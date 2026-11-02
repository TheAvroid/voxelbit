"""netrelay.py -- THE PLAYERS' MEETING PLACE (networking stage 1, user 2026-11-01: "go ahead and start on stage 1. I also
want players to be able to chat within the game as well and they can see eachothers messages").

A relay, not a game server: it keeps no world. Every game connects here over TCP, says which map it is on, and from then
on what it sends -- where its player stands and what it is doing, ~15 times a second, and the lines it chats -- is passed
on to every other game on the SAME map. Each world stays its own (stage 1: presence + chat).

One line a message, words split by single spaces, '\n' at the end (platform/netplay.h is the other side):

    game -> relay   HELLO <version> <map> <name>       first, once
                    S <state...>                       its player, as it is (passed on as is)
                    C <text>                           a chat line
                    BYE
    relay -> game   WELCOME <id>                       your id
                    JOIN <id> <name>                   someone here (everyone already here too, after WELCOME)
                    LEAVE <id>
                    S <id> <state...>
                    C <id> <text>
                    FULL                               the map has kMaxPerMap players already

    python netrelay.py [--port 40000] [--host 0.0.0.0]

Started by /host in the game (pythonw, hidden); anyone who can reach this PC's port joins with /join <address>.
"""
import argparse
import asyncio
import re
import sys
import time

VERSION = 1
MAX_PER_MAP = 16
IDLE_S = 20.0            # nothing heard this long: gone
MAX_LINE = 600           # a longer line is cut off (a chat line is held to 120 by the game)
NAME_RE = re.compile(r'[^a-z0-9.\-]')


def log(*a):
    print(time.strftime('[%H:%M:%S]'), *a, flush=True)


class Peer:
    def __init__(self, pid, writer):
        self.id = pid
        self.writer = writer
        self.map = None
        self.name = None
        self.heard = time.monotonic()


class Relay:
    def __init__(self):
        self.next_id = 1
        self.maps = {}   # map -> {id: Peer}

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
                    m = NAME_RE.sub('', parts[1].lower())[:40] or 'world'
                    name = NAME_RE.sub('', parts[2].lower())[:12] or f'player{p.id}'
                    here = self.maps.setdefault(m, {})
                    if len(here) >= MAX_PER_MAP:
                        self.send(p, 'FULL')
                        await writer.drain()
                        break
                    p.map, p.name = m, name
                    here[p.id] = p
                    self.send(p, f'WELCOME {p.id}')
                    for q in self.others(p):
                        self.send(p, f'JOIN {q.id} {q.name}')
                    self.broadcast(p, f'JOIN {p.id} {p.name}')
                    log(f'#{p.id} {name} joined {m} from {addr[0]} ({len(here)} here)')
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
    a = ap.parse_args()
    relay = Relay()
    server = await asyncio.start_server(relay.handle, a.host, a.port)
    log(f'netrelay v{VERSION} listening on {a.host}:{a.port}')
    async with server:
        await server.serve_forever()


if __name__ == '__main__':
    try:
        asyncio.run(main())
    except KeyboardInterrupt:
        sys.exit(0)
