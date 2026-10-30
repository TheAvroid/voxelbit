"""THE ISLAND (user 2026-10-28: "make a 20kmx20km version of the map. just do the pine forest. Use the west side of lake
tahoe for the pine forest and turn it into a 20kmx20km island with sandy beaches. make sure this is being streamed"):
a KM-square window of an assembled Tahoe block (its west shore's forest), made an island in a sea.

    python tools/island.py --from tahoe80c --to island20a --e0 726000 --n1 4336000 --km 20

  1. the window cut out of --from's ground (.vbdem/.vbcov/.vbndvi), its header's corner and middle its own
  2. THE COAST: a rounded square KM/2 - INSET from the middle, its line wandering (fbm 3 km and 800 m); the hill's LARGE
     shape (the ground blurred over ~600 m) brought down to a gentle concave rise from the sea (CAP: 3.5 % at the water,
     steeper inland) wherever it stands over it, the lidar's own detail kept on it -- faded out over the last COAST_FADE
     m to the water; under the water a shelf down to SHELF m
  3. THE SEA: every cell under LEVEL joined to the edge -- the ground the water's surface, the cover water (byte 80),
     NDVI 128, the shore byte its distance to land (the engine's depth); THE BEACHES: sand (class 9) BEACH_MIN..MAX m
     wide along it, no more than BEACH_HIGH over the sea
  4. the trees and shrubs cut out and moved (their x, z are the block's metres), the rocks' raster cut out (its tiles
     the world's, moved); none in the water, on the sand, or on ground the coast lowered; rock2boulders + vbpack
  5. the species map (.vbevt) and the cave sites moved to the island's middle; the tiles packed (vbtiles)
"""
import os, struct, subprocess, sys, time
import numpy as np
from scipy import ndimage

TOOLS = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, TOOLS)
import naturalize   # (its value noise, fbm)
from tahoe_sections import utm2ll

BAKE = 'C:/voxelbit/source/places/tahoe100/bake'
arg = lambda k, d=None: sys.argv[sys.argv.index(k) + 1] if k in sys.argv else d
SRC = BAKE + '/' + arg('--from', 'tahoe80c')
DST = BAKE + '/' + arg('--to', 'island20a')
SKM = 80                                   # the source block (its middle the world's: UTM 756000, 4331000)
SW = SKM * 1000
SE0, SN1 = 756000 - SW // 2, 4331000 + SW // 2
KM = int(arg('--km', '20'))
W = KM * 1000
E0, N1 = int(arg('--e0', '726000')), int(arg('--n1', '4336000'))
OX, OZ = E0 - SE0, SN1 - N1                # the window's corner in the source block's metres
SHIFT_X, SHIFT_Z = SW / 2 - OX - W / 2, SW / 2 - OZ - W / 2   # source world -> island world (+20000, -5000 here)
# THE SEA under the window's lowest ground (1391 m, the Rubicon's canyon): at Lake Tahoe's level it ran up every canyon
# lower than the lake from the edge, fjords half across the island. Another water than the lake: the shore rule's depth
LEVEL = float(arg('--level', '1380'))
INSET, CORNER = 1600.0, 2600.0             # the coast's rounded square: in from the edges, its corners' radius
COAST_FADE = 300.0                         # the lidar's detail faded to nothing over the last metres to the water
SHELF = 25.0
C = 10                                     # the coarse grid, m
WATER_BYTE, WATER_NDVI = 80, 128
BEACH = 9
BEACH_MIN, BEACH_MAX, BEACH_HIGH, BEACH_NDVI = 15.0, 45.0, 4.0, 112


def log(m):
    print('[%s] %s' % (time.strftime('%H:%M:%S'), m), flush=True)


def cap(sd):
    """the coast's rise over the sea at sd m inland (under the sea: the shelf)"""
    up = LEVEL + 0.05 * sd + 0.00015 * sd * sd   # (5 % at the water -- the beaches -- 2,000 m in: 700 m up)
    down = LEVEL - 1.0 - np.minimum(SHELF, 0.02 * -sd)
    return np.where(sd >= 0, up, down)


def main():
    t0 = time.time()
    sdem = np.memmap(SRC + '.vbdem', np.float32, 'r', 104, (SW, SW))
    scov = np.memmap(SRC + '.vbcov', np.uint8, 'r', 210, (2, SW, SW))
    sndv = np.memmap(SRC + '.vbndvi', np.uint8, 'r', 16, (SW, SW))
    dem = np.array(sdem[OZ:OZ + W, OX:OX + W])
    cov = np.array(scov[:, OZ:OZ + W, OX:OX + W])
    ndv = np.array(sndv[OZ:OZ + W, OX:OX + W])
    log('cut %d x %d m at E %d N %d (ground %.0f .. %.0f m)' % (W, W, E0, N1, dem.min(), dem.max()))
    # 2. THE COAST, on the coarse grid: the inland distance to a wandering rounded square
    n = W // C
    cc = (np.arange(n) + 0.5) * C
    Z, X = np.meshgrid(cc, cc, indexing='ij')
    h = W / 2 - INSET
    qx, qz = np.abs(X - W / 2) - (h - CORNER), np.abs(Z - W / 2) - (h - CORNER)
    box = np.hypot(np.maximum(qx, 0), np.maximum(qz, 0)) + np.minimum(np.maximum(qx, qz), 0) - CORNER
    wob = 700.0 * naturalize.fbm(X + E0, Z + N1, 3000.0, 17) + 220.0 * naturalize.fbm(X + E0, Z + N1, 800.0, 29)
    sd10 = -box + wob   # (m inland of the coast; < 0 the sea's)
    lo10 = dem.reshape(n, C, n, C).mean(axis=(1, 3))
    base10 = ndimage.gaussian_filter(lo10, 60.0, mode='nearest')
    new10 = np.minimum(base10, cap(sd10))
    log('the coast: %.0f km2 of island inside its line' % ((sd10 > 0).sum() * C * C / 1e6))
    # ...at 1 m, a strip at a time: the large shape lowered, the detail kept (faded at the water)
    lowered = np.zeros((W, W), bool)
    STR = 1000
    for j0 in range(0, W, STR):
        j1 = j0 + STR
        k0, k1 = max(0, j0 // C - 2), min(n, j1 // C + 2)
        def up(a):   # (the coarse rows k0..k1 to 1 m, bilinear, the strip's rows)
            u = ndimage.zoom(a[k0:k1], C, order=1, mode='nearest', grid_mode=True)
            return u[j0 - k0 * C:j1 - k0 * C, :W]
        b, nb, sd = up(base10), up(new10), up(sd10)
        drop = b - nb
        m = drop > 0.01
        if not m.any():
            continue
        d = dem[j0:j1]
        w = np.clip(sd / COAST_FADE, 0.0, 1.0)
        d[m] = (nb + (d - b) * w)[m]
        lowered[j0:j1] |= m & (drop > 0.3)
    log('the hill brought down to the sea: %.0f km2 lowered' % (lowered.sum() / 1e6))
    # 3. THE SEA: under LEVEL and joined to the edge (coarse, then every metre)
    low10 = dem.reshape(n, C, n, C).min(axis=(1, 3)) < LEVEL
    lab, _ = ndimage.label(low10, structure=np.ones((3, 3)))
    edge = np.unique(np.concatenate([lab[0], lab[-1], lab[:, 0], lab[:, -1]]))
    sea10 = np.isin(lab, edge[edge > 0])
    sea10 = ndimage.binary_dilation(sea10, structure=np.ones((3, 3)))
    sea = np.repeat(np.repeat(sea10, C, axis=0), C, axis=1) & (dem < LEVEL)
    dem[sea] = LEVEL
    cov[0][sea] = WATER_BYTE
    ndv[sea] = WATER_NDVI
    # (the distances a 2 km strip at a time, with a margin: the shore byte caps at 255 m, a beach at BEACH_MAX)
    nbeach = 0
    for j0 in range(0, W, 2000):
        j1 = j0 + 2000
        a0, a1 = max(0, j0 - 300), min(W, j1 + 300)
        s = sea[a0:a1]
        ds = ndimage.distance_transform_edt(s)[j0 - a0:j1 - a0]          # (each sea cell's metres to land)
        ss = sea[j0:j1]
        sh = cov[1, j0:j1]
        sh[ss] = np.minimum(255, np.rint(ds[ss])).astype(np.uint8)
        dl = ndimage.distance_transform_edt(~s)[j0 - a0:j1 - a0]         # (each land cell's metres to the sea)
        zz = np.arange(j0, j1, 4, dtype=np.float64)
        xx = np.arange(0, W, 4, dtype=np.float64)
        Zb, Xb = np.meshgrid(zz, xx, indexing='ij')
        u = np.clip(0.5 + naturalize.fbm(Xb + E0, Zb + N1, 120.0, 91), 0.0, 1.0)
        width = BEACH_MIN + (BEACH_MAX - BEACH_MIN) * np.repeat(np.repeat(u, 4, axis=0), 4, axis=1)[:j1 - j0, :W]
        c0 = cov[0, j0:j1]
        bch = ~ss & ((c0 >> 4) != 5) & (dl > 0) & (dl <= width) & (dem[j0:j1] - LEVEL <= BEACH_HIGH)
        c0[bch] = np.uint8(BEACH << 4) | (c0[bch] & 15)
        ndv[j0:j1][bch] = BEACH_NDVI
        nbeach += int(bch.sum())
    log('the sea: %.0f km2 at %.2f m; beaches: %.2f km2 of sand' % (sea.sum() / 1e6, LEVEL, nbeach / 1e6))
    # the files
    latNW, lonNW = utm2ll(E0, N1)
    latSE, lonSE = utm2ll(E0 + W, N1 - W)
    geo = struct.pack('<6d', lonNW, latNW, (lonSE - lonNW) / W, (latNW - latSE) / W, 1.0, 1.0)
    ramp = open(SRC + '.vbcov', 'rb').read(210)[64:98]
    with open(DST + '.vbdem', 'wb') as f:
        f.write(b'VBDEM01\0' + struct.pack('<ii', W, W) + geo + struct.pack('<2f', float(dem.min()), float(dem.max())) + b'\0' * 32)
        f.write(dem.tobytes())
    with open(DST + '.vbcov', 'wb') as f:
        f.write(b'VBCOV03\0' + struct.pack('<ii', W, W) + geo + ramp + b'\0' * 112)
        f.write(cov.tobytes())
    with open(DST + '.vbndvi', 'wb') as f:
        f.write(b'VBNDVI1\0' + struct.pack('<ii', W, W))
        f.write(ndv.tobytes())
    log('ground written')
    # 4. THE TREES AND SHRUBS: cut, moved, none in the sea or on the sand (on lowered ground they stand: the engine sets
    #    them on the ground as it is); the ROCKS none on lowered ground either (their raster's heights would float)
    wetb = (cov[0] >> 4 == 5) | (cov[0] >> 4 == BEACH)
    gone = wetb
    for ext in ('.vbtrees', '.vbshrubs'):
        b = open(SRC + ext, 'rb').read()
        nrec = struct.unpack('<i', b[8:12])[0]
        a = np.frombuffer(b[12:12 + 16 * nrec], np.float32).reshape(nrec, 4)
        inw = (a[:, 0] >= OX) & (a[:, 0] < OX + W) & (a[:, 1] >= OZ) & (a[:, 1] < OZ + W)
        k = a[inw].copy()
        k[:, 0] -= OX
        k[:, 1] -= OZ
        xi = np.clip(k[:, 0].astype(np.int64), 0, W - 1)
        zi = np.clip(k[:, 1].astype(np.int64), 0, W - 1)
        keep = k[~wetb[zi, xi]]
        with open(DST + ext, 'wb') as f:
            f.write(b'VBTREE1\0' + struct.pack('<i', len(keep)) + keep.tobytes())
        log('%s: %d in the window, %d kept' % (ext, len(k), len(keep)))
    gone = wetb | lowered
    # THE ROCKS' RASTER: the tiles over the window, moved; none on the sea, the sand or lowered ground
    f = open(SRC + '.vbrocks', 'rb')
    hd = f.read(32)
    x0, z0, cell, tc, tx, ty = struct.unpack('<3f3i', hd[8:32])
    offs = np.frombuffer(f.read(8 * tx * ty), np.int64)
    TM = tc * cell
    bx0 = x0 + SW / 2   # (the source tiles' corner in its block's metres)
    i0, i1 = int((OX - bx0) // TM), int((OX + W - bx0) // TM) + 1
    k0, k1 = int((OZ - bx0) // TM), int((OZ + W - bx0) // TM) + 1
    ntx, nty = i1 - i0, k1 - k0
    nx0, nz0 = bx0 + i0 * TM - OX - W / 2, bx0 + k0 * TM - OZ - W / 2
    newOff = np.zeros(ntx * nty, np.int64)
    cells = 0
    with open(DST + '.vbrocks', 'wb') as fo:
        fo.write(hd[:8] + struct.pack('<3f3i', nx0, nz0, cell, tc, ntx, nty))
        fo.write(b'\0' * (8 * ntx * nty))
        for kk in range(k0, k1):
            for ii in range(i0, i1):
                if kk < 0 or ii < 0 or kk >= ty or ii >= tx or not offs[kk * tx + ii]:
                    continue
                f.seek(int(offs[kk * tx + ii]))
                b = f.read(tc * tc * 3)
                hh = np.frombuffer(b[:tc * tc * 2], np.uint16).reshape(tc, tc).copy()
                ee = np.frombuffer(b[tc * tc * 2:], np.uint8).reshape(tc, tc).copy()
                wz = bx0 + kk * TM + (np.arange(tc) + 0.5) * cell - OZ
                wx = bx0 + ii * TM + (np.arange(tc) + 0.5) * cell - OX
                zi, xi = wz.astype(np.int64), wx.astype(np.int64)
                inz, inx = (zi >= 0) & (zi < W), (xi >= 0) & (xi < W)
                bad = np.ones((tc, tc), bool)
                sub = np.ix_(np.nonzero(inz)[0], np.nonzero(inx)[0])
                bad[sub] = gone[np.ix_(zi[inz], xi[inx])]
                hh[bad], ee[bad] = 0, 0
                if not hh.any():
                    continue
                newOff[(kk - k0) * ntx + (ii - i0)] = fo.tell()
                fo.write(hh.tobytes()), fo.write(ee.tobytes())
                cells += int((hh > 0).sum())
        fo.seek(32)
        fo.write(newOff.tobytes())
    f.close()
    log('rocks: %d tiles, %d rock cells' % (int((newOff > 0).sum()), cells))
    gone = wetb
    r = subprocess.run([os.path.join(TOOLS, 'rock2boulders.exe'), DST + '.vbrocks', DST + '_split'], capture_output=True, text=True)
    log('rock2boulders exit %d' % r.returncode)
    os.replace(DST + '_split.vbboulders', DST + '.vbboulders')
    r = subprocess.run([os.path.join(TOOLS, 'vbpack.exe'), DST + '_split.vboutcrops', DST + '.vboutcrops'], capture_output=True, text=True)
    log('vbpack exit %d' % r.returncode)
    os.remove(DST + '_split.vboutcrops')
    # 5. THE SPECIES MAP AND THE CAVE SITES, moved
    b = bytearray(open(SRC + '.vbevt', 'rb').read())
    ew, eh, ex0, ez0, ecell = struct.unpack('<ii3f', bytes(b[8:28]))
    b[8:28] = struct.pack('<ii3f', ew, eh, ex0 + SHIFT_X, ez0 + SHIFT_Z, ecell)
    open(DST + '.vbevt', 'wb').write(bytes(b))
    sites = []
    for line in open('C:/voxelbit/engine/assets/dem/tahoe80.vbcavesites'):
        p = line.split()
        if len(p) < 5:
            continue
        x, z = float(p[0]) + SHIFT_X, float(p[1]) + SHIFT_Z
        if abs(x) > W / 2 - 50 or abs(z) > W / 2 - 50:
            continue
        xi, zi = int(x + W / 2), int(z + W / 2)
        if gone[zi, xi] or dem[zi, xi] < LEVEL + 3:
            continue
        sites.append('%.1f %.1f %s %s %s\n' % (x, z, p[2], p[3], p[4]))
    open(DST + '.vbcavesites', 'w').writelines(sites)
    log('cave sites: %d on the island' % len(sites))
    r = subprocess.run([os.path.join(TOOLS, 'vbtiles.exe'), DST + '.vbdem', DST + '.vbcov', DST + '.vbtile', '--align-datum',
                        '1397.275146484375'], capture_output=True, text=True)
    log('vbtiles exit %d %s' % (r.returncode, (r.stdout.strip().splitlines() or [''])[-1]))
    log('done in %.0f s: %s.*' % (time.time() - t0, DST))


if __name__ == '__main__':
    main()
