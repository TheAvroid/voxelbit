"""bakecrop -- cut a small SQUARE out of a finished place bake, every layer the engine reads, as a map of its own.

    py engine/tools/bakecrop.py <src dir>/<name>.vbdem <dst dir>/<new>.vbdem --x <world x> --z <world z> --size <m>
         [--home <x> <z> <yaw>]   (in the NEW map's world metres; default its middle, facing north)
         [--name <place>]         (the place's NAME -- default the new map's file name; NEVER the source's: a cabin, a
                                  /home and a map's own hooks are keyed by it -- phys1 named 'diablo' sent physics.bat to
                                  earth.bat's cabin, 100 km away, 2026-11-26)

(user 2026-11-26: "can you get a very small 1kmx1km peice of our earth.bat world and put it in physics.bat for testing...
make sure this 1km area has trees" -- the 1 km sandbox for the PhysX -> Jolt work, cut from dia100.)

THE FRAME. A map is centred on 0: a DEM w samples wide has world x = column - (w - 1) / 2. The new map's columns are
the old ones less c0, so every position moves by S = (W - 1)/2 - c0 - (N - 1)/2 (and the same in z) -- tree and shrub
records (in the DEM's sample grid) simply lose c0 / r0; boulders and every gridded layer's origin (world metres) gain S.

WHAT IS CUT (the rest are optional to the engine and left out: roads, bridges, houses, tunnels, caves, rivers, the
full-res .vbrocks -- outcrops stand in for it when boulders are bodies -- and .vbndvi / .metatrees, which it never reads):
  .vbdem  .vbcov            the rows/columns, lon/lat origin moved, min/max recomputed (.vbtile is baked by the game)
  .vbtrees .vbshrubs        the records inside, less c0/r0
  .vbboulders               the boulders inside, plus S
  .vboutcrops (VBROCKS*)    the 64 m tiles touching it, blobs copied as they are, origin plus S
  .vbmoss                   the tiles touching it, origin plus S
  .vbevt .vbtmap            the 30 m cells touching it (+2), origin plus S; the TreeMap tree lists kept whole
  .vbplace                  the source's, with town 0 and the new home
numpy only (memory-mapped: dia100's layers are 2-170 GB).
"""
import os
import struct
import sys

import numpy as np

DEMH = struct.Struct('<8s2i6d2f8i')        # 104 bytes
COVH = struct.Struct('<8s2i6di30s28i')     # 210 bytes


def side(path, ext):
    return path[:-len('.vbdem')] + ext


def main():
    a = sys.argv[1:]
    if len(a) < 2:
        print(__doc__)
        return 2
    src, dst = a[0], a[1]
    cx = cz = None
    size = 1000
    home = None
    name = None
    i = 2
    while i < len(a):
        if a[i] == '--x': cx = float(a[i + 1]); i += 2
        elif a[i] == '--z': cz = float(a[i + 1]); i += 2
        elif a[i] == '--size': size = int(a[i + 1]); i += 2
        elif a[i] == '--home': home = (float(a[i + 1]), float(a[i + 2]), float(a[i + 3])); i += 4
        elif a[i] == '--name': name = a[i + 1]; i += 2
        else:
            print('unknown arg', a[i]); return 2
    if cx is None or cz is None:
        print('need --x and --z'); return 2
    os.makedirs(os.path.dirname(dst) or '.', exist_ok=True)

    # -- the DEM: the frame everything else follows
    with open(src, 'rb') as f:
        h = list(DEMH.unpack(f.read(DEMH.size)))
    W, H = h[1], h[2]
    N = size
    c0 = int(round(cx + (W - 1) / 2 - N / 2))
    r0 = int(round(cz + (H - 1) / 2 - N / 2))
    c0 = max(0, min(W - N, c0)); r0 = max(0, min(H - N, r0))
    SX = (W - 1) / 2 - c0 - (N - 1) / 2
    SZ = (H - 1) / 2 - r0 - (N - 1) / 2
    print('crop  columns %d..%d rows %d..%d  -> world shift (%+.1f, %+.1f)' % (c0, c0 + N, r0, r0 + N, SX, SZ))
    dem = np.memmap(src, dtype='<f4', mode='r', offset=DEMH.size, shape=(H, W))
    cut = np.ascontiguousarray(dem[r0:r0 + N, c0:c0 + N])
    h[1], h[2] = N, N
    h[3] += c0 * h[5]            # originLon: west edge east by c0 steps
    h[4] -= r0 * h[6]            # originLat: north edge south by r0 steps (lat = originLat - row * stepLat)
    h[9], h[10] = float(cut.min()), float(cut.max())
    with open(dst, 'wb') as f:
        f.write(DEMH.pack(*h)); f.write(cut.tobytes())
    print('  .vbdem       %d x %d, %.0f..%.0f m' % (N, N, h[9], h[10]))

    # -- the cover: the same grid
    cs, cd = side(src, '.vbcov'), side(dst, '.vbcov')
    if os.path.exists(cs):
        with open(cs, 'rb') as f:
            ch = list(COVH.unpack(f.read(COVH.size)))
        # PLANES, ONE AFTER THE OTHER (fixed 2026-11-28 -- water.bat's pond came out with no water): a .vbcov is
        # W x H bytes of plane 0 (class << 4 | colour -- what the engine reads, demtiles.cpp) then W x H of plane 1 (the
        # distance to shore, naip2cov.py). This read them as two bytes a sample side by side, so every crop's cover was
        # plane 0's rows 2r, 2r+1 squeezed into one -- the classes scrambled (phys1's too)
        planes = (os.path.getsize(cs) - COVH.size) // (ch[1] * ch[2])
        cov = np.memmap(cs, dtype=np.uint8, mode='r', offset=COVH.size, shape=(planes, ch[2], ch[1]))
        cc = np.ascontiguousarray(cov[:, r0:r0 + N, c0:c0 + N])
        ch[1], ch[2] = N, N
        ch[3] += c0 * ch[5]; ch[4] -= r0 * ch[6]
        with open(cd, 'wb') as f:
            f.write(COVH.pack(*ch)); f.write(cc.tobytes())
        print('  .vbcov       %d plane(s)' % planes)

    # -- trees + shrubs: records in the DEM's sample grid
    for ext in ('.vbtrees', '.vbshrubs'):
        ts = side(src, ext)
        if not os.path.exists(ts): continue
        r = np.memmap(ts, dtype='<f4', mode='r', offset=12).reshape(-1, 4)
        keep = []
        step = 20_000_000
        for k in range(0, len(r), step):
            b = np.asarray(r[k:k + step])
            m = (b[:, 0] >= c0) & (b[:, 0] < c0 + N) & (b[:, 1] >= r0) & (b[:, 1] < r0 + N)
            if m.any():
                b = b[m].copy(); b[:, 0] -= c0; b[:, 1] -= r0; keep.append(b)
        out = np.concatenate(keep) if keep else np.zeros((0, 4), '<f4')
        with open(side(dst, ext), 'wb') as f:
            f.write(b'VBTREE1\0' + struct.pack('<i', len(out)) + out.astype('<f4').tobytes())
        print('  %-12s %d' % (ext, len(out)))

    # -- boulders: world metres
    bs = side(src, '.vbboulders')
    if os.path.exists(bs):
        r = np.memmap(bs, dtype='<f4', mode='r', offset=12).reshape(-1, 8)
        lo, hi = -(N - 1) / 2 - 0.5, (N - 1) / 2 + 0.5
        keep = []
        step = 20_000_000
        for k in range(0, len(r), step):
            b = np.asarray(r[k:k + step]).copy()
            b[:, 0] += SX; b[:, 1] += SZ
            m = (b[:, 0] >= lo) & (b[:, 0] < hi) & (b[:, 1] >= lo) & (b[:, 1] < hi)
            if m.any(): keep.append(b[m])
        out = np.concatenate(keep) if keep else np.zeros((0, 8), '<f4')
        with open(side(dst, '.vbboulders'), 'wb') as f:
            f.write(b'VBBOULD1' + struct.pack('<i', len(out)) + out.astype('<f4').tobytes())
        print('  .vbboulders  %d' % len(out))

    ox0, ox1 = -(N / 2) - SX, (N / 2) - SX
    oz0, oz1 = -(N / 2) - SZ, (N / 2) - SZ

    # -- outcrops (VBROCKS1/2/3): whole 64 m tiles, blobs as they are
    os_ = side(src, '.vboutcrops')
    if os.path.exists(os_):
        with open(os_, 'rb') as f:
            mg = f.read(8)
            x0, z0, cell = struct.unpack('<3f', f.read(12))
            tc, tx, ty = struct.unpack('<3i', f.read(12))
            packed = mg in (b'VBROCKS2', b'VBROCKS3')
            off = np.frombuffer(f.read(8 * tx * ty), '<u8').reshape(ty, tx)
            ln = np.frombuffer(f.read(4 * tx * ty), '<u4').reshape(ty, tx) if packed else None
            tm = tc * cell
            i0 = max(0, int(np.floor((ox0 - x0) / tm))); i1 = min(tx, int(np.ceil((ox1 - x0) / tm)))
            j0 = max(0, int(np.floor((oz0 - z0) / tm))); j1 = min(ty, int(np.ceil((oz1 - z0) / tm)))
            nx, ny = i1 - i0, j1 - j0
            raw = tc * tc * 2   # (VBROCKS1: an unpacked tile -- rock2tiles' 2 bytes a cell)
            blobs, noff, nln = [], np.zeros((ny, nx), '<u8'), np.zeros((ny, nx), '<u4')
            pos = 8 + 24 + 8 * nx * ny + (4 * nx * ny if packed else 0)
            for j in range(ny):
                for i in range(nx):
                    o = int(off[j0 + j, i0 + i])
                    if not o: continue
                    L = int(ln[j0 + j, i0 + i]) if packed else raw
                    f.seek(o); blob = f.read(L)
                    noff[j, i] = pos; nln[j, i] = L; blobs.append(blob); pos += L
        with open(side(dst, '.vboutcrops'), 'wb') as g:
            g.write(mg + struct.pack('<3f', x0 + i0 * tm + SX, z0 + j0 * tm + SZ, cell) + struct.pack('<3i', tc, nx, ny))
            g.write(noff.tobytes())
            if packed: g.write(nln.tobytes())
            for b in blobs: g.write(b)
        print('  .vboutcrops  %d x %d tiles, %d with rock' % (nx, ny, len(blobs)))

    # -- moss: whole tiles, raw
    ms = side(src, '.vbmoss')
    if os.path.exists(ms):
        with open(ms, 'rb') as f:
            mg = f.read(8)
            mw, mh = struct.unpack('<2i', f.read(8))
            mx0, mz0 = struct.unpack('<2d', f.read(16))
            mcell, = struct.unpack('<f', f.read(4))
            mt, mtx, mty = struct.unpack('<3i', f.read(12))
            off = np.frombuffer(f.read(8 * mtx * mty), '<u8').reshape(mty, mtx)
            tm = mt * mcell
            i0 = max(0, int(np.floor((ox0 - mx0) / tm))); i1 = min(mtx, int(np.ceil((ox1 - mx0) / tm)))
            j0 = max(0, int(np.floor((oz0 - mz0) / tm))); j1 = min(mty, int(np.ceil((oz1 - mz0) / tm)))
            nx, ny = i1 - i0, j1 - j0
            tb = mt * mt
            blobs, noff = [], np.zeros((ny, nx), '<u8')
            pos = 8 + 8 + 16 + 4 + 12 + 8 * nx * ny
            for j in range(ny):
                for i in range(nx):
                    o = int(off[j0 + j, i0 + i])
                    if not o: continue
                    f.seek(o); blobs.append(f.read(tb)); noff[j, i] = pos; pos += tb
        with open(side(dst, '.vbmoss'), 'wb') as g:
            g.write(mg + struct.pack('<2i', nx * mt, ny * mt) + struct.pack('<2d', mx0 + i0 * tm + SX, mz0 + j0 * tm + SZ))
            g.write(struct.pack('<f', mcell) + struct.pack('<3i', mt, nx, ny) + noff.tobytes())
            for b in blobs: g.write(b)
        print('  .vbmoss      %d x %d tiles, %d with moss' % (nx, ny, len(blobs)))

    # -- the stands (.vbevt) and TreeMap (.vbtmap): 30 m cells, +2 round
    for ext in ('.vbevt', '.vbtmap'):
        es = side(src, ext)
        if not os.path.exists(es): continue
        with open(es, 'rb') as f:
            mg = f.read(8)
            ew, eh = struct.unpack('<2i', f.read(8))
            ex0, ez0, ec = struct.unpack('<3f', f.read(12))
            cnt = struct.unpack('<2i', f.read(8)) if ext == '.vbtmap' else None
            grid = np.frombuffer(f.read(2 * ew * eh), '<u2').reshape(eh, ew)
            rest = f.read()   # (.vbtmap: the tree lists, kept whole)
        i0 = max(0, int(np.floor((ox0 - ex0) / ec)) - 2); i1 = min(ew, int(np.ceil((ox1 - ex0) / ec)) + 2)
        j0 = max(0, int(np.floor((oz0 - ez0) / ec)) - 2); j1 = min(eh, int(np.ceil((oz1 - ez0) / ec)) + 2)
        g2 = np.ascontiguousarray(grid[j0:j1, i0:i1])
        with open(side(dst, ext), 'wb') as g:
            g.write(mg + struct.pack('<2i', i1 - i0, j1 - j0) + struct.pack('<3f', ex0 + i0 * ec + SX, ez0 + j0 * ec + SZ, ec))
            if cnt: g.write(struct.pack('<2i', *cnt))
            g.write(g2.tobytes()); g.write(rest)
        print('  %-12s %d x %d cells' % (ext, i1 - i0, j1 - j0))

    # -- the place: the source's rules, no town, the new home
    ps = side(src, '.vbplace')
    lines = open(ps, encoding='utf-8').read().splitlines() if os.path.exists(ps) else ['name x']
    hx, hz, hy = home if home else (0.0, 0.0, 0.0)
    out = ['# %s -- cut from %s by tools/bakecrop.py (%d m square at %.0f, %.0f)' % (
        os.path.basename(dst), os.path.basename(src), N, cx, cz)]
    for ln in lines:
        k = ln.split()[0] if ln.split() else ''
        if k.startswith('#') or k in ('home', 'town', 'name'): continue
        out.append(ln)
    out += ['name      %s' % (name or os.path.basename(dst)[:-len('.vbdem')]), 'town      0', 'home      %.0f %.0f %.0f' % (hx, hz, hy)]
    open(side(dst, '.vbplace'), 'w', encoding='utf-8', newline='\r\n').write('\n'.join(out) + '\n')
    print('  .vbplace     home %.0f %.0f %.0f' % (hx, hz, hy))
    return 0


if __name__ == '__main__':
    sys.exit(main())
