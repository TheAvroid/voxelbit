"""The Kebler block's lidar trees, window by window (the Kebler prototype, 2026-10-10).

lpc2trees holds its rasters for the whole block at 0.5 m -- for 30 x 30 km that is
~3.6 G cells a raster, far past this machine's 32 GB -- so the block is cut into
5 km windows (100 m of pad each side), each its own small geobake block with only
the lidar tiles that touch it (hard links, no copies), and the windows' cores are
stitched into one .vbtrees in the block's own grid.

    python tools/kebler_trees.py run   [--only I,J] [--threads N]
    python tools/kebler_trees.py merge OUT.vbtrees

The lidar (CO_WestCentral_2019) is NAD83(2011) / Conus Albers (EPSG 6350) in 1 km
tiles named for their SW corner: w0938n1828 is x -938000..-937000, y 1828000..1829000.
A window whose tiles are not all downloaded yet is skipped (run again later).
"""
import math, os, struct, subprocess, sys

E0, N1, W = 300000.0, 4320000.0, 30000          # the block (geobake's --e0 --n1 --w/--h)
CORE, PAD = 5000, 100
LAZ = 'C:/voxelbit/source/places/kebler/lpc/laz'
DEM = 'C:/voxelbit/source/places/kebler/dem'
FILL = 'C:/geo/dem/colorado/13arcsec_10m'
NAIP = 'C:/voxelbit/source/places/kebler/naip'
WORK = 'C:/voxelbit/source/places/kebler/trees'
TOOLS = os.path.dirname(os.path.abspath(__file__))
PREFIX = 'USGS_LPC_CO_WestCentral_2019_A19_'


def _listed():
    import json
    p = os.path.join(os.path.dirname(LAZ), 'tnm_lpc.json')
    d = json.load(open(p))
    items = d['items'] if isinstance(d, dict) else d
    return set(os.path.basename(it['downloadURL']) for it in items if 'CO_WestCentral_2019' in it.get('downloadURL', ''))


LISTED = _listed()
ALLOW_MISSING = 0   # --allow-missing N: bake a window short of N tiles (12 the TNM list names were never fetched)

# -- projections (GRS80): UTM 13 inverse, Albers 6350 forward --------------------
A, F = 6378137.0, 1 / 298.257222101
E2 = F * (2 - F)
E = math.sqrt(E2)


def utm2ll(x, y, zone=13):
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


def qf(phi):
    s = math.sin(phi)
    return (1 - E2) * (s / (1 - E2 * s * s) - (1 / (2 * E)) * math.log((1 - E * s) / (1 + E * s)))


def mf(phi):
    s = math.sin(phi)
    return math.cos(phi) / math.sqrt(1 - E2 * s * s)


_p1, _p2, _p0 = map(math.radians, (29.5, 45.5, 23.0))
_n = (mf(_p1) ** 2 - mf(_p2) ** 2) / (qf(_p2) - qf(_p1))
_C = mf(_p1) ** 2 + _n * qf(_p1)
_rho0 = A * math.sqrt(_C - _n * qf(_p0)) / _n


def ll2alb(lat, lon):
    rho = A * math.sqrt(_C - _n * qf(math.radians(lat))) / _n
    th = _n * math.radians(lon + 96.0)
    return rho * math.sin(th), _rho0 - rho * math.cos(th)


def windows():
    for j in range(W // CORE):
        for i in range(W // CORE):
            yield i, j, E0 + i * CORE, N1 - j * CORE


def tiles_for(e0, n1):
    xs, ys = [], []
    for e in (e0 - PAD - 200, e0 + CORE + PAD + 200):
        for n in (n1 + PAD + 200, n1 - CORE - PAD - 200):
            x, y = ll2alb(*utm2ll(e, n))
            xs.append(x), ys.append(y)
    out = []
    for tx in range(int(math.floor(min(xs) / 1000)), int(math.floor(max(xs) / 1000)) + 1):
        for ty in range(int(math.floor(min(ys) / 1000)), int(math.floor(max(ys) / 1000)) + 1):
            out.append('%sw%04dn%04d.laz' % (PREFIX, -tx, ty))
    return out


def run(only=None, threads=0):
    os.makedirs(WORK, exist_ok=True)
    have = set(os.listdir(LAZ))
    for i, j, ce, cn in windows():
        if only and (i, j) not in only:
            continue
        name = 'win_%d_%d' % (i, j)
        wd = os.path.join(WORK, name)
        out = os.path.join(wd, 'trees.vbtrees')
        if os.path.exists(out):
            print(name, 'done already')
            continue
        # ONLY THE TILES THE PROJECT HAS COUNT: one it never flew is not in TNM's list
        need = [t for t in tiles_for(ce, cn) if t in LISTED]
        missing = [t for t in need if t not in have]
        if len(missing) > ALLOW_MISSING:
            print(name, 'waiting for %d of %d tiles' % (len(missing), len(need)))
            continue
        os.makedirs(os.path.join(wd, 'laz'), exist_ok=True)
        for t in need:
            src, dst = os.path.join(LAZ, t), os.path.join(wd, 'laz', t)
            if t in have and not os.path.exists(dst):
                os.link(src, dst)
        e0w, n1w, size = ce - PAD, cn + PAD, CORE + 2 * PAD
        blk = os.path.join(wd, 'blk')
        if not os.path.exists(blk + '.vbcov'):
            subprocess.run(['cmd', '/c', os.path.join(TOOLS, 'geobake.bat'), '--dem-dir', DEM, '--fill-dir', FILL,
                            '--naip-dir', NAIP, '--epsg', '26913', '--e0', str(int(e0w)), '--n1', str(int(n1w)),
                            '--w', str(size), '--h', str(size), '--out', blk], check=True,
                           stdout=open(os.path.join(wd, 'geobake.log'), 'w'), stderr=subprocess.STDOUT)
        lat, lon = utm2ll(e0w + size / 2, n1w - size / 2)
        cmd = [os.path.join(TOOLS, 'lpc2trees.exe'), os.path.join(wd, 'laz'), blk, '%.6f' % lat, '%.6f' % lon, str(size), out,
               '--src', 'albers', '--utm-block', str(int(e0w)), str(int(n1w)), '--work', wd]
        if threads:
            cmd += ['--threads', str(threads)]
        env = dict(os.environ)
        env['PATH'] = 'C:/msys64/mingw64/bin;' + env.get('PATH', '')
        print(name, '%d tiles (%d missing) ...' % (len(need), len(missing)), flush=True)
        r = subprocess.run(cmd, env=env, stdout=open(os.path.join(wd, 'lpc2trees.log'), 'w'), stderr=subprocess.STDOUT)
        print(name, 'exit', r.returncode, 'trees' if os.path.exists(out) else 'NO TREES (see lpc2trees.log)', flush=True)


def merge(dst):
    recs = []
    for i, j, ce, cn in windows():
        p = os.path.join(WORK, 'win_%d_%d' % (i, j), 'trees.vbtrees')
        if not os.path.exists(p):
            print('win_%d_%d missing' % (i, j))
            continue
        b = open(p, 'rb').read()
        n = struct.unpack('<i', b[8:12])[0]
        e0w, n1w = ce - PAD, cn + PAD
        ox, oz = e0w - E0, N1 - n1w           # the window's grid in the block's
        kept = 0
        for k in range(n):
            x, z, h, r = struct.unpack('<4f', b[12 + 16 * k:28 + 16 * k])
            bx, bz = x + ox, z + oz
            if ce - E0 <= bx < ce - E0 + CORE and N1 - cn <= bz < N1 - cn + CORE:
                recs.append((bx, bz, h, r))
                kept += 1
        print('win_%d_%d: %d of %d' % (i, j, kept, n))
    with open(dst, 'wb') as f:
        f.write(b'VBTREE1\0')
        f.write(struct.pack('<i', len(recs)))
        for rec in recs:
            f.write(struct.pack('<4f', *rec))
    print('wrote %s: %d trees' % (dst, len(recs)))


def cut_ndvi(full, wd, e0w, n1w, size):
    """The window's NDVI, cut from the block's (geobake's <block>.vbndvi -- the same 1 m
    UTM grid); outside the block (the pad of an edge window) 0, which nothing reads."""
    dst = os.path.join(wd, 'blk.vbndvi')
    if os.path.exists(dst) and os.path.getmtime(dst) > os.path.getmtime(full):
        return
    with open(full, 'rb') as f:
        hd = f.read(16)
        bw, bh = struct.unpack('<ii', hd[8:16])
        i0, j0 = int(e0w - E0), int(N1 - n1w)
        out = bytearray(b'\x7f' * (size * size))
        for j in range(size):
            bj = j0 + j
            if bj < 0 or bj >= bh:
                continue
            a, b = max(0, i0), min(bw, i0 + size)
            if b <= a:
                continue
            f.seek(16 + bj * bw + a)
            out[j * size + (a - i0):j * size + (b - i0)] = f.read(b - a)
    with open(dst, 'wb') as g:
        g.write(b'VBNDVI1\0' + struct.pack('<ii', size, size))
        g.write(out)


def layers(full_ndvi, only=None):
    """THE BUSHES AND BOULDERS (2026-10-10): each window's shrubs.vbtrees and rocks.vbrock
    from its cached rasters (lpc2trees --reuse --layer shrubs / rocks)."""
    for i, j, ce, cn in windows():
        if only and (i, j) not in only:
            continue
        name = 'win_%d_%d' % (i, j)
        wd = os.path.join(WORK, name)
        if not os.path.exists(os.path.join(wd, 'lpc2trees.cache')):
            print(name, 'no cache (run first)')
            continue
        e0w, n1w, size = ce - PAD, cn + PAD, CORE + 2 * PAD
        cut_ndvi(full_ndvi, wd, e0w, n1w, size)
        lat, lon = utm2ll(e0w + size / 2, n1w - size / 2)
        base = [os.path.join(TOOLS, 'lpc2trees.exe'), os.path.join(wd, 'laz'), os.path.join(wd, 'blk'), '%.6f' % lat, '%.6f' % lon,
                str(size)]
        tail = ['--src', 'albers', '--utm-block', str(int(e0w)), str(int(n1w)), '--work', wd, '--reuse']
        env = dict(os.environ)
        env['PATH'] = 'C:/msys64/mingw64/bin;' + env.get('PATH', '')
        # the window's NW corner in WORLD metres (the DEM centred on 0, +z south)
        ox, oz = (e0w - E0) - W / 2, (N1 - n1w) - W / 2
        for lay, out, extra in (('shrubs', 'shrubs.vbtrees', []), ('rocks', 'rocks.vbrock', ['--origin', str(ox), str(oz)])):
            dst = os.path.join(wd, out)
            if os.path.exists(dst) and os.path.getmtime(dst) > os.path.getmtime(os.path.join(TOOLS, 'lpc2trees.exe')):
                continue
            r = subprocess.run(base + [dst] + tail + ['--layer', lay] + extra, env=env,
                               stdout=open(os.path.join(wd, 'lpc2%s.log' % lay), 'w'), stderr=subprocess.STDOUT)
            print(name, lay, 'exit', r.returncode, flush=True)


def merge_shrubs(dst):
    recs = []
    for i, j, ce, cn in windows():
        p = os.path.join(WORK, 'win_%d_%d' % (i, j), 'shrubs.vbtrees')
        if not os.path.exists(p):
            print('win_%d_%d shrubs missing' % (i, j))
            continue
        b = open(p, 'rb').read()
        n = struct.unpack('<i', b[8:12])[0]
        e0w, n1w = ce - PAD, cn + PAD
        ox, oz = e0w - E0, N1 - n1w
        for k in range(n):
            x, z, h, r = struct.unpack('<4f', b[12 + 16 * k:28 + 16 * k])
            bx, bz = x + ox, z + oz
            if ce - E0 <= bx < ce - E0 + CORE and N1 - cn <= bz < N1 - cn + CORE:
                recs.append((bx, bz, h, r))
    with open(dst, 'wb') as f:
        f.write(b'VBTREE1\0')
        f.write(struct.pack('<i', len(recs)))
        for rec in recs:
            f.write(struct.pack('<4f', *rec))
    print('wrote %s: %d shrubs' % (dst, len(recs)))


def merge_rocks(dst):
    ws = [os.path.join(WORK, 'win_%d_%d' % (i, j), 'rocks.vbrock') for i, j, ce, cn in windows()]
    ws = [w for w in ws if os.path.exists(w)]
    subprocess.run([os.path.join(TOOLS, 'rock2tiles.exe'), dst, '0', '0', str(-W / 2), str(-W / 2), str(W), str(CORE)] + ws, check=True)


if __name__ == '__main__':
    if sys.argv[1] == 'layers':
        only = None
        if '--only' in sys.argv:
            a, b = sys.argv[sys.argv.index('--only') + 1].split(',')
            only = {(int(a), int(b))}
        layers(sys.argv[2], only)
    elif sys.argv[1] == 'merge-shrubs':
        merge_shrubs(sys.argv[2])
    elif sys.argv[1] == 'merge-rocks':
        merge_rocks(sys.argv[2])
    elif sys.argv[1] == 'run':
        only, th = None, 0
        if '--only' in sys.argv:
            a, b = sys.argv[sys.argv.index('--only') + 1].split(',')
            only = {(int(a), int(b))}
        if '--allow-missing' in sys.argv:
            ALLOW_MISSING = int(sys.argv[sys.argv.index('--allow-missing') + 1])
        if '--threads' in sys.argv:
            th = int(sys.argv[sys.argv.index('--threads') + 1])
        run(only, th)
    else:
        merge(sys.argv[2])
