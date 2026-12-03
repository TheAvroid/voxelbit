# smoothshore -- a map's shores reshaped in its .vbdem / .vbcov (water.bat's lake1, user 2026-11-30):
#
#  1. THE ISLANDS GROWN ("can you add more landmass to these rasied spots in the water"): every island (land wholly in the
#     water, under ISLAND_MAX_M2) spreads ISLAND_GROW_M over the shallow shelf round it, its outline rounded (a Gaussian of the
#     grown mask, ISLAND_SIGMA_M). Its ground rises from a voxel and a half over the water at the new edge, DOME_SLOPE a metre
#     inwards, at most DOME_MAX_M over the water; what stood higher keeps its height. The new ground is sand.
#  2. THE SHORES SMOOTHED ("smooth out the sand bank wave pattern. make it look like that pattern in the under water sand
#     bed"): the cover's lake edge is a staircase of 5-10 m runs. water' = Gaussian(water, SIGMA) > 0.5 near the shores, with
#     narrow water (what an opening of OPEN_R removes -- creeks) kept as is and every island of step 1 kept whole (the
#     first take of this smoothing washed 49 small islands away).
#  Cells that change take their nearest unchanged neighbour of the new kind: height and cover byte, every plane.
#  Always run from the originals: <file>.before-shore-<date> (made the first time from the files as they were).
#    py -3.13 smoothshore.py <map>.vbdem [--report]
import os, shutil, struct, sys
import numpy as np
from scipy import ndimage

SIGMA, OPEN_R = 5.0, 4
ISLAND_MAX_M2, ISLAND_GROW_M, ISLAND_SIGMA_M = 500, 8, 3.0
DOME_SLOPE, DOME_MAX_M, DOME_EDGE_M = 0.25, 1.2, 0.15
TAG = '.before-shore-2026-11-30'

path = sys.argv[1]
report = '--report' in sys.argv
cpath = path[:-6] + '.vbcov'
for pth in (path, cpath):
    if not os.path.exists(pth + TAG): shutil.copy2(pth, pth + TAG); print('  kept', pth + TAG)
DEMH = struct.Struct('<8s2i6d2f8i'); COVH = struct.Struct('<8s2i6di30s28i')
with open(path, 'rb') as f: hdr = f.read(DEMH.size)
h = DEMH.unpack(hdr); W, H = h[1], h[2]
with open(path + TAG, 'rb') as f0: h0min = float(DEMH.unpack(f0.read(DEMH.size))[9])   # (the original's lowest ground)
dem = np.fromfile(path + TAG, '<f4', offset=DEMH.size, count=W * H).reshape(H, W).astype(np.float64)
raw = np.fromfile(cpath + TAG, np.uint8, offset=COVH.size); P = raw.size // (W * H)
cov = raw.reshape(P, H, W).copy()
water = (cov[0] >> 4) == 5

# 0. THE PUDDLES FILLED (user 2026-11-30: "the small body of water is glitched out in the terrain. try to remove small puddles
#    of water from the map"): every water under PUDDLE_MAX_M2 -- 417 of lake1's 424, most of them 1-20 m2 of lidar noise,
#    perched in the sand with walls under them -- is land: its height a smooth surface across its banks (Laplace), its
#    cover the nearest land's
PUDDLE_MAX_M2 = 1000
def fill_puddles(dem, cov, water, what):
    wl, wn = ndimage.label(water)
    wsz = np.bincount(wl.ravel())
    puddle = np.zeros(wn + 1, bool)
    puddle[1:] = wsz[1:] < PUDDLE_MAX_M2
    pm = puddle[wl] & water
    for sl in ndimage.find_objects(np.where(pm, wl, 0)):
        if sl is None: continue
        y0, y1 = max(sl[0].start - 3, 0), min(sl[0].stop + 3, H)
        x0, x1 = max(sl[1].start - 3, 0), min(sl[1].stop + 3, W)
        sub, mm = dem[y0:y1, x0:x1].copy(), pm[y0:y1, x0:x1]
        bank = ndimage.binary_dilation(mm, iterations=1) & ~mm
        if not bank.any(): continue
        sub[mm] = sub[bank].mean()
        for _ in range(int(4 * max(sub.shape)) + 20):
            av = 0.25 * (np.roll(sub, 1, 0) + np.roll(sub, -1, 0) + np.roll(sub, 1, 1) + np.roll(sub, -1, 1))
            sub[mm] = av[mm]
        dem[y0:y1, x0:x1] = sub
    _, (ly, lx) = ndimage.distance_transform_edt(water, return_indices=True)   # (nearest land)
    for pl in range(P):
        cov[pl][pm] = cov[pl][ly[pm], lx[pm]]
    print(f'  {what}: {int(puddle.sum())} puddles filled ({int(pm.sum())} cells)')
    return water & ~pm
# 0a. THE EXPOSED BED IS LAND (user 2026-11-30, standing in lake3's lake: "Im in water but the water isnt rendering properly"):
#     the cover's water is the reservoir at full pool, the lidar was flown at low water -- flat (hydro-flattened) pools at
#     a dozen levels (11..30 m) with the bare, sloping bed between them, all of it "water". Drawn at its own height (rivers
#     follow land) that bed was a sheet of water with no depth draped over the sand. WATER MUST HAVE DEPTH: a water cell
#     more than DRY_TOL_M over the nearest flat pool (within DRY_POOL_M), or -- with no pool near, a river -- more than
#     DRY_RIVER_TOL_M over the lowest water within DRY_RIVER_R_M, is land: sand, its own lidar
DRY_TOL_M, DRY_POOL_M, DRY_RIVER_TOL_M, DRY_RIVER_R_M = 0.3, 60.0, 0.4, 15
_rng = ndimage.maximum_filter(dem, size=5) - ndimage.minimum_filter(dem, size=5)
_flat = water & (_rng < 0.02)
_fl, _fn = ndimage.label(_flat)
_big = np.zeros(_fn + 1, bool); _big[1:] = np.bincount(_fl.ravel(), minlength=_fn + 1)[1:] >= 400
_flat &= _big[_fl]
_fd, (_fy, _fx) = ndimage.distance_transform_edt(~_flat, return_indices=True)
_yy, _xx = np.mgrid[-DRY_RIVER_R_M:DRY_RIVER_R_M + 1, -DRY_RIVER_R_M:DRY_RIVER_R_M + 1]
_lo = ndimage.minimum_filter(np.where(water, dem, 1.0e9), footprint=(_xx * _xx + _yy * _yy <= DRY_RIVER_R_M ** 2))
bed = water & np.where(_fd < DRY_POOL_M, dem > dem[_fy, _fx] + DRY_TOL_M, dem > _lo + DRY_RIVER_TOL_M)
_, (_ly, _lx) = ndimage.distance_transform_edt(water, return_indices=True)   # (nearest land: its cover's other planes)
for pl in range(1, P):
    cov[pl][bed] = cov[pl][_ly[bed], _lx[bed]]
cov[0][bed] = (9 << 4) | (cov[0][_ly[bed], _lx[bed]] & 0x0F)
water &= ~bed
_pids = np.arange(_fn + 1)
_plev = np.zeros(_fn + 1); _plev[1:] = ndimage.median(dem, _fl, _pids[1:]) if _fn else 0.0
POOL_LEV = np.where(_fd < DRY_POOL_M, _plev[_fl[_fy, _fx]], np.nan)   # (each cell's nearest flat pool's level -- NaN past it)
print(f'  exposed bed: {int(bed.sum())} water cells over their pool made sand ({int(_flat.sum())} cells of flat pool)')
water = fill_puddles(dem, cov, water, 'puddles in the map')
# 1. the islands
land, n = ndimage.label(~water)
sz = ndimage.sum(np.ones_like(land), land, range(1, n + 1))
edge = set(np.unique(np.concatenate([land[0], land[-1], land[:, 0], land[:, -1]])).tolist())
small = np.zeros(n + 1, bool)
for k in range(1, n + 1):
    small[k] = k not in edge and sz[k - 1] < ISLAND_MAX_M2
isl = small[land] & ~water
# (grown further in some directions than others -- a smooth random field, ~6 m across, 0.5x..1.4x the reach: not circles)
rng = np.random.default_rng(20261130)
wob = ndimage.gaussian_filter(rng.random((H, W)), 6.0)
wob = (wob - wob.min()) / max(wob.max() - wob.min(), 1e-9)
grown = ndimage.distance_transform_edt(~isl) <= ISLAND_GROW_M * (0.5 + 0.9 * wob)
shape = (ndimage.gaussian_filter(grown.astype(np.float64), ISLAND_SIGMA_M) > 0.5) | isl
shape &= water | isl                                   # (into the water only)
newland = shape & water
inside = ndimage.distance_transform_edt(shape)         # metres in from the island's new edge
_, (wy, wx) = ndimage.distance_transform_edt(~water, return_indices=True)
# the level the game DRAWS that water at -- its body's low end (3rd percentile, as ClipGround's FineBodies), not the
# lidar beside it (user 2026-11-30: "theres a cylinder wall": on lake3 a river body falls 12 m and is drawn at its foot,
# so an island grown from the lidar there stood 7 m out of the water)
# (the water's own smoothed surface beside it -- user 2026-11-30, "Lakes flat, rivers follow land": a lake's lidar is
#  level and stays so; a river reach falls, and its islands stand a voxel over the water round them, not its foot)
def water_surface(mask):
    num = ndimage.gaussian_filter(np.where(mask, dem, 0.0), WATER_SIGMA_M)
    den = ndimage.gaussian_filter(mask.astype(np.float64), WATER_SIGMA_M)
    sm = np.where(den > 1e-6, num / np.maximum(den, 1e-6), dem)
    return sm   # (a per-pool flat level + sand bars between pools: tried 2026-11-30 and REVERTED -- "theres sand stripps everywhere")
WATER_SIGMA_M = 6.0
wsurf0 = water_surface(water)
lvl = wsurf0[wy, wx]                                   # each cell's nearest water's smoothed surface
dome = lvl + DOME_EDGE_M + np.minimum(DOME_SLOPE * inside, DOME_MAX_M)
dem[newland] = dome[newland]
dem[isl] = dome[isl]   # (the island's own lidar too -- its old rock tops stood up to 6 m over the drawn water: "rocky spikes")
_, (iy, ix) = ndimage.distance_transform_edt(~isl, return_indices=True)
for pl in range(P):
    cov[pl][newland] = cov[pl][iy[newland], ix[newland]]
cov[0][newland] = (9 << 4) | (cov[0][newland] & 0x0F)  # (sand)
print(f'{os.path.basename(path)}: {int(small.sum())} islands grown, {int(newland.sum())} cells of water made land')
water = (cov[0] >> 4) == 5

# 2. the shores
yy, xx = np.mgrid[-OPEN_R:OPEN_R + 1, -OPEN_R:OPEN_R + 1]
wide = ndimage.binary_opening(water, structure=(xx * xx + yy * yy <= OPEN_R * OPEN_R))
narrow = water & ~wide
sm = ndimage.gaussian_filter(wide.astype(np.float64), SIGMA) > 0.5
near = ndimage.binary_dilation(wide, iterations=int(3 * SIGMA)) & ndimage.binary_dilation(~wide, iterations=int(3 * SIGMA))
new = np.where(near, sm | narrow, water) & ~shape     # (no island washed away)
wet_new, dry_new = new & ~water, water & ~new
print(f'  shores: {int(wet_new.sum())} made water, {int(dry_new.sum())} made land (sigma {SIGMA} m)')
if report: sys.exit()
stay_w, stay_l = water & new, ~water & ~new
_, (wy, wx) = ndimage.distance_transform_edt(~stay_w, return_indices=True)
_, (ly, lx) = ndimage.distance_transform_edt(~stay_l, return_indices=True)
dem[wet_new] = dem[wy[wet_new], wx[wet_new]]
dem[dry_new] = np.maximum(dem[ly[dry_new], lx[dry_new]], dem[dry_new] + 0.1)
for pl in range(P):
    c = cov[pl]
    c[wet_new] = c[wy[wet_new], wx[wet_new]]
    c[dry_new] = c[ly[dry_new], lx[dry_new]]
land2, n2 = ndimage.label(~new)
new = fill_puddles(dem, cov, new, 'slivers the smoothing cut off')

# (NO WATER LEFT, NO BANKS -- 2026-12-02: on a square whose every pool was a puddle the steps above filled, the nearest-water
#  lookup below has nothing to find: distance_transform_edt hands back index -1, which wraps to the far edge, and the
#  "lips" raised a corner 170 m to that edge's height -- a pyramid in the map. Nothing to lay back: write and stop)
if not new.any():
    print('  no water left -- banks, sand and slopes untouched')
    with open(path, 'r+b') as f:
        f.seek(DEMH.size); f.write(dem.astype('<f4').tobytes())
        hh0 = list(h); hh0[9], hh0[10] = min(float(dem.min()), h0min), float(dem.max()); f.seek(0); f.write(DEMH.pack(*hh0))
    with open(cpath, 'r+b') as f:
        f.seek(COVH.size); f.write(cov.tobytes())
    print('  written')
    sys.exit(0)

# 3. THE BANKS LAID BACK (user 2026-11-30: "can you make the banks more flatter? its very steep" / "smooth out the steep
#    banks"): a river drawn at its body's foot stands its land metres over it, and the game's own curve (beachRampM, 10 m
#    of reach) could only climb that steeply. Every land cell is held under a curve from its nearest water's DRAWN level
#    (the body's 3rd percentile, as the game takes it): BANK_EDGE_M over it at the edge, flat for BANK_A_M, then BANK_SLOPE
#    a metre -- the land over that curve brought down to it (a smooth minimum, BANK_SOFT_M), the land under it untouched
BANK_SLOPE, BANK_A_M, BANK_EDGE_M, BANK_SOFT_M = 0.25, 4.0, 0.15, 0.5
BANK_REACH_M, BANK_FADE_M = 40.0, 12.0   # (only the banks: nothing past BANK_REACH_M of the water, faded out over the last BANK_FADE_M -- the first take had no reach and cut the valley's mountains down to the slope)
# (THE WATER FOLLOWS ITS OWN LIDAR, SMOOTHED -- "Lakes flat, rivers follow land": every water cell its smoothed lidar
#  surface (WATER_SIGMA_M): a hydro-flattened lake level as before, a river reach a smooth fall -- nothing cut into the
#  land to hold a falling river flat. The game reads each water column's level off this (V2_BANK_CONE)
wsurf = water_surface(new)
dem[new] = wsurf[new]
dd, (ny, nx) = ndimage.distance_transform_edt(~new, return_indices=True)
base = dem[ny, nx] + BANK_EDGE_M                       # (the water beside it, its own surface)
f = np.where(dd < BANK_A_M, BANK_SLOPE * dd * dd / (2.0 * BANK_A_M), BANK_SLOPE * (dd - 0.5 * BANK_A_M))
cap = base + f
landm = ~new
hh = dem
q = np.clip(BANK_SOFT_M - np.abs(hh - cap), 0.0, None) / BANK_SOFT_M
smin = np.minimum(hh, cap) - q * q * BANK_SOFT_M * 0.25
wfade = np.clip((BANK_REACH_M - dd) / BANK_FADE_M, 0.0, 1.0); wfade = wfade * wfade * (3.0 - 2.0 * wfade)
smin = hh + (smin - hh) * wfade
BANK_MAX_CUT_M = 5.0   # (a soft cap on how deep: a mountain's foot by the water laid back a little, not shaved off)
smin = hh - BANK_MAX_CUT_M * np.tanh((hh - smin) / BANK_MAX_CUT_M)
# (LAND UNDER ITS OWN WATER RAISED, RISING -- an island grown at a lower water's level sat in its lake as a pit; held up by
#  the floor above, which FALLS away from the water, it came out a bowl -- user 2026-11-30: "now the land is concaved". Land
#  under its nearest water's level is raised to the bank curve instead -- a voxel over the water at the edge, rising inland
#  -- at most DEP_RISE_M over the water: an island a low dome, a hollow by a lake a shelf, never a basin)
# (...BUT A FLOOR THAT FALLS AWAY, NOT A SHELF -- user 2026-11-30, "walls of stone now": beside lake3's river (lidar 29-32 m)
#  a strip of valley at 25 m was raised flat to the river's level out to BANK_REACH_M and stopped there -- two plateaus with
#  a one-cell slot between them, its 5 m sides drawn as rock. Land under its water is raised only to a floor that starts a
#  voxel over the water and falls DEP_SLOPE a metre: an island or hollow by its own water still a low shelf, land under a
#  perched water a short even ramp down to its own lidar -- the raise ends where the floor meets the ground, no edge)
# (...AT MOST A SHELF, NOT A PLATEAU -- 2026-12-02: beside a perched reservoir (water 221 m over a hillside falling 1.2 m a
#  metre to 126 m) the floor, falling only DEP_SLOPE, never met the ground: the hillside was raised flat out to BANK_REACH_M
#  and ended in a 35 m cliff -- 23 squares had such raises ending in > 5 m steps. The raise is now a soft cap of
#  DEP_MAX_RISE_M, fading out with the banks' own fade (wfade): a shelf by the water, never a wall where it ends)
DEP_SLOPE, DEP_MAX_RISE_M = 0.25, 2.0
floor_d = base - DEP_SLOPE * np.maximum(0.0, dd - 1.5)
dep = landm & (dd < BANK_REACH_M) & (hh < floor_d)
rise = DEP_MAX_RISE_M * np.tanh(np.clip(floor_d - hh, 0.0, None) / DEP_MAX_RISE_M) * wfade
smin[dep] = np.maximum(smin[dep], (hh + rise)[dep])
# (and the first 1.5 m beside any water raised to it where the lidar stood lower -- a lake perched over its valley kept
#  its own level, a lip at its edge, not drawn at the foot of the drop)
lip = landm & (dd <= 1.5)
smin[lip] = np.maximum(smin[lip], base[lip])
raised = lip & (smin > hh)
print(f'  lips: {int(raised.sum())} cells by the water raised to its level')
dem[raised] = smin[raised]
cut = landm & (np.abs(smin - hh) > 0.01) & (dd < BANK_REACH_M + 40.0)
print(f'  banks: {int(cut.sum())} land cells laid back (up to {float((hh - smin)[cut].max()) if cut.any() else 0:.1f} m)')
dem[cut] = smin[cut]
# (...AND THE BANKS SMOOTHED -- user 2026-11-30: "there are steep terrain of sand banks. smooth this out": the cut stops at
#  BANK_MAX_CUT_M, and a bank taller than that kept a steep face over it. The land within BANK_SMOOTH_M of the water is
#  blended toward a Gaussian of itself (BANK_SMOOTH_SIGMA_M, the land alone), fading out over BANK_SMOOTH_FADE_M: a short
#  steep face becomes a long even slope; the water untouched, and the land beside it still never under it)
BANK_SMOOTH_M, BANK_SMOOTH_FADE_M, BANK_SMOOTH_SIGMA_M = 20.0, 15.0, 4.0
# (WATER COUNTS, at its own level -- user 2026-12-02, a 15 m sand wall at earth.bat x 5883 z -2087: averaged over the land
#  alone, a cell at the water's edge took the high ground behind it and went UP, six passes of steep sand below built a
#  shelf over the water with a cliff into it. With the water in the average the edge is drawn DOWN toward it)
lsm = ndimage.gaussian_filter(dem, BANK_SMOOTH_SIGMA_M)
wsm = np.clip((BANK_SMOOTH_M + BANK_SMOOTH_FADE_M - dd) / BANK_SMOOTH_FADE_M, 0.0, 1.0)
wsm = wsm * wsm * (3.0 - 2.0 * wsm)
sm_ok = landm & (wsm > 0.0)
dem[sm_ok] = (dem + (lsm - dem) * wsm)[sm_ok]
lipm = landm & (dd <= 1.5)
dem[lipm] = np.maximum(dem[lipm], base[lipm])
print(f'  bank smoothing: {int(sm_ok.sum())} land cells near the water smoothed')
# (...AND NO ROCK AT THE WATER'S EDGE -- user 2026-11-30: "now im seeing rocky spikes": rock cover draws as jagged talus;
#  within SHORE_SAND_M of the water it is sand)
SHORE_SAND_M = 6.0
rk = landm & (dd < SHORE_SAND_M) & ((cov[0] >> 4) == 3)
cov[0][rk] = (9 << 4) | (cov[0][rk] & 0x0F)
print(f'  shore rock: {int(rk.sum())} cells by the water made sand')
# (...AND NO STRIP OF FOREST FLOOR LEFT IN THE SAND -- user 2026-11-30, "theres a odd rock texture in the sand": a thin strip
#  of forest cover between laid-back beaches drew as forest floor, and the floor's stone patches (ClipGround's "stone
#  through the flat floor") made it a band of stone. Within BANK_REACH_M of the water, land whose 9 m round is mostly
#  sand is sand)
from scipy.ndimage import uniform_filter
sandm = (cov[0] >> 4) == 9
frac = uniform_filter(sandm.astype(np.float64), size=9)
mk = landm & (dd < BANK_REACH_M) & ~sandm & ((frac > 0.5) | (cut & (dd < 15.0))) & np.isin(cov[0] >> 4, [1, 2, 3, 6, 7, 8])   # (and all the land the banks reshaped: a beach -- its forest floor drew stone patches in bands)
cov[0][mk] = (9 << 4) | (cov[0][mk] & 0x0F)
print(f'  sand strips: {int(mk.sum())} cells of floor in the sand made sand')
# 5. STEEP SAND LAID BACK, ANYWHERE (user 2026-11-30: "there are steep terrain of sand banks. smooth this out" -- a 6 m sand
#    terrace a metre wide in the lidar, nowhere near the water): wherever sand is steeper than SAND_SLOPE_MIN, it is blended
#    toward a Gaussian of the land (SAND_SIGMA_M), the more the steeper, SAND_PASSES times -- a step becomes a long slope.
#    Forest, meadow and rock slopes are left as they are; the water and the land beside it as above
SAND_SLOPE_MIN, SAND_SLOPE_FULL, SAND_SIGMA_M, SAND_PASSES = 0.4, 0.9, 3.0, 6
sandl = landm & ((cov[0] >> 4) == 9)
sand_zone = ndimage.binary_dilation(sandl, iterations=3) & landm
nsm = 0
for _ in range(SAND_PASSES):
    gy, gx = np.gradient(dem)
    sl = np.hypot(gx, gy)
    ws = np.clip((sl - SAND_SLOPE_MIN) / (SAND_SLOPE_FULL - SAND_SLOPE_MIN), 0.0, 1.0)
    ws = ndimage.maximum_filter(ws, size=5)                  # (the face and its foot and top together)
    lsm = ndimage.gaussian_filter(dem, SAND_SIGMA_M)          # (water counts, at its own level)
    go = sand_zone & (ws > 0.0)
    nsm = max(nsm, int(go.sum()))
    dem[go] = (dem + (lsm - dem) * ws)[go]
# 6. NO SAND WALL AT THE WATER (user 2026-12-02 on earth.bat, x 5883 z -2087: "theres a wall in the sand bank. smooth this
#    out"): sand within CONE_REACH_M of the water is held under an even slope from it -- BANK_EDGE_M over the water at the
#    edge, rising CONE_SLOPE a metre -- the sand over that brought down to it (a soft cap, at most CONE_MAX_CUT_M), fading
#    out over the last CONE_FADE_M: the lidar's drop into the hydro-flattened water becomes a bank you can walk down
#    (...AND NOT A STEP WHERE THE SAND ENDS -- the first take cut the sand alone, and the forest strip beside it kept its
#    height: an 8 m wall 14 m up the same bank. The cut carries on into the land next to the sand, fading out over
#    CONE_SAND_FADE_M from the sand's edge)
CONE_SLOPE, CONE_REACH_M, CONE_FADE_M, CONE_MAX_CUT_M, CONE_SAND_FADE_M = 0.6, 40.0, 15.0, 8.0, 15.0
sandl = landm & ((cov[0] >> 4) == 9)
cone = base + CONE_SLOPE * np.maximum(0.0, dd - 1.0)
over = np.clip(dem - cone, 0.0, None)
cut = CONE_MAX_CUT_M * np.tanh(over / CONE_MAX_CUT_M)
cf = np.clip((CONE_REACH_M - dd) / CONE_FADE_M, 0.0, 1.0); cf = cf * cf * (3.0 - 2.0 * cf)
sw = np.clip(1.0 - ndimage.distance_transform_edt(~sandl) / CONE_SAND_FADE_M, 0.0, 1.0); sw = sw * sw * (3.0 - 2.0 * sw)
cz = landm & (dd < CONE_REACH_M) & (over > 0) & (sw > 0)
dem[cz] = (dem - cut * cf * sw)[cz]
lipm = landm & (dd <= 1.5)
dem[lipm] = np.maximum(dem[lipm], base[lipm])
print(f'  steep sand: {nsm} cells laid back ({SAND_PASSES} passes)')
print(f'  sand by the water: {int(cz.sum())} cells under a {CONE_SLOPE} slope from it (up to {float((cut * cf * sw)[cz].max()) if cz.any() else 0:.1f} m)')
with open(path, 'r+b') as f:
    f.seek(DEMH.size); f.write(dem.astype('<f4').tobytes())
    hh = list(h); hh[9], hh[10] = min(float(dem.min()), h0min), float(dem.max()); f.seek(0); f.write(DEMH.pack(*hh))   # (the original's minimum kept: the game's datum stays, the edit goes in live)
with open(cpath, 'r+b') as f:
    f.seek(COVH.size); f.write(cov.tobytes())
print('  written')
