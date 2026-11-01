"""PALMS ON THE ISLAND'S BEACH (user 2026-10-31: "can you put palm trees and other tropical brush/bushes on the outsides of
the map. put it on the beach").

Kualoa's lidar -- windward Oahu, its coconut groves and ranch shore (tools/oasis_fetch.py -> source/places/oasis/
kualoa_pts.npz, the same square v1.7's tropics and 10-25's oasis came from) -- laid along the whole coast: its crowns (the
canopy's peaks, as tools/tahoe_oasis.py finds them) and its understorey, in 1.6 km SEGMENTS round the island, each one a
300 m deep STRIP of Kualoa (one of its six most wooded, by hash, mirrored half the time) with Kualoa's rows running in
from the water. Only on the sand: from the water's edge (trees 15 m in, sparse at first) to tools/island_sand.py's tree
line, and only where the cover is the beach's (class 9). The species grid is ClipGround::kOasisEvt (9901) over the
beach's 30 m cells: the engine makes those crowns coconut palms, royal palms, hala, hau, kukui ... and the brush the
oasis's shrubs (TreeStream::oasisTreeSpecies / oasisShrubSpecies -- any map's since 2026-10-31, not a desert's only).

    py -3 tools/island_palms.py --src tahoe80J --dst tahoe80W [--radius 39500 --noise 300]

Writes <dst>.vbtrees/.vbshrubs/.vbevt; every other file a hard link to --src's (the cover is not touched: the tiles too).
"""
import os, struct, sys, time
import numpy as np
from scipy import ndimage
from scipy.spatial import cKDTree

TOOLS = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, TOOLS)
DEM_DIR = 'C:/voxelbit/engine/assets/dem'


def arg(name, default=None):
    return sys.argv[sys.argv.index(name) + 1] if name in sys.argv else default


SRC_NAME, DST_NAME = arg('--src', 'tahoe80J'), arg('--dst', 'tahoe80W')
SRC, DST = '%s/%s' % (DEM_DIR, SRC_NAME), '%s/%s' % (DEM_DIR, DST_NAME)
PTS = arg('--pts', 'C:/voxelbit/source/places/oasis/kualoa_pts.npz')
# (island_sand's coast, steps and tree line -- the same numbers, read from the same map)
_argv = sys.argv
sys.argv = [_argv[0], '--src', SRC_NAME, '--radius', arg('--radius', '39500'), '--noise', arg('--noise', '300'),
            '--shape', arg('--shape', 'circle'), '--corner', arg('--corner', '8000'), '--lobe', arg('--lobe', '0')]
import island_sand as sand
sys.argv = _argv

COV_HDR, EVT_HDR = 210, 28
OASIS_EVT = 9901
SEG = 1600             # a segment of coast, m: Kualoa's square's width
SPAN = 300             # how deep a strip of Kualoa is laid, m (the sand is ~290 m)
TREE_MIN_H, SHRUB_MIN_H = 3.0, 0.6
TREE_IN, SHRUB_IN = float(arg('--tree-in', 60)), 8.0   # nothing nearer the water than this (trees 15 m till 10-31
# evening -- user: "cut the palm tree frequency in half on the beaches. remove them closer to the water": 60 m)
TREE_KEEP = float(arg('--tree-keep', 0.5))   # every crown's chance x this (the same evening: half as many)
W, H = sand.W, sand.H


def log(m):
    print('[%s] %s' % (time.strftime('%H:%M:%S'), m), flush=True)


def kualoa_grid():
    """Kualoa's 1 m grid: its canopy over its ground (CHM) and its understorey's returns a square metre."""
    a = np.load(PTS)
    half = float(a['half'])
    n = int(2 * half)
    x, y, z, c = a['x'], a['y'], a['z'], a['c']
    i = np.clip((x + half).astype(np.int64), 0, n - 1)
    j = np.clip((half - y).astype(np.int64), 0, n - 1)   # (row 0 the north edge)
    k = j * n + i
    g = c == 2
    G = np.full(n * n, np.inf, np.float32)
    np.minimum.at(G, k[g], z[g])
    G = G.reshape(n, n)
    hole = ~np.isfinite(G)
    if hole.any():
        _, idx = ndimage.distance_transform_edt(hole, return_indices=True)
        G = G[idx[0], idx[1]]
    veg = ~np.isin(c, (7, 9, 18))
    T = np.full(n * n, -np.inf, np.float32)
    np.maximum.at(T, k[veg], z[veg])
    T = T.reshape(n, n)
    chm = np.where(np.isfinite(T), np.maximum(T - G, 0.0), 0.0).astype(np.float32)
    wet = np.zeros(n * n, bool)
    wet[k[c == 9]] = True
    chm[wet.reshape(n, n)] = 0.0
    hz = z - G.ravel()[k]
    u = np.bincount(k[veg & (hz > 0.5) & (hz < 3.0)], minlength=n * n).reshape(n, n)
    log('Kualoa: %d points, a %d m square; canopy over 3 m on %.0f%% of it' % (len(x), n, 100.0 * (chm > 3).mean()))
    return chm, u


def crowns(chm, lo, hi, size):   # (tools/tahoe_oasis.py's)
    s = ndimage.gaussian_filter(chm, 1.0)
    peak = (s == ndimage.maximum_filter(s, size=size)) & (s >= lo) & (s < hi)
    jj, ii = np.nonzero(peak)
    h = chm[jj, ii]
    r = np.zeros(len(jj))
    for dx, dz in [(1, 0), (1, 1), (0, 1), (-1, 1), (-1, 0), (-1, -1), (0, -1), (1, -1)]:
        reach = np.full(len(jj), 8.0)
        live = np.ones(len(jj), bool)
        step = np.hypot(dx, dz)
        for k in range(1, 9):
            y, x = np.clip(jj + dz * k, 0, s.shape[0] - 1), np.clip(ii + dx * k, 0, s.shape[1] - 1)
            stop = live & (s[y, x] < 0.5 * h)
            reach[stop] = (k - 0.5) * step
            live &= ~stop
        r += reach
    r = r / 8.0
    if len(jj) > 1:
        pts = np.stack([ii, jj], 1).astype(np.float64)
        d, _ = cKDTree(pts).query(pts, 2)
        r = np.minimum(r, 0.55 * d[:, 1])
    return jj, ii, h, np.clip(r, 0.4, 9.0)


def spaced(jj, ii, h):   # (tools/tahoe_oasis.py's: none nearer another than 0.3 of their mean height + 1.5 m)
    order = np.argsort(-h)
    pts = np.stack([ii, jj], 1).astype(np.float64)
    tree = cKDTree(pts)
    keep = np.zeros(len(h), bool)
    for k in order:
        ok = True
        for m in tree.query_ball_point(pts[k], 0.3 * float(h[k]) + 1.5 + 9.0):
            if keep[m] and np.hypot(*(pts[k] - pts[m])) < 0.15 * float(h[k] + h[m]) + 1.5:
                ok = False
                break
        keep[k] = ok
    return keep


def kualoa_plants(chm, u):
    tj, ti, th, tr = crowns(chm, TREE_MIN_H, 60.0, 5)
    keep = spaced(tj, ti, th)
    tj, ti, th, tr = tj[keep], ti[keep], th[keep], tr[keep]
    sj, si, sh, sr = crowns(chm, SHRUB_MIN_H, TREE_MIN_H, 3)
    mask = np.zeros(chm.shape, bool)
    mask[tj, ti] = True
    near = ndimage.distance_transform_edt(~mask)
    k = near[sj, si] > 2.0
    us = ndimage.gaussian_filter(u.astype(np.float64), 1.5)
    knot = (us == ndimage.maximum_filter(us, size=5)) & (us >= 1.0)
    uj, ui = np.nonzero(knot)
    uh = np.clip(0.8 + 0.25 * us[uj, ui], 0.8, 3.0)
    sj, si = np.concatenate([sj[k], uj]), np.concatenate([si[k], ui])
    sh, sr = np.concatenate([sh[k], uh]), np.concatenate([sr[k], 0.45 * uh + 0.3])
    log('Kualoa: %d crowns, %d shrubs and understorey knots' % (len(tj), len(sj)))
    return (tj, ti, th, tr), (sj, si, sh, sr)


def strips(trees, n):
    """Kualoa's six most wooded 300 m strips (their first rows)."""
    tj = trees[0]
    starts = list(range(0, n - SPAN + 1, 100))
    score = [int(((tj >= s) & (tj < s + SPAN)).sum()) for s in starts]
    best = [starts[i] for i in np.argsort(score)[::-1][:6]]
    log('strips: rows %s (%s crowns)' % (best, [score[starts.index(b)] for b in best]))
    return best


def seg_hash(k):
    h = (np.uint64(k) * np.uint64(2654435761) + np.uint64(0x9E37)) & np.uint64(0xffffffff)
    h = ((h ^ (h >> np.uint64(15))) * np.uint64(0x2c1b3c6d)) & np.uint64(0xffffffff)
    return int(h ^ (h >> np.uint64(12)))


def lay(plants, best, line, n, near_water, sparse, keep_lo, keep_hi):
    """keep_lo / keep_hi: each plant's chance at the water's edge / SPARSE m in and on (a beach, not a jungle)."""
    jj, ii, hh, rr = plants
    out = []
    circ = 2 * np.pi * sand.R0
    for k in range(int(np.ceil(circ / SEG))):
        h = seg_hash(k)
        s0 = best[h % len(best)]
        m = (jj >= s0) & (jj < s0 + SPAN)
        if not m.any():
            continue
        kx = ii[m].astype(np.float64)
        if (h >> 8) & 1:
            kx = n - 1 - kx
        u = k * SEG + kx * (SEG / n)
        v = near_water + (jj[m] - s0).astype(np.float64)
        ok = u < circ
        th = u / sand.R0 - np.pi
        R = sand.cs.boundary_r(th)   # (the coast along that angle -- a circle's or a round-cornered square's)
        x = (R - v) * np.cos(th)
        z = (R - v) * np.sin(th)
        d = sand.coast(x, z)
        ok &= (d >= near_water) & (d < line[sand.angle_index(x, z)] - 3.0)
        # (sparse at the water, Kualoa's own density from SPARSE m in)
        t = np.clip((d - near_water) / sparse, 0.0, 1.0)
        rnd = ((np.arange(len(d)) * 2654435761 + h) % 1000) / 1000.0
        ok &= rnd < keep_lo[m] + (keep_hi[m] - keep_lo[m]) * t * t * (3 - 2 * t)
        out.append(np.stack([x[ok] + H, z[ok] + H, hh[m][ok], rr[m][ok]], 1).astype(np.float32))
    a = np.concatenate(out)
    # only on the sand (the cover's beach)
    cov = np.memmap(SRC + '.vbcov', np.uint8, 'r', COV_HDR, (2, W, W))
    o = np.argsort(a[:, 1])
    a = a[o]
    c = np.clip(a[:, 0].astype(np.int64), 0, W - 1)
    r = np.clip(a[:, 1].astype(np.int64), 0, W - 1)
    on = (cov[0, r, c] >> 4) == 9
    return a[on]


def write(ext, add):
    b = open(SRC + ext, 'rb').read()
    n = struct.unpack('<i', b[8:12])[0]
    with open(DST + ext + '.part', 'wb') as f:
        f.write(b[:8] + struct.pack('<i', n + len(add)))
        f.write(b[12:12 + 16 * n])
        f.write(add.tobytes())
    os.replace(DST + ext + '.part', DST + ext)
    log('%s: %d of Kualoa\'s laid on the beach (heights %.1f .. %.1f m) -> %d' %
        (ext, len(add), float(add[:, 2].min()), float(add[:, 2].max()), n + len(add)))


def species(line):
    b = open(SRC + '.vbevt', 'rb').read()
    w, h = struct.unpack('<2i', b[8:16])
    x0, z0, cell = struct.unpack('<3f', b[16:28])
    g = np.frombuffer(b[EVT_HDR:], np.int16).reshape(h, w).copy()
    xs = x0 + (np.arange(w) + 0.5) * cell
    zs = z0 + (np.arange(h) + 0.5) * cell
    X, Z = np.meshgrid(xs, zs)
    d = sand.coast(X, Z)
    band = (d >= 0) & (d < sand.REACH)
    jj, ii = np.nonzero(band)
    beach = d[jj, ii] < line[sand.angle_index(X[jj, ii], Z[jj, ii])]
    g[jj[beach], ii[beach]] = OASIS_EVT
    with open(DST + '.vbevt.part', 'wb') as f:
        f.write(b[:EVT_HDR] + g.tobytes())
    os.replace(DST + '.vbevt.part', DST + '.vbevt')
    log('.vbevt: %d beach cells the tropics (%d)' % (int(beach.sum()), OASIS_EVT))


def links():
    for ext in ('.vbdem', '.vbcov', '.vbtile', '.vbboulders', '.vboutcrops', '.vbcavesites', '.vbplace', '.vbbed',
                '.vbbed.coarse'):
        if os.path.exists(SRC + ext):
            if os.path.exists(DST + ext):
                os.remove(DST + ext)
            os.link(SRC + ext, DST + ext)
    log('the rest hard linked to %s' % SRC_NAME)


def main():
    t0 = time.time()
    chm, u = kualoa_grid()
    trees, shrubs = kualoa_plants(chm, u)
    best = strips(trees, chm.shape[0])
    line = sand.tree_line()
    links()
    # A BEACH OF PALMS, NOT A JUNGLE: Kualoa's canopy is half closed (52% over 3 m) -- every crown laid would bury the sand.
    # Its PALM-shaped crowns (narrow for their height: TreeStream::oasisTreeSpecies makes those coconut and royal palms)
    # are kept 60% at the water, all of them in from 120 m; its broad ones (hau, kukui, monkeypod) 12% -> 35%; the brush
    # 25% -> 60%. No crown over 32 m (Kualoa's wires and roofs read as peaks) or under 3 m.
    tj, ti, th, tr = trees
    sane = (th >= 3.0) & (th <= 32.0)
    trees = (tj[sane], ti[sane], th[sane], tr[sane])
    palm = (trees[3] < 0.3 * trees[2]) & (trees[2] >= 6.0)
    log('Kualoa: %d crowns 3..32 m, %d of them palm-shaped' % (len(palm), int(palm.sum())))
    write('.vbtrees', lay(trees, best, line, chm.shape[0], TREE_IN, 120.0, np.where(palm, 0.6, 0.12) * TREE_KEEP,
                          np.where(palm, 1.0, 0.35) * TREE_KEEP))
    ns = len(shrubs[0])
    write('.vbshrubs', lay(shrubs, best, line, chm.shape[0], SHRUB_IN, 60.0, np.full(ns, 0.25), np.full(ns, 0.6)))
    species(line)
    log('done in %.0f min' % ((time.time() - t0) / 60))


if __name__ == '__main__':
    main()
