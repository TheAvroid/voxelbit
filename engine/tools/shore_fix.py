"""shore_fix -- THE SHORES FIXED IN THE MAP ITSELF, ONCE, so every part of the game reads the same ground.

(user 2026-11-30, after a night of runtime shore rules that each fixed one spot and broke another -- walls in the banks,
black sand, divots, water at two levels: "why is this so hard to do?" -> "yes" to fixing the data offline, the 1 km lake cut
first.) The game drew the ground, walked it, shadowed it and drew it far off from the same .vbdem through four separate
rule sets; any disagreement of a voxel was a wall. Here the .vbdem's own heights are made consistent:

  1. THE WATER, ONE LEVEL A LAKE. Water cells (cover class 5) within JOIN_M of each other are one body. A lake (a flat
     holding FLAT_SHARE of it) takes its commonest lidar height on all its water; a river keeps its fall, smoothed. Nothing
     is lowered under its banks -- the land is brought to the water (2, 3).
  2. THE BANKS OVER IT, EASED DOWN. Land within RAMP_SAND_M (beach, class 9) or RAMP_OTHER_M (anything else) of a body
     comes down to a voxel over its level at the water's edge and rises smoothly back to the lidar by that distance. A
     bank more than CLIFF_M over the water is a cliff and keeps its face (blended out over CLIFF_BLEND_M, no seam).
  3. THE LAND UNDER IT, FILLED. Land lower than a body's level beside it is raised flat to a voxel over it out to FILL_M
     and eases back down to the lidar by FILL_FAR_M -- the swale behind a beach, the canyon past a perched lake.
  4. THE SHORE SMOOTHED. Within SMOOTH_M of water the land is blended toward a Gaussian of itself (SMOOTH_SIGMA_M), so the
     sand's 10 cm steps fall in even curves, not the lidar's bumps.

Trees, shrubs and boulders stand on the ground the game reads from the .vbdem, so they move with it -- nothing floats.
The game re-bakes the .vbtile when the .vbdem is newer. The original is kept beside it (<name>.vbdem.orig-<date>) and
only ever written once.

    py -3.13 engine/tools/shore_fix.py <map>.vbdem [--flow] [--report]
    (--flow: the water follows the land -- no level forced on anything off the lidar's own flats)
"""
import os
import shutil
import struct
import sys

import numpy as np
FLOW = False
from scipy import ndimage

DEMH = struct.Struct('<8s2i6d2f8i')
COVH = struct.Struct('<8s2i6di30s28i')
WATER, BEACH = 5, 9
JOIN_M = 2.0
BANK_UNDER_M = 0.10
VOX = 0.10
RAMP_SAND_M, RAMP_OTHER_M = 8.0, 6.0
CLIFF_M, CLIFF_BLEND_M = 4.0, 2.0
FILL_M, FILL_FAR_M = 16.0, 40.0
SMOOTH_M, SMOOTH_SIGMA_M = 12.0, 1.5


def smooth01(t):
    t = np.clip(t, 0.0, 1.0)
    return t * t * (3.0 - 2.0 * t)


def main():
    if len(sys.argv) < 2:
        raise SystemExit(__doc__)
    path = sys.argv[1]
    report = '--report' in sys.argv
    global FLOW
    FLOW = '--flow' in sys.argv
    src = path + '.orig-2026-11-30'
    if os.path.exists(src):   # (always from the original -- a second run never builds on the first)
        print('  from the original:', src)
    else:
        src = path
    with open(path, 'rb') as f:
        hdr = f.read(DEMH.size)
    h = DEMH.unpack(hdr)
    W, H = h[1], h[2]
    dem0 = np.fromfile(src, dtype='<f4', offset=DEMH.size, count=W * H).reshape(H, W).astype(np.float64)
    cpath = path[:-len('.vbdem')] + '.vbcov'
    raw = np.fromfile(cpath, dtype=np.uint8, offset=COVH.size)
    P = raw.size // (W * H)
    cls = (raw.reshape(P, H, W)[0] >> 4)
    water = cls == WATER
    print(f'{os.path.basename(path)}: {W} x {H}, {water.mean() * 100:.1f}% water')

    # 1. the bodies, joined within JOIN_M; each one level
    r = int(round(JOIN_M))
    yy, xx = np.mgrid[-r:r + 1, -r:r + 1]
    disk = (xx * xx + yy * yy) <= r * r
    lab, n = ndimage.label(ndimage.binary_dilation(water, structure=disk))
    lab = np.where(water, lab, 0)
    # every cell's nearest water cell (and its distance, metres -- 1 m cells)
    dist_w, (wy, wx) = ndimage.distance_transform_edt(~water, return_indices=True)
    # the water cells sorted by body, for each body's own heights
    wl = lab[water]
    wh = dem0[water]
    order = np.argsort(wl, kind='stable')
    wl, wh = wl[order], wh[order]
    bounds = np.searchsorted(wl, np.arange(n + 2))
    # each body's level: a LAKE (most of its water one flat -- FLAT_SHARE of it at its commonest level) keeps that level on
    # all its water within FLAT_UNDER_M .. FLAT_OVER_M of it; a RIVER keeps its fall. Then the whole water's surface is
    # smoothed (normalised Gaussian over the water alone, RIVER_SIGMA_M) -- a lake's flat stays flat, a river's steps
    # become a smooth fall. No body is lowered under its banks: the land comes to the water instead (2 and 3 below)
    FLAT_SHARE, FLAT_UNDER_M, FLAT_OVER_M, RIVER_SIGMA_M = 0.05, 1.5, 3.0, 4.0
    if FLOW:
        RIVER_SIGMA_M = 6.0   # (a wider fall between a river's steps)
    surf = dem0.copy()
    flatcell = np.zeros_like(water)   # (the cells a lake's flat holds -- exactly its level after the smoothing)
    flat = 0
    for k in range(1, n + 1):
        a, b = bounds[k], bounds[k + 1]
        if b <= a:
            continue
        hv = np.round(wh[a:b] / VOX).astype(np.int64)
        vals, cnt = np.unique(hv, return_counts=True)
        if cnt.max() < FLAT_SHARE * (b - a):
            continue
        L = float(vals[np.argmax(cnt)]) * VOX
        m = (lab == k)
        # (--flow: water follows the land -- user 2026-11-30, "make the water flow" / "make the transition from water in
        #  different layers smooth": only the lidar's own flat (its cells within a voxel of the level) is held exactly;
        #  nothing over or under it is forced to it, the smoothing below joins them)
        if FLOW:
            near = m & (np.abs(dem0 - L) < 1.51)   # (a lake: its lidar, hydro-flattened in pieces, wobbles up to 1.5 m round its flat -- not a fall)
        else:
            near = m & (dem0 >= L - FLAT_UNDER_M) & (dem0 <= L + FLAT_OVER_M)
        surf[near] = L
        flatcell |= near
        flat += 1
    wf = water.astype(np.float64)
    num = ndimage.gaussian_filter(np.where(water, surf, 0.0), RIVER_SIGMA_M)
    den = ndimage.gaussian_filter(wf, RIVER_SIGMA_M)
    smooth = np.where(den > 1e-6, num / np.maximum(den, 1e-6), surf)
    # (a lake's flat cells stay exactly flat; the smoothing only where the water is not one flat)
    lvl = np.where(water, smooth, np.nan)
    lvl[flatcell] = surf[flatcell]
    print(f'  {n} bodies of water (joined within {JOIN_M:.0f} m), {flat} of them lakes (one flat level), the rest rivers (smoothed)')

    dem = dem0.copy()
    dem[water] = lvl[water]

    # 2 + 3. the land by the water: eased down to it, or filled up to it
    Lnear = lvl[wy, wx]                       # the nearest water cell's level, for every cell
    land = ~water
    target = Lnear + VOX                      # a voxel over the water at its edge
    d = dist_w                                # metres to the nearest water cell (1 m cells)
    over = dem0 - target
    beach = cls == BEACH
    R = np.where(beach, RAMP_SAND_M, RAMP_OTHER_M)
    cliff = 1.0 - smooth01((over - CLIFF_M) / CLIFF_BLEND_M)     # 1 under CLIFF_M, 0 past it
    eased = target + over * smooth01(d / R)
    down = land & (over > 0) & (d < R)
    dem[down] = (dem0 + (eased - dem0) * cliff)[down]
    filled = target + over * smooth01((d - FILL_M) / (FILL_FAR_M - FILL_M))
    up = land & (over < 0) & (d < FILL_FAR_M)
    dem[up] = filled[up]

    # 4. the shore smoothed
    band = land & (d < SMOOTH_M)
    sm = ndimage.gaussian_filter(np.where(water, target, dem), SMOOTH_SIGMA_M)
    wgt = 1.0 - smooth01(d / SMOOTH_M)
    dem[band] = (dem + (sm - dem) * wgt)[band]
    # (never under the water beside it within a metre and a half)
    edge = land & (d <= 1.5)
    dem[edge] = np.maximum(dem[edge], target[edge])

    ch = np.abs(dem - dem0)
    print(f'  land changed: {np.count_nonzero(ch[land] > 0.05)} cells over 5 cm, the most {ch[land].max():.2f} m; '
          f'water cells re-levelled: {np.count_nonzero(ch[water] > 0.05)}')
    if report:
        return
    bak = path + '.orig-2026-11-30'
    if not os.path.exists(bak):
        shutil.copy2(path, bak)
        print('  original kept:', bak)
    with open(path, 'r+b') as f:
        f.seek(DEMH.size)
        f.write(dem.astype('<f4').tobytes())
        # (the header's min / max, as bakecrop writes them)
        hh = list(h)
        f.seek(0)
        hh_min_idx, hh_max_idx = 9, 10   # the two floats after the six doubles
        hh[hh_min_idx], hh[hh_max_idx] = float(dem.min()), float(dem.max())
        f.write(DEMH.pack(*hh))
    print('  written', path)


main()
