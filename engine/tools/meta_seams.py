"""THE SEAMS BETWEEN THE LIDAR'S FOREST AND META'S, FILLED FROM META'S CANOPY HEIGHT (user 2026-11-13, earth.bat from the
air: "theres empty space here: clean this up" -- bare strips 20-40 m wide running along ridges and turning sharp corners).

meta_canopy.py zeroes Meta's CHM within COVER_M (40 m) of every LIDAR CROWN, so Meta never doubles the survey -- but the
lidar's crowns stop short of the survey's edge (its segmentation finds no tops in the last few metres of points), so
along every edge of the survey there was a band that the lidar left empty and Meta was kept out of. The survey's
edges follow watersheds and section lines: the strips ran along ridges and turned square corners.

This fills exactly that band, after the bake, into <bake>.vbtrees (the old file kept once as .vbtrees.before-seams):
  1. 10 m cells: dL = distance to the nearest lidar crown, dM = to the nearest Meta crown (<bake>.metatrees.lidar.vbtrees,
     <bake>.metatrees -- both written by meta_canopy). A SEAM cell: dL > SEAM_IN (the lidar's own forest left alone),
     dL <= COVER_M + 10 (inside the band Meta was kept out of), dM <= COVER_M + 20 (Meta's forest on the other side).
  2. Meta's CHM read for the 2 km tiles that hold seam cells only (windows over HTTP, as meta_canopy); tops and crowns by
     meta_canopy.tops_and_crowns, the same under-canopy fill (its 0.78 count ratio), heights mapped quantile for
     quantile onto the .metatrees' own (already calibrated to the lidar).
  3. Kept: a crown in a seam cell, its ground not water / beach / road (cover classes 5, 9, 12), not steeper than the
     place's max_tree_slope -- the filters the bake's own trees went through.
Measured canopy, not a scatter: a cell Meta sees as under 5 m stays open.

    py -3 tools/meta_seams.py --place diablo --km 50 [--dry]
"""
import os, shutil, struct, sys, time
import numpy as np

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from places import P, NAME
import meta_canopy as MC

KM = MC.KM
W = KM * 1000
BAKE = P['dir'] + '/bake/%s%d' % (P['prefix'], KM)
C = 10                 # m, the mask's cell
SEAM_IN = 12.0         # m: a cell this near a lidar crown is the lidar's own
TILE = 2000
RATIO = 0.78           # Meta / lidar crown count where both see (meta_canopy's calibrate, Diablo 11-12)
NO_TREE_CLASSES = (5, 9, 12)   # water, beach sand, paved road


def log(s):
    print(time.strftime('%H:%M:%S ') + s, flush=True)


def load(p):
    b = open(p, 'rb').read()
    n = struct.unpack('<i', b[8:12])[0]
    return np.frombuffer(b[12:12 + 16 * n], np.float32).reshape(n, 4)


def occupancy(T):
    g = np.zeros((W // C, W // C), bool)
    g[(T[:, 1] // C).astype(int).clip(0, W // C - 1), (T[:, 0] // C).astype(int).clip(0, W // C - 1)] = True
    return g


def chm_window(t, za, zb, xa, xb):
    """Meta's CHM on block rows za..zb, columns xa..xb (1 m, north first) -- read for this window only"""
    import rasterio
    from rasterio.windows import Window
    e0, n1 = MC.E0 + xa, MC.N1 - za
    w, h = xb - xa, zb - za
    cx, cy = t.transform([e0, e0 + w, e0, e0 + w], [n1, n1, n1 - h, n1 - h])
    px = MC.TILE_PX * 2 ** MC.Z / (2 * MC.MERC)
    gc = lambda x: (np.asarray(x) + MC.MERC) * px
    gr = lambda y: (MC.MERC - np.asarray(y)) * px
    c0, c1 = int(gc(min(cx))) - 2, int(gc(max(cx))) + 3
    r0, r1 = int(gr(max(cy))) - 2, int(gr(min(cy))) + 3
    mos = np.zeros((r1 - r0, c1 - c0), np.uint8)
    for ty in range(r0 // MC.TILE_PX, (r1 - 1) // MC.TILE_PX + 1):
        for tx in range(c0 // MC.TILE_PX, (c1 - 1) // MC.TILE_PX + 1):
            a0, a1 = max(c0, tx * MC.TILE_PX), min(c1, (tx + 1) * MC.TILE_PX)
            b0, b1 = max(r0, ty * MC.TILE_PX), min(r1, (ty + 1) * MC.TILE_PX)
            for attempt in range(4):
                try:
                    with rasterio.open(MC.URL % MC.quadkey(tx, ty)) as r:
                        mos[b0 - r0:b1 - r0, a0 - c0:a1 - c0] = r.read(
                            1, window=Window(a0 - tx * MC.TILE_PX, b0 - ty * MC.TILE_PX, a1 - a0, b1 - b0))
                    break
                except Exception as e:
                    if attempt == 3:
                        log('  tile %s: %s -- left empty' % (MC.quadkey(tx, ty), e))
                    time.sleep(2 + 3 * attempt)
    e = MC.E0 + np.arange(xa, xb) + 0.5
    n = MC.N1 - (np.arange(za, zb) + 0.5)
    EE, NN = np.meshgrid(e, n)
    X, Y = t.transform(EE.ravel(), NN.ravel())
    ci = (gc(X) - c0).astype(np.int64).clip(0, mos.shape[1] - 1)
    ri = (gr(Y) - r0).astype(np.int64).clip(0, mos.shape[0] - 1)
    return mos[ri, ci].reshape(h, w).astype(np.float32)


def main():
    from scipy import ndimage
    from pyproj import Transformer
    lid = load(BAKE + '.metatrees.lidar.vbtrees')
    met = load(BAKE + '.metatrees')
    log('%s %d km: %d lidar crowns, %d Meta crowns' % (NAME, KM, len(lid), len(met)))
    dL = ndimage.distance_transform_edt(~occupancy(lid)) * C
    dM = ndimage.distance_transform_edt(~occupancy(met)) * C
    seam = (dL > SEAM_IN) & (dL <= MC.COVER_M + 10) & (dM <= MC.COVER_M + 20)
    del dL, dM
    log('seam cells: %d (%.1f km2, %.2f%% of the square)' % (int(seam.sum()), seam.sum() * C * C / 1e6, 100 * seam.mean()))
    if '--dry' in sys.argv:
        np.save(BAKE + '.seams.npy', seam)
        return
    t = Transformer.from_crs('EPSG:%d' % (26900 + P['zone']), 'EPSG:3857', always_xy=True)
    HALO = MC.HALO
    parts = []
    tiles = [(z0, x0) for z0 in range(0, W, TILE) for x0 in range(0, W, TILE)
             if seam[z0 // C:(z0 + TILE) // C, x0 // C:(x0 + TILE) // C].any()]
    log('%d of %d tiles hold seam cells' % (len(tiles), (W // TILE) ** 2))
    for ti, (z0, x0) in enumerate(tiles):
        z1, x1 = min(W, z0 + TILE), min(W, x0 + TILE)
        za, zb, xa, xb = max(0, z0 - HALO), min(W, z1 + HALO), max(0, x0 - HALO), min(W, x1 + HALO)
        chm = chm_window(t, za, zb, xa, xb)
        recs = MC.tops_and_crowns(chm, seed=4242 + ti)
        rng = np.random.default_rng(9090 + ti)
        if len(recs):
            recs[:, 0] += xa
            recs[:, 1] += za
            recs[:, 0] += rng.uniform(-0.6, 0.6, len(recs)).astype(np.float32)   # (as meta_canopy: no Mercator rows)
            recs[:, 1] += rng.uniform(-0.6, 0.6, len(recs)).astype(np.float32)
            inside = (recs[:, 0] >= x0) & (recs[:, 0] < x1) & (recs[:, 1] >= z0) & (recs[:, 1] < z1)
            recs = recs[inside]
        # (the under-canopy fill, as meta_canopy's -- at random points of the tile's seam where Meta sees 5 m and over)
        sm = np.repeat(np.repeat(seam[z0 // C:z1 // C, x0 // C:x1 // C], C, 0), C, 1)
        cc = chm[z0 - za:z1 - za, x0 - xa:x1 - xa]
        if len(recs):
            ii = (recs[:, 0] - x0).astype(int).clip(0, x1 - x0 - 1)
            jj = (recs[:, 1] - z0).astype(int).clip(0, z1 - z0 - 1)
            recs = recs[sm[jj, ii]]
        extra = int(len(recs) * (1.0 / RATIO - 1.0))
        cj, ci = np.nonzero(sm & (cc >= MC.MIN_H))
        if extra > 0 and len(cj):
            pick = rng.integers(0, len(cj), extra)
            ex = x0 + ci[pick] + rng.random(extra)
            ez = z0 + cj[pick] + rng.random(extra)
            eh = cc[cj[pick], ci[pick]] * rng.uniform(0.5, 0.9, extra)
            keep = eh >= MC.MIN_H
            fill = np.stack([ex[keep], ez[keep], eh[keep], 0.25 * eh[keep] + 0.8], 1).astype(np.float32)
            recs = np.concatenate([recs, fill]) if len(recs) else fill
        if len(recs):
            parts.append(recs)
        if ti % 10 == 9 or ti == len(tiles) - 1:
            log('tiles %d of %d: %d seam crowns so far' % (ti + 1, len(tiles), sum(len(p) for p in parts)))
    new = np.concatenate(parts) if parts else np.zeros((0, 4), np.float32)
    # HEIGHTS: quantile for quantile onto the .metatrees' own -- the same pipeline's output, calibrated to the lidar
    if len(new):
        q = np.linspace(0, 100, 201)
        nq = np.maximum.accumulate(np.percentile(new[:, 2], q) + np.arange(201) * 1e-4)
        new[:, 2] = np.interp(new[:, 2], nq, np.percentile(met[:, 2], q)).astype(np.float32)
    n0 = len(new)
    # THE BAKE'S OWN FILTERS: no tree on water, a beach or a road; none on a face steeper than max_tree_slope
    cov = np.memmap(BAKE + '.vbcov', np.uint8, 'r', 210, (2, W, W))
    i = np.clip(new[:, 0].astype(np.int64), 2, W - 3)
    j = np.clip(new[:, 1].astype(np.int64), 2, W - 3)
    cls = np.asarray(cov[0][j, i]) >> 4
    keep = ~np.isin(cls, NO_TREE_CLASSES)
    if P.get('max_tree_slope'):
        dem = np.memmap(BAKE + '.vbdem', np.float32, 'r', 104, (W, W))
        gx = (np.asarray(dem[j, i + 2]) - np.asarray(dem[j, i - 2])) / 4.0
        gz = (np.asarray(dem[j + 2, i]) - np.asarray(dem[j - 2, i])) / 4.0
        keep &= np.hypot(gx, gz) <= float(P['max_tree_slope'])
    new = new[keep]
    log('seam crowns: %d made, %d kept (water / beach / road / cliff: %d out); height median %.1f m' % (
        n0, len(new), n0 - len(new), float(np.median(new[:, 2])) if len(new) else 0.0))
    p = BAKE + '.vbtrees'
    if not os.path.exists(p + '.before-seams'):
        shutil.copyfile(p, p + '.before-seams')
    old = load(p + '.before-seams')
    allr = np.concatenate([old, new]) if len(new) else old
    with open(p + '.part', 'wb') as f:
        f.write(b'VBTREE1\0' + struct.pack('<i', len(allr)) + allr.tobytes())
    os.replace(p + '.part', p)
    log('wrote %s: %d trees (+%d in the seams)' % (p, len(allr), len(new)))


if __name__ == '__main__':
    main()
