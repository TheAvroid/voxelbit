"""netrelay.py -- THE PLAYERS' MEETING PLACE (networking stage 1, user 2026-11-01: "go ahead and start on stage 1. I also
want players to be able to chat within the game as well and they can see eachothers messages").

A relay, not a game server: it keeps no world. Every game connects here over TCP, says which map it is on, and from then
on what it sends -- where its player stands and what it is doing, ~15 times a second, and the lines it chats -- is passed
on to every other game on the SAME map. Each world stays its own (stage 1: presence + chat).

PLAYER ACCOUNTS (user 2026-11-02: "can we create a player login, so that a player has their own custom name along with
their own password. and the server remembers it for when they want to log in again?"). A name can be OWNED: the first
/login with a name makes the account, every later one has to bring the same password. The password itself never crosses
the network and is never kept here -- the game turns it into a key (PBKDF2-SHA256 of the password, salted with the name:
platform/netplay.cpp NetPlay::deriveKey) and, logging in, proves it holds the key by signing a one-time challenge
(HMAC-SHA256 over "<nonce>:<name>"). Only an account's FIRST login sends the key itself. The keys are kept in
<data>/accounts.json. A guest (no login, or an older game) keeps its name unless an account owns it; then it plays as
guest<id>. Logging in where you are already logged in closes the older connection (DENIED there, so it stops retrying).

One line a message, words split by single spaces, '\n' at the end (platform/netplay.h is the other side):

    game -> relay   HELLO <version> <map> <name> [LOGIN]   first, once (LOGIN: an account's, version 2 on)
                    PROOF <hmac hex>                   (answering AUTH .. OLD) the challenge, signed with the key
                    MAKE <key hex>                     (answering AUTH .. NEW) the new account's key
                    S <state...>                       its player, as it is (passed on as is)
                    C <text>                           a chat line
                    BYE
    relay -> game   AUTH <nonce> OLD|NEW               (LOGIN) the name has an account / has none yet
                    DENIED <why...>                    the login was refused (the connection then closes)
                    WELCOME <id> <name>                your id, and the name you have here
                    JOIN <id> <name>                   someone here (everyone already here too, after WELCOME)
                    LEAVE <id>
                    S <id> <state...>
                    C <id> <text>
                    FULL                               the map has kMaxPerMap players already

    python netrelay.py [--port 40000] [--host 0.0.0.0] [--data <folder for accounts.json>]

Started by /host in the game (pythonw, hidden); anyone who can reach this PC's port joins with /join <address>.
"""
import argparse
import asyncio
import hashlib
import hmac
import json
import os
import re
import secrets
import sys
import time

VERSION = 2
MAX_PER_MAP = 16
IDLE_S = 20.0            # nothing heard this long: gone
MAX_LINE = 600           # a longer line is cut off (a chat line is held to 120 by the game)
NAME_RE = re.compile(r'[^a-z0-9.\-]')
KEY_RE = re.compile(r'^[0-9a-f]{64}$')
AUTH_S = 15.0            # an AUTH not answered this long: gone
FAILS_MAX = 8            # this many refused logins from one address...
FAILS_S = 300.0          # ...within this long, and it is refused outright until they age out


def log(*a):
    print(time.strftime('[%H:%M:%S]'), *a, flush=True)


class Peer:
    def __init__(self, pid, writer):
        self.id = pid
        self.writer = writer
        self.map = None
        self.name = None
        self.heard = time.monotonic()
        self.account = None   # the account's name, logged in


class Accounts:
    """name -> {key, made, seen}, in one json file written whole (a temp file, then renamed over)."""

    def __init__(self, folder):
        self.path = os.path.join(folder, 'accounts.json')
        self.all = {}
        try:
            with open(self.path, encoding='utf-8') as f:
                self.all = json.load(f)
        except FileNotFoundError:
            pass
        log(f'{len(self.all)} accounts in {self.path}')

    def save(self):
        tmp = self.path + '.tmp'
        with open(tmp, 'w', encoding='utf-8') as f:
            json.dump(self.all, f, indent=1, sort_keys=True)
            f.flush()
            os.fsync(f.fileno())
        os.replace(tmp, self.path)

    def get(self, name):
        return self.all.get(name)

    def make(self, name, key):
        now = int(time.time())
        self.all[name] = {'key': key, 'made': now, 'seen': now}
        self.save()

    def seen(self, name):
        self.all[name]['seen'] = int(time.time())
        self.save()


def proof_of(key_hex, nonce, name):
    return hmac.new(bytes.fromhex(key_hex), f'{nonce}:{name}'.encode(), hashlib.sha256).hexdigest()


class Relay:
    def __init__(self, data):
        self.next_id = 1
        self.maps = {}   # map -> {id: Peer}
        self.accounts = Accounts(data)
        self.online = {}   # account name -> Peer (logged in)
        self.fails = {}    # address -> [times of refused logins]

    def send(self, p, line):
        try:
            p.writer.write((line + '\n').encode('utf-8', 'replace'))
        except Exception:
            pass

    def others(self, p):
        return [q for q in self.maps.get(p.map, {}).values() if q is not p]

    def broadcast(self, p, line):
        for q in self.others(p):
            self.send(q, line)

    def recent_fails(self, ip):
        now = time.monotonic()
        t = [x for x in self.fails.get(ip, []) if now - x < FAILS_S]
        if t:
            self.fails[ip] = t
        else:
            self.fails.pop(ip, None)
        return t

    async def login(self, p, reader, writer, ip, name):
        """The LOGIN half of a HELLO: True when the name is theirs (made or proved); else DENIED is sent."""
        async def deny(why):
            self.send(p, f'DENIED {why}')
            await writer.drain()
            log(f'#{p.id} {name} from {ip}: refused ({why})')
            return False
        if len(self.recent_fails(ip)) >= FAILS_MAX:
            return await deny('too many wrong passwords -- wait a few minutes')
        acct = self.accounts.get(name)
        nonce = secrets.token_hex(16)
        self.send(p, f'AUTH {nonce} {"OLD" if acct else "NEW"}')
        await writer.drain()
        try:
            raw = await asyncio.wait_for(reader.readline(), timeout=AUTH_S)
        except asyncio.TimeoutError:
            return await deny('no answer')
        verb, _, arg = raw.decode('utf-8', 'replace').strip().partition(' ')
        if acct:
            if verb != 'PROOF' or not hmac.compare_digest(arg.lower(), proof_of(acct['key'], nonce, name)):
                self.fails.setdefault(ip, []).append(time.monotonic())
                return await deny('wrong password')
            self.accounts.seen(name)
        else:
            key = arg.lower()
            if verb != 'MAKE' or not KEY_RE.match(key):
                return await deny('bad account key')
            self.accounts.make(name, key)
            log(f'#{p.id} account made: {name} (from {ip})')
        old = self.online.get(name)
        if old is not None and old is not p:   # (logged in somewhere else: that one goes, and is told not to come back)
            self.send(old, 'DENIED logged in somewhere else')
            try:
                old.writer.close()
            except Exception:
                pass
        self.online[name] = p
        return True

    async def handle(self, reader, writer):
        p = Peer(self.next_id, writer)
        self.next_id += 1
        addr = writer.get_extra_info('peername')
        sock = writer.get_extra_info('socket')
        try:
            import socket
            sock.setsockopt(socket.IPPROTO_TCP, socket.TCP_NODELAY, 1)
        except Exception:
            pass
        try:
            while True:
                try:
                    raw = await asyncio.wait_for(reader.readline(), timeout=IDLE_S)
                except asyncio.TimeoutError:
                    log(f'#{p.id} {p.name} silent {IDLE_S:.0f} s -- dropped')
                    break
                if not raw:
                    break
                p.heard = time.monotonic()
                line = raw.decode('utf-8', 'replace').rstrip('\r\n')[:MAX_LINE]
                verb, _, rest = line.partition(' ')
                if p.map is None:
                    if verb != 'HELLO':
                        break
                    parts = rest.split(' ', 2)
                    if len(parts) < 3:
                        break
                    try:
                        ver = int(parts[0])
                    except ValueError:
                        ver = 1
                    want_login = False
                    if ver >= 2:   # (version 1 sent the name alone, spaces and all)
                        words = parts[2].split(' ')
                        parts[2], want_login = words[0], len(words) > 1 and words[1] == 'LOGIN'
                    m = NAME_RE.sub('', parts[1].lower())[:40] or 'world'
                    name = NAME_RE.sub('', parts[2].lower())[:12] or f'player{p.id}'
                    if len(self.maps.get(m, {})) >= MAX_PER_MAP:
                        self.send(p, 'FULL')
                        await writer.drain()
                        break
                    if want_login:
                        if not await self.login(p, reader, writer, addr[0], name):
                            break
                        p.account = name
                    elif self.accounts.get(name) is not None:
                        name = f'guest{p.id}'   # (an account owns that name)
                    here = self.maps.setdefault(m, {})
                    p.map, p.name = m, name
                    here[p.id] = p
                    self.send(p, f'WELCOME {p.id} {p.name}')
                    for q in self.others(p):
                        self.send(p, f'JOIN {q.id} {q.name}')
                    self.broadcast(p, f'JOIN {p.id} {p.name}')
                    log(f'#{p.id} {name}{" (account)" if p.account else ""} joined {m} from {addr[0]} ({len(here)} here)')
                elif verb == 'S':
                    self.broadcast(p, f'S {p.id} {rest}')
                elif verb == 'C':
                    text = ''.join(ch for ch in rest if ch >= ' ')[:120].strip()
                    if text:
                        log(f'#{p.id} {p.name}: {text}')
                        self.broadcast(p, f'C {p.id} {text}')
                elif verb == 'BYE':
                    break
                await writer.drain()
        except (ConnectionError, OSError):
            pass
        finally:
            if p.account and self.online.get(p.account) is p:
                del self.online[p.account]
            if p.map is not None:
                self.maps.get(p.map, {}).pop(p.id, None)
                self.broadcast(p, f'LEAVE {p.id}')
                log(f'#{p.id} {p.name} left {p.map}')
                if not self.maps.get(p.map):
                    self.maps.pop(p.map, None)
            try:
                writer.close()
            except Exception:
                pass


async def main():
    ap = argparse.ArgumentParser()
    ap.add_argument('--host', default='0.0.0.0')
    ap.add_argument('--port', type=int, default=40000)
    ap.add_argument('--data', default=os.path.dirname(os.path.abspath(__file__)), help='where accounts.json is kept')
    a = ap.parse_args()
    os.makedirs(a.data, exist_ok=True)
    relay = Relay(a.data)
    server = await asyncio.start_server(relay.handle, a.host, a.port)
    log(f'netrelay v{VERSION} listening on {a.host}:{a.port}')
    async with server:
        await server.serve_forever()


if __name__ == '__main__':
    try:
        asyncio.run(main())
    except KeyboardInterrupt:
        sys.exit(0)
