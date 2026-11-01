"""LAKE TAHOE MADE LAND (user 2026-10-30: "can you fill in lake tahoe with natural land and trees, shrub, rock, etc?").

The 80 km map's lake (497 km2, its surface the DEM's hydro-flattened 1897.89 m, cover class 5) becomes a forested valley
floor, written as a NEW map beside the installed one -- engine/assets/dem/tahoe80L.* -- so tahoe80 stays as it was:

  ground   a smooth floor across the old lake from its own shore heights (harmonic, solved coarse to fine at 80/40/20/10
           m), then MOUNTAINS (10-30, user: "procedurally generate mountains ... make it look natural": a warped ridged multifractal, the
           west higher, cut by stream-power rivers at 20 m) with the donors' REAL fine ground on it (< ~30 m): each tile's is
           a donor's lidar ground less its 600 m low-pass (hills, gullies, boulder fields), feathered over 100 m
  plants   never a scatter (memory vegetation-from-lidar): each 500 m tile copies ONE real lidar donor tile of the Tahoe
  + rocks  basin's own wild forest -- its trees, shrubs, boulders, ground cover (both cover bytes) and LANDFIRE species --
           turned a random quarter turn and mirrored or not, so no pattern repeats
  donors   700 m windows on a 100 m lattice: no water and no sand in them, 1900-2500 m, mean slope < 14 deg, 80-600
           crowns/ha, >= 60 % LANDFIRE forest, >= 1.5 km from the map's edge
  beaches  the lake's sand ring (class 9 within BEACH_M of the old water) takes the donors' cover and plants too

    py -3 tools/tahoe_fill_lake.py plan      masks, the floor, the donors, each tile's pick -> WORK/plan.npz (+ preview)
    py -3 tools/tahoe_fill_lake.py write     tahoe80L.{vbdem,vbcov,vbevt,vbtrees,vbshrubs,vbboulders} written, the rest
                                             hard-linked; then tools/vbtiles.exe for tahoe80L.vbtile
Everything is read from the installed tahoe80.* (never changed).
"""
import os, struct, sys, time

import numpy as np
from scipy import ndimage
from scipy.spatial import cKDTree

DEM = 'C:/voxelbit/engine/assets/dem/'
# (any map with the lake -- user 2026-10-31: "restore the mountains to cover up lake tahoe again" on the island, east
#  mountains and canyon map: --src tahoe80F)
SRC = DEM + (sys.argv[sys.argv.index('--src') + 1] if '--src' in sys.argv else 'tahoe80')
DST = DEM + (sys.argv[sys.argv.index('--dst') + 1] if '--dst' in sys.argv else 'tahoe80L')   # (written while the game reads tahoe80L: a new name, then run.bat)
WORK = 'C:/voxelbit/source/places/tahoe100/fill_lake'
W = 80000
OFF = 39999.5                     # sample -> world metres (world = sample - OFF)
LEVEL = 1897.89
R0, R1, C0, C1 = 22000, 57500, 29000, 50000   # the lake's box, 1 m samples (rows 22320-57000, cols 29280-49520) + room
G = 10                            # the coarse grid, m
T, F = 500, 100                   # a tile and its feather
RAMP_M = 60.0                     # the donor's fine detail fades in this far from the old shore
DETAIL_M = 30.0
FLOOR = LEVEL + 0.7
BEACH_M = float(sys.argv[sys.argv.index('--beach-m') + 1]) if '--beach-m' in sys.argv else 120.0   # (11-01: tahoe80B's lake sand runs ~140 m wide -- tahoe_lake_beach x3.8 + beach_clean)
LOWPASS_M = 300.0                 # the relief carried: the donor's ground less this low-pass (~+-25 m knolls and gullies)
MID_RISE, MID_M = 60.0, 3000.0
DR0, DR1, DC0, DC1 = 8000, 74000, 8000, (int(sys.argv[sys.argv.index('--dc1') + 1]) if '--dc1' in sys.argv else 54000)   # where donors are looked for (west of the Carson crest: no desert)
DESERT = (7109, 7090, 7091, 9901)   # ClipGround::isDesertEvt: the Sonoran laid east of the Carson crest, and the oasis
DENSE = 300.0                       # crowns/ha: a gap-filling donor's forest
GAP_M = {'.vbtrees': 8.0}   # its trees land only in OPENINGS this wide (10-30: at 4 m, + shrubs, the fill doubled the
                            # forest and the frame went 51 -> 13 fps over it)
SEAM_M, SEAM_SLOPE = 60.0, 30.0     # the old shore's bank met by a ramp this wide, no steeper (deg)
MAX_SLOPE = 35.0                    # the new ground's steepest, deg (steeper drew as a striped granite wall)
FOREST = (7011, 7019, 7027, 7028, 7031, 7032, 7033, 7044, 7050, 7051, 7052, 7054, 7055, 7056, 7057, 7058, 7061, 7062)
t0 = time.time()


def log(m):
    print('[%5.0f s] %s' % (time.time() - t0, m), flush=True)


def dem_mm(path=SRC, mode='r'):
    return np.memmap(path + '.vbdem', np.float32, mode, 104, (W, W))


def cov_mm(path=SRC, mode='r'):
    return np.memmap(path + '.vbcov', np.uint8, mode, 210, (2, W, W))


def strided(a, r0, r1, c0, c1, s, plane=None):
    """every s'th sample of a memmap block, a row at a time (no whole block in RAM)"""
    out = []
    for r in range(r0, r1, s):
        out.append(np.asarray((a[plane, r] if plane is not None else a[r])[c0:c1:s]))
    return np.array(out)


def evt_read(path=SRC):
    b = open(path + '.vbevt', 'rb').read()
    w, h = struct.unpack('<ii', b[8:16])
    x0, z0, cell = struct.unpack('<3f', b[16:28])
    return b[:28], np.frombuffer(b[28:28 + 2 * w * h], '<i2').reshape(h, w).copy(), x0, z0, cell


def recs_read(path):
    b = np.memmap(path, np.uint8, 'r')
    n = struct.unpack('<i', bytes(b[8:12]))[0]
    return bytes(b[:8]), n


def harmonic(known_val, unknown):
    """Laplace's fill of `unknown` from the known cells around it, coarse to fine (80, 40, 20, 10 m)"""
    levels = [8, 4, 2, 1]
    guess = None
    for s in levels:
        kv = known_val[::s, ::s]
        un = unknown[::s, ::s]
        if guess is None:
            v = np.where(un, np.nanmean(kv[~un]), kv)
        else:
            up = np.kron(guess, np.ones((2, 2), np.float32))[:kv.shape[0], :kv.shape[1]]
            if up.shape != kv.shape:
                up = np.pad(up, ((0, kv.shape[0] - up.shape[0]), (0, kv.shape[1] - up.shape[1])), mode='edge')
            v = np.where(un, up, kv)
        it = {8: 4000, 4: 1500, 2: 600, 1: 300}[s]
        for _ in range(it):
            p = np.pad(v, 1, mode='edge')
            avg = 0.25 * (p[:-2, 1:-1] + p[2:, 1:-1] + p[1:-1, :-2] + p[1:-1, 2:])
            v = np.where(un, avg, kv)
        guess = v
        log('  floor at %d m: %d unknowns' % (s * G, int(un.sum())))
    return guess.astype(np.float32)


# -- THE MOUNTAINS (user 2026-10-30: "now that area is very flat. can you procedurally generate mountains... just make the
# left side of the map, keep expanding eastward. make it look natural") -----------------------------------------------
MACRO_H = 650.0         # the massifs' rise over the floor at full strength, m
QHP_M, QP, QOV, QK = 1000.0, 2500, 500, 300   # the quilted relief: low-pass sigma, piece, overlap (m), candidates a piece
QAMP, QLIFT = 1.0, 60.0  # its strength, and a lift so its valleys stay off the floor
MTN_RAMP = 1800.0       # m in from the old shore before the massifs reach full strength
REL_RAMP = 800.0        # ...and the quilted ridges and valleys
WEST_BIAS = 0.35        # the west stands this much higher than the east (the Desolation crest carried on eastward)


def noise(shape, cell, lam, rng, wz=None, wx=None):
    """value noise of wavelength lam m on a grid of `cell` m, sampled at (row, col) + the warp (m), in [-1, 1]"""
    gr = rng.uniform(-1, 1, (int(shape[0] * cell / lam) + 6, int(shape[1] * cell / lam) + 6))
    zz, xx = np.mgrid[0:shape[0], 0:shape[1]].astype(np.float32)
    zz, xx = zz * cell, xx * cell
    if wz is not None:
        zz, xx = zz + wz, xx + wx
    return ndimage.map_coordinates(gr, [zz / lam + 2, xx / lam + 2], order=3, mode='mirror').astype(np.float32)


def mountains(shape, cell, rng):
    """ridged multifractal over a domain warp, its massifs by a 15 km envelope: [0, 1]"""
    wz = noise(shape, cell, 7000, rng) * 1500 + noise(shape, cell, 2500, rng) * 400
    wx = noise(shape, cell, 7000, rng) * 1500 + noise(shape, cell, 2500, rng) * 400
    tot = np.zeros(shape, np.float32)
    amp, wgt, norm = 1.0, np.ones(shape, np.float32), 0.0
    for lam in (9000, 4500, 2250, 1125, 560, 280, 140):
        r = 1.0 - np.abs(noise(shape, cell, lam, rng, wz, wx))
        r = r * r * wgt
        wgt = np.clip(r * 2.0, 0, 1)
        tot += r * amp
        norm += amp
        amp *= 0.5
    m = tot / norm
    m = (m - m.min()) / (m.max() - m.min())
    env = 0.55 + 0.45 * (0.5 + 0.5 * noise(shape, cell, 15000, rng))
    return np.clip(m, 0, 1) ** 1.25 * env


def erode(h, mask, cell, passes=6, k=0.0035, talus=36.0):
    """rivers cut by stream power (incision ~ sqrt(drained area) x slope, D8) and the slopes let down to the talus
    angle -- the ground outside `mask` fixed (it is the real land round it)"""
    H, Wd = h.shape
    nb = [(-1, -1), (-1, 0), (-1, 1), (0, -1), (0, 1), (1, -1), (1, 0), (1, 1)]
    for p in range(passes):
        pad = np.pad(h, 1, mode='edge')
        best = np.zeros_like(h); rec = np.full(h.shape, -1, np.int64)
        idx = np.arange(H * Wd).reshape(H, Wd)
        pidx = np.pad(idx, 1, mode='edge')
        for dy, dx in nb:
            s = (h - pad[1 + dy:1 + dy + H, 1 + dx:1 + dx + Wd]) / (cell * np.hypot(dy, dx))
            take = s > best
            best = np.where(take, s, best)
            rec = np.where(take, pidx[1 + dy:1 + dy + H, 1 + dx:1 + dx + Wd], rec)
        order = np.argsort(-h, axis=None).tolist()
        recl = rec.ravel().tolist()
        acc = [1.0] * (H * Wd)
        for i in order:
            r = recl[i]
            if r >= 0:
                acc[r] += acc[i]
        A = np.array(acc, np.float32).reshape(H, Wd) * cell * cell
        cut = k * np.sqrt(A) * best * cell
        h = np.where(mask, h - np.minimum(cut, 25.0), h)
        # the talus: a step steeper than `talus` over a cell is let down halfway, a few times
        lim = np.tan(np.radians(talus)) * cell
        for _ in range(8):
            pad = np.pad(h, 1, mode='edge')
            lo = np.minimum.reduce([pad[1 + dy:1 + dy + H, 1 + dx:1 + dx + Wd] for dy, dx in nb[1::2]])
            over = (h - lo) - lim
            h = np.where(mask & (over > 0), h - 0.5 * over, h)
        h = np.where(mask, ndimage.gaussian_filter(h, 0.6), h)
        log('  erosion pass %d: drained area up to %.1f km2' % (p + 1, A.max() / 1e6))
    return h


def plan():
    os.makedirs(WORK, exist_ok=True)
    dem, cov = dem_mm(), cov_mm()
    # -- the box at 10 m: the lake (Tahoe's own water: class 5 at its level, the one big piece) and its shore
    d10 = strided(dem, R0, R1, C0, C1, G)
    c10 = strided(cov, R0, R1, C0, C1, G, plane=0) >> 4
    w = (c10 == 5) & (np.abs(d10 - LEVEL) < 0.05)
    lab, n = ndimage.label(w)
    sz = ndimage.sum(w, lab, range(1, n + 1))
    lake = lab == (int(np.argmax(sz)) + 1)
    lake = ndimage.binary_fill_holes(lake) & w | lake
    log('lake at 10 m: %.1f km2' % (lake.sum() * G * G / 1e6))
    din = ndimage.distance_transform_edt(lake) * G
    dout = ndimage.distance_transform_edt(~lake) * G
    beach = (c10 == 9) & (dout <= BEACH_M) & ~lake
    log('its beach ring: %.2f km2' % (beach.sum() * G * G / 1e6))
    # THE FLOOR: the nearest shore's own height (the land cells touching the water), smoothed over ~500 m inside the
    # lake only, then a broad rise away from the shore (MID_RISE m by MID_M in) -- a valley floor level with its old
    # shore that climbs gently toward the middle. (harmonic() rose 200 m in the middle on the steep shores' coarse
    # samples -- an accident of the solver, not a shape anyone chose)
    ring = ndimage.binary_dilation(lake) & ~lake
    _, (ir, ic) = ndimage.distance_transform_edt(~ring, return_indices=True)
    near = d10[ir, ic]
    m = lake.astype(np.float32)
    sm = ndimage.gaussian_filter(np.where(lake, near, 0.0), 25) / np.maximum(ndimage.gaussian_filter(m, 25), 1e-6)
    blend = np.clip(din / 300.0, 0, 1)
    rise = np.clip(din / MID_M, 0, 1)
    base = np.where(lake, near * (1 - blend) + sm * blend + MID_RISE * rise * rise * (3 - 2 * rise), d10).astype(np.float32)
    log('floor: %.1f..%.1f m over the old lake' % (base[lake].min(), base[lake].max()))
    floor = base
    # -- the donors: 10 m rasters of the basin
    D10 = strided(dem, DR0, DR1, DC0, DC1, G)
    K10 = strided(cov, DR0, DR1, DC0, DC1, G, plane=0) >> 4
    log('donor area read: %d x %d at 10 m' % D10.shape[::-1])
    L10 = ndimage.gaussian_filter(D10, LOWPASS_M / G / 2.0)
    # THE MOUNTAINS (user 2026-10-30: "procedurally generate mountains ... make it look natural"): their LARGE shape
    # generated -- massifs from a 14/7/3.5 km fBm, the west the higher -- and their ridges and valleys SYNTHESISED from
    # the Sierra's own: the basin's mountain relief (its ground less a ~2 km low-pass) quilted in 2.5 km pieces, turned
    # and mirrored, each laid where its overlap best matches what is down already and its edge cut along the least-
    # different path (image quilting) -- new ranges no survey ever saw, with real drainage in them
    HP = (D10 - ndimage.gaussian_filter(D10, QHP_M / G)).astype(np.float32)
    P, OV = QP // G, QOV // G
    wet = ndimage.uniform_filter(((K10 == 5) | (K10 == 9)).astype(np.float32), P, mode='constant')
    rel = np.sqrt(ndimage.uniform_filter(HP * HP, P, mode='constant'))
    mh = ndimage.uniform_filter(D10, P, mode='constant')
    okc = (wet < 0.005) & (mh > 2000) & (mh < 3100)
    okc[:P // 2 + 1] = okc[-P // 2 - 1:] = False
    okc[:, :P // 2 + 1] = okc[:, -P // 2 - 1:] = False
    thr = np.percentile(rel[okc], 50)
    okc &= rel >= thr
    pos = np.argwhere(okc) - P // 2          # the patch's corner
    log('quilting from %d mountain windows (relief %.0f m and over)' % (len(pos), thr))
    rq = np.random.default_rng(1030)
    need = ndimage.binary_dilation(lake, iterations=OV)
    out = np.zeros(lake.shape, np.float32)
    done = np.zeros(lake.shape, bool)
    step = P - OV
    variant = lambda a, v: np.fliplr(np.rot90(a, v & 3)) if v & 4 else np.rot90(a, v & 3)
    placed = 0
    for y in range(0, lake.shape[0], step):
        for x in range(0, lake.shape[1], step):
            hh, ww = min(P, lake.shape[0] - y), min(P, lake.shape[1] - x)
            if not need[y:y + hh, x:x + ww].any():
                continue
            have = done[y:y + hh, x:x + ww]
            cur = out[y:y + hh, x:x + ww]
            cands = []
            for t in rq.integers(0, len(pos), QK):
                v = int(rq.integers(0, 8))
                r0, c0 = pos[t]
                pt = variant(HP[r0:r0 + P, c0:c0 + P], v)[:hh, :ww]
                e = float(((pt - cur) ** 2)[have].mean()) if have.any() else 0.0
                cands.append((e, t, v))
            cands.sort(key=lambda c: c[0])
            e, t, v = cands[int(rq.integers(0, 4))]
            r0, c0 = pos[t]
            pt = variant(HP[r0:r0 + P, c0:c0 + P], v)[:hh, :ww].copy()
            # LEVELLED TO WHAT IS DOWN: the plane (offset and tilt) of its difference over the overlap taken off, so a
            # seam is never a step (the pieces' relief keeps ~2 km swells the high-pass leaves)
            if have.sum() > 50:
                yy, xx = np.nonzero(have)
                A = np.c_[np.ones(len(yy)), yy, xx].astype(np.float64)
                co = np.linalg.lstsq(A, (pt - cur)[have].astype(np.float64), rcond=None)[0]
                # (the tilt held to 0.1 m a cell: fitted on a thin strip it can run away across the rest of the piece)
                co[1], co[2] = np.clip(co[1], -0.1, 0.1), np.clip(co[2], -0.1, 0.1)
                co[0] = float(((pt - cur)[have] - co[1] * yy - co[2] * xx).mean())
                gy_, gx_ = np.mgrid[0:hh, 0:ww]
                pt -= (co[0] + co[1] * gy_ + co[2] * gx_).astype(np.float32)
            take = np.ones((hh, ww), bool)
            err = (pt - cur) ** 2
            # the least-different cut through each overlap (dynamic programming), the old side kept beyond it
            if x > 0 and have[:, :OV].any():
                E = err[:, :OV].copy()
                for k in range(1, hh):
                    pr = np.pad(E[k - 1], 1, constant_values=np.inf)
                    E[k] += np.minimum(np.minimum(pr[:-2], pr[1:-1]), pr[2:])
                cut = int(np.argmin(E[-1]))
                for k in range(hh - 1, -1, -1):
                    take[k, :cut] = False
                    if k > 0:
                        lo, hi = max(0, cut - 1), min(OV, cut + 2)
                        cut = lo + int(np.argmin(E[k - 1, lo:hi]))
            if y > 0 and have[:OV, :].any():
                E = err[:OV, :].T.copy()
                for k in range(1, ww):
                    pr = np.pad(E[k - 1], 1, constant_values=np.inf)
                    E[k] += np.minimum(np.minimum(pr[:-2], pr[1:-1]), pr[2:])
                cut = int(np.argmin(E[-1]))
                for k in range(ww - 1, -1, -1):
                    take[:cut, k] = False
                    if k > 0:
                        lo, hi = max(0, cut - 1), min(OV, cut + 2)
                        cut = lo + int(np.argmin(E[k - 1, lo:hi]))
            take |= ~have
            # (a 3-cell blend across the cut, so no seam is a step)
            wgt = ndimage.gaussian_filter(take.astype(np.float32), 6.0)
            wgt = np.where(have, wgt, 1.0)
            out[y:y + hh, x:x + ww] = wgt * pt + (1 - wgt) * cur
            done[y:y + hh, x:x + ww] = True
            placed += 1
    log('quilted: %d pieces, relief %.0f..%.0f m (std %.0f)' % (placed, out[lake].min(), out[lake].max(), out[lake].std()))
    rng_m = np.random.default_rng(2030)
    macro = noise(lake.shape, G, 14000, rng_m) + 0.5 * noise(lake.shape, G, 7000, rng_m) + 0.25 * noise(lake.shape, G, 3500, rng_m)
    macro = np.clip((macro - macro[lake].min()) / (macro[lake].max() - macro[lake].min()), 0, 1)
    west = 1.0 + WEST_BIAS * (1.0 - 2.0 * np.linspace(0, 1, lake.shape[1], dtype=np.float32))[None, :]
    sm_ = lambda t: t * t * (3 - 2 * t)
    rp = sm_(np.clip(din / MTN_RAMP, 0, 1))            # the massifs over 1.8 km
    rq_ = sm_(np.clip(din / REL_RAMP, 0, 1))           # the ridges and valleys sooner
    base = np.where(lake, np.maximum(floor + rp * MACRO_H * macro * west + rq_ * (QAMP * out + QLIFT), FLOOR), floor).astype(np.float32)
    # NO WALLS (user 10-30: "there are stone walls when there shouldnt be, it looks unnatural"): every step steeper than
    # MAX_SLOPE over a 10 m cell is let down from above and filled from below, half each way, until none is left -- a
    # ridge's crest rounds and the floor's edge eases up into the slope
    lim = np.tan(np.radians(MAX_SLOPE)) * G
    nbs = [(-1, 0), (1, 0), (0, -1), (0, 1), (-1, -1), (-1, 1), (1, -1), (1, 1)]
    for it in range(400):
        pad = np.pad(base, 1, mode='edge')
        H_, W_ = base.shape
        lo = np.min([pad[1 + dy:1 + dy + H_, 1 + dx:1 + dx + W_] + lim * np.hypot(dy, dx) for dy, dx in nbs], axis=0)
        hi = np.max([pad[1 + dy:1 + dy + H_, 1 + dx:1 + dx + W_] - lim * np.hypot(dy, dx) for dy, dx in nbs], axis=0)
        over = np.maximum(base - lo, 0) * lake
        under = np.maximum(hi - base, 0) * lake
        if over.max() < 0.05 and under.max() < 0.05:
            break
        base = np.maximum(base - 0.5 * over + 0.5 * under, FLOOR).astype(np.float32)
    gy3, gx3 = np.gradient(base, G)
    log('slopes held to %.0f deg (%d passes): steepest now %.1f deg' % (MAX_SLOPE, it + 1,
        float(np.degrees(np.arctan(np.hypot(gx3, gy3)))[ndimage.binary_erosion(lake, iterations=2)].max())))
    log('mountains: %.0f..%.0f m' % (base[lake].min(), base[lake].max()))
    gy, gx = np.gradient(D10, G)
    slope = np.degrees(np.arctan(np.hypot(gx, gy)))
    # crowns per 10 m cell
    tc = np.zeros(D10.shape, np.float32)
    hdr, nt = recs_read(SRC + '.vbtrees')
    mm = np.memmap(SRC + '.vbtrees', np.float32, 'r', 12, (nt, 4))
    for a in range(0, nt, 4000000):
        x = mm[a:a + 4000000, 0]; z = mm[a:a + 4000000, 1]
        r = ((z - DR0) // G).astype(np.int64); c = ((x - DC0) // G).astype(np.int64)
        ok = (r >= 0) & (r < tc.shape[0]) & (c >= 0) & (c < tc.shape[1])
        np.add.at(tc, (r[ok], c[ok]), 1)
    log('crowns counted: %d' % nt)
    _, evt, ex0, ez0, ecell = evt_read()
    rr = (np.arange(DR0, DR1, G) + 5 - OFF - ez0) / ecell
    cc = (np.arange(DC0, DC1, G) + 5 - OFF - ex0) / ecell
    E10 = evt[np.clip(rr.astype(int), 0, evt.shape[0] - 1)[:, None], np.clip(cc.astype(int), 0, evt.shape[1] - 1)[None, :]]
    forest = np.isin(E10, FOREST).astype(np.float32)
    desert = np.isin(E10, DESERT).astype(np.float32)
    # (and NO ROAD: the towns' and roads' cover was made natural, but their cuts and fills are still in the ground -- a
    #  donor carrying one laid a 2-3 m stone bank or a straight line across the new valleys, user 10-30: "finding walls")
    devl = ((E10 >= 7295) & (E10 <= 7300) | (E10 >= 7900) & (E10 <= 7939)).astype(np.float32)
    bad = ((K10 == 5) | (K10 == 9)).astype(np.float32)
    box = lambda a, k: ndimage.uniform_filter(a, k, mode='constant')
    WIN, CEN = (T + 2 * F) // G, T // G
    m_bad = box(bad, WIN); m_h = box(D10, WIN); m_s = box(slope, WIN)
    m_t = box(tc, CEN) * CEN * CEN / (T * T / 1e4)    # crowns/ha over the central 500 m
    m_d = box(desert, WIN) + box(devl, WIN)
    m_f = box(forest, CEN)
    # a window's centre at 10 m index (i, j); lattice every 100 m, 1.5 km off the edges
    cand = []
    for i in range(WIN // 2, D10.shape[0] - WIN // 2, 10):
        for j in range(WIN // 2, D10.shape[1] - WIN // 2, 10):
            sr, sc = DR0 + i * G, DC0 + j * G
            if sr < 1500 or sc < 1500 or sr > W - 1500 or sc > W - 1500:
                continue
            # (the mountains want every height and steepness the basin has: 1900-3300 m, to 40 deg, forest to bare rock)
            # (NO DESERT IN IT, user 10-30: "you have patches of desert now ... clean this up" -- and real forest below the
            #  alpine, so no dry flat or bare rectangle lands in a wooded valley)
            if m_bad[i, j] > 0 or m_d[i, j] > 0 or not (1900 <= m_h[i, j] <= 3300) or m_s[i, j] >= 40 or m_t[i, j] > 750:
                continue
            if m_h[i, j] < 2650 and (m_t[i, j] < 120 or m_f[i, j] < 0.6):
                continue
            cand.append((sr - (T + 2 * F) // 2, sc - (T + 2 * F) // 2, m_h[i, j], m_s[i, j], m_t[i, j], m_f[i, j]))   # the 700 m window's corner
    cstat = np.array([c[2:] for c in cand], np.float32)
    cand = np.array([c[:2] for c in cand], np.int64)
    log('donor windows: %d (%.0f..%.0f m, slope to %.0f deg)' % (len(cand), cstat[:, 0].min(), cstat[:, 0].max(), cstat[:, 1].max()))
    # -- every tile of the box that holds lake or beach: a donor, a turn, a mirror
    nti, ntj = (R1 - R0) // T, (C1 - C0) // T
    rng = np.random.default_rng(2026_10_30)
    pick = np.full((nti, ntj), -1, np.int64)
    pick2 = np.full((nti, ntj), -1, np.int64)
    rot = rng.integers(0, 4, (nti, ntj))
    flip = rng.integers(0, 2, (nti, ntj))
    need = (lake | beach)
    # EACH TILE'S DONOR FROM GROUND LIKE ITS OWN: the nearest 20 in height (/80 m) and steepness (/3 deg), one at random
    by, bx = np.gradient(base, G)
    bslope = np.degrees(np.arctan(np.hypot(bx, by)))
    for i in range(nti):
        for j in range(ntj):
            blk = (slice(i * T // G, (i + 1) * T // G), slice(j * T // G, (j + 1) * T // G))
            lm = lake[blk]
            th = base[blk][lm].mean() if lm.any() else base[blk].mean()
            ts = bslope[blk][lm].mean() if lm.any() else bslope[blk].mean()
            dd = np.abs(cstat[:, 0] - th) / 80.0 + np.abs(cstat[:, 1] - ts) / 3.0
            best = np.argpartition(dd, 20)[:20]
            pick[i, j] = best[rng.integers(0, 20)]
            # ...AND A DENSE ONE FOR ITS GAPS (user 10-30: "I need you to fill out these patches a bit more" -- the
            # donors' own meadows and clearings stood open): >= DENSE crowns/ha of forest, the nearest 20 in height
            if th < 2650 and cstat[pick[i, j], 2] < 250:   # (only where its first donor is patchy)
                dd2 = np.where((cstat[:, 2] >= DENSE) & (cstat[:, 3] >= 0.8), dd, np.inf)
                best2 = np.argpartition(dd2, 20)[:20]
                best2 = best2[np.isfinite(dd2[best2])]
                if len(best2):
                    pick2[i, j] = best2[rng.integers(0, len(best2))]
    used = np.zeros((nti, ntj), bool)
    for i in range(nti):
        for j in range(ntj):
            used[i, j] = need[i * T // G:(i + 1) * T // G, j * T // G:(j + 1) * T // G].any()
    log('tiles: %d of %d hold lake or beach' % (used.sum(), used.size))
    np.savez_compressed(WORK + '/plan.npz', lake=lake, beach=beach, din=din.astype(np.float32), base=base, cand=cand,
                        pick=pick, pick2=pick2, rot=rot, flip=flip, used=used, L10=L10.astype(np.float32))
    log('dense gap donors: %d of %d tiles' % ((pick2[used] >= 0).sum(), used.sum()))
    # preview: the floor + the old shore
    try:
        from PIL import Image
        v = np.where(lake, base, d10)
        gy2, gx2 = np.gradient(v, G)
        sh = np.clip(0.55 + 0.45 * (-gx2 * 0.7 - gy2 * 0.7) / np.sqrt(1 + gx2 ** 2 + gy2 ** 2), 0, 1)   # sun from the NW
        tint = np.clip((v - 1880) / 1400.0, 0, 1)
        im = (np.dstack([0.45 + 0.55 * tint, 0.6 + 0.4 * tint, 0.4 + 0.6 * tint]) * sh[..., None] * 255).astype(np.uint8)
        edge = ndimage.binary_dilation(lake, iterations=2) & ~lake
        im[edge] = (40, 90, 200)
        Image.fromarray(im[::2, ::2]).save(WORK + '/plan_preview.png')
    except Exception as e:
        log('no preview: %s' % e)
    log('plan written')


# -- the transforms: an N-square patch turned k quarter turns (np.rot90) and mirrored (np.fliplr) -------------------------
def tf_arr(a, k, fl):
    a = np.rot90(a, k)
    return np.fliplr(a) if fl else a


def tf_pts(r, c, n, k, fl):
    """continuous (row, col) in an n-square patch, as tf_arr moves its cells"""
    for _ in range(k):
        r, c = n - c, r
    if fl:
        c = n - c
    return r, c


def inv_pts(r, c, n, k, fl):
    if fl:
        c = n - c
    for _ in range(k):
        r, c = c, n - r
    return r, c


def write():
    P = np.load(WORK + '/plan.npz')
    lake, beach, din, base, cand, pick, rot, flip, used, L10 = (P[k] for k in
        ('lake', 'beach', 'din', 'base', 'cand', 'pick', 'rot', 'flip', 'used', 'L10'))
    pick2 = P['pick2'] if 'pick2' in P else np.full(pick.shape, -1, np.int64)
    dem, cov = dem_mm(), cov_mm()
    nti, ntj = pick.shape
    # --records-only (10-30): the trees, shrubs and stones again, the ground as it is (a gap rule changed)
    if '--records-only' not in sys.argv:
        # 1. THE FILES: copies of the installed ones, then the box patched in place
        for ext in ('.vbdem', '.vbcov'):
            if not os.path.exists(DST + ext) or os.path.getsize(DST + ext) != os.path.getsize(SRC + ext):
                log('copying %s' % ext)
                with open(SRC + ext, 'rb') as fi, open(DST + ext + '.part', 'wb') as fo:
                    while True:
                        b = fi.read(64 << 20)
                        if not b:
                            break
                        fo.write(b)
                        time.sleep(0.15)   # (gently: the user's game reads the same disk)
                os.replace(DST + ext + '.part', DST + ext)
        odem, ocov = dem_mm(DST, 'r+'), cov_mm(DST, 'r+')
        # 2. THE GROUND, a row of tiles at a time
        win = T + 2 * F
        fw = np.ones(win, np.float32)
        ramp = 0.5 - 0.5 * np.cos(np.linspace(0, np.pi, 2 * F))
        fw[:2 * F] = ramp
        fw[-2 * F:] = ramp[::-1]
        feather = np.outer(fw, fw)

        def relief(i, j):
            """tile (i, j)'s donor relief over its 700 m window, turned"""
            dr, dc = cand[pick[i, j]]
            a = np.asarray(dem[dr:dr + win, dc:dc + win], np.float32)
            rr = (np.arange(dr, dr + win) - DR0) / G
            cc = (np.arange(dc, dc + win) - DC0) / G
            # (only the ground's own fine detail now -- its boulders, steps and hummocks under ~30 m: the mountains are the
            #  floor's, so the donor's own hills would fight them)
            lo = ndimage.gaussian_filter(a, DETAIL_M / 2.0)
            return tf_arr(a - lo, rot[i, j], flip[i, j])

        def central(arr2d_fn, i, j):
            dr, dc = cand[pick[i, j]]
            return tf_arr(arr2d_fn(dr + F, dc + F), rot[i, j], flip[i, j])

        BW = C1 - C0
        near10 = ndimage.binary_dilation(lake, iterations=3)
        for i in range(nti):
            if not used[max(0, i - 1):i + 2].any():
                continue
            rows = slice(R0 + i * T, R0 + (i + 1) * T)
            acc = np.zeros((T, BW), np.float32)
            wsum = np.zeros((T, BW), np.float32)
            for ii in (i - 1, i, i + 1):
                if ii < 0 or ii >= nti:
                    continue
                for j in range(ntj):
                    if not used[max(0, ii - 1):ii + 2, max(0, j - 1):j + 2].any():
                        continue
                    rel = relief(ii, j)
                    top = R0 + ii * T - F                 # the window's first sample row
                    a0, a1 = max(top, rows.start), min(top + win, rows.stop)
                    if a1 <= a0:
                        continue
                    left = C0 + j * T - F
                    b0, b1 = max(left, C0), min(left + win, C1)
                    acc[a0 - rows.start:a1 - rows.start, b0 - C0:b1 - C0] += (rel * feather)[a0 - top:a1 - top, b0 - left:b1 - left]
                    wsum[a0 - rows.start:a1 - rows.start, b0 - C0:b1 - C0] += feather[a0 - top:a1 - top, b0 - left:b1 - left]
            rel = np.where(wsum > 0, acc / np.maximum(wsum, 1e-6), 0.0)
            # the band's lake and beach at 1 m (Tahoe's water inside the 10 m lake, grown 30 m)
            old = np.asarray(dem[rows, C0:C1])
            k0 = np.asarray(cov[0, rows, C0:C1])
            k1 = np.asarray(cov[1, rows, C0:C1])
            gr = (np.arange(rows.start, rows.stop) - R0) / G
            gc = (np.arange(C0, C1) - C0) / G
            gi = np.clip(gr.astype(int), 0, lake.shape[0] - 1)
            gj = np.clip(gc.astype(int), 0, lake.shape[1] - 1)
            near = near10[gi][:, gj]
            wat = ((k0 >> 4) == 5) & (np.abs(old - LEVEL) < 0.05) & near
            bch = beach[gi][:, gj] & ((k0 >> 4) == 9)
            if not (wat.any() or bch.any()):
                continue
            b1m = ndimage.map_coordinates(base, np.meshgrid(gr, gc, indexing='ij'), order=3, mode='nearest')
            d1m = ndimage.map_coordinates(din, np.meshgrid(gr, gc, indexing='ij'), order=1, mode='nearest')
            rp = np.clip(d1m / RAMP_M, 0, 1)
            rp = rp * rp * (3 - 2 * rp)
            h = np.maximum(b1m + rp * rel, FLOOR).astype(np.float32)
            new = np.where(wat, h, old)
            # cover: each tile's donor, hard edges
            n0, n1 = k0.copy(), k1.copy()
            for j in range(ntj):
                cs = slice(j * T, (j + 1) * T)
                m = wat[:, cs] | bch[:, cs]
                if not m.any():
                    continue
                dr, dc = cand[pick[i, j]]
                p0 = tf_arr(np.asarray(cov[0, dr + F:dr + F + T, dc + F:dc + F + T]), rot[i, j], flip[i, j])
                p1 = tf_arr(np.asarray(cov[1, dr + F:dr + F + T, dc + F:dc + F + T]), rot[i, j], flip[i, j])
                n0[:, cs][m] = p0[m]
                n1[:, cs][m] = p1[m]
            odem[rows, C0:C1] = new
            ocov[0, rows, C0:C1] = n0
            ocov[1, rows, C0:C1] = n1
            log('  tile row %d/%d: %d lake m2 made land, %d beach m2 grown over' % (i + 1, nti, wat.sum(), bch.sum()))
        odem.flush(); ocov.flush()
        del odem, ocov
        # 3. THE SPECIES: every 30 m cell in the lake or beach takes its donor's
        hdr, evt, ex0, ez0, ecell = evt_read()
        nevt = evt.copy()
        ys, xs = np.mgrid[0:evt.shape[0], 0:evt.shape[1]]
        sr = ez0 + (ys + 0.5) * ecell + OFF    # the cell middle in samples
        sc = ex0 + (xs + 0.5) * ecell + OFF
        li = ((sr - R0) // G).astype(int); lj = ((sc - C0) // G).astype(int)
        inbox = (li >= 0) & (li < lake.shape[0]) & (lj >= 0) & (lj < lake.shape[1])
        li, lj = np.clip(li, 0, lake.shape[0] - 1), np.clip(lj, 0, lake.shape[1] - 1)
        sel = inbox & (lake[li, lj] | beach[li, lj])
        ti = ((sr - R0) // T).astype(int); tj = ((sc - C0) // T).astype(int)
        for y, x in zip(*np.nonzero(sel)):
            i, j = ti[y, x], tj[y, x]
            if not (0 <= i < nti and 0 <= j < ntj):
                continue
            u, v = inv_pts(sr[y, x] - (R0 + i * T), sc[y, x] - (C0 + j * T), T, rot[i, j], flip[i, j])
            dr, dc = cand[pick[i, j]]
            wr, wc = dr + F + u - OFF, dc + F + v - OFF   # donor world z, x
            ey, exx = int((wr - ez0) / ecell), int((wc - ex0) / ecell)
            if 0 <= ey < evt.shape[0] and 0 <= exx < evt.shape[1]:
                nevt[y, x] = evt[ey, exx]
        with open(DST + '.vbevt', 'wb') as f:
            f.write(hdr + nevt.astype('<i2').tobytes())
        log('species: %d cells of 30 m from their donors' % int(sel.sum()))
    # 4. THE PLANTS AND STONES: each tile's donor's records, turned, where the tile is lake or beach (10 m)
    region = lake | beach
    donors = np.unique(np.concatenate([pick[used], pick2[used & (pick2 >= 0)]]))
    dcell = {}
    for t in donors:
        dr, dc = cand[t]
        dcell[t] = (dr + F, dc + F)
    nfill = [0]
    want = np.zeros((W // 100, W // 100), bool)
    for (r, c) in dcell.values():
        want[r // 100:(r + T) // 100 + 1, c // 100:(c + T) // 100 + 1] = True

    def carry(path, stride, world, yawcol=None, gap=None):
        nfill[0] = 0
        hdr, n = recs_read(path)
        mm = np.memmap(path, np.float32, 'r', 12, (n, stride))
        keep = []
        for a in range(0, n, 4000000):
            ch = np.asarray(mm[a:a + 4000000])
            x = ch[:, 0] + (OFF if world else 0.0); z = ch[:, 1] + (OFF if world else 0.0)
            k = want[np.clip((z // 100).astype(int), 0, W // 100 - 1), np.clip((x // 100).astype(int), 0, W // 100 - 1)]
            keep.append(ch[k])
        pool = np.concatenate(keep)
        px = pool[:, 0] + (OFF if world else 0.0); pz = pool[:, 1] + (OFF if world else 0.0)
        # by 100 m cell, so a donor's 500 m is six row-runs of a sorted array
        key = (pz // 100).astype(np.int64) * (W // 100) + (px // 100).astype(np.int64)
        order = np.argsort(key, kind='stable')
        pool, px, pz, key = pool[order], px[order], pz[order], key[order]

        def of(r0, c0):
            idx = []
            for cr in range(int(r0 // 100), int((r0 + T - 1) // 100) + 1):
                lo = np.searchsorted(key, cr * (W // 100) + int(c0 // 100), 'left')
                hi = np.searchsorted(key, cr * (W // 100) + int((c0 + T - 1) // 100), 'right')
                idx.append(np.arange(lo, hi))
            idx = np.concatenate(idx)
            return idx[(pz[idx] >= r0) & (pz[idx] < r0 + T) & (px[idx] >= c0) & (px[idx] < c0 + T)]

        out = []
        for i in range(nti):
            for j in range(ntj):
                if not used[i, j]:
                    continue
                r0, c0 = dcell[pick[i, j]]
                m = of(r0, c0)
                if not len(m):
                    continue
                rr, cc = tf_pts(pz[m] - r0, px[m] - c0, T, rot[i, j], flip[i, j])
                tz, tx = R0 + i * T + rr, C0 + j * T + cc
                ok = region[np.clip(((tz - R0) // G).astype(int), 0, region.shape[0] - 1),
                            np.clip(((tx - C0) // G).astype(int), 0, region.shape[1] - 1)]
                rec = pool[m][ok].copy()
                rec[:, 0] = tx[ok] - (OFF if world else 0.0)
                rec[:, 1] = tz[ok] - (OFF if world else 0.0)
                if yawcol is not None:
                    yw = rec[:, yawcol] + rot[i, j] * (np.pi / 2)
                    rec[:, yawcol] = -yw if flip[i, j] else yw
                out.append(rec)
                if gap and pick2[i, j] >= 0:
                    r2, c2 = dcell[pick2[i, j]]
                    m2 = of(r2, c2)
                    if not len(m2):
                        continue
                    k2, f2 = (rot[i, j] + 1) % 4, 1 - flip[i, j]
                    rr2, cc2 = tf_pts(pz[m2] - r2, px[m2] - c2, T, k2, f2)
                    tz2, tx2 = R0 + i * T + rr2, C0 + j * T + cc2
                    ok2 = region[np.clip(((tz2 - R0) // G).astype(int), 0, region.shape[0] - 1),
                                 np.clip(((tx2 - C0) // G).astype(int), 0, region.shape[1] - 1)]
                    if len(rec):
                        dd_, _ = cKDTree(np.c_[rec[:, 0], rec[:, 1]]).query(np.c_[tx2 - (OFF if world else 0.0), tz2 - (OFF if world else 0.0)])
                        ok2 &= dd_ > gap
                    rec2 = pool[m2][ok2].copy()
                    rec2[:, 0] = tx2[ok2] - (OFF if world else 0.0)
                    rec2[:, 1] = tz2[ok2] - (OFF if world else 0.0)
                    out.append(rec2)
                    nfill[0] += len(rec2)
        add = np.concatenate(out) if out else np.zeros((0, stride), np.float32)
        return hdr, n, add.astype(np.float32)

    for ext, stride, world, yc in (('.vbtrees', 4, False, None), ('.vbshrubs', 4, False, None), ('.vbboulders', 8, True, 4)):
        hdr, n, add = carry(SRC + ext, stride, world, yc, GAP_M.get(ext))
        with open(SRC + ext, 'rb') as fi, open(DST + ext + '.part', 'wb') as fo:
            fo.write(hdr + struct.pack('<i', n + len(add)))
            fi.seek(12)
            while True:
                b = fi.read(64 << 20)
                if not b:
                    break
                fo.write(b)
            fo.write(add.tobytes())
        os.replace(DST + ext + '.part', DST + ext)
        log('%s: %d carried in (%d -> %d; %d of them into the gaps)' % (ext, len(add), n, n + len(add), nfill[0]))
    # 5. THE REST AS THEY ARE: hard links
    # (NOT the lake's survey on a filled lake -- 10-31: its "surface" read off the new ground dyed a pond with Tahoe's
    #  depths, a straight seam; --bed links it anyway. The place file goes with the rest: its sea, canyon, desert 0)
    for ext in ('.vboutcrops', '.vbcavesites', '.vbplace') + (('.vbbed', '.vbbed.coarse') if '--bed' in sys.argv else ()):
        if os.path.exists(SRC + ext) and not os.path.exists(DST + ext):
            os.link(SRC + ext, DST + ext)
    if '--records-only' not in sys.argv:
        dewater()
        seams()
    log('written; next: tools/vbtiles.exe %s.vbdem %s.vbcov %s.vbtile' % (DST, DST, DST))


def seams():
    """NO WALL AT THE OLD SHORE (user 10-30: "finding walls at the seems of the new generated map ... fix this"): the
    lake's real banks stand up to a few metres over its hydro-flattened 1897.89, and with the water gone they were
    stone walls over the new floor. Every new cell within SEAM_M of the real land is held within SEAM_SLOPE of the
    nearest real cell's height -- a ramp up (or down) to the bank, never a step. A band at a time, with room."""
    P = np.load(WORK + '/plan.npz')
    lake = P['lake']
    dem, cov = dem_mm(), cov_mm()
    odem = dem_mm(DST, 'r+')
    pad = int(SEAM_M) + 2
    tn = np.tan(np.radians(SEAM_SLOPE))
    near10 = ndimage.binary_dilation(lake, iterations=3)
    moved = 0
    for r0 in range(R0, R1, 1000):
        a0, a1 = max(0, r0 - pad), min(W, min(r0 + 1000, R1) + pad)
        old = np.asarray(dem[a0:a1, C0 - pad:C1 + pad])
        k0 = np.asarray(cov[0, a0:a1, C0 - pad:C1 + pad])
        gi = np.clip((np.arange(a0, a1) - R0) // G, 0, lake.shape[0] - 1)
        gj = np.clip((np.arange(C0 - pad, C1 + pad) - C0) // G, 0, lake.shape[1] - 1)
        wat = ((k0 >> 4) == 5) & (np.abs(old - LEVEL) < 0.05) & near10[gi][:, gj]
        if not wat.any():
            continue
        d, (ir, ic) = ndimage.distance_transform_edt(wat, return_indices=True)
        land = old[ir, ic]                       # the nearest real cell's height
        cur = np.asarray(odem[a0:a1, C0 - pad:C1 + pad])
        lim = tn * d
        new = np.where(wat & (d <= SEAM_M), np.clip(cur, land - lim, land + lim), cur)
        b0, b1 = r0 - a0, r0 - a0 + (min(r0 + 1000, R1) - r0)
        odem[r0:min(r0 + 1000, R1), C0:C1] = new[b0:b1, pad:-pad]
        moved += int((np.abs(new - cur) > 0.05)[b0:b1, pad:-pad].sum())
    odem.flush()
    log('seams: %d m2 of new ground eased to the old banks' % moved)


def dewater():
    """NO DONOR'S POND ON A MOUNTAINSIDE (10-30: a marsh's water cover, carried onto a slope, drew a turquoise sheet):
    every water cell (class 5) over the old lake takes the nearest dry cell's two cover bytes, a band at a time"""
    P = np.load(WORK + '/plan.npz')
    lake = P['lake']
    ocov = cov_mm(DST, 'r+')
    n = 0
    for r0 in range(R0, R1, 1000):
        rows = slice(r0, min(r0 + 1000, R1))
        k0 = np.asarray(ocov[0, rows, C0:C1]); k1 = np.asarray(ocov[1, rows, C0:C1])
        gi = np.clip((np.arange(rows.start, rows.stop) - R0) // G, 0, lake.shape[0] - 1)
        gj = np.clip((np.arange(C0, C1) - C0) // G, 0, lake.shape[1] - 1)
        wet = ((k0 >> 4) == 5) & lake[gi][:, gj]
        if not wet.any():
            continue
        _, (ir, ic) = ndimage.distance_transform_edt((k0 >> 4) == 5, return_indices=True)
        ocov[0, rows, C0:C1] = np.where(wet, k0[ir, ic], k0)
        ocov[1, rows, C0:C1] = np.where(wet, k1[ir, ic], k1)
        n += int(wet.sum())
    ocov.flush()
    log('dewater: %d m2 of carried water cover made dry ground' % n)


if __name__ == '__main__':
    {'plan': plan, 'write': write, 'dewater': dewater, 'seams': seams}[sys.argv[1] if len(sys.argv) > 1 else 'plan']()
