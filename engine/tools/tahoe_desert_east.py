"""THE SONORAN DESERT OVER TAHOE'S EAST (user 2026-10-24: "revert the water change in the east, remove the oceans, and
instead remove everything in the east side, and recreate the cactus biome from v1.5. no gRASS" -> real Sonoran lidar,
from the Carson Range crest -> "I dont want the extremely flat terrain").

    py -3 tools/tahoe_desert_east.py --from j --to k [--km 60] [--son son30]

Everything east of the CARSON RANGE CREST is Organ Pipe Cactus National Monument's (tools/places.py 'sonoran', the 30 km
block son30 -- its own lidar, ground and photograph):
  1. THE CREST, a line down the map: each 100 m row's highest ground (smoothed 300 m) between Lake Tahoe's east shore
     and world x 22 km, the line then median-filtered and smoothed along z (2 km, 1 km) -- world x ~5..16 km
  2. THE GROUND east of it: Tahoe's own shape at the 4 km scale (the range's fall to the valleys) with Organ Pipe's ground
     ABOVE its own 4 km shape laid on it -- its ridges, the Ajo Range's foothills, its washes and bajadas -- coming in
     over RAMP m from the crest (the crest itself unchanged). Organ Pipe's relief is lifted by its own 5th percentile so
     it stands up out of Tahoe's valleys rather than digging under the block's datum.
  3. Its PLACE, fixed whatever the two blocks' sizes (the desert does not move when the map grows -- 70 km takes son40,
     the same middle): Organ Pipe's middle-relative x = Tahoe world x - 15 km; north of Tahoe's world z 0 its z = world
     z + 15 km, south of it MIRRORED (15 km - world z) -- the one join, continuous.
  4. its COVER (class, the photograph's colour as the nearest of Tahoe's eight, no shore), NDVI, PLANTS (every tree under
     14 m -- v1.5's desert_trees_filter -- and every shrub), ROCK cells, all by that place; every Tahoe tree, shrub and
     rock east of the crest gone; the species map east of it LANDFIRE 7109 (Sonoran Paloverde-Mixed Cacti Desert
     Scrub) -- the engine's desert (ClipGround::isDesertEvt): its cacti, palo verde and creosote, no grass, no snow
  5. the rocks re-split (rock2boulders, vbpack), the tiles packed (vbtiles)
The lake bed and place file are hard links to --from's.
"""
import os, shutil, struct, subprocess, sys, time
import numpy as np
from scipy import ndimage

TOOLS = os.path.dirname(os.path.abspath(__file__))
KM = int(sys.argv[sys.argv.index('--km') + 1]) if '--km' in sys.argv else 60
BAKE = 'C:/voxelbit/source/places/tahoe100/bake/tahoe%d' % KM
SRC = BAKE + sys.argv[sys.argv.index('--from') + 1]
DST = BAKE + sys.argv[sys.argv.index('--to') + 1]
SON = 'C:/voxelbit/source/places/sonoran/bake/' + (sys.argv[sys.argv.index('--son') + 1] if '--son' in sys.argv else 'son30')
W = KM * 1000
SW = struct.unpack('<i', open(SON + '.vbdem', 'rb').read(12)[8:12])[0]   # (its .vbdem header's width)
# Organ Pipe's block metres from Tahoe's (section 3): x = X - OX; north rows z = Z + OZ, south rows z = MZ - Z
OX = W // 2 + 15000 - SW // 2
OZ = 15000 + SW // 2 - W // 2
MZ = W // 2 + 15000 + SW // 2 - 1
LAKE = 1897.89
DATUM = 1397.275146484375
FLOOR = DATUM + 3.0          # (no ground under the block's datum: the tiles count voxels up from it)
RAMP = 2000.0                # m from the crest to Organ Pipe's ground whole
SIG = 4000.0                 # the scale the two grounds' shapes are split at, m
G = 30                       # the coarse grid those shapes are taken on, m
STRIP = 1000
TREE_MAX_H = 14.0            # v1.5's desert_trees_filter
DESERT_EVT = 7109
COV_HDR, DEM_HDR, NDVI_HDR = 210, 104, 16


def log(m):
    print('[%s] %s' % (time.strftime('%H:%M'), m), flush=True)


def crest_line():
    """The crest's block x for every 1 m row (float array, W)."""
    dem = np.memmap(SRC + '.vbdem', np.float32, 'r', DEM_HDR, (W, W))
    S = 100
    d = np.array(dem[S // 2::S, S // 2::S])
    n = d.shape[0]
    xs = (np.arange(n) + 0.5) * S
    ds = ndimage.gaussian_filter(d, 3)
    near = (xs > W / 2 - 2000) & (xs < W / 2 + 12000)
    cx = np.zeros(n)
    for j in range(n):
        lk = np.nonzero((np.abs(d[j] - LAKE) < 0.05) & near)[0]
        i0 = lk.max() + 1 if len(lk) else int(np.searchsorted(xs, W / 2))
        i1 = int(np.searchsorted(xs, W / 2 + 22000))
        cx[j] = xs[i0 + int(np.argmax(ds[j, i0:i1]))]
    cx = ndimage.gaussian_filter1d(ndimage.median_filter(cx, 21, mode='nearest'), 10, mode='nearest')
    line = np.interp(np.arange(W) + 0.5, xs, cx)
    log('the crest: world x %.1f .. %.1f km (mean %.1f)' % ((line.min() - W / 2) / 1e3, (line.max() - W / 2) / 1e3,
                                                          (line.mean() - W / 2) / 1e3))
    return line


# THE EDGE IS NOT A LINE (user 2026-10-25: "the transition is a straight line between the desert and the pine forest ...
# make the transition much more smoother" -> "switch to the terrain driven version"): desert or forest is decided a
# point at a time by an ECOTONE that follows the LAND, as the Carson Range's own does -- the woods hold on high, on the
# north-facing slopes and down the gullies; the desert takes the low ground and the sun-facing slopes first:
#   the forest's hold F = 0.9 elevation + 0.5 northness + 0.4 gully, on the map's own ground as this tool lays it (the
#     30 m blend of Tahoe's and Organ Pipe's -- see ground), elevation scaled about ECO_TREELINE_M, northness the slope
#     falling to the north (+z is south), gully how far the ground lies under its 150 m surroundings
#   s = (distance east of the crest) / ECO_REACH_M - F, desert where s > 0 -- so the edge runs along the contours,
#     reaches out along spurs and in up the drainages
#   and FEATHERED: over s +- ECO_FEATHER the desert's share rises 0 -> 1, a point desert where it is over a clumpy
#     threshold (naturalize.uniform, ~90 m patches; a 60 m noise roughens the edge) -- clumps and stragglers, no line
#   held: forest within ECO_WEST_M west of the crest (Tahoe's side whole), desert past ECO_EAST_M east of it
# The ground takes it a metre at a time (bilinear over an ECO_CELL m grid of share - threshold); the plants and the
# species map at the species map's 30 m cells (the engine draws a record by the cell it stands in); the rocks at 0.5 m.
ECO_CELL = 5.0
ECO_MARGIN = 3000.0
ECO_TREELINE_M = 1950.0    # the woods' lower edge on the range's dry side, about
ECO_REACH_M = 3000.0
ECO_FEATHER = 0.6
ECO_WEST_M, ECO_EAST_M = 1500.0, 3500.0
# THE POCKETS PULLED IN (user 2026-10-25: "bring the furthest out pockets of pine forest biome within the desert back in
# more. they are too far out into the desert"): past ECO_PULL_M east of the crest the forest needs ever better ground --
# s rises by 1 every ECO_PULL_RATE m -- so the last pockets thin out by themselves well before ECO_EAST_M's hard edge
ECO_PULL_M, ECO_PULL_RATE = 2000.0, 700.0


class Ecotone:
    def __init__(self, line):
        sys.path.insert(0, TOOLS)
        import naturalize   # (its value noise)
        # THE MAP'S GROUND AT 30 m, as ground() will lay it (Tahoe's shape + Organ Pipe's relief over RAMP)
        Ts = coarse_shape(SRC + '.vbdem', W)
        Ss = coarse_shape(SON + '.vbdem', SW)
        son = np.memmap(SON + '.vbdem', np.float32, 'r', DEM_HDR, (SW, SW))
        sc = np.array(son[G // 2::G, G // 2::G], np.float64)
        lift = float(np.percentile(sc - ndimage.gaussian_filter(sc, SIG / G, mode='nearest'), 5))
        T30 = np.array(np.memmap(SRC + '.vbdem', np.float32, 'r', DEM_HDR, (W, W))[G // 2::G, G // 2::G], np.float64)
        n = T30.shape[0]
        X30, Z30 = np.meshgrid((np.arange(n) + 0.5) * G, (np.arange(n) + 0.5) * G)
        rowsZ = np.clip(Z30.astype(np.int64), 0, W - 1)
        sz = son_z(rowsZ).astype(np.float64) + 0.5
        w = np.clip((X30 - line[rowsZ]) / RAMP, 0.0, 1.0)
        w = w * w * (3 - 2 * w)
        H = Ts + w * (sample(sc, X30 - OX, sz) - sample(Ss, X30 - OX, sz) - lift) + (1 - w) * (T30 - Ts)
        dHdz, dHdx = np.gradient(H, float(G))
        north = np.clip(dHdz / 0.25, -1.0, 1.0)   # (rising to the south = facing north)
        gully = np.clip((ndimage.gaussian_filter(H, 150.0 / G) - H) / 12.0, -1.0, 1.0)
        elev = np.clip((H - ECO_TREELINE_M) / 350.0, -2.0, 2.0)
        F = 0.9 * elev + 0.5 * north + 0.4 * gully
        s30 = (X30 - line[rowsZ]) / ECO_REACH_M - F
        log('the ecotone: the forest held by elevation (about %.0f m), north slopes and gullies; s from %.1f to %.1f' %
            (ECO_TREELINE_M, float(s30.min()), float(s30.max())))
        # ...AT 5 m, FEATHERED
        self.xa = max(0.0, float(np.floor(line.min())) - ECO_MARGIN)
        nx = int((W - self.xa) / ECO_CELL) + 2
        nz = int(W / ECO_CELL) + 2
        self.s = np.empty((nz, nx), np.float32)
        X = self.xa + np.arange(nx) * ECO_CELL
        for j0 in range(0, nz, 1000):
            j1 = min(nz, j0 + 1000)
            XX, ZZ = np.meshgrid(X, np.arange(j0, j1) * ECO_CELL)
            d = XX - line[np.clip(ZZ.astype(np.int64), 0, W - 1)]
            s = sample(s30, XX, ZZ) + 0.12 * naturalize.fbm(XX, ZZ, 60.0, 317) + np.clip((d - ECO_PULL_M) / ECO_PULL_RATE, 0.0, None)
            t = np.clip(s / (2 * ECO_FEATHER) + 0.5, 0.0, 1.0)
            t = t * t * (3 - 2 * t)
            v = t - naturalize.uniform(XX, ZZ, 90.0, 311)
            v = np.where(d < -ECO_WEST_M, -1.0, np.where(d > ECO_EAST_M, 1.0, v))
            self.s[j0:j1] = v.astype(np.float32)
        log('the ecotone grid: %d x %d at %.0f m' % (nx, nz, ECO_CELL))

    def score(self, X, Z):
        """t - threshold, bilinear (> 0 desert); west of the grid -1 (forest)."""
        fx = (np.asarray(X, np.float64) - self.xa) / ECO_CELL
        fz = np.asarray(Z, np.float64) / ECO_CELL
        west = fx < 0
        fx = np.clip(fx, 0, self.s.shape[1] - 1.001)
        fz = np.clip(fz, 0, self.s.shape[0] - 1.001)
        i, j = fx.astype(np.int64), fz.astype(np.int64)
        tx, tz = (fx - i).astype(np.float32), (fz - j).astype(np.float32)
        v = (self.s[j, i] * (1 - tx) + self.s[j, i + 1] * tx) * (1 - tz) + \
            (self.s[j + 1, i] * (1 - tx) + self.s[j + 1, i + 1] * tx) * tz
        return np.where(west, -1.0, v)

    def desert(self, X, Z):
        return self.score(X, Z) > 0


def evt_cells():
    """The species map's lattice: (x0, z0, cell) in block metres -- a record is drawn by the cell it stands in."""
    w, h, x0, z0, cell = struct.unpack('<ii3f', open(SRC + '.vbevt', 'rb').read(28)[8:28])
    return x0 + W / 2, z0 + W / 2, cell


def desert_cell(eco, X, Z):
    """Desert or not, by the species map's 30 m cell the point stands in (its middle's score)."""
    ex, ez, cell = evt_cells()
    cx = ex + (np.floor((np.asarray(X, np.float64) - ex) / cell) + 0.5) * cell
    cz = ez + (np.floor((np.asarray(Z, np.float64) - ez) / cell) + 0.5) * cell
    return eco.desert(cx, cz)


def coarse_shape(path, n):
    """A block's ground on the G m grid, smoothed at SIG: (grid, origin offset in m)."""
    m = np.memmap(path, np.float32, 'r', DEM_HDR, (n, n))
    c = np.array(m[G // 2::G, G // 2::G], np.float64)
    return ndimage.gaussian_filter(c, SIG / G, mode='nearest')


def sample(grid, X, Z):
    """Bilinear in a G m grid whose samples sit at G/2 + k G (X, Z in the grid's block metres)."""
    fx = np.clip((X - G / 2) / G, 0, grid.shape[1] - 1.001)
    fz = np.clip((Z - G / 2) / G, 0, grid.shape[0] - 1.001)
    i, j = fx.astype(np.int64), fz.astype(np.int64)
    tx, tz = fx - i, fz - j
    return ((grid[j, i] * (1 - tx) + grid[j, i + 1] * tx) * (1 - tz) +
            (grid[j + 1, i] * (1 - tx) + grid[j + 1, i + 1] * tx) * tz)


def son_z(Z):
    """Tahoe block row(s) -> Organ Pipe's block row(s): shifted north of the middle, mirrored south of it."""
    return np.where(Z < W // 2, Z + OZ, MZ - Z)


def copy(ext):
    if not os.path.exists(DST + ext):
        t0 = time.time()
        shutil.copyfile(SRC + ext, DST + ext + '.part')
        os.replace(DST + ext + '.part', DST + ext)
        log('copied %s (%.0f s)' % (ext, time.time() - t0))


def ramp_map():
    """Organ Pipe's eight photograph colours -> the nearest of Tahoe's (the cover's low bits)."""
    def ramp(p):
        h = open(p, 'rb').read(COV_HDR)
        return np.frombuffer(h[68:68 + 24], np.uint8).reshape(8, 3).astype(np.int32)
    a, b = ramp(SON + '.vbcov'), ramp(SRC + '.vbcov')
    lut = np.array([int(np.argmin(((b - a[k]) ** 2).sum(1))) for k in range(8)] + list(range(8, 16)), np.uint8)
    log('colours: Organ Pipe %s -> Tahoe %s' % (a.tolist(), [b[int(lut[k])].tolist() for k in range(8)]))
    return lut


DESERT_FLOOR = 10   # the cover's desert-floor class (engine ClipGround: sand and bare earth, no grass)
ROCK_RELIEF_M = 0.25   # the desert's rock out of the lidar DEM (see ground): ~5% of the hills, ~0 of the flats
ROCK_SLOPE = 0.6       # ~31 degrees
ROCK_NDVI = 140        # NDVI byte (128 + 128 NDVI): ~0.09, bare
# THE DESERT'S BOULDERS OUT OF ITS GROUND (user 2026-10-25: "I want more rocks on the desert terrain, I dont really see
# any"): Organ Pipe's survey classes its rocks as GROUND, so a boulder there is a knob in the 1 m DEM, not a rock return.
# A bare metre standing BOULDER_RELIEF_M over its BOULDER_WIN m surroundings is lifted OFF the terrain (ground) and laid
# back as a ROCK CELL of the same height (rocks): rock2boulders parts those into boulder BODIES -- the desert's volcanic
# stones, real places and real sizes -- and keeps the big ones as outcrops.
BOULDER_RELIEF_M = 0.4
BOULDER_WIN = 15
BOULDER_MAX_M = 4.0
BOULDER_MARGIN = 8     # rows/columns read round a block so the window sees the same ground everywhere


def son_bump(S, N):
    """Organ Pipe's ground (1 m, float) and NDVI bytes -> the boulders' heights over it, m (0 none)."""
    relief = S - ndimage.uniform_filter(S, BOULDER_WIN, mode='nearest')
    return np.where((relief > BOULDER_RELIEF_M) & (N < ROCK_NDVI), np.minimum(relief, BOULDER_MAX_M), 0.0)


def ground(line, eco):
    Ts = coarse_shape(SRC + '.vbdem', W)
    Ss = coarse_shape(SON + '.vbdem', SW)
    son = np.memmap(SON + '.vbdem', np.float32, 'r', DEM_HDR, (SW, SW))
    sc = np.array(son[G // 2::G, G // 2::G], np.float64)
    lift = float(np.percentile(sc - ndimage.gaussian_filter(sc, SIG / G, mode='nearest'), 5))
    log("Organ Pipe's relief over its own %d km shape: 5th percentile %.0f m (lifted by it)" % (SIG / 1000, lift))
    for ext in ('.vbdem', '.vbcov', '.vbndvi'):
        copy(ext)
    dem = np.memmap(DST + '.vbdem', np.float32, 'r+', DEM_HDR, (W, W))
    cov = np.memmap(DST + '.vbcov', np.uint8, 'r+', COV_HDR, (2, W, W))
    ndv = np.memmap(DST + '.vbndvi', np.uint8, 'r+', NDVI_HDR, (W, W))
    scov = np.memmap(SON + '.vbcov', np.uint8, 'r', COV_HDR, (2, SW, SW))
    sndv = np.memmap(SON + '.vbndvi', np.uint8, 'r', NDVI_HDR, (SW, SW))
    lut = ramp_map()
    x0 = int(eco.xa)
    X = np.arange(x0, W, dtype=np.float64) + 0.5
    sx = np.arange(x0, W) - OX
    lo_h, hi_h = 1e9, -1e9
    rock_px = 0
    bump_px = [0]
    for j0 in range(0, W, STRIP):
        j1 = min(W, j0 + STRIP)
        Z = np.arange(j0, j1, dtype=np.float64) + 0.5
        sz = son_z(np.arange(j0, j1))
        a, b = int(sz.min()), int(sz.max()) + 1
        S = np.array(son[a:b, sx[0]:sx[-1] + 1], np.float64)[sz - a]
        XX, ZZ = np.meshgrid(X, Z)
        des = eco.desert(XX, ZZ)
        # ...ITS BOULDERS LIFTED OFF IT (son_bump -- laid back as rocks): read with BOULDER_MARGIN rows either side so the
        # window sees the ground the rocks step's tiles see
        jj = np.arange(max(0, j0 - BOULDER_MARGIN), min(W, j1 + BOULDER_MARGIN))
        szz = son_z(jj)
        a2, b2 = int(szz.min()), int(szz.max()) + 1
        Sm = np.array(son[a2:b2, sx[0]:sx[-1] + 1], np.float64)[szz - a2]
        Nm = np.array(sndv[a2:b2, sx[0]:sx[-1] + 1])[szz - a2]
        bump = son_bump(Sm, Nm)[j0 - jj[0]:j0 - jj[0] + (j1 - j0)]
        bump = np.where(des, bump, 0.0)
        bump_px[0] += int((bump > 0).sum())
        Sflat = S - bump
        east = XX > line[j0:j1, None]
        w = np.clip((XX - line[j0:j1, None]) / RAMP, 0.0, 1.0)
        w = w * w * (3 - 2 * w)
        T = np.array(dem[j0:j1, x0:], np.float64)
        ts = sample(Ts, XX, ZZ)
        ss = sample(Ss, XX - OX, son_z(ZZ.astype(np.int64)).astype(np.float64) + 0.5)
        new = ts + w * (Sflat - ss - lift) + (1 - w) * (T - ts)
        new = np.where(east, np.maximum(new, FLOOR), T).astype(np.float32)
        dem[j0:j1, x0:] = new
        lo_h, hi_h = min(lo_h, float(new[east].min()) if east.any() else lo_h), max(hi_h, float(new[east].max()) if east.any() else hi_h)
        # ...ITS FLOOR WHERE THE ECOTONE SAYS DESERT: Organ Pipe's colour (as the nearest of Tahoe's eight), the desert
        # floor's class (its rock stays rock; its "water" -- a playa -- and every other class is the floor), no shore
        c0 = np.array(cov[0, j0:j1, x0:])
        s0 = np.array(scov[0, a:b, sx[0]:sx[-1] + 1])[sz - a]
        sn = np.array(sndv[a:b, sx[0]:sx[-1] + 1])[sz - a]
        # ...AND ITS ROCK OUT OF ITS OWN LIDAR (user 2026-10-25: "the desert seems to be missing rocks? ... look to the same
        # lidar data of the desert you got, and add the correct rocks to the terrain"): Organ Pipe's survey classes its
        # bare rock as GROUND, so its outcrops, ledges and talus are in the 1 m bare-earth DEM, not the boulder layer --
        # a metre standing ROCK_RELIEF_M over its 5 m surroundings, or steeper than ROCK_SLOPE, and bare in the
        # photograph (NDVI byte under ROCK_NDVI) is rock (the cover's class 3: the ground's Rock family, which the
        # engine draws in the desert's volcanic colours -- TraceGround.slang)
        relief = S - ndimage.uniform_filter(S, 5, mode='nearest')
        gz, gx = np.gradient(S)
        rocky = ((relief > ROCK_RELIEF_M) | (gx * gx + gz * gz > ROCK_SLOPE * ROCK_SLOPE)) & (sn < ROCK_NDVI)
        # (ITS OWN COLOUR INDEX, not the nearest of Tahoe's eight -- user 2026-10-25: "allow more color to the desert
        #  terrain. I want to see darker browns": the engine draws a desert column with Organ Pipe's own eight photograph
        #  colours, TraceGround.slang's kDesertPhoto, tans to dark browns -- Tahoe's eight have none of them)
        sc0 = np.where(((s0 >> 4) == 3) | rocky, np.uint8(3 << 4), np.uint8(DESERT_FLOOR << 4)) | (s0 & 15)
        rock_px += int((rocky & des).sum())
        c0[des] = sc0[des]
        cov[0, j0:j1, x0:] = c0
        c1 = np.array(cov[1, j0:j1, x0:])
        c1[des] = 0
        cov[1, j0:j1, x0:] = c1
        nd = np.array(ndv[j0:j1, x0:])
        nd[des] = np.array(sndv[a:b, sx[0]:sx[-1] + 1])[sz - a][des]
        ndv[j0:j1, x0:] = nd
        if j0 % 10000 == 0:
            log('ground: row %d km' % (j0 // 1000))
    dem.flush(), cov.flush(), ndv.flush()
    log('the ground east of the crest: %.0f .. %.0f m; %.1f km2 of the desert is rock out of its lidar, %.2f km2 of it boulders lifted off the ground' %
        (lo_h, hi_h, rock_px / 1e6, bump_px[0] / 1e6))


def plants(line, eco):
    for ext in ('.vbtrees', '.vbshrubs'):
        b = open(SRC + ext, 'rb').read()
        n = struct.unpack('<i', b[8:12])[0]
        a = np.frombuffer(b[12:12 + 16 * n], np.float32).reshape(n, 4)
        keep = np.ones(n, bool)
        for k0 in range(0, n, 4_000_000):
            k1 = min(n, k0 + 4_000_000)
            keep[k0:k1] = ~desert_cell(eco, a[k0:k1, 0], a[k0:k1, 1])
        keep = a[keep]
        sb = open(SON + ext, 'rb').read()
        sn = struct.unpack('<i', sb[8:12])[0]
        s = np.frombuffer(sb[12:12 + 16 * sn], np.float32).reshape(sn, 4)
        if ext == '.vbtrees':
            s = s[s[:, 2] <= TREE_MAX_H]
        north = s.copy()
        north[:, 0] += OX
        north[:, 1] -= OZ
        south = s.copy()
        south[:, 0] += OX
        south[:, 1] = MZ + 1 - s[:, 1]
        north = north[north[:, 1] < W / 2]
        south = south[south[:, 1] >= W / 2]
        add = np.concatenate([north, south])
        add = add[(add[:, 0] >= 0) & (add[:, 0] < W) & (add[:, 1] >= 0) & (add[:, 1] < W)]
        add = add[desert_cell(eco, add[:, 0], add[:, 1])]
        out = np.concatenate([keep, add]).astype(np.float32)
        with open(DST + ext + '.part', 'wb') as f:
            f.write(b'VBTREE1\0' + struct.pack('<i', len(out)) + out.tobytes())
        os.replace(DST + ext + '.part', DST + ext)
        log('%s: %d of Tahoe kept (the forest side of the ecotone), %d of Organ Pipe laid (its desert side)' %
            (ext, len(keep), len(add)))


def read_rocks(path):
    f = open(path, 'rb')
    h = f.read(32)
    x0, z0, cell, tc, tx, ty = struct.unpack('<3f3i', h[8:32])
    offs = np.frombuffer(f.read(8 * tx * ty), np.int64)
    return f, h, x0, z0, cell, tc, tx, ty, offs


# THE ROCKS ON EVERY CORE (user 2026-10-25: "why are rocks so slow? can we download in paralel or something"): the
# raster is 60 km at 0.5 m in 128 m tiles -- ~220 thousand of them, each asked the ecotone cell by cell, on one core it
# was ~70 min. Now the tile rows are dealt to ROCK_JOBS processes (each writes its own part file, the parts then joined
# in order and their offsets moved), and a tile wholly past the ecotone's held edges (ECO_WEST_M, ECO_EAST_M) skips the
# per-cell question: all forest is left as it is, all desert takes Organ Pipe's whole.
ROCK_JOBS = max(1, min(24, (os.cpu_count() or 4) - 2))
# (VB_ROCK_JOBS: fewer -- 24 workers ran a 32 GB PC out of memory beside an open game, 10-27)
ROCK_JOBS = int(os.environ.get('VB_ROCK_JOBS', ROCK_JOBS))
_W = {}   # a worker's own: the ecotone grid (memory-mapped), the crest line, the two rasters


def _rock_init(eco_path, xa, line_path):
    e = Ecotone.__new__(Ecotone)
    e.xa, e.s = xa, np.load(eco_path, mmap_mode='r')
    _W['eco'], _W['line'] = e, np.load(line_path)
    _W['src'], _W['son'] = read_rocks(SRC + '.vbrocks'), read_rocks(SON + '.vbrocks')
    _W['sdem'] = np.memmap(SON + '.vbdem', np.float32, 'r', DEM_HDR, (SW, SW))
    _W['sndv'] = np.memmap(SON + '.vbndvi', np.uint8, 'r', NDVI_HDR, (SW, SW))


def _rock_rows(job):
    """Tile rows [r0, r1) -> (their part file, [(tile, offset in the part)], cells emptied, cells laid)."""
    r0, r1, part = job
    eco, line = _W['eco'], _W['line']
    f, h, x0, z0, cell, tc, tx, ty, offs = _W['src']
    sf, _, sx0, sz0, scell, stc, stx, sty, soffs = _W['son']
    TM = tc * cell
    stiles = {}

    def son_tile(k):
        if k not in stiles:
            if soffs[k] == 0:
                stiles[k] = None
            else:
                sf.seek(int(soffs[k]))
                bb = sf.read(tc * tc * 3)
                stiles[k] = (np.frombuffer(bb[:tc * tc * 2], np.uint16).reshape(tc, tc),
                             np.frombuffer(bb[tc * tc * 2:], np.uint8).reshape(tc, tc))
        return stiles[k]

    out, gone, laid, bumps = [], 0, 0, 0
    xmin = float(eco.xa)
    with open(part, 'wb') as fo:
        for j0 in range(r0, r1):
            bz = z0 + j0 * TM + (np.arange(tc) + 0.5) * cell + W / 2
            lz = line[np.clip(bz.astype(np.int64), 0, W - 1)]
            for i0 in range(tx):
                k = j0 * tx + i0
                bx = x0 + i0 * TM + (np.arange(tc) + 0.5) * cell + W / 2
                if bx[-1] <= xmin or bx[-1] - lz.max() < -ECO_WEST_M:
                    east = None                                   # (all forest: as it is)
                elif bx[0] - lz.min() > ECO_EAST_M:
                    east = np.ones((tc, tc), bool)                # (all desert)
                else:
                    east = eco.desert(np.broadcast_to(bx[None, :], (tc, tc)), np.broadcast_to(bz[:, None], (tc, tc)))
                if offs[k]:
                    f.seek(int(offs[k]))
                    bb = f.read(tc * tc * 3)
                    hh = np.frombuffer(bb[:tc * tc * 2], np.uint16).reshape(tc, tc).copy()
                    ee = np.frombuffer(bb[tc * tc * 2:], np.uint8).reshape(tc, tc).copy()
                elif east is not None and east.any():
                    hh = np.zeros((tc, tc), np.uint16)
                    ee = np.zeros((tc, tc), np.uint8)
                else:
                    continue
                if east is not None and east.any():
                    gone += int((east & (hh > 0)).sum())
                    hh[east], ee[east] = 0, 0
                    # Organ Pipe's cell under each: block x - OX, its row (son_z), in its own tiles
                    scx = bx - OX - SW / 2                                   # its centred metres
                    scz = son_z(np.clip(bz.astype(np.int64), 0, W - 1)) + 0.5 - SW / 2
                    ti = np.floor((scx - sx0) / TM).astype(np.int64)
                    tj = np.floor((scz - sz0) / TM).astype(np.int64)
                    ci = np.clip(((scx - sx0) - ti * TM) / cell, 0, tc - 1).astype(np.int64)
                    cj = np.clip(((scz - sz0) - tj * TM) / cell, 0, tc - 1).astype(np.int64)
                    for uj in np.unique(tj):
                        for ui in np.unique(ti):
                            if uj < 0 or ui < 0 or uj >= sty or ui >= stx:
                                continue
                            t = son_tile(int(uj * stx + ui))
                            if t is None:
                                continue
                            rr, cc = np.nonzero((tj == uj)[:, None] & (ti == ui)[None, :] & east)
                            if not len(rr):
                                continue
                            hv = t[0][cj[rr], ci[cc]]
                            hh[rr, cc] = hv
                            ee[rr, cc] = t[1][cj[rr], ci[cc]]
                            laid += int((hv > 0).sum())
                    # ...AND THE BOULDERS THE GROUND STEP LIFTED OFF THE TERRAIN (son_bump), back as rock this tall
                    sXc = np.clip((bx - OX).astype(np.int64), 0, SW - 1)
                    sZc = son_z(np.clip(bz.astype(np.int64), 0, W - 1))
                    zb0, zb1 = max(0, int(sZc.min()) - BOULDER_MARGIN), min(SW, int(sZc.max()) + 1 + BOULDER_MARGIN)
                    xb0, xb1 = max(0, int(sXc.min()) - BOULDER_MARGIN), min(SW, int(sXc.max()) + 1 + BOULDER_MARGIN)
                    blk = son_bump(np.array(_W['sdem'][zb0:zb1, xb0:xb1], np.float64), np.array(_W['sndv'][zb0:zb1, xb0:xb1]))
                    bcm = np.rint(blk[(sZc - zb0)[:, None], (sXc - xb0)[None, :]] * 100.0).astype(np.int64)
                    put = east & (bcm > 0)
                    if put.any():
                        hh[put] = np.maximum(hh[put], np.minimum(bcm[put], 65535).astype(np.uint16))
                        bumps += int(put.sum())
                    if (hh > 0).any():   # (every rock cell's distance to its rock's edge, cm -- rock2boulders reads it)
                        e = ndimage.distance_transform_edt(hh > 0) * cell * 100.0 - 0.5 * cell * 100.0
                        ee = np.clip(np.rint(e), 0, 255).astype(np.uint8) * (hh > 0)
                if not hh.any():
                    continue
                out.append((k, fo.tell()))
                fo.write(hh.tobytes())
                fo.write(ee.tobytes())
            if len(stiles) > 2000:
                stiles.clear()
    return part, out, gone, laid, bumps


def rocks(line, eco):
    import concurrent.futures
    _, h, x0, z0, cell, tc, tx, ty, _ = read_rocks(SRC + '.vbrocks')
    eco_path, line_path = DST + '.eco.npy', DST + '.crest.npy'
    np.save(eco_path, eco.s)
    t0 = time.time()
    step = max(1, ty // (ROCK_JOBS * 6))
    jobs = [(r, min(ty, r + step), DST + '.rocks_part%04d' % n) for n, r in enumerate(range(0, ty, step))]
    gone = laid = bumps = 0
    results = []
    with concurrent.futures.ProcessPoolExecutor(ROCK_JOBS, initializer=_rock_init,
                                                initargs=(eco_path, eco.xa, line_path)) as ex:
        for r in ex.map(_rock_rows, jobs):
            results.append(r)
            gone += r[2]
            laid += r[3]
            bumps += r[4]
    # ...THE PARTS JOINED, in tile order (the jobs are in row order), their offsets moved to the whole file's
    out = DST + '.vbrocks'
    newOff = np.zeros(tx * ty, np.int64)
    with open(out + '.part', 'wb') as fo:
        fo.write(h)
        fo.write(b'\0' * (8 * tx * ty))
        for part, tiles, _, _, _ in results:
            base = fo.tell()
            with open(part, 'rb') as fp:
                shutil.copyfileobj(fp, fo, 64 << 20)
            for k, o in tiles:
                newOff[k] = base + o
            os.remove(part)
        fo.seek(32)
        fo.write(newOff.tobytes())
    os.replace(out + '.part', out)
    os.remove(eco_path)
    log("rocks: %d of Tahoe's cells on the desert side emptied, %d of Organ Pipe's laid, %d of its ground's boulders "
        "(%d jobs, %.0f s)" % (gone, laid, bumps, ROCK_JOBS, time.time() - t0))
    r = subprocess.run([os.path.join(TOOLS, 'rock2boulders.exe'), out, DST + '_split'], capture_output=True, text=True)
    log('rock2boulders exit %d' % r.returncode)
    os.replace(DST + '_split.vbboulders', DST + '.vbboulders')
    r = subprocess.run([os.path.join(TOOLS, 'vbpack.exe'), DST + '_split.vboutcrops', DST + '.vboutcrops'], capture_output=True, text=True)
    log('vbpack exit %d' % r.returncode)
    os.remove(DST + '_split.vboutcrops')   # (unpacked: nothing reads it -- vbpack's .vboutcrops is the game's)


def species(line, eco):
    b = bytearray(open(SRC + '.vbevt', 'rb').read())
    w, h, x0, z0, cell = struct.unpack('<ii3f', b[8:28])
    g = np.frombuffer(bytes(b[28:28 + 2 * w * h]), np.int16).reshape(h, w).copy()
    bx = x0 + (np.arange(w) + 0.5) * cell + W / 2
    bz = z0 + (np.arange(h) + 0.5) * cell + W / 2
    east = eco.desert(np.broadcast_to(bx[None, :], (h, w)), np.broadcast_to(bz[:, None], (h, w)))
    g[east] = DESERT_EVT
    b[28:28 + 2 * w * h] = g.tobytes()
    open(DST + '.vbevt.part', 'wb').write(bytes(b))
    os.replace(DST + '.vbevt.part', DST + '.vbevt')
    log('species: %d of %d cells east of the crest are %d' % (int(east.sum()), w * h, DESERT_EVT))


def main():
    line = crest_line()
    np.save(DST + '.crest.npy', line.astype(np.float32))
    eco = Ecotone(line)
    if '--rocks-on' not in sys.argv:   # (--rocks-on: the ground and plants already laid -- resume at the rocks)
        ground(line, eco)
        plants(line, eco)
    rocks(line, eco)
    species(line, eco)
    r = subprocess.run([os.path.join(TOOLS, 'vbtiles.exe'), DST + '.vbdem', DST + '.vbcov', DST + '.vbtile', '--align-datum',
                        repr(DATUM)], capture_output=True, text=True)
    log('vbtiles exit %d %s' % (r.returncode, (r.stdout.strip().splitlines() or [''])[-1]))
    for ext in ('.vbbed', '.vbbed.coarse', '.vbplace'):
        if os.path.exists(SRC + ext) and not os.path.exists(DST + ext):
            os.link(SRC + ext, DST + ext)
    open(DST + '.desert.done', 'w').write('ok\n')
    log('done: %s.* ready to install' % DST)


if __name__ == '__main__':
    main()
