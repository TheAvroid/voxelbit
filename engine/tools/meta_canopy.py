"""Meta / WRI's 1 m global canopy height map -> the TREES WHERE NO LIDAR FLEW (user 2026-11-12: "go ahead with meta
canopy height"). Diablo Lake's survey covers 66% of its 10 km square; the edges had ground and photo but no crowns.

    py -3 tools/meta_canopy.py --place diablo [--km 10]

Tolan et al. 2024, "Very high resolution canopy height maps from RGB imagery using self-supervised vision transformer
and convolutional decoder trained on aerial lidar" (Meta / World Resources Institute, CC BY 4.0): s3 dataforgood-fb-data
forests/v1/alsgedi_global_v6_float/chm/<quadkey>.tif -- zoom-9 quadkey tiles, 65536^2 px of ~1.19 m (EPSG:3857), uint8
metres, cloud-optimised (windowed reads over HTTP; nothing is kept on disk). Satellite-derived, so it UNDERSHOOTS the
tallest crowns (about 40 m at most here, where the lidar measures 60 m firs) -- it is only used where lidar is absent.

The method is lpc2trees.cpp's, on Meta's CHM in place of the lidar's (THE TREES 3-5):
  1. the CHM resampled (nearest) onto the block's own 1 m grid (UTM, NW corner E0 N1), ZEROED within 40 m of any lidar
     CROWN (the windows' own trees -- not the tiles' boxes, which overstate a survey-edge tile) -- never doubled;
  2. a 3x3 binomial smooth (Meta's whole metres become a surface; ties broken by a hair of noise);
  3. TOPS: local maxima >= 3 m in a circular window of radius 0.8 + 0.12 h m;
  4. CROWN RADIUS: 16 rays from the top, stopped where the canopy falls under half the height or climbs 0.5 m out of
     its lowest point so far, capped at 0.3 h + 1 m; the mean, at least 0.5 m.
-> <place>/bake/<prefix><km>.metatrees, VBTREE1 (x, z, h, r -- block metres, as the merged .vbtrees); tahoe_finish.py's
trees() appends it to the map's trees at the merge.
"""
import json, math, os, struct, sys
import numpy as np

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from places import P, NAME

KM = int(sys.argv[sys.argv.index('--km') + 1]) if '--km' in sys.argv else P['km']
W = KM * 1000
E0, N1 = float(P['ce']) - W / 2, float(P['cn']) + W / 2
PLACE = P['dir']
OUT = PLACE + '/bake/%s%d.metatrees' % (P['prefix'], KM)
URL = 'https://dataforgood-fb-data.s3.amazonaws.com/forests/v1/alsgedi_global_v6_float/chm/%s.tif'
TILE_PX, Z = 65536, 9
MERC = 20037508.342789244
BUFFER_M = 20
COVER_M = 40   # (a crown-less gap in the lidar's own forest narrower than ~80 m stays the lidar's)
# NO SMOOTH, AND HEIGHTS MAPPED ONTO THE LIDAR'S (user 11-12, screenshot: the Meta-filled edge read as a sparse
# rectangle beside the lidar forest). Measured in four 1 km boxes the lidar flew: the 3x3 smooth merged neighbouring
# crowns -- 0.29-0.43 x the lidar's count of >= 5 m crowns; unsmoothed 0.73-1.09 x. And Meta's heights run low (p90
# 21-28 m where the lidar's are 35-41 m): calibrate() maps them, quantile for quantile, onto the lidar crowns' heights
# in boxes both cover -- measured, per map, every run.
SMOOTH = False
CALIB_BOXES = 8
MIN_H = 5.0   # (a crown Meta calls under 5 m is within its error of brush -- lpc2trees' 2 m floor is the lidar's)


def log(s):
    print(s, flush=True)


def quadkey(tx, ty):
    return ''.join(str(((tx >> i) & 1) + 2 * ((ty >> i) & 1)) for i in range(Z - 1, -1, -1))


def lidar_cover():
    """1 m mask (north first) of where the LIDAR'S OWN CROWNS are, grown by COVER_M (2026-11-12, Diablo: a tile's box is
    NOT its coverage -- q48121F2225 sits on the 2016 survey's edge, 7.9 M points where a full tile has 12-22 M, and the
    box-based mask left ~35 ha of its unflown half with neither lidar nor Meta crowns: the user's "missing patches of
    trees"). Ground the survey flew but that holds no crown within COVER_M is open ground the lidar saw -- or ground it
    never saw; Meta's CHM tells them apart (meadow, rock and lake under 5 m are left open)."""
    from scipy import ndimage
    import tahoe100_lidar as L
    tmp = OUT + '.lidar.vbtrees'
    n = L.merge_trees('trees.vbtrees', tmp)   # (the windows' crowns, block metres -- as tahoe_finish merges them)
    b = open(tmp, 'rb').read()
    T = np.frombuffer(b[12:12 + 16 * n], np.float32).reshape(n, 4)
    global LIDAR_CROWNS
    LIDAR_CROWNS = T.copy()
    m = np.zeros((W // 10, W // 10), bool)
    m[(T[:, 1] // 10).astype(int).clip(0, W // 10 - 1), (T[:, 0] // 10).astype(int).clip(0, W // 10 - 1)] = True
    m = ndimage.binary_dilation(m, structure=np.ones((3, 3), bool), iterations=COVER_M // 10)
    log('lidar crowns: %d; their cover (grown %d m) %.1f%% of the %d km square' % (n, COVER_M, 100 * m.mean(), KM))
    return m   # (10 m cells -- IN TILES since 50 km: the 1 m mask is cut out a tile at a time, cover_at)


def cover_at(m10, za, zb, xa, xb):
    """the 1 m lidar cover of block rows za..zb, columns xa..xb, from the 10 m mask"""
    return m10[(np.arange(za, zb) // 10)[:, None], (np.arange(xa, xb) // 10)[None, :]]


def lidar_cover_boxes():
    """(the first way, 11-12 morning: the survey tiles' BOXES grown by BUFFER_M -- left a partly flown tile's empty half
    bare; kept for reference)"""
    from scipy import ndimage
    import tahoe100_lidar as L
    m = np.zeros((W // 10, W // 10), bool)   # (10 m cells, then grown and upsampled)
    if os.path.exists(L.INVENTORY):
        for it in json.load(open(L.INVENTORY)):
            b = it['boundingBox']
            xs, ys = [], []
            for la in (b['minY'], b['maxY']):
                for lo in (b['minX'], b['maxX']):
                    x, y = L.ll2utm(la, lo)
                    xs.append(x), ys.append(y)
            c0, c1 = int((min(xs) - E0) // 10), int(math.ceil((max(xs) - E0) / 10))
            r0, r1 = int((N1 - max(ys)) // 10), int(math.ceil((N1 - min(ys)) / 10))
            m[max(0, r0):max(0, min(m.shape[0], r1)), max(0, c0):max(0, min(m.shape[1], c1))] = True
    m = ndimage.binary_dilation(m, iterations=max(1, BUFFER_M // 10))
    log('lidar covers %.1f%% of the %d km square (with a %d m buffer)' % (100 * m.mean(), KM, BUFFER_M))
    return np.repeat(np.repeat(m, 10, 0), 10, 1)


class MetaCHM:
    """Meta's CHM over the block, read once (uint8 Mercator mosaic, ~4 GB at 50 km); .at(za, zb, xa, xb) = block rows
    za..zb, columns xa..xb on the 1 m grid (float32 metres, north first) -- the block is worked IN TILES (user
    2026-11-12, the 50 km Diablo: the whole 1 m grid at once was 10 GB a float array, several of them -- past 32 GB)"""
    def __init__(self):
        from pyproj import Transformer
        self.t = Transformer.from_crs('EPSG:%d' % (26900 + P['zone']), 'EPSG:3857', always_xy=True)
        self.mos, self.c0, self.r0, self.gc, self.gr = meta_mosaic(self.t)

    def at(self, za, zb, xa, xb):
        e = E0 + np.arange(xa, xb) + 0.5
        n = N1 - (np.arange(za, zb) + 0.5)
        EE, NN = np.meshgrid(e, n)
        X, Y = self.t.transform(EE.ravel(), NN.ravel())
        ci = (self.gc(X) - self.c0).astype(np.int64).clip(0, self.mos.shape[1] - 1)
        ri = (self.gr(Y) - self.r0).astype(np.int64).clip(0, self.mos.shape[0] - 1)
        return self.mos[ri, ci].reshape(zb - za, xb - xa).astype(np.float32)


def meta_mosaic(t):
    import rasterio
    from rasterio.windows import Window
    # the block's corners -> global zoom-9 pixel columns / rows
    cx, cy = t.transform([E0, E0 + W, E0, E0 + W], [N1, N1, N1 - W, N1 - W])
    px = TILE_PX * 2 ** Z / (2 * MERC)
    gc = lambda x: (np.asarray(x) + MERC) * px
    gr = lambda y: (MERC - np.asarray(y)) * px
    c0, c1 = int(gc(min(cx))) - 2, int(gc(max(cx))) + 3
    r0, r1 = int(gr(max(cy))) - 2, int(gr(min(cy))) + 3
    mos = np.zeros((r1 - r0, c1 - c0), np.uint8)
    for ty in range(r0 // TILE_PX, (r1 - 1) // TILE_PX + 1):
        for tx in range(c0 // TILE_PX, (c1 - 1) // TILE_PX + 1):
            k = quadkey(tx, ty)
            a0, a1 = max(c0, tx * TILE_PX), min(c1, (tx + 1) * TILE_PX)
            b0, b1 = max(r0, ty * TILE_PX), min(r1, (ty + 1) * TILE_PX)
            try:
                with rasterio.open(URL % k) as r:
                    a = r.read(1, window=Window(a0 - tx * TILE_PX, b0 - ty * TILE_PX, a1 - a0, b1 - b0))
            except Exception as e:   # (open ocean has no tile)
                log('tile %s: %s -- left empty' % (k, e))
                continue
            mos[b0 - r0:b1 - r0, a0 - c0:a1 - c0] = a
            log('tile %s: %d x %d px read' % (k, a1 - a0, b1 - b0))
    return mos, c0, r0, gc, gr


def tops_and_crowns(chm, crowns=True, seed=12345):
    from scipy import ndimage
    rng = np.random.default_rng(seed)
    HZ, HX = chm.shape
    if SMOOTH:
        s = ndimage.convolve(chm, np.outer([1, 2, 1], [1, 2, 1]).astype(np.float32) / 16.0, mode='nearest')
    else:
        s = chm.copy()
    s += rng.random(s.shape, np.float32) * 1e-3   # (ties: Meta's heights are whole metres)
    top = np.zeros(s.shape, bool)
    rad = 0.8 + 0.12 * s
    for rc in range(1, 9):   # radius classes 1..8 m (h up to ~60 m)
        sel = (s >= 3.0) & (np.rint(rad) == rc) if rc < 8 else (s >= 3.0) & (np.rint(rad) >= rc)
        if not sel.any():
            continue
        yy, xx = np.mgrid[-rc:rc + 1, -rc:rc + 1]
        fp = xx * xx + yy * yy <= rc * rc
        mx = ndimage.maximum_filter(s, footprint=fp, mode='nearest')
        top |= sel & (s >= mx)
    js, is_ = np.nonzero(top)
    h = np.maximum(s[js, is_], chm[js, is_])   # (the raw CHM's own height at the top, as lpc2trees' "raw max")
    # KEPT FROM 5 m (11-12, Diablo: 36% of the 3 m tops were 3-5 m, where Meta's ~2.8 m error makes brush a "tree";
    #  the 5 m+ kept: median 13 m, the lidar window's own median)
    k = h >= MIN_H
    js, is_, h = js[k], is_[k], h[k]
    if not crowns:
        return h
    if not len(js):   # (a tile with no canopy -- lake, rock, the lidar's -- has no tops)
        return np.zeros((0, 4), np.float32)
    # 16 rays, 0.5 m steps
    ang = np.arange(16) * (2 * np.pi / 16)
    dx, dz = np.cos(ang), np.sin(ang)
    cap = 0.3 * h + 1.0
    n = len(js)
    length = np.zeros((n, 16), np.float32)
    alive = np.ones((n, 16), bool)
    low = np.repeat(h[:, None], 16, 1).astype(np.float32)
    step = 0.5
    for k in range(1, int(math.ceil(cap.max() / step)) + 1):
        d = k * step
        x = (is_[:, None] + 0.5 + d * dx[None, :]).astype(np.int64).clip(0, HX - 1)
        z = (js[:, None] + 0.5 + d * dz[None, :]).astype(np.int64).clip(0, HZ - 1)
        v = s[z, x]
        stop = (v < 0.5 * h[:, None]) | (v > low + 0.5) | (d > cap[:, None])
        alive &= ~stop
        length[alive] = d
        low = np.where(alive, np.minimum(low, v), low)
        if not alive.any():
            break
    r = np.maximum(0.5, length.mean(1))
    return np.stack([is_ + 0.5, js + 0.5, h, r], 1).astype(np.float32)


def calibrate(meta, m10):
    """(meta quantiles, lidar quantiles) of the >= MIN_H crowns' heights in up to CALIB_BOXES 1 km boxes the lidar
    covers whole and Meta sees forest in -- or None (no such box: heights left as Meta's)"""
    T = LIDAR_CROWNS
    cand = []
    for z0 in range(0, W - 999, 1000):
        for x0 in range(0, W - 999, 1000):
            c = m10[z0 // 10:(z0 + 1000) // 10, x0 // 10:(x0 + 1000) // 10].mean()
            if c <= 0.98:
                continue
            f = (meta.at(z0, z0 + 1000, x0, x0 + 1000) >= MIN_H).mean()
            if f > 0.4:
                cand.append((-f, x0, z0))
    cand.sort()
    mh, lh = [], []
    for _, x0, z0 in cand[:CALIB_BOXES]:
        mh.append(tops_and_crowns(meta.at(z0, z0 + 1000, x0, x0 + 1000), crowns=False))
        m = (T[:, 0] >= x0) & (T[:, 0] < x0 + 1000) & (T[:, 1] >= z0) & (T[:, 1] < z0 + 1000) & (T[:, 2] >= MIN_H)
        lh.append(T[m, 2])
        log('calibrate: box (%d, %d) -- Meta %d crowns, lidar %d' % (x0, z0, len(mh[-1]), len(lh[-1])))
    if not mh:
        log('calibrate: no 1 km box both cover -- Meta heights kept')
        return None
    mh, lh = np.concatenate(mh), np.concatenate(lh)
    q = np.linspace(0, 100, 101)
    mq, lq = np.percentile(mh, q), np.percentile(lh, q)
    mq = np.maximum.accumulate(mq + np.arange(101) * 1e-4)   # (strictly rising: Meta's whole metres tie)
    log('calibrate: %d boxes; count Meta/lidar %.2f; heights median %.1f -> %.1f m, p90 %.1f -> %.1f m' % (
        min(len(cand), CALIB_BOXES), len(mh) / max(1, len(lh)), mq[50], lq[50], mq[90], lq[90]))
    return mq, lq, len(mh) / max(1, len(lh))


TILE, HALO = 2000, 24   # (a tile's tops kept in its core; the halo covers the widest top window, 8 m, and crown ray, ~19 m)


def main():
    m10 = lidar_cover()
    meta = MetaCHM()
    cal = calibrate(meta, m10)
    ratio = cal[2] if cal is not None else 0.7
    parts, over3, nfill = [], 0, 0
    tiles = [(z0, x0) for z0 in range(0, W, TILE) for x0 in range(0, W, TILE)]
    for ti, (z0, x0) in enumerate(tiles):
        z1, x1 = min(W, z0 + TILE), min(W, x0 + TILE)
        za, zb, xa, xb = max(0, z0 - HALO), min(W, z1 + HALO), max(0, x0 - HALO), min(W, x1 + HALO)
        chm = meta.at(za, zb, xa, xb)
        core = (slice(z0 - za, z1 - za), slice(x0 - xa, x1 - xa))
        over3 += int((chm[core] >= 3).sum())
        chm[cover_at(m10, za, zb, xa, xb)] = 0.0
        recs = tops_and_crowns(chm, seed=12345 + ti)
        if len(recs):
            recs[:, 0] += xa
            recs[:, 1] += za
            recs = recs[(recs[:, 0] >= x0) & (recs[:, 0] < x1) & (recs[:, 1] >= z0) & (recs[:, 1] < z1)]
        rng = np.random.default_rng(777 + ti)
        # NOT IN ROWS (user 2026-11-12, a Meta-filled slope at Diablo: "you are also filling in this section poorly"): Meta's
        # ~1.2 m Mercator pixels, read nearest onto the 1 m UTM grid, put the tops on the pixels' diagonal rows -- the forest
        # came out in stripes. Each top moved up to ~0.6 m, so no two rows line up
        if len(recs):
            recs[:, 0] += rng.uniform(-0.6, 0.6, len(recs)).astype(np.float32)
            recs[:, 1] += rng.uniform(-0.6, 0.6, len(recs)).astype(np.float32)
        # ...AND AS THICK AS THE LIDAR'S (same): Meta finds ~70% of the crowns the lidar does where both see (calibrate's
        # count ratio) -- a thin wood with the ground between. The rest are filled in: smaller trees under its canopy, at
        # random points where Meta sees 5 m and over, their height a share of the canopy's there, their crowns to match
        extra = int(len(recs) * max(0.0, 1.0 / max(ratio, 0.3) - 1.0))
        if extra > 0:
            cc = chm[core]
            cj, ci = np.nonzero(cc >= MIN_H)
            if len(cj):
                pick = rng.integers(0, len(cj), extra)
                ex = x0 + ci[pick] + rng.random(extra)
                ez = z0 + cj[pick] + rng.random(extra)
                eh = cc[cj[pick], ci[pick]] * rng.uniform(0.5, 0.9, extra)
                keep = eh >= MIN_H
                fill = np.stack([ex[keep], ez[keep], eh[keep], 0.25 * eh[keep] + 0.8], 1).astype(np.float32)
                nfill += len(fill)
                recs = np.concatenate([recs, fill]) if len(recs) else fill
        if len(recs):
            parts.append(recs)
        if ti % 25 == 24 or ti == len(tiles) - 1:
            log('tiles %d of %d: %d crowns so far' % (ti + 1, len(tiles), sum(len(p) for p in parts)))
    log('Meta CHM: %.1f%% of the square over 3 m (all of it)' % (100.0 * over3 / (W * W)))
    log('filled in: %d smaller crowns (Meta/lidar count %.2f)' % (nfill, ratio))
    recs = np.concatenate(parts) if parts else np.zeros((0, 4), np.float32)
    if cal is not None and len(recs):
        recs[:, 2] = np.interp(recs[:, 2], cal[0], cal[1]).astype(np.float32)
    os.makedirs(os.path.dirname(OUT), exist_ok=True)
    with open(OUT + '.part', 'wb') as f:
        f.write(b'VBTREE1\0' + struct.pack('<i', len(recs)) + recs.tobytes())
    os.replace(OUT + '.part', OUT)
    hs = recs[:, 2]
    log('wrote %s: %d crowns where no lidar flew (height median %.1f m, p95 %.1f m; crown r median %.1f m)' % (
        OUT, len(recs), float(np.median(hs)) if len(hs) else 0, float(np.percentile(hs, 95)) if len(hs) else 0,
        float(np.median(recs[:, 3])) if len(hs) else 0))


if __name__ == '__main__':
    main()
