"""THE ROADS GROWN OVER AND THE LAKES GIVEN BEACHES (user 2026-10-30: a screenshot of straight treeless lines through the
forest -- "fix these lines in the terrain across the map. must be roads. naturalize them" -- and "I want you to make
sandy beaches next to lakes. flat sandy smooth beaches. dont take up any surface area of the water, come backwards
towards the terrain with the beaches. put crabs on the beach.")

    py -3 tools/tahoe_roads_beaches.py --src tahoe80N --dst tahoe80O [--plan WX WZ]

Works on the INSTALLED map (engine/assets/dem/<src>.*): the build folders the corridor tool needs (.vbndvi, raw
.vbrocks) are gone, and tahoe_corridors had missed these anyway -- it never took a gap that was ROCK in the cover (a
gravel road reads grey), nor one narrower than its 40 m closing, nor one joined to a meadow.

1. ROADS, at 5 m (see roads()): where the tree density DIPS along LANDFIRE's roads (EVT 7299, +-45 m), and the long
   thin dips anywhere (power lines, firebreaks) -- the highway, the county roads, the old subdivisions' streets. Each
   60 m tile of road takes the NEAREST forest tile
   within 400 m (no road or water in it, as treed as the forest round it): its trees and shrubs into the road (no tree
   within 2.5 m of a standing one, no plant within 1 m) and its cover onto the road's cells, by the same offset --
   tahoe_corridors' carry. The ground's height is left as it is (naturalize already blended the road beds).
2. BEACHES, at 1 m: round every LAKE or pond (water bodies >= 3,000 m2, the creeks left alone), the land within a
   width wandering 14..37 m (a 90 m noise) of the water, not rock, and no more than 6 m above the water, is the beach
   class (9: the engine's sand, where the crabs live -- Bunnies kMarchCrab), and its ground is laid FLAT and smooth: the
   water's own level + 0.12 m rising 2.5 cm a metre inland. The water is never touched. Behind it the ground EASES from
   the sand's height back to the land's own over 40 m (a smoothstep: level off the sand, the hillside's slope where it
   meets it), so where the shore was higher the beach is cut back into it without a wall.
   Trees and shrubs on the sand go.
3. vbtiles.exe for the new .vbtile; .vbbed(.coarse), .vbevt, .vboutcrops, .vbboulders, .vbcavesites hard-linked from
   --src.

--plan WX WZ [HALF]: detect only, round world (WX, WZ), and write previews to the work dir; nothing written to the map.
"""
import os, struct, subprocess, sys, time
import numpy as np
from scipy import ndimage
from scipy.spatial import cKDTree

TOOLS = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, TOOLS)
import naturalize   # (its value noise, fbm)

DEM_DIR = 'C:/voxelbit/engine/assets/dem'
WORK = 'C:/voxelbit/source/places/tahoe100/roads_beaches'


def arg(name, default=None):
    return sys.argv[sys.argv.index(name) + 1] if name in sys.argv else default


SRC = DEM_DIR + '/' + arg('--src', 'tahoe80N')
DST = DEM_DIR + '/' + arg('--dst', 'tahoe80O')
W = 80000
C = 5                      # the road grid, m
T = 60                     # a fill tile, m
ROAD_WIDE = 30.0           # a long thin cut is no wider than this on average, m (see roads)
DONOR_M = 400.0
TREE_GAP, PLANT_GAP = 2.5, 1.0
LAKE_MIN = 3000.0          # m2: a lake or pond; the creeks are thinner
BEACH = 9
# (14..37 m and 6 m high, DOUBLED -- user 2026-10-30: "double the surface area of the beaches"; tahoe80O had 6..16 m and
#  3 m: 7.01 km2; 12..32 and 5 m gave 12.76, 1.82x)
BEACH_MIN, BEACH_MAX = 14.0, 37.0
BEACH_HIGH = 6.0           # no beach where the shore stands higher than this over the water (a rocky shore stays)
BEACH_BASE, BEACH_RISE = 0.12, 0.025
BLEND_M = 40.0             # behind the beach the ground eases from the sand's height to the land's over this, m
STRIP = 1000


def log(m):
    print('[%s] %s' % (time.strftime('%H:%M:%S'), m), flush=True)


def recs(p):
    b = open(p, 'rb').read()
    k = struct.unpack('<i', b[8:12])[0]
    return np.frombuffer(b[12:12 + 16 * k], np.float32).reshape(k, 4).copy()


def write_recs(p, a):
    with open(p + '.part', 'wb') as f:
        f.write(b'VBTREE1\0' + struct.pack('<i', len(a)) + a.astype(np.float32).tobytes())
    os.replace(p + '.part', p)


def disc(r):
    yy, xx = np.mgrid[-r:r + 1, -r:r + 1]
    return xx * xx + yy * yy <= r * r


def grid5(cov):
    """The cover's class on the 5 m grid (a cell's middle) -- water and rock, for the roads and the lakes."""
    n = W // C
    cls = np.zeros((n, n), np.uint8)
    for j0 in range(0, W, STRIP):
        cls[j0 // C:(j0 + STRIP) // C] = np.asarray(cov[0, j0 + C // 2:j0 + STRIP:C, C // 2::C]) >> 4
    return cls


def landfire_roads():
    """LANDFIRE's roads (EVT 7299, its 30 m cells) on the 5 m grid, widened +-45 m: they lie up to a cell off the real
    cut, so they say WHERE to look and the trees say exactly where the road is."""
    raw = open(SRC + '.vbevt', 'rb').read()
    w_, h_ = struct.unpack('<2i', raw[8:16])
    ex0, ez0, cell = struct.unpack('<3f', raw[16:28])
    evt = np.frombuffer(raw[28:28 + 2 * w_ * h_], np.int16).reshape(h_, w_)
    n = W // C
    mid = C * (np.arange(n) + 0.5) - W / 2
    ci = np.clip(((mid - ex0) / cell).astype(np.int64), 0, w_ - 1)
    cj = np.clip(((mid - ez0) / cell).astype(np.int64), 0, h_ - 1)
    lf = (evt == 7299)[np.ix_(cj, ci)].view(np.uint8)
    return ndimage.maximum_filter(lf, size=19) > 0


def roads(trees, cls):
    """THE ROADS, as two things the forest shows (prototyped on the user's spot, world -31330 -23245): (1) where the
    trees DIP (3.5 m density under half the forest's round it, 60 m) within 45 m of one of LANDFIRE's roads -- the
    highway's lanes, the county roads, the old subdivisions' streets; (2) anywhere, the long THIN dips (a third of the
    forest's density, what a 45 m opening takes away, >= 400 m long, <= 30 m wide) -- power lines, firebreaks. Gaps
    in the trees alone (a 5 m cell with no trunk) speckle every wood and joined the roads to everything: judged by
    density instead. Only in forest (a 60 m density over 0.15 trees a 5 m cell), never on water."""
    n = W // C
    cnt = np.bincount(np.clip((trees[:, 1] // C).astype(np.int64), 0, n - 1) * n +
                      np.clip((trees[:, 0] // C).astype(np.int64), 0, n - 1), minlength=n * n).reshape(n, n)
    treed = cnt > 0
    cnt = cnt.astype(np.float32)
    water = cls == 5
    d2 = ndimage.gaussian_filter(cnt, 60.0 / C)
    d1 = ndimage.gaussian_filter(cnt, 3.5 / C)
    del cnt
    forest = (d2 > 0.15) & ~water
    lf = landfire_roads()
    a = (d1 < 0.5 * d2) & forest & lf
    del lf
    log('roads: %.1f km2 where the trees dip along LANDFIRE\'s roads' % (a.sum() * C * C / 1e6))
    gap = ((d1 < 0.35 * d2) & forest).view(np.uint8)
    del d1, d2
    opened = ndimage.maximum_filter(ndimage.minimum_filter(gap, size=9), size=9)
    thin = (gap > 0) & (opened == 0)
    del gap, opened
    lab, m = ndimage.label(thin, structure=np.ones((3, 3)))
    if m:
        idx = np.arange(1, m + 1)
        area = ndimage.sum(thin, lab, idx) * C * C
        length = np.array([np.hypot(o[0].stop - o[0].start, o[1].stop - o[1].start) * C for o in ndimage.find_objects(lab)])
        keep = (length >= 400.0) & (area / np.maximum(length, 1.0) <= ROAD_WIDE)
        b = np.isin(lab, idx[keep])
        log('roads: %d long thin cuts, %.0f km' % (int(keep.sum()), length[keep].sum() / 1000.0))
    else:
        b = np.zeros_like(thin)
    del lab, thin
    road = a | b
    # a road is a strip: the specks off it go (< 2,000 m2)
    lab, m = ndimage.label(road, structure=np.ones((3, 3)))
    if m:
        sz = ndimage.sum(road, lab, np.arange(1, m + 1)) * C * C
        road = np.concatenate([[False], sz >= 2000.0])[lab]
    log('roads: %.1f km2 to grow over' % (road.sum() * C * C / 1e6))
    return road, treed, water


def plan_tiles(road, treed, water):
    """Every 60 m tile with road in it, and its donor: the nearest clean forest tile within DONOR_M."""
    k = T // C
    nt = W // T
    e = nt * k
    rT = road[:e, :e].reshape(nt, k, nt, k).any(axis=(1, 3))
    tT = treed[:e, :e].reshape(nt, k, nt, k).mean(axis=(1, 3))
    bad = (road | water)[:e, :e].reshape(nt, k, nt, k).any(axis=(1, 3))
    # as treed as the forest round it (its own share against the 300 m round it), and treed at all
    near = ndimage.uniform_filter(tT, size=5)
    good = (tT >= np.maximum(0.35, 0.9 * near)) & ~bad
    gj, gi = np.nonzero(good)
    tj, ti = np.nonzero(rT)
    if not len(gj) or not len(tj):
        return tj[:0], ti[:0], gj, gi, np.zeros(0, np.int64)
    d, q = cKDTree(np.stack([gi, gj], 1)).query(np.stack([ti, tj], 1), k=1, distance_upper_bound=DONOR_M / T)
    ok = np.isfinite(d)
    log('road tiles: %d, %d with forest within %.0f m' % (len(ok), int(ok.sum()), DONOR_M))
    return tj[ok], ti[ok], gj, gi, q[ok]


def carry_plants(lay, road, tj, ti, gj, gi, src):
    nt = W // T
    n = W // C

    def inRoad(x, z):
        return road[np.clip((z // C).astype(np.int64), 0, n - 1), np.clip((x // C).astype(np.int64), 0, n - 1)]

    treeKD = cKDTree(lay['trees'][:, :2])
    shrubKD = cKDTree(lay['shrubs'][:, :2])
    for name in ('trees', 'shrubs'):
        a = lay[name]
        key = (a[:, 1] // T).astype(np.int64) * (nt + 1) + (a[:, 0] // T).astype(np.int64)
        order = np.argsort(key, kind='stable')
        ks = key[order]
        out = []
        for t in range(len(tj)):
            sj, si = gj[src[t]], gi[src[t]]
            kk = sj * (nt + 1) + si
            lo, hi = np.searchsorted(ks, kk), np.searchsorted(ks, kk, side='right')
            if hi <= lo:
                continue
            r = a[order[lo:hi]].copy()
            r[:, 0] += (ti[t] - si) * T
            r[:, 1] += (tj[t] - sj) * T
            out.append(r)
        if not out:
            continue
        o = np.concatenate(out)
        keep = inRoad(o[:, 0], o[:, 1])
        if name == 'trees':
            dd, _ = treeKD.query(o[:, :2], k=1, distance_upper_bound=TREE_GAP)
            keep &= ~np.isfinite(dd)
        else:
            d1, _ = treeKD.query(o[:, :2], k=1, distance_upper_bound=PLANT_GAP)
            d2, _ = shrubKD.query(o[:, :2], k=1, distance_upper_bound=PLANT_GAP)
            keep &= ~np.isfinite(d1) & ~np.isfinite(d2)
        lay[name] = np.concatenate([a, o[keep]])
        log('%s: %d carried onto the roads' % (name, int(keep.sum())))


def carry_cover(cov, road, tj, ti, gj, gi, src):
    cells = 0
    for t in range(len(tj)):
        sj, si = gj[src[t]], gi[src[t]]
        y0, x0, sy0, sx0 = tj[t] * T, ti[t] * T, sj * T, si * T
        m = np.repeat(np.repeat(road[y0 // C:(y0 + T) // C, x0 // C:(x0 + T) // C], C, 0), C, 1)
        if not m.any():
            continue
        for pl in (0, 1):
            dst = np.array(cov[pl, y0:y0 + T, x0:x0 + T])
            dst[m] = np.asarray(cov[pl, sy0:sy0 + T, sx0:sx0 + T])[m]
            cov[pl, y0:y0 + T, x0:x0 + T] = dst
        cells += int(m.sum())
    cov.flush()
    log('road ground: %.2f km2 laid with the forest floor beside it' % (cells / 1e6))


def lakes5(cls):
    """Water bodies of LAKE_MIN m2 and more, on the 5 m grid (the creeks are left out)."""
    water = cls == 5
    lab, m = ndimage.label(water, structure=np.ones((3, 3)))
    if m == 0:
        return water
    area = ndimage.sum(water, lab, np.arange(1, m + 1)) * C * C
    big = np.concatenate([[False], area >= LAKE_MIN])
    out = big[lab]
    log('lakes: %d of %d water bodies are >= %.0f m2' % (int(big.sum()), m, LAKE_MIN))
    return out


def beaches(src, dem, cov, lake5, lay, x_lo=0, x_hi=W, z_lo=0, z_hi=W, write=True, preview=None):
    """The beach band, strip by strip at 1 m (see the module note): `src` the ground read, `dem` the ground written.
    Returns the plants' keep masks."""
    PAD = int(BEACH_MAX + BLEND_M + 4)
    kill = {name: np.zeros(len(a), bool) for name, a in lay.items()}
    byz = {name: np.argsort(a[:, 1], kind='stable') for name, a in lay.items()}
    zs = {name: lay[name][byz[name], 1] for name in lay}
    total = moved = 0
    for j0 in range(z_lo, z_hi, STRIP):
        j1 = min(z_hi, j0 + STRIP)
        a0, a1 = max(0, j0 - PAD), min(W, j1 + PAD)
        lk = lake5[a0 // C:(a1 + C - 1) // C, x_lo // C:(x_hi + C - 1) // C]
        if not lk.any():
            continue
        cols = np.nonzero(lk.any(axis=0))[0]
        c0 = max(x_lo, x_lo + cols[0] * C - PAD)
        c1 = min(x_hi, x_lo + (cols[-1] + 1) * C + PAD)
        cls = np.asarray(cov[0, a0:a1, c0:c1]) >> 4
        lkup = np.repeat(np.repeat(lake5[a0 // C:(a1 + C - 1) // C, c0 // C:(c1 + C - 1) // C], C, 0), C, 1)
        oz, ox = a0 - (a0 // C) * C, c0 - (c0 // C) * C
        lkup = lkup[oz:oz + (a1 - a0), ox:ox + (c1 - c0)]
        wet = (cls == 5) & lkup
        if not wet.any():
            continue
        # (ALL OF IT ON THE PADDED ROWS, read from the SOURCE ground -- a strip's blend reaches BLEND_M past its own
        #  beach, so a beach in the next strip's rows must be seen, and the rows the last strip wrote must not be read
        #  back as the land: they would be blended twice)
        d = np.asarray(src[a0:a1, c0:c1]).astype(np.float32)
        dist, (iz, ix) = ndimage.distance_transform_edt(~wet, return_indices=True)
        level = d[iz, ix]   # the water's own height at the nearest water cell
        del iz, ix
        # the width: a smooth noise on a 4 m lattice, 0..1
        zz = np.arange(a0, a1, 4, dtype=np.float64)
        xx = np.arange(c0, c1, 4, dtype=np.float64)
        Z, X = np.meshgrid(zz, xx, indexing='ij')
        u = np.clip(0.5 + naturalize.fbm(X, Z, 90.0, 77), 0.0, 1.0)
        u = np.repeat(np.repeat(u, 4, axis=0), 4, axis=1)[:a1 - a0, :c1 - c0]
        width = BEACH_MIN + (BEACH_MAX - BEACH_MIN) * u
        land = cls != 5
        b = land & (cls != 3) & (dist > 0) & (dist <= width) & (d - level <= BEACH_HIGH) & (d >= level - 0.5)
        # (a speck of beach is not a beach: at least a few metres of it together)
        b = ndimage.binary_opening(b, structure=disc(1))
        if not b.any():
            continue
        # THE SAND NOT A RAMP (user 2026-10-30: "make the step lines more natural. they are very straight the lines on the
        # beach"): an even 2.5 cm a metre put a 10 cm voxel step every 4 m, every one parallel to the water -- contour
        # lines ruled along the shore. Now the rise itself wanders along the shore (1.2..3.8 cm a metre, a 60 m noise)
        # and the sand carries a few cm of soft swell (14 m and 5 m noises), so the steps wander, break and close into
        # patches as a real beach's do; never lower than 4 cm over the water (no puddle at the edge)
        rise = BEACH_RISE * (0.5 + 1.0 * np.clip(0.5 + naturalize.fbm(X, Z, 60.0, 81), 0.0, 1.0))
        swell = 0.09 * naturalize.fbm(X, Z, 14.0, 83) + 0.04 * naturalize.fbm(X, Z, 5.0, 85)
        rise = np.repeat(np.repeat(rise, 4, axis=0), 4, axis=1)[:a1 - a0, :c1 - c0]
        swell = np.repeat(np.repeat(swell, 4, axis=0), 4, axis=1)[:a1 - a0, :c1 - c0]
        flat = level + np.maximum(0.04, BEACH_BASE + rise * dist + swell * np.clip(dist / 6.0, 0.0, 1.0))
        newd = d.copy()
        newd[b] = flat[b]
        # THE LAND BEHIND IT, EASED IN (user 2026-10-30: "the flat sandy beaches dont blend into the terrain well. its
        # flat and then the terrain is too steep. even it out please" -- it was capped at 1:2 for 12 m, a wall behind
        # the sand): over BLEND_M behind the beach's back edge the ground goes from the sand's height to the land's own
        # on a smoothstep -- level where it leaves the sand, the hillside's own slope where it meets it, no kink at
        # either end. (The boulders sit on whatever ground is under them -- .vbboulders keeps no height.)
        bd, (bz, bx) = ndimage.distance_transform_edt(~b, return_indices=True)
        eh = flat[bz, bx]
        del bz, bx
        t = np.clip(bd / BLEND_M, 0.0, 1.0)
        s = t * t * (3.0 - 2.0 * t)
        back = land & ~b & (bd <= BLEND_M)
        newd[back] = (eh + (d - eh) * s)[back]
        del eh, t, s
        r0, r1 = j0 - a0, j1 - a0
        b, back, newd, dd = b[r0:r1], back[r0:r1], newd[r0:r1], d[r0:r1]
        moved += int((np.abs(newd - dd) > 0.05).sum())
        total += int(b.sum())
        if preview is not None:
            preview.append((j0, c0, b.copy(), back.copy(), (newd - dd).copy()))
        if write:
            dem[j0:j1, c0:c1] = newd
            cb = np.array(cov[0, j0:j1, c0:c1])
            cb[b] = np.uint8(BEACH << 4) | (cb[b] & 15)
            cov[0, j0:j1, c0:c1] = cb
        # the plants on the sand go
        for name in lay:
            lo, hi = np.searchsorted(zs[name], j0), np.searchsorted(zs[name], j1)
            if hi <= lo:
                continue
            ids = byz[name][lo:hi]
            p = lay[name][ids]
            inx = (p[:, 0] >= c0) & (p[:, 0] < c1)
            ids, p = ids[inx], p[inx]
            hit = b[(p[:, 1] - j0).astype(np.int64).clip(0, j1 - j0 - 1), (p[:, 0] - c0).astype(np.int64).clip(0, c1 - c0 - 1)]
            kill[name][ids[hit]] = True
        if write and (j0 // STRIP) % 10 == 0:
            log('beaches: row %d km -- %.2f km2 so far' % (j0 // 1000, total / 1e6))
    if write:
        dem.flush(), cov.flush()
    log('beaches: %.2f km2 of sand, %d cells of ground moved; %d trees and %d shrubs off the sand' %
        (total / 1e6, moved, int(kill['trees'].sum()), int(kill['shrubs'].sum())))
    return kill


def plan(wx, wz, half):
    os.makedirs(WORK, exist_ok=True)
    from PIL import Image
    lay = {'trees': recs(SRC + '.vbtrees'), 'shrubs': recs(SRC + '.vbshrubs')}
    cov = np.memmap(SRC + '.vbcov', np.uint8, 'r', 210, (2, W, W))
    dem = np.memmap(SRC + '.vbdem', np.float32, 'r', 104, (W, W))
    cls = grid5(cov)
    road, treed, water = roads(lay['trees'], cls)
    bx, bz = int(wx + W / 2), int(wz + W / 2)
    x0, x1, z0, z1 = bx - half, bx + half, bz - half, bz + half
    r = road[z0 // C:z1 // C, x0 // C:x1 // C]
    t = treed[z0 // C:z1 // C, x0 // C:x1 // C]
    img = np.zeros(r.shape + (3,), np.uint8)
    img[t] = (40, 110, 40)
    img[water[z0 // C:z1 // C, x0 // C:x1 // C]] = (30, 80, 200)
    img[r] = (255, 40, 40)
    Image.fromarray(img).save(WORK + '/plan_roads.png')
    lake5 = lakes5(cls)
    prev = []
    beaches(dem, dem, cov, lake5, lay, x0, x1, z0, z1, write=False, preview=prev)
    bimg = np.zeros((z1 - z0, x1 - x0, 3), np.uint8)
    c0 = np.asarray(cov[0, z0:z1, x0:x1]) >> 4
    bimg[c0 == 5] = (30, 80, 200)
    bimg[(c0 != 5)] = (60, 90, 50)
    for j0, cx0, b, back, delta in prev:
        h, w_ = b.shape
        ys, xs = slice(j0 - z0, j0 - z0 + h), slice(cx0 - x0, cx0 - x0 + w_)
        sub = bimg[ys, xs]
        sub[back] = (150, 110, 70)
        sub[b] = (240, 220, 150)
    Image.fromarray(bimg[::2, ::2]).save(WORK + '/plan_beaches.png')
    log('plan written: %s/plan_roads.png (5 m), plan_beaches.png (2 m)' % WORK)


def main():
    if '--plan' in sys.argv:
        i = sys.argv.index('--plan')
        plan(float(sys.argv[i + 1]), float(sys.argv[i + 2]), int(sys.argv[i + 3]) if len(sys.argv) > i + 3 and
             not sys.argv[i + 3].startswith('--') else 3000)
        return
    os.makedirs(WORK, exist_ok=True)
    lay = {'trees': recs(SRC + '.vbtrees'), 'shrubs': recs(SRC + '.vbshrubs')}
    log('read: %d trees, %d shrubs' % (len(lay['trees']), len(lay['shrubs'])))
    src_cov = np.memmap(SRC + '.vbcov', np.uint8, 'r', 210, (2, W, W))
    cls = grid5(src_cov)
    road, treed, water = roads(lay['trees'], cls)
    tj, ti, gj, gi, src = plan_tiles(road, treed, water)
    carry_plants(lay, road, tj, ti, gj, gi, src)
    del src_cov
    # the new files: the ground and the cover copied, then written in place
    for ext in ('.vbdem', '.vbcov'):
        log('copying %s' % ext)
        with open(SRC + ext, 'rb') as fi, open(DST + ext + '.part', 'wb') as fo:
            while True:
                buf = fi.read(1 << 26)
                if not buf:
                    break
                fo.write(buf)
        os.replace(DST + ext + '.part', DST + ext)
    cov = np.memmap(DST + '.vbcov', np.uint8, 'r+', 210, (2, W, W))
    dem = np.memmap(DST + '.vbdem', np.float32, 'r+', 104, (W, W))
    carry_cover(cov, road, tj, ti, gj, gi, src)
    del road, treed, water
    lake5 = lakes5(cls)
    kill = beaches(np.memmap(SRC + '.vbdem', np.float32, 'r', 104, (W, W)), dem, cov, lake5, lay)   # (read the source's ground)
    for name in lay:
        lay[name] = lay[name][~kill[name]]
    write_recs(DST + '.vbtrees', lay['trees'])
    write_recs(DST + '.vbshrubs', lay['shrubs'])
    log('plants written: %d trees, %d shrubs' % (len(lay['trees']), len(lay['shrubs'])))
    del dem, cov
    r = subprocess.run([os.path.join(TOOLS, 'vbtiles.exe'), DST + '.vbdem', DST + '.vbcov', DST + '.vbtile'],
                       capture_output=True, text=True)
    log('vbtiles exit %d %s' % (r.returncode, (r.stdout.strip().splitlines() or [''])[-1]))
    for ext in ('.vbbed', '.vbbed.coarse', '.vbevt', '.vboutcrops', '.vbboulders', '.vbcavesites'):
        if os.path.exists(SRC + ext) and not os.path.exists(DST + ext):
            os.link(SRC + ext, DST + ext)
    log('done: %s.* ready (point run.bat at %s.vbdem)' % (DST, os.path.basename(DST)))


if __name__ == '__main__':
    main()
