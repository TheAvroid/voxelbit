"""Lake Tahoe's lidar trees, shrubs and boulders, window by window AS THE TILES ARRIVE
(user 2026-10-10: "you can start the bake as soon as the tiles are in").

    python tools/tahoe_lidar.py once        bake every window whose tiles are all in, merge, install
    python tools/tahoe_lidar.py watch [MIN] the same every MIN minutes (default 10) until all are done
    python tools/tahoe_lidar.py status      which windows wait for how many tiles

THE BLOCK is geobake's (UTM 10N, E 736000..776000, N 4311000..4351000, 1 m), cut into 8 x 8
windows of 5 km (100 m of pad each side). Two lidar projects, ONE A PLACE (lpcfetch's rule):
CA_SierraNevada_B22 (UTM 10 and 11 -- lpc2trees places each tile by its own zone) wherever it
flew, NV_USFSR4_D23 (Conus Albers) on the Nevada side it did not; a window takes the tiles of
both that touch it and lpc2trees reads each in its own projection. Tiles left off B22's keep-list
(wholly over the lake, tools/lake_tiles.py) are not waited for.

A WINDOW'S GROUND IS CUT, NOT RE-BAKED: blk.vbdem / .vbcov / .vbndvi are the block bake's own
rows (the same 1 m UTM grid), so the trees stand on exactly the ground the engine draws.

THE ORDER: nearest Emerald Bay first (the spawn), so the first trees grow where the player is.
INSTALL: the merged .vbtrees / .vbshrubs go into engine/assets/dem -- only while no v1.exe runs.
"""
import json, math, os, shutil, struct, subprocess, sys, time

E0, N1, W = 736000.0, 4351000.0, 40000
CORE, PAD = 5000, 100
NW = W // CORE
PLACE = 'C:/voxelbit/source/places/tahoe40'
BAKE = PLACE + '/bake/tahoe40'
WORK = PLACE + '/trees'
ASSETS = 'C:/voxelbit/engine/assets/dem'
TOOLS = os.path.dirname(os.path.abspath(__file__))
SPAWN = (-4508.0, 16144.0)   # world x, z of Inspiration Point (world = block grid - 20000, +z south)
PROJECTS = [  # (name, the fetch dir, a keep-list or None)
    ('CA_SierraNevada_B22', PLACE + '/lpc', PLACE + '/lpc/keep_b22.txt'),
    ('NV_USFSR4_D23', PLACE + '/lpc_nv', None),
]

A, F = 6378137.0, 1 / 298.257222101
E2 = F * (2 - F)


def ll2utm(lat, lon, zone=10):
    k0 = 0.9996
    lon0 = math.radians((zone - 1) * 6 - 180 + 3)
    phi, lam = math.radians(lat), math.radians(lon)
    ep2 = E2 / (1 - E2)
    N = A / math.sqrt(1 - E2 * math.sin(phi) ** 2)
    T = math.tan(phi) ** 2
    C = ep2 * math.cos(phi) ** 2
    Aa = math.cos(phi) * (lam - lon0)
    M = A * ((1 - E2 / 4 - 3 * E2 ** 2 / 64 - 5 * E2 ** 3 / 256) * phi - (3 * E2 / 8 + 3 * E2 ** 2 / 32 + 45 * E2 ** 3 / 1024) * math.sin(2 * phi)
             + (15 * E2 ** 2 / 256 + 45 * E2 ** 3 / 1024) * math.sin(4 * phi) - (35 * E2 ** 3 / 3072) * math.sin(6 * phi))
    x = k0 * N * (Aa + (1 - T + C) * Aa ** 3 / 6 + (5 - 18 * T + T * T + 72 * C - 58 * ep2) * Aa ** 5 / 120) + 500000
    y = k0 * (M + N * math.tan(phi) * (Aa * Aa / 2 + (5 - T + 9 * C + 4 * C * C) * Aa ** 4 / 24
                                       + (61 - 58 * T + T * T + 600 * C - 330 * ep2) * Aa ** 6 / 720))
    return x, y


def utm2ll(x, y, zone=10):
    k0 = 0.9996
    x -= 500000.0
    m = y / k0
    mu = m / (A * (1 - E2 / 4 - 3 * E2 ** 2 / 64 - 5 * E2 ** 3 / 256))
    e1 = (1 - math.sqrt(1 - E2)) / (1 + math.sqrt(1 - E2))
    p = mu + (3 * e1 / 2 - 27 * e1 ** 3 / 32) * math.sin(2 * mu) + (21 * e1 ** 2 / 16 - 55 * e1 ** 4 / 32) * math.sin(4 * mu) \
        + (151 * e1 ** 3 / 96) * math.sin(6 * mu)
    ep2 = E2 / (1 - E2)
    C = ep2 * math.cos(p) ** 2
    T = math.tan(p) ** 2
    Nn = A / math.sqrt(1 - E2 * math.sin(p) ** 2)
    R = A * (1 - E2) / (1 - E2 * math.sin(p) ** 2) ** 1.5
    D = x / (Nn * k0)
    lat = p - (Nn * math.tan(p) / R) * (D * D / 2 - (5 + 3 * T + 10 * C - 4 * C * C - 9 * ep2) * D ** 4 / 24
                                       + (61 + 90 * T + 298 * C + 45 * T * T - 252 * ep2 - 3 * C * C) * D ** 6 / 720)
    lon = (D - (1 + 2 * T + C) * D ** 3 / 6 + (5 - 2 * C + 28 * T - 3 * C * C + 8 * ep2 + 24 * T * T) * D ** 5 / 120) / math.cos(p)
    return math.degrees(lat), (zone - 1) * 6 - 180 + 3 + math.degrees(lon)


def windows():
    out = []
    for j in range(NW):
        for i in range(NW):
            ce, cn = E0 + i * CORE, N1 - j * CORE
            wx, wz = ce - E0 + CORE / 2 - W / 2, N1 - cn + CORE / 2 - W / 2
            out.append((math.hypot(wx - SPAWN[0], wz - SPAWN[1]), i, j, ce, cn))
    out.sort()
    return [(i, j, ce, cn) for _, i, j, ce, cn in out]


def tile_index():
    """Every needed tile of every project: name -> (path, its UTM-10 bounding box)."""
    idx = {}
    taken = set()
    for name, d, keep in PROJECTS:
        js = os.path.join(d, 'tnm_lpc.json')
        if not os.path.exists(js):
            continue
        allowed = set(l.strip() for l in open(keep)) if keep and os.path.exists(keep) else None
        for it in json.load(open(js)):
            url = it['downloadURL']
            if '/' + name + '/' not in url and '_' + name + '_' not in url:
                continue
            t = os.path.basename(url)
            if t in idx or (allowed is not None and t not in allowed):
                continue
            b = it['boundingBox']
            xs, ys = [], []
            for la in (b['minY'], b['maxY']):
                for lo in (b['minX'], b['maxX']):
                    x, y = ll2utm(la, lo)
                    xs.append(x), ys.append(y)
            idx[t] = (os.path.join(d, 'laz', t), name, min(xs), max(xs), min(ys), max(ys), int(it.get('sizeInBytes') or 0))
    # ONE PROJECT A PLACE -- PER 1 m CELL, NOT PER TILE (2026-10-14, user: "there seems to be missing lidar data here",
    # a bare slope of Mt Rose): a D23 tile whose middle a B22 tile's BOX covered was dropped, but B22's 11SKD4847 is half
    # flown -- its box covers a hole. Every D23 tile is taken now, and lpc2trees --fill-tag lets it fill only the cells
    # B22 left with no return at all (where B22 flew, B22 alone, as before).
    return idx


def need(idx, ce, cn):
    e0, e1, n0, n1 = ce - PAD - 50, ce + CORE + PAD + 50, cn - CORE - PAD - 50, cn + PAD + 50
    return [t for t, v in idx.items() if v[3] > e0 and v[2] < e1 and v[5] > n0 and v[4] < n1]


def have(v):
    return os.path.exists(v[0]) and (not v[6] or os.path.getsize(v[0]) == v[6])


def cut(wd, e0w, n1w, size):
    """The window's ground, cover and NDVI, cut from the block bake's rows."""
    i0, j0 = int(e0w - E0), int(N1 - n1w)
    def rows(src, hdr, bpc, planes, fill):
        with open(src, 'rb') as f:
            h = f.read(hdr)
            bw, bh = struct.unpack('<ii', h[8:16])
            outs = []
            for pl in range(planes):
                out = bytearray(fill * (size * size))
                for j in range(size):
                    bj = min(max(j0 + j, 0), bh - 1)
                    a, b = max(0, i0), min(bw, i0 + size)
                    f.seek(hdr + pl * bw * bh * bpc + (bj * bw + a) * bpc)
                    out[(j * size + (a - i0)) * bpc:(j * size + (b - i0)) * bpc] = f.read((b - a) * bpc)
                outs.append(out)
            return h, outs
    h, (dem,) = rows(BAKE + '.vbdem', 104, 4, 1, b'\0\0\0\0')
    hd = bytearray(h)
    hd[8:16] = struct.pack('<ii', size, size)
    open(os.path.join(wd, 'blk.vbdem'), 'wb').write(bytes(hd) + bytes(dem))
    h, (cov, shore) = rows(BAKE + '.vbcov', 210, 1, 2, b'\0')
    hc = bytearray(h)
    hc[8:16] = struct.pack('<ii', size, size)
    open(os.path.join(wd, 'blk.vbcov'), 'wb').write(bytes(hc) + bytes(cov) + bytes(shore))
    h, (nd,) = rows(BAKE + '.vbndvi', 16, 1, 1, b'\x7f')
    open(os.path.join(wd, 'blk.vbndvi'), 'wb').write(b'VBNDVI1\0' + struct.pack('<ii', size, size) + bytes(nd))


def bake_window(i, j, ce, cn, tiles, idx):
    name = 'win_%d_%d' % (i, j)
    wd = os.path.join(WORK, name)
    os.makedirs(os.path.join(wd, 'laz'), exist_ok=True)
    for t in tiles:
        dst = os.path.join(wd, 'laz', t)
        if not os.path.exists(dst):
            os.link(idx[t][0], dst)
    e0w, n1w, size = ce - PAD, cn + PAD, CORE + 2 * PAD
    cut(wd, e0w, n1w, size)
    lat, lon = utm2ll(e0w + size / 2, n1w - size / 2)
    env = dict(os.environ)
    env['PATH'] = 'C:/msys64/mingw64/bin;' + env.get('PATH', '')
    base = [os.path.join(TOOLS, 'lpc2trees.exe'), os.path.join(wd, 'laz'), os.path.join(wd, 'blk'), '%.6f' % lat, '%.6f' % lon, str(size)]
    tail = ['--src', 'utm', '--utm-block', str(int(e0w)), str(int(n1w)), '--utm-zone', '10', '--fill-tag', 'NV_USFSR4_D23', '--work', wd, '--force']   # (the block is zone 10 everywhere: lpc2trees gUtmZone)
    ox, oz = (e0w - E0) - W / 2, (N1 - n1w) - W / 2
    for lay, out, extra in (('trees', 'trees.vbtrees', []),
                            ('shrubs', 'shrubs.vbtrees', ['--reuse', '--layer', 'shrubs']),
                            ('rocks', 'rocks.vbrock', ['--reuse', '--layer', 'rocks', '--origin', str(ox), str(oz)])):
        dst = os.path.join(wd, out)
        if os.path.exists(dst):
            continue
        if lay != 'trees' and not os.path.exists(os.path.join(wd, 'lpc2trees.cache')):
            break
        r = subprocess.run(base + [dst] + tail + extra, env=env, stdout=open(os.path.join(wd, 'lpc2%s.log' % lay), 'w'),
                           stderr=subprocess.STDOUT)
        print(name, lay, 'exit', r.returncode, flush=True)
        if r.returncode != 0:
            break


def relayer():
    """THE BAKED WINDOWS AGAIN, after the block's cover changed (2026-10-10: Emerald Bay's glint
    specks were land): each one's ground, cover and NDVI re-cut, its shrubs and boulders re-run
    from its cache (the trees stand: no lidar crown grows on water)."""
    for i, j, ce, cn in windows():
        wd = os.path.join(WORK, 'win_%d_%d' % (i, j))
        if not os.path.exists(os.path.join(wd, 'lpc2trees.cache')):
            continue
        e0w, n1w, size = ce - PAD, cn + PAD, CORE + 2 * PAD
        cut(wd, e0w, n1w, size)
        lat, lon = utm2ll(e0w + size / 2, n1w - size / 2)
        env = dict(os.environ)
        env['PATH'] = 'C:/msys64/mingw64/bin;' + env.get('PATH', '')
        base = [os.path.join(TOOLS, 'lpc2trees.exe'), os.path.join(wd, 'laz'), os.path.join(wd, 'blk'), '%.6f' % lat, '%.6f' % lon, str(size)]
        tail = ['--src', 'utm', '--utm-block', str(int(e0w)), str(int(n1w)), '--utm-zone', '10', '--work', wd, '--force', '--reuse']
        ox, oz = (e0w - E0) - W / 2, (N1 - n1w) - W / 2
        for lay, out, extra in (('shrubs', 'shrubs.vbtrees', ['--layer', 'shrubs']),
                                ('rocks', 'rocks.vbrock', ['--layer', 'rocks', '--origin', str(ox), str(oz)])):
            r = subprocess.run(base + [os.path.join(wd, out)] + tail + extra, env=env,
                               stdout=open(os.path.join(wd, 'lpc2%s.log' % lay), 'w'), stderr=subprocess.STDOUT)
            print('win_%d_%d' % (i, j), lay, 'redone, exit', r.returncode, flush=True)


def merge(fname, dst):
    recs = []
    for i, j, ce, cn in windows():
        p = os.path.join(WORK, 'win_%d_%d' % (i, j), fname)
        if not os.path.exists(p):
            continue
        b = open(p, 'rb').read()
        n = struct.unpack('<i', b[8:12])[0]
        ox, oz = (ce - PAD) - E0, N1 - (cn + PAD)
        for k in range(n):
            x, z, h, r = struct.unpack('<4f', b[12 + 16 * k:28 + 16 * k])
            bx, bz = x + ox, z + oz
            if ce - E0 <= bx < ce - E0 + CORE and N1 - cn <= bz < N1 - cn + CORE:
                recs.append((bx, bz, h, r))
    with open(dst, 'wb') as f:
        f.write(b'VBTREE1\0')
        f.write(struct.pack('<i', len(recs)))
        f.write(b''.join(struct.pack('<4f', *r) for r in recs))
    return len(recs)


def game_running():
    out = subprocess.run(['tasklist', '/FI', 'IMAGENAME eq v1.exe'], capture_output=True, text=True).stdout
    return 'v1.exe' in out


def once():
    idx = tile_index()
    done = 0
    for i, j, ce, cn in windows():
        wd = os.path.join(WORK, 'win_%d_%d' % (i, j))
        if all(os.path.exists(os.path.join(wd, f)) for f in ('trees.vbtrees', 'shrubs.vbtrees', 'rocks.vbrock')):
            done += 1
            continue
        tiles = need(idx, ce, cn)
        if not tiles:   # all lake (or no lidar at all): nothing to grow
            os.makedirs(wd, exist_ok=True)
            for f in ('trees.vbtrees', 'shrubs.vbtrees'):
                open(os.path.join(wd, f), 'wb').write(b'VBTREE1\0' + struct.pack('<i', 0))
            open(os.path.join(wd, 'rocks.vbrock'), 'wb').write(b'')
            done += 1
            continue
        missing = [t for t in tiles if not have(idx[t])]
        if missing:
            continue
        bake_window(i, j, ce, cn, tiles, idx)
        done += 1
    os.makedirs(PLACE + '/bake', exist_ok=True)
    nt = merge('trees.vbtrees', BAKE + '.vbtrees')
    ns = merge('shrubs.vbtrees', BAKE + '.vbshrubs')
    print('merged: %d trees, %d shrubs from %d of %d windows' % (nt, ns, done, NW * NW), flush=True)
    # THE BOULDERS over the square that holds every baked window with rock (tools/rock2tiles
    # keeps the whole square in memory -- 20 km of 0.5 m cells is ~5 GB; the full 40 km block,
    # 19 GB, waits for a tile-by-tile merge)
    rocks = []
    for i, j, ce, cn in windows():
        p = os.path.join(WORK, 'win_%d_%d' % (i, j), 'rocks.vbrock')
        if os.path.exists(p) and os.path.getsize(p) > 28:
            rocks.append((i, j, p))
    haveRocks = False
    if rocks:
        # the whole block: rock2tiles merges a band of tiles at a time (~0.2 GB at 40 km)
        r = subprocess.run([os.path.join(TOOLS, 'rock2tiles.exe'), BAKE + '.vbrocks', '0', '0', str(-W / 2), str(-W / 2), str(W),
                            str(CORE)] + [q[2] for q in rocks], capture_output=True, text=True)
        print('rocks: %d windows -> exit %d %s' % (len(rocks), r.returncode,
                                                   r.stdout.strip().splitlines()[-1] if r.stdout.strip() else ''), flush=True)
        haveRocks = r.returncode == 0
    if game_running():
        print('a game is running: not installed (next pass)', flush=True)
    else:
        for e in ('vbtrees', 'vbshrubs') + (('vbrocks',) if haveRocks else ()):
            shutil.copyfile(BAKE + '.' + e, ASSETS + '/tahoe40.' + e)
        print('installed into', ASSETS, flush=True)
    return done


def status():
    idx = tile_index()
    for i, j, ce, cn in windows():
        tiles = need(idx, ce, cn)
        miss = sum(1 for t in tiles if not have(idx[t]))
        wd = os.path.join(WORK, 'win_%d_%d' % (i, j))
        st = 'baked' if os.path.exists(os.path.join(wd, 'trees.vbtrees')) else ('READY' if not miss else 'waiting %d/%d' % (miss, len(tiles)))
        print('win_%d_%d  %s' % (i, j, st))


if __name__ == '__main__':
    cmd = sys.argv[1] if len(sys.argv) > 1 else 'status'
    if cmd == 'status':
        status()
    elif cmd == 'once':
        once()
    elif cmd == 'relayer':
        relayer()
        once()
    elif cmd == 'watch':
        every = float(sys.argv[2]) if len(sys.argv) > 2 else 10.0
        while once() < NW * NW:
            time.sleep(every * 60)
        print('all windows baked', flush=True)
