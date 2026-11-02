"""Publish an update for the voxelbit launcher (updater/updater.cpp).

    py -3 tools/publish_update.py --keygen       make the signing key (once) and write updater/pubkey.h
    py -3 tools/publish_update.py                stage the game (package.py's stage), publish it
    py -3 tools/publish_update.py --launcher-only    publish only a new launcher over the last game

(user 2026-10-23: "the website will say download on the button, it downloads the launcher (which auto updates)";
2026-10-26: "start" -- unsigned for now: "I cant do the code signing cert because im not making any money yet".)

---------------------------------------------------------------------------
WHAT GOES ON THE SERVER (voxelbit.net/update/)
---------------------------------------------------------------------------

    manifest.json   every file of the game: its path, size, SHA-256 and the pieces it is made of; the launcher's own entry
    manifest.sig    ECDSA P-256 over manifest.json's exact bytes (64 bytes, r then s) -- the launcher carries the public
                    key (updater/pubkey.h) and refuses a manifest that does not verify, so whoever gets into the web host
                    still cannot hand players a different game. Not code signing: free, and ours.
    chunks/ab/<sha256>   a piece of a file, 16 MB at most, XPRESS_HUFF-compressed (Windows' own, Cabinet.dll -- the
                    launcher decompresses with the same API) unless that did not shrink it; named by the SHA-256 of its
                    UNCOMPRESSED bytes, so a piece that did not change is never uploaded or downloaded again, and its URL
                    never changes meaning (Cloudflare may cache it forever)

The store of every piece ever published is release-update/store (kept; never pushed). Each run writes
release-update/outbox/<version>/: 1-chunks/ (only the pieces the server does not have yet) and 2-manifest/. UPLOAD
1-chunks FIRST, then 2-manifest -- a manifest that names pieces not there yet would fail every player's update.

The installed layout is the Inno installer's (tools/voxelbit.iss): %LOCALAPPDATA%\\voxelbit\\voxelbit.exe (v1.exe
renamed), its DLLs and plugins beside it, data\\ under it -- so a player who installed with the old installer is
adopted in place: the launcher hashes what is there and fetches only what differs.
"""
import ctypes
import hashlib
import json
import os
import re
import shutil
import subprocess
import sys
import time

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
sys.path.insert(0, os.path.join(ROOT, 'tools'))
import package   # stage(), sweep(), Compressor, STAGE

PIECE = 16 << 20
OUT = os.path.join(ROOT, 'release-update')
STORE = os.path.join(OUT, 'store')
KEY = os.path.join(os.path.expanduser('~'), '.voxelbit', 'update-signing-key.pem')
PUBKEY_H = os.path.join(ROOT, 'updater', 'pubkey.h')
LAUNCHER_SRC = os.path.join(ROOT, 'updater', 'updater.cpp')
LAUNCHER_EXE = os.path.join(ROOT, 'updater', 'voxelbit.exe')
# THE DOWNLOAD -- the launcher under the plain name (user 2026-10-26: "rename the launcher exe file to just voxelbit.exe").
# NOT website\\voxelbit.exe: that is still the old installer the download button serves; this goes up in its place the
# day the site switches to the launcher
DOWNLOAD = os.path.join(OUT, 'download', 'voxelbit.exe')
# what the installed game is started with -- the installer's shortcut line ({app} is the install folder)
RUN_EXE = 'voxelbit.exe'
# (the map is package.py's MAP -- the one it ships -- since 2026-11-01's island, tahoe80OA; was tahoe40 written out)
RUN_MAP = re.search(r"^MAP = '([^']+)'", open(os.path.join(ROOT, 'tools', 'package.py'), encoding='utf-8').read(), re.M).group(1)
RUN_ARGS = ('--player --loading-window --clip-dem "{app}\\data\\engine\\assets\\dem\\%s.vbdem" --no-dome '
            '--granite --forest-spawn' % RUN_MAP)


def keygen():
    from cryptography.hazmat.primitives.asymmetric import ec
    from cryptography.hazmat.primitives import serialization
    if os.path.exists(KEY):
        print('publish: the key exists already (%s) -- not replacing it: every launcher out there trusts it' % KEY)
        k = serialization.load_pem_private_key(open(KEY, 'rb').read(), None)
    else:
        os.makedirs(os.path.dirname(KEY), exist_ok=True)
        k = ec.generate_private_key(ec.SECP256R1())
        with open(KEY, 'wb') as f:
            f.write(k.private_bytes(serialization.Encoding.PEM, serialization.PrivateFormat.PKCS8,
                                    serialization.NoEncryption()))
        print('publish: new signing key at %s -- BACK IT UP. Lost, no launcher already installed can be updated again'
              % KEY)
    n = k.public_key().public_numbers()
    xy = n.x.to_bytes(32, 'big') + n.y.to_bytes(32, 'big')
    with open(PUBKEY_H, 'w') as f:
        f.write('// THE UPDATE SIGNING KEY\'S PUBLIC HALF -- written by tools/publish_update.py --keygen. The private half is\n'
                '// %USERPROFILE%\\.voxelbit\\update-signing-key.pem, never in the repository.\n#pragma once\n'
                'static const unsigned char kVbUpdatePubXY[64] = {\n')
        for i in range(0, 64, 16):
            f.write('    ' + ', '.join('0x%02x' % b for b in xy[i:i + 16]) + ',\n')
        f.write('};\n')
    print('publish: wrote %s' % PUBKEY_H)


def sign(data):
    from cryptography.hazmat.primitives.asymmetric import ec, utils
    from cryptography.hazmat.primitives import hashes, serialization
    if not os.path.exists(KEY):
        sys.exit('publish: no signing key -- run with --keygen first')
    k = serialization.load_pem_private_key(open(KEY, 'rb').read(), None)
    r, s = utils.decode_dss_signature(k.sign(data, ec.ECDSA(hashes.SHA256())))
    return r.to_bytes(32, 'big') + s.to_bytes(32, 'big')


def piece_path(h):
    return os.path.join(STORE, 'chunks', h[:2], h)


def add_file(path, comp, fresh):
    """Hash a file and store its pieces; returns its manifest entry's (size, sha256, pieces)."""
    whole = hashlib.sha256()
    pieces = []
    with open(path, 'rb') as f:
        while True:
            data = f.read(PIECE)
            if not data:
                break
            whole.update(data)
            h = hashlib.sha256(data).hexdigest()
            dst = piece_path(h)
            if os.path.exists(dst):
                z = os.path.getsize(dst)
                stored = 1 if z == len(data) and open(dst, 'rb').read() == data else 0
            else:
                body, stored = comp.chunk(data)
                stored = 1 if stored else 0
                os.makedirs(os.path.dirname(dst), exist_ok=True)
                with open(dst + '.part', 'wb') as o:
                    o.write(body)
                os.replace(dst + '.part', dst)
                z = len(body)
                fresh.add(h)
            pieces.append([h, z, stored])
    return os.path.getsize(path), whole.hexdigest(), pieces


def launcher_version():
    m = re.search(r'#define\s+VB_LAUNCHER_VERSION\s+(\d+)', open(LAUNCHER_SRC, encoding='utf-8').read())
    return int(m.group(1)) if m else 0


def git_short():
    try:
        return subprocess.run(['git', '-C', ROOT, 'rev-parse', '--short', 'HEAD'], capture_output=True, text=True).stdout.strip()
    except OSError:
        return ''


def main():
    args = sys.argv[1:]
    if '--keygen' in args:
        keygen()
        return
    if not os.path.exists(LAUNCHER_EXE):
        sys.exit('publish: no %s -- build it with updater\\build.bat' % LAUNCHER_EXE)
    t0 = time.time()
    fresh = set()
    last = os.path.join(OUT, 'manifest.json')
    with package.Compressor() as comp:
        if '--launcher-only' in args:
            if not os.path.exists(last):
                sys.exit('publish: nothing published yet -- publish the game first')
            man = json.load(open(last, encoding='utf-8'))
        else:
            print('publish: staging the game (package.py)')
            package.stage()
            files = []
            try:
                for top, rename in (('app', True), ('data', False)):
                    base = os.path.join(package.STAGE, top)
                    for dp, _, fn in os.walk(base):
                        for name in sorted(fn):
                            full = os.path.join(dp, name)
                            rel = os.path.relpath(full, base).replace('\\', '/')
                            # the installer's layout: app\\* at the root (v1.exe as voxelbit.exe), data\\* under data/
                            p = (RUN_EXE if rel == 'v1.exe' else rel) if rename else 'data/' + rel
                            s, h, pcs = add_file(full, comp, fresh)
                            files.append({'p': p, 's': s, 'h': h, 'c': pcs})
            finally:
                package.sweep()
            files.sort(key=lambda e: e['p'])
            stamp = time.strftime('%Y.%m.%d.%H%M')
            man = {'format': 1, 'version': stamp, 'build': git_short(), 'piece': PIECE,
                   'run': {'exe': RUN_EXE, 'args': RUN_ARGS}, 'files': files}
        s, h, pcs = add_file(LAUNCHER_EXE, comp, fresh)
        man['launcher'] = {'version': launcher_version(), 's': s, 'h': h, 'c': pcs}
        if '--launcher-only' in args:
            man['version'] = man['version'].split('+')[0] + '+L%d' % man['launcher']['version']
    body = json.dumps(man, separators=(',', ':'), sort_keys=True).encode('utf-8')
    sig = sign(body)
    os.makedirs(OUT, exist_ok=True)
    with open(last, 'wb') as f:
        f.write(body)
    with open(os.path.join(OUT, 'manifest.sig'), 'wb') as f:
        f.write(sig)
    # THE OUTBOX: what the server does not have yet, then the manifest
    box = os.path.join(OUT, 'outbox', man['version'].replace('+', '_'))
    if os.path.isdir(box):
        shutil.rmtree(box)
    sent_list = os.path.join(OUT, 'uploaded.txt')   # every piece ever put in an outbox (the server has them once uploaded)
    sent = set(open(sent_list).read().split()) if os.path.exists(sent_list) else set()
    need = set()
    for e in man['files'] + [man['launcher']]:
        for h, _, _ in e['c']:
            if h not in sent:
                need.add(h)
    nbytes = 0
    for h in sorted(need):
        dst = os.path.join(box, '1-chunks', 'chunks', h[:2], h)
        os.makedirs(os.path.dirname(dst), exist_ok=True)
        try:
            os.link(piece_path(h), dst)
        except OSError:
            shutil.copy2(piece_path(h), dst)
        nbytes += os.path.getsize(dst)
    os.makedirs(os.path.join(box, '2-manifest'), exist_ok=True)
    shutil.copy2(last, os.path.join(box, '2-manifest', 'manifest.json'))
    shutil.copy2(os.path.join(OUT, 'manifest.sig'), os.path.join(box, '2-manifest', 'manifest.sig'))
    with open(sent_list, 'a') as f:
        for h in sorted(need):
            f.write(h + '\n')
    # the website's download: the launcher itself
    os.makedirs(os.path.dirname(DOWNLOAD), exist_ok=True)
    shutil.copy2(LAUNCHER_EXE, DOWNLOAD)
    total = sum(e['s'] for e in man['files'])
    print('publish: version %s (%s), %d files, %.2f GB; launcher v%d' % (
        man['version'], man.get('build', ''), len(man['files']), total / 1e9, man['launcher']['version']))
    print('publish: %d new pieces this time (%.1f MB to upload, %d pieces stored in all) -- %.0f s' % (
        len(need), nbytes / 1e6, sum(len(f) for _, _, f in os.walk(os.path.join(STORE, 'chunks'))), time.time() - t0))
    print('publish: UPLOAD %s\\1-chunks\\chunks  into  public_html/update/chunks  FIRST,' % box)
    print('         then   %s\\2-manifest\\*     into  public_html/update/' % box)
    print('         the launcher for the download button: %s' % DOWNLOAD)


if __name__ == '__main__':
    main()
