"""THE EAST UNDER AN OCEAN (user 2026-10-24: "I want you to remove the east side completely with an ocean" -> a natural
shore, the hills as islands -> "detect the really flat areas and fill them with water": the east's).

    python tools/tahoe_ocean.py --km 60 --from e --to f

The sea stands at LAKE TAHOE'S OWN LEVEL (1897.89 m, its flat surface in the block's .vbdem) -- the engine's one water
level, so the lake's water, shore and depth rules serve it unchanged -- and comes in from the map's EAST EDGE: every
cell below that level and connected to the east edge is sea (100 km2 of probe at 100 m: 772 km2, the Carson, Eagle and
Washoe valleys and the low hills, the coast along the Carson Range's east foot from x ~14 km; it never meets the
lake -- the range is higher all along). What stands above the level stays, islands with their plants.
  1. the sea at 10 m, each cell its LOWEST metre (a channel lets the sea through), labelled from the east edge
  2. at 1 m, every cell of it (and the 10 m ring round it) under the level: the ground = the level (the water's
     surface, as the lake's), the cover = water (byte 80, the lake's), NDVI 128, the shore byte = its distance to land
     (capped 255 -- the engine reads the depth from it, as the lake's where its bed was not surveyed)
  3. every tree, shrub, boulder and outcrop in the sea gone; the rocks re-split; the tiles packed
The lake bed, species map and place file are hard links to --from's.
"""
import os, shutil, struct, subprocess, sys, time
import numpy as np
from scipy import ndimage

TOOLS = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, TOOLS)
from places import P

KM = int(sys.argv[sys.argv.index('--km') + 1]) if '--km' in sys.argv else 60
SRC = P['dir'] + '/bake/%s%d%s' % (P['prefix'], KM, sys.argv[sys.argv.index('--from') + 1] if '--from' in sys.argv else '')
DST = P['dir'] + '/bake/%s%d%s' % (P['prefix'], KM, sys.argv[sys.argv.index('--to') + 1])
W = KM * 1000
LAKE = 1897.89           # Lake Tahoe's surface in the block (checked: the lake's cells all read this)
# THE SEA STANDS 0.6 m OVER THE LAKE (user 2026-10-24: "the water is artifacting in the east ... the light blue square
# should not be there"): at the lake's own level the engine took it for Lake Tahoe and read its depth off the lake's
# survey and its coarse filled grid -- a big square round the lake, shallow outside the lake: turquoise, cut square.
# Water more than half a metre off the lake's level is another water (ClipGround::waterDepthM, the lagoons' rule): the
# shore rule's bowl, everywhere alike. --level overrides.
LEVEL = float(sys.argv[sys.argv.index('--level') + 1]) if '--level' in sys.argv else LAKE + 0.6
C = 10                   # the probe cell, m
STRIP, MARGIN = 2000, 260
WATER_BYTE, WATER_NDVI = 80, 128


def log(m):
    print('[%s] %s' % (time.strftime('%H:%M'), m), flush=True)


def copy(ext):
    if not os.path.exists(DST + ext):
        t0 = time.time()
        shutil.copyfile(SRC + ext, DST + ext + '.part')
        os.replace(DST + ext + '.part', DST + ext)
        log('copied %s (%.0f s)' % (ext, time.time() - t0))


def main():
    dem0 = np.memmap(SRC + '.vbdem', np.float32, 'r', 104, (W, W))
    n = W // C
    lo = np.zeros((n, n), np.float32)
    for j0 in range(0, W, 1000):
        lo[j0 // C:(j0 + 1000) // C] = np.asarray(dem0[j0:j0 + 1000]).reshape(1000 // C, C, n, C).min(axis=(1, 3))
    below = lo < LEVEL
    lab, k = ndimage.label(below, structure=np.ones((3, 3)))
    sea10 = np.isin(lab, np.unique(lab[:, -1][lab[:, -1] > 0]))
    cand10 = ndimage.binary_dilation(sea10, structure=np.ones((3, 3)))
    xs = (np.arange(n) + 0.5) * C - W / 2
    log('the sea at 10 m: %.0f km2 from the east edge, its coast from world x %.1f km' %
        (sea10.sum() * C * C / 1e6, xs[np.nonzero(sea10.any(axis=0))[0].min()] / 1000))
    del lo, lab
    for ext in ('.vbdem', '.vbcov', '.vbndvi'):
        copy(ext)
    dem = np.memmap(DST + '.vbdem', np.float32, 'r+', 104, (W, W))
    cov = np.memmap(DST + '.vbcov', np.uint8, 'r+', 210, (2, W, W))
    ndv = np.memmap(DST + '.vbndvi', np.uint8, 'r+', 16, (W, W))
    # 2. the sea at 1 m, a strip at a time; the shore distances over the strip and MARGIN rows either side
    sea_rows = np.nonzero(cand10.any(axis=1))[0]
    r0, r1 = int(sea_rows.min()) * C, int(sea_rows.max() + 1) * C
    newCells = 0
    sea1 = {}   # strip start -> the strip's new-sea mask, packed (for the shore pass)
    for j0 in range(r0, r1, STRIP):
        j1 = min(W, j0 + STRIP, r1)
        m10 = np.repeat(np.repeat(cand10[j0 // C:(j1 + C - 1) // C], C, axis=0), C, axis=1)[:j1 - j0]
        d = np.array(dem[j0:j1])
        c0 = np.array(cov[0, j0:j1])
        s = m10 & (d < LEVEL) & ((c0 >> 4) != 5)
        if s.any():
            d[s] = LEVEL
            dem[j0:j1] = d
            c0[s] = WATER_BYTE
            cov[0, j0:j1] = c0
            nd = np.array(ndv[j0:j1])
            nd[s] = WATER_NDVI
            ndv[j0:j1] = nd
            newCells += int(s.sum())
            sea1[j0] = np.packbits(s, axis=1)
    dem.flush(), cov.flush(), ndv.flush()
    log('the sea at 1 m: %.1f km2 of new water at %.2f m' % (newCells / 1e6, LEVEL))
    for j0, packed in sea1.items():
        j1 = min(W, j0 + STRIP, r1)
        a0, a1 = max(0, j0 - MARGIN), min(W, j1 + MARGIN)
        wat = (np.asarray(cov[0, a0:a1]) >> 4) == 5
        dist = ndimage.distance_transform_edt(wat)[j0 - a0:j1 - a0]
        s = np.unpackbits(packed, axis=1, count=W).astype(bool)
        sh = np.array(cov[1, j0:j1])
        sh[s] = np.minimum(255, np.rint(dist[s])).astype(np.uint8)
        cov[1, j0:j1] = sh
    cov.flush()
    log('the shore distances written')
    beaches(dem, cov, ndv, r0, r1)
    # 3. the plants and rocks in the sea (and on its beaches)
    for ext in ('.vbtrees', '.vbshrubs'):
        b = open(SRC + ext, 'rb').read()
        nrec = struct.unpack('<i', b[8:12])[0]
        a = np.frombuffer(b[12:12 + 16 * nrec], np.float32).reshape(nrec, 4)
        x = np.clip(a[:, 0].astype(np.int64), 0, W - 1)
        z = np.clip(a[:, 1].astype(np.int64), 0, W - 1)
        wet = np.zeros(nrec, bool)
        for k0 in range(0, nrec, 4_000_000):   # (the records are grouped by region: read their rows' cover in place)
            k1 = min(nrec, k0 + 4_000_000)
            wet[k0:k1] = np.isin(cov[0][z[k0:k1], x[k0:k1]] >> 4, (5, BEACH))
        keep = a[~wet]
        with open(DST + ext + '.part', 'wb') as f:
            f.write(b'VBTREE1\0' + struct.pack('<i', len(keep)) + keep.tobytes())
        os.replace(DST + ext + '.part', DST + ext)
        log('%s: %d in the water dropped, %d kept' % (ext, int(wet.sum()), len(keep)))
    rocks(cov)
    r = subprocess.run([os.path.join(TOOLS, 'vbtiles.exe'), DST + '.vbdem', DST + '.vbcov', DST + '.vbtile', '--align-datum',
                        '1397.275146484375'], capture_output=True, text=True)
    log('vbtiles exit %d %s' % (r.returncode, (r.stdout.strip().splitlines() or [''])[-1]))
    for ext in ('.vbbed', '.vbbed.coarse', '.vbevt', '.vbplace'):
        if os.path.exists(SRC + ext) and not os.path.exists(DST + ext):
            os.link(SRC + ext, DST + ext)
    log('done: %s.* ready to install' % DST)


BEACH = 9                       # the cover's beach class (engine ClipGround: the Sand family)
BEACH_MIN, BEACH_MAX = 10.0, 35.0   # its width from the water, m, wandering on a 120 m noise
BEACH_HIGH = 4.0                # ...and no more than this above the sea (a steep coast keeps a narrow strand)
BEACH_NDVI = 112                # (bare sand: NDVI about -0.12)


def beaches(dem, cov, ndv, r0, r1):
    """THE SANDY BEACHES (user 2026-10-24: "I want you to add beaches to the east side terrain. theres no sandy
    beaches"): every land cell within BEACH_MIN..BEACH_MAX m of the sea (the width wandering along the coast) and no
    more than BEACH_HIGH above it is the beach class -- the engine draws it as sand, no plant or rock stands on it."""
    sys.path.insert(0, TOOLS)
    import naturalize   # (its value noise)
    x0 = W // 2 + 10000   # (the sea is east of world x 14 km: the columns from x 10 km)
    cols = W - x0
    total = 0
    for j0 in range(max(0, r0 - 60), min(W, r1 + 60), STRIP):
        j1 = min(W, j0 + STRIP, r1 + 60)
        a0, a1 = max(0, j0 - 60), min(W, j1 + 60)
        d = np.asarray(dem[a0:a1, x0:])
        c = np.asarray(cov[0, a0:a1, x0:]) >> 4
        sea = (c == 5) & (np.abs(d - LEVEL) < 0.01)
        if not sea.any():
            continue
        dist = ndimage.distance_transform_edt(~sea)[j0 - a0:j1 - a0]
        d, c = d[j0 - a0:j1 - a0], c[j0 - a0:j1 - a0]
        # the width: a smooth noise on a 4 m lattice, 0..1
        zz = np.arange(j0, j1, 4, dtype=np.float64)
        xx = np.arange(x0, W, 4, dtype=np.float64)
        Z, X = np.meshgrid(zz, xx, indexing='ij')
        u = np.clip(0.5 + naturalize.fbm(X, Z, 120.0, 91), 0.0, 1.0)
        u = np.repeat(np.repeat(u, 4, axis=0), 4, axis=1)[:j1 - j0, :cols]
        width = BEACH_MIN + (BEACH_MAX - BEACH_MIN) * u
        b = (c != 5) & (c != 3) & (dist > 0) & (dist <= width) & (d - LEVEL <= BEACH_HIGH)
        if not b.any():
            continue
        cb = np.array(cov[0, j0:j1, x0:])
        cb[b] = np.uint8(BEACH << 4) | (cb[b] & 15)
        cov[0, j0:j1, x0:] = cb
        nb = np.array(ndv[j0:j1, x0:])
        nb[b] = BEACH_NDVI
        ndv[j0:j1, x0:] = nb
        total += int(b.sum())
    cov.flush(), ndv.flush()
    log('beaches: %.2f km2 of sand along the sea' % (total / 1e6))


def rocks(cov):
    """The rock raster's cells in the water emptied, then rock2boulders and vbpack as every bake."""
    f = open(SRC + '.vbrocks', 'rb')
    h = f.read(32)
    x0, z0, cell, tc, tx, ty = struct.unpack('<3f3i', h[8:32])
    offs = np.frombuffer(f.read(8 * tx * ty), np.int64)
    out = DST + '.vbrocks'
    newOff = np.zeros(tx * ty, np.int64)
    gone = 0
    TM = tc * cell
    with open(out + '.part', 'wb') as fo:
        fo.write(h)
        fo.write(b'\0' * (8 * tx * ty))
        for k in np.nonzero(offs)[0]:
            f.seek(int(offs[k]))
            b = f.read(tc * tc * 3)
            hh = np.frombuffer(b[:tc * tc * 2], np.uint16).reshape(tc, tc).copy()
            ee = np.frombuffer(b[tc * tc * 2:], np.uint8).reshape(tc, tc).copy()
            j0, i0 = divmod(int(k), tx)
            wz = z0 + j0 * TM + (np.arange(tc) + 0.5) * cell + W / 2
            wx = x0 + i0 * TM + (np.arange(tc) + 0.5) * cell + W / 2
            zi = np.clip(wz.astype(np.int64), 0, W - 1)
            xi = np.clip(wx.astype(np.int64), 0, W - 1)
            if wx[-1] > W * 0.5 + 10000:   # (the sea is east of x 14 km: only those tiles can hold any)
                wet = np.isin(np.asarray(cov[0][np.ix_(zi, xi)]) >> 4, (5, BEACH))
                m = wet & (hh > 0)
                if m.any():
                    gone += int(m.sum())
                    hh[m], ee[m] = 0, 0
            if not hh.any():
                continue
            newOff[k] = fo.tell()
            fo.write(hh.tobytes())
            fo.write(ee.tobytes())
        fo.seek(32)
        fo.write(newOff.tobytes())
    f.close()
    os.replace(out + '.part', out)
    log('rocks: %d rock cells in the water emptied' % gone)
    r = subprocess.run([os.path.join(TOOLS, 'rock2boulders.exe'), out, DST + '_split'], capture_output=True, text=True)
    log('rock2boulders exit %d' % r.returncode)
    os.replace(DST + '_split.vbboulders', DST + '.vbboulders')
    r = subprocess.run([os.path.join(TOOLS, 'vbpack.exe'), DST + '_split.vboutcrops', DST + '.vboutcrops'], capture_output=True, text=True)
    log('vbpack exit %d' % r.returncode)
    os.remove(DST + '_split.vboutcrops')   # (unpacked: nothing reads it -- vbpack's .vboutcrops is the game's)


if __name__ == '__main__':
    main()
