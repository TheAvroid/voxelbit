"""NO TOWNS: a block's developed ground made the natural ground round it (user 2026-10-23: "make it where 60km comes
without town/cities from the start").

    python tools/naturalize.py PREFIX E0 N1        (PREFIX.vbcov / PREFIX.vbndvi, in place; tools/tahoe_sections.py
                                                    assemble runs it on the block before vbtiles)

WHERE THE TOWNS ARE: LANDFIRE's existing vegetation (the block's own .vbevt, 30 m) -- 7295 quarries, 7296..7298
developed low / medium / high, 7299 roads, 7900..7939 the lawns and planted trees of towns, and FARM LAND, 7960..7999
(user 2026-10-24: "located those circles all over the map and remove them" -- Carson Valley's centre-pivot circles,
hay and crops: 81 km2 of the 60 km). The 30 m squares are smoothed and read through noise, so a town's edge wanders
like a meadow's instead of stepping round LANDFIRE's grid (dev_at: the same mask for the rocks).

WHAT GOES THERE: the ground round it. The WILD cells (natural, and ~150 m from any town) of every 150 m square are counted (class, the class's photo
colours, its NDVI) and spread into the developed squares from their neighbours (a normalised blur, wider where a town is
big: Carson City's middle reads the sagebrush round it, South Lake Tahoe's the pine floor); every developed cell then
draws its class and colour from that mix through smooth noise, so it lies in patches like the real ground beside it.
"Water" in a town that LANDFIRE does not call open water within 90 m becomes land: geobake reads flat dark ground as
water, and in a town that is every flat roof, parking lot and pool (Carson City: 0.6 km2 of a 25 km2 section); a lake
or river stays as it is.
THE VALLEY FLOORS (user 2026-10-24: "this land needs to be completely overhauled?" -- Carson Valley's fields read as
sagebrush in LANDFIRE too, their squares and their irrigation "water" with them): in the ring round tahoe40, every flat
(< 3%) floor below 1,560 m ASL that is not open water or forest -- Carson, Eagle and Washoe valleys -- is laid fresh
as the valley it was: sagebrush, bare patches, wet meadow where LANDFIRE has marsh (the 30 m DEM samples of the block's
own .vbdem: set_dem). And in that ring ANY "water" not near open water is land. THE SAME IN A MARSH (9011 emergent marsh, 9005 alkaline depression, 9829 wet meadow): the
flood-irrigated pasture round the circles read as open water, turquoise sheets; there it becomes WET MEADOW (the
meadow class, the square's meadow colours), not the dry mix. The DEM is not touched (the bare earth already).

The lidar's trees stay (they are real: lpc2trees drops roofs by their multi-return share); the lidar's ROCKS in a
town are roofs, cars and walls -- the rock combine drops them with dev_at.
"""
import os, struct, sys, time
import numpy as np
from scipy import ndimage, special

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from places import P, TAHOE   # (--place NAME, tools/places.py)

# THE RING RULES ARE TAHOE'S (in_ring, the valley floors, stray water made land): another place has no tahoe40 square,
# no Carson Valley -- and its small lakes (Colorado's tarns, under LANDFIRE's 30 m open water) must stay water
EVT = 'C:/voxelbit/source/places/tahoe100/bake/tahoe100.vbevt' if TAHOE else P['dir'] + '/bake/' + P['prefix'] + '.vbevt'
CE, CN = P['ce'], P['cn']         # world 0 (the .vbevt's x0 / z0 are world metres from here)
COV_HDR, NDVI_HDR = 210, 16
B = 150                           # the mix's squares, metres
STRIP = 300                       # rows a pass reads at once (a multiple of B)
WATER, SNOW, UNKNOWN = 5, 4, 0
NCLS, NCOL = 9, 16


def dev_codes(g):
    return ((g >= 7295) & (g <= 7299)) | ((g >= 7900) & (g <= 7939)) | ((g >= 7960) & (g <= 7999))


MARSH = (9011, 9005, 9829)
RIPARIAN = (9003, 9019, 9022, 9129, 9503, 9629)
ROAD_SIGMA = 30.0   # m: how far either side the ground under a road is read from
# ...AND ONLY A ROAD BED'S OWN FEW METRES: the blend is whole up to ROAD_FULL m of change and gone by ROAD_MAX -- the
# first cut (no limit, 30 m wider corridors) moved 336 km2 by up to 137 m: a mountain road on a cliff side "filled" from
# the cliff top and the canyon floor at once. A valley's embankment or cut is metres; a canyon road stays as it is.
ROAD_FULL, ROAD_MAX = 3.0, 8.0
MEADOW, BARE, DRY = 2, 6, 7
VALLEY_ASL, VALLEY_SLOPE = 1560.0, 0.03
FOREST = (7011, 7019, 7027, 7028, 7031, 7032, 7033, 7044, 7050, 7051, 7052, 7054, 7055, 7056, 7057, 7058, 7061, 7062,
          9003, 9019, 9022)
DEM = None   # the block's .vbdem, for the valley floors (set_dem); none: no valley rule
# THE VALLEY FLOORS' WORKED GROUND (valley_grid): the farms, the towns and roads, the flood-irrigated "emergent marsh"
# and wet meadow, the introduced and ruderal grass on the old fields
VALLEY_FIELDS = tuple(range(7960, 8000)) + tuple(range(7295, 7300)) + tuple(range(7900, 7940)) + (9011, 9829, 9308, 9309, 9828)


def set_dem(path):
    global DEM, _evt
    DEM, _evt = path, None


def in_ring(E, N):
    """Outside tahoe40's own square (world |x|, |z| < 20 km) -- the 40 km stays as it shipped."""
    if not TAHOE:
        return np.zeros(np.shape(E), bool)
    return (np.abs(E - CE) >= 20000.0) | (np.abs(CN - N) >= 20000.0)


def kept_water(g, cell):
    """LANDFIRE's open water that is a LAKE OR A RIVER: a connected body of 5 ha or more, or 3 km or more long (Washoe
    Lake, the Carson River, every Sierra lake) -- the rest of the valleys' 7292 is the farms' irrigation ponds."""
    wv = g == 7292
    lab, n = ndimage.label(wv, structure=np.ones((3, 3)))
    if not n:
        return wv
    idx = np.arange(1, n + 1)
    area = ndimage.sum(wv, lab, idx) * cell * cell
    ext = np.array([max(o[0].stop - o[0].start, o[1].stop - o[1].start) * cell for o in ndimage.find_objects(lab)])
    keep = np.zeros(n + 1, bool)
    keep[1:] = (area >= 5e4) | (ext >= 3000.0)
    return keep[lab]


RIVER_RIP_M = 300.0   # a riparian square this near a lake or a river is the river's own woods


def valley_grid(g, x0, z0, cell):
    """On the .vbevt's lattice: the ring's flat valley floors, smoothed 0..1 -- and (as attributes of the call, see
    evt) the valleys' irrigation PONDS and DITCH ROWS laid into them."""
    h, w = g.shape
    valley_grid.ponds = valley_grid.ditches = np.zeros((h, w), bool)
    if not DEM or not TAHOE:
        return np.zeros((h, w), np.float32)
    hd = open(DEM, 'rb').read(104)
    W, H = struct.unpack('<ii', hd[8:16])
    d = np.memmap(DEM, np.float32, 'r', 104, (H, W))
    xw = x0 + (np.arange(w) + 0.5) * cell
    zw = z0 + (np.arange(h) + 0.5) * cell
    ii, jj = np.round(xw + W / 2).astype(np.int64), np.round(zw + H / 2).astype(np.int64)
    okx = (ii >= 0) & (ii < W)
    el = np.full((h, w), np.nan, np.float32)
    for r in np.nonzero((jj >= 0) & (jj < H))[0]:
        el[r, okx] = np.asarray(d[jj[r]])[ii[okx]]
    have = ~np.isnan(el)
    els = ndimage.gaussian_filter(np.where(have, el, 9999.0), 1.0)
    gy, gx = np.gradient(els, cell)
    slope = np.hypot(gx, gy)
    X, Z = np.meshgrid(xw, zw)
    ring = (np.abs(X) >= 20000.0) | (np.abs(Z) >= 20000.0)
    # (the Great Basin side only, east of the middle: the west slope's few flat canyon bottoms below 1,560 m are its own)
    # ...ONLY WHAT PEOPLE MADE OF IT (user 2026-10-24: "its like theres no lidar data in the east of the map"): the
    # first rule took every flat floor below 1,560 m that was not water or forest -- the natural big sagebrush flats
    # with it, so their lidar trees (tall sagebrush, bitterbrush, junipers) were dropped as planted and their ground
    # repainted: 90% of a Carson Valley window's trees gone. Now a floor square is the valley only where LANDFIRE has
    # the farms, the towns, the irrigated "marsh" and the planted grass on it; the wild sagebrush keeps its own.
    v = have & ring & (X > 0) & (els < VALLEY_ASL) & (slope < VALLEY_SLOPE) & np.isin(g, VALLEY_FIELDS)
    v = ndimage.binary_closing(ndimage.binary_opening(v, iterations=1), iterations=2) & have & ring
    # ...AND WHAT THE FARMS LEFT IN THEM (user 2026-10-24, Carson Valley: "theres literally nothing here" -- straight
    # green and red lines and a rectangular pond on the old fields): LANDFIRE's riparian squares more than 300 m from a
    # lake or a river are the woods along the IRRIGATION DITCHES, and its small open water the irrigation PONDS -- on the
    # valley floor (within 300 m of it) they are laid as the valley too. The Carson River's own woods, Washoe Lake and
    # every pond off the valleys (the Sierra's tarns) stay as they are.
    kw = kept_water(g, cell)
    zone = ndimage.binary_dilation(v, iterations=int(round(300.0 / cell))) & ring & (X > 0)
    near_w = ndimage.binary_dilation(kw, iterations=int(round(RIVER_RIP_M / cell)))
    ditches = zone & np.isin(g, RIPARIAN + (9003, 9019, 9022)) & ~near_w
    ponds = zone & (g == 7292) & ~kw
    valley_grid.ponds, valley_grid.ditches = ponds, ditches
    v = v | ditches | ponds
    print('valleys: %.1f km2 of flat valley floor in the ring (%.1f km2 of ditch rows, %.1f ha of ponds laid into it)' %
          (v.sum() * cell * cell / 1e6, ditches.sum() * cell * cell / 1e6, ponds.sum() * cell * cell / 1e4), flush=True)
    return ndimage.gaussian_filter(v.astype(np.float32), 1.0)


_evt = None


def evt():
    """The .vbevt's developed squares, smoothed: (field, its UTM NW corner, its cell)."""
    global _evt
    if _evt is None:
        b = open(EVT, 'rb').read()
        w, h, x0, z0, cell = struct.unpack('<ii3f', b[8:28])
        g = np.frombuffer(b[28:28 + 2 * w * h], np.int16).reshape(h, w)
        vf = valley_grid(g, x0, z0, cell)
        ponds, ditches = valley_grid.ponds, valley_grid.ditches   # (the valleys' farm leftovers, laid as the valley)
        f = np.maximum(ndimage.gaussian_filter(dev_codes(g).astype(np.float32), 0.7), vf)
        # LANDFIRE's open water, 90 m round, smoothed (its 30 m squares left stair-stepped water edges) -- not the
        # valleys' irrigation ponds: their photo's "water" is land now
        wet = ndimage.gaussian_filter(ndimage.binary_dilation((g == 7292) & ~ponds, iterations=3).astype(np.float32), 1.0)
        # ...and NEAR a town (~150 m): a park, a lawn, a cemetery's trees inside Carson City are not the wild ground
        # round it -- only the far side of this feeds the mix (else the desert town grows forest smudges)
        near = ndimage.gaussian_filter((dev_codes(g) | (vf > 0.5)).astype(np.float32), 4.0)
        # ...the ROAD corridors (7299, 30 m round, the edge smoothed: tools/naturalize.roads), FARM LAND and the
        # RIPARIAN woods (the river's own cottonwoods and willows: never dropped as planted trees)
        road = ndimage.gaussian_filter((g == 7299).astype(np.float32), 0.7)   # (no wider: 30 m round took 336 km2)
        # ...and THE RIVER'S FLOODPLAIN (user 2026-10-24, the squares left in Carson Valley: LANDFIRE's "emergent marsh"
        # there is the flood-irrigated hay, field by field): a valley's wet meadow lies along its river, ~600 m either
        # side of the open water and the riverside woods, smoothed -- not on the old fields' rectangles
        rip = np.isin(g, RIPARIAN) & ~ditches   # (the ditch rows are no river's: their trees go as planted)
        river = ndimage.gaussian_filter(ndimage.binary_dilation((((g == 7292) & ~ponds) | rip), iterations=20)
                                        .astype(np.float32), 3.0)
        _evt = (f, CE + x0, CN - z0, cell, wet, near, np.isin(g, MARSH), vf, road, (g >= 7960) & (g <= 7999),
                rip, river)
    return _evt


def vnoise(x, y, salt):
    """Value noise on the unit lattice, -0.5..0.5 (x, y float64 arrays)."""
    fx, fy = np.floor(x), np.floor(y)
    tx, ty = x - fx, y - fy
    sx, sy = tx * tx * (3 - 2 * tx), ty * ty * (3 - 2 * ty)
    ix, iy = fx.astype(np.int64).astype(np.uint32), fy.astype(np.int64).astype(np.uint32)

    def hh(a, b):
        with np.errstate(over='ignore'):
            q = (a * np.uint32(0x8da6b343)) ^ (b * np.uint32(0xd8163841)) ^ np.uint32((salt * 0xcb1ab31f) & 0xFFFFFFFF)
            q ^= q >> np.uint32(15); q *= np.uint32(0x2c1b3c6d); q ^= q >> np.uint32(12); q *= np.uint32(0x297a2d39)
            q ^= q >> np.uint32(15)
        return (q & np.uint32(0xFFFF)).astype(np.float32) / 65535.0 - 0.5

    one = np.uint32(1)
    a0 = hh(ix, iy) + (hh(ix + one, iy) - hh(ix, iy)) * sx
    a1 = hh(ix, iy + one) + (hh(ix + one, iy + one) - hh(ix, iy + one)) * sx
    return (a0 + (a1 - a0) * sy).astype(np.float32)


def fbm(E, N, scale, salt):
    """Two octaves (scale, scale / 3) -- about normal, sd ~0.2."""
    return vnoise(E / scale, N / scale, salt) + 0.5 * vnoise(E / (scale / 3), N / (scale / 3), salt + 1)


FBM_SD = None


def uniform(E, N, scale, salt):
    """fbm made ~uniform 0..1 (its own measured spread), so a mix's shares come out as they are."""
    global FBM_SD
    if FBM_SD is None:
        r = np.random.default_rng(1)
        s = fbm(r.uniform(0, 1e5, 200000), r.uniform(0, 1e5, 200000), 10.0, 7)
        FBM_SD = float(s.std())
    return special.ndtr(fbm(E, N, scale, salt) / FBM_SD)


def dev_at(E, N):
    """Developed? at UTM E, N (arrays): the smoothed 30 m squares read through a wandering edge."""
    f, eE, eN, cell = evt()[:4]
    u = (E - eE) / cell - 0.5
    v = (eN - N) / cell - 0.5
    val = ndimage.map_coordinates(f, [v.ravel(), u.ravel()], order=1, mode='nearest').reshape(np.shape(E))
    return val + 0.6 * fbm(E, N, 25.0, 31) > 0.5


def field_at(k, E, N):
    """evt()[k] read bilinearly at UTM E, N."""
    e = evt()
    u = (E - e[1]) / e[3] - 0.5
    v = (e[2] - N) / e[3] - 0.5
    return ndimage.map_coordinates(e[k], [np.ravel(v), np.ravel(u)], order=1, mode='nearest').reshape(np.shape(E))


def wet_at(E, N):
    """Real water near (LANDFIRE's open water within 90 m) at UTM E, N."""
    return field_at(4, E, N) > 0.5


def valley_at(E, N):
    """One of the ring's valley floors at UTM E, N."""
    return field_at(7, E, N) > 0.5


def grid_at(k, E, N):
    """evt()[k], a 30 m grid of LANDFIRE squares, at UTM E, N (nearest)."""
    e = evt()
    m = e[k]
    u = np.clip(((E - e[1]) / e[3]).astype(np.int64), 0, m.shape[1] - 1)
    v = np.clip(((e[2] - N) / e[3]).astype(np.int64), 0, m.shape[0] - 1)
    return m[v, u]


def marsh_at(E, N):
    """LANDFIRE's marsh or wet meadow at UTM E, N (its 30 m squares)."""
    return grid_at(6, E, N)


def farm_at(E, N):
    return grid_at(9, E, N)


def planted_at(E, N):
    """A tree here was planted (user 2026-10-24: the windbreaks' straight rows): the ring's farm land and valley floors,
    and the Great Basin side's towns (east of tahoe40's square) -- not the riparian woods, not the forest towns' pines."""
    if not TAHOE:   # another place: its farm land and its towns' planted trees, the riparian woods kept
        return (farm_at(E, N) | dev_at(E, N)) & ~grid_at(10, E, N)
    east = (E - CE) > 20000.0
    return in_ring(E, N) & (valley_at(E, N) | farm_at(E, N) | (east & dev_at(E, N))) & ~grid_at(10, E, N)


def wild_at(E, N):
    """Far enough from any town (~150 m) to be the wild ground a town's mix is drawn from."""
    _, eE, eN, cell, _, near = evt()[:6]
    u = (E - eE) / cell - 0.5
    v = (eN - N) / cell - 0.5
    return ndimage.map_coordinates(near, [v.ravel(), u.ravel()], order=1, mode='nearest').reshape(np.shape(E)) < 0.03


def bilerp(grid, fy, fx, idx=None):
    """grid [by, bx, ...] at fractional square coords (cell centres at .5): bilinear, edges held; with idx, only
    grid[by, bx, idx] (one class's row a cell -- the whole 9 x 16 a cell is gigabytes in a town)."""
    gy, gx = grid.shape[0], grid.shape[1]
    y = np.clip(fy - 0.5, 0, gy - 1)
    x = np.clip(fx - 0.5, 0, gx - 1)
    y0, x0 = np.minimum(y.astype(np.int64), gy - 2), np.minimum(x.astype(np.int64), gx - 2)
    g = (lambda a, b: grid[a, b]) if idx is None else (lambda a, b: grid[a, b, idx])
    v = g(y0, x0)
    sh = (len(y0),) + (1,) * (v.ndim - 1)
    ty, tx = (y - y0).reshape(sh).astype(np.float32), (x - x0).reshape(sh).astype(np.float32)
    return ((v * (1 - tx) + g(y0, x0 + 1) * tx) * (1 - ty) + (g(y0 + 1, x0) * (1 - tx) + g(y0 + 1, x0 + 1) * tx) * ty)


def spread(num, wt):
    """A normalised blur: each square's mix from its natural neighbours, wider until there is enough of it."""
    out = np.zeros_like(num)
    done = np.zeros(wt.shape, bool)
    for s in (1.0, 3.0, 8.0, 25.0):
        w = ndimage.gaussian_filter(wt, s, mode='nearest')
        n = np.stack([ndimage.gaussian_filter(num[..., c], s, mode='nearest') for c in range(num.shape[-1])], -1)
        ok = (w > 0.25 * B * B * 0.05) & ~done
        out[ok] = n[ok] / w[ok][:, None]
        done |= ok
    out[~done] = num.sum((0, 1)) / max(1.0, wt.sum())
    return out


def roads(prefix, e0, n1):
    """ROAD BEDS OUT OF THE GROUND (user 2026-10-24: "the earth in its raw form" -- I-580's and US-50's cuts and fills
    read as straight lines across the valleys): inside LANDFIRE's road corridors the bare earth is laid again from the
    ground either side of them -- a normalised blur that ignores the corridor itself, at 5 m, ROAD_SIGMA wide -- blended
    in by the corridor's smoothed edge. Water is never moved."""
    t0 = time.time()
    W, H = struct.unpack('<ii', open(prefix + '.vbdem', 'rb').read(16)[8:16])
    dem = np.memmap(prefix + '.vbdem', np.float32, 'r+', 104, (H, W))
    cov = np.memmap(prefix + '.vbcov', np.uint8, 'r', COV_HDR, (2, H, W))
    D = 5                                   # the interpolation's cell, m
    S, PAD = 1000, int(4 * ROAD_SIGMA)      # rows a band, and the rows read round it (multiples of D)
    E = e0 + np.arange(W, dtype=np.float64) + 0.5
    moved, worst = 0, 0.0
    for j0 in range(0, H, S):
        j1 = min(H, j0 + S)
        a0, a1 = max(0, j0 - PAD), min(H, j1 + PAD)
        a1 = a0 + ((a1 - a0) // D) * D if a1 < H else a1
        N = n1 - np.arange(a0, a1, dtype=np.float64)[:, None] - 0.5
        a = field_at(8, np.broadcast_to(E, (a1 - a0, W)), np.broadcast_to(N, (a1 - a0, W))).astype(np.float32)
        if a.max() < 0.05:
            continue
        d = np.array(dem[a0:a1])
        keep = ((a < 0.05) & ((np.array(cov[0, a0:a1]) >> 4) != WATER)).astype(np.float32)
        h, w = (a1 - a0) // D, W // D
        dw = (d[:h * D, :w * D] * keep[:h * D, :w * D]).reshape(h, D, w, D).sum((1, 3))
        ww = keep[:h * D, :w * D].reshape(h, D, w, D).sum((1, 3))
        sg = ROAD_SIGMA / D
        num, den = ndimage.gaussian_filter(dw, sg), ndimage.gaussian_filter(ww, sg)
        fill5 = np.where(den > 1e-3, num / np.maximum(den, 1e-6), 0.0).astype(np.float32)
        ok5 = (den > 1e-3).astype(np.float32)
        fill = ndimage.zoom(fill5, D, order=1)[:a1 - a0, :W]
        ok = ndimage.zoom(ok5, D, order=1)[:a1 - a0, :W]
        if fill.shape != d.shape:   # (the band's last few columns / rows past the 5 m grid: the ground as it is)
            fill = np.pad(fill, ((0, d.shape[0] - fill.shape[0]), (0, d.shape[1] - fill.shape[1])), mode='edge')
            ok = np.pad(ok, ((0, d.shape[0] - ok.shape[0]), (0, d.shape[1] - ok.shape[1])), mode='edge')
        k = slice(j0 - a0, j1 - a0)
        water = (np.array(cov[0, j0:j1]) >> 4) == WATER
        blend = np.clip(a[k] * 1.5, 0.0, 1.0) * (ok[k] > 0.99) * ~water
        blend *= np.clip((ROAD_MAX - np.abs(fill[k] - d[k])) / (ROAD_MAX - ROAD_FULL), 0.0, 1.0)
        new = d[k] * (1.0 - blend) + fill[k] * blend
        moved += int((blend > 0.01).sum())
        worst = max(worst, float(np.abs(new - d[k]).max()))
        dem[j0:j1] = new.astype(np.float32)
    dem.flush()
    print('roads: %.1f km2 of road bed laid from the ground beside it, the most moved %.1f m (%.0f s)' %
          (moved / 1e6, worst, time.time() - t0), flush=True)


def run(prefix, e0, n1, dem=None):
    t0 = time.time()
    set_dem(dem or prefix + '.vbdem')   # (the BLOCK's: its middle is world 0 -- a section's own is not)
    roads(prefix, e0, n1)
    set_dem(dem or prefix + '.vbdem')   # (...and every mask after reads the ground without them)
    fc = open(prefix + '.vbcov', 'r+b')
    hdr = fc.read(COV_HDR)
    W, H = struct.unpack('<ii', hdr[8:16])
    cov = np.memmap(prefix + '.vbcov', np.uint8, 'r+', COV_HDR, (2, H, W))
    ndv = np.memmap(prefix + '.vbndvi', np.uint8, 'r+', NDVI_HDR, (H, W))
    fc.close()
    gy, gx = -(-H // B), -(-W // B)
    # -- PASS 1: every natural cell counted into its 150 m square ---------------------------------------------------------
    cnt = np.zeros((gy, gx, NCLS), np.float64)          # class counts
    col = np.zeros((gy, gx, NCLS * NCOL), np.float64)    # colour counts a class
    nds = np.zeros((gy, gx, NCLS), np.float64)          # NDVI sums a class
    ndev = nmarsh = 0
    E = e0 + np.arange(W, dtype=np.float64) + 0.5
    devrows = {}
    for j0 in range(0, H, STRIP):
        j1 = min(H, j0 + STRIP)
        N = n1 - np.arange(j0, j1, dtype=np.float64)[:, None] - 0.5
        EE, NN = np.broadcast_to(E, (j1 - j0, W)), np.broadcast_to(N, (j1 - j0, W))
        dev = dev_at(EE, NN)
        c = cov[0, j0:j1]
        cls, clr = c >> 4, c & 15
        nat = ~dev & (cls != WATER) & (cls != UNKNOWN) & wild_at(EE, NN)
        key = ((np.arange(j0, j1) // B)[:, None] * gx + (np.arange(W) // B)[None, :])[nat]
        k9 = key * NCLS + cls[nat]
        cnt.reshape(-1)[:] += np.bincount(k9, minlength=gy * gx * NCLS)
        nds.reshape(-1)[:] += np.bincount(k9, weights=ndv[j0:j1][nat].astype(np.float64) / 127.5 - 1.0,
                                         minlength=gy * gx * NCLS)
        col.reshape(-1)[:] += np.bincount(k9 * NCOL + clr[nat], minlength=gy * gx * NCLS * NCOL)
        # ...and STRAY "water" -- not near real open water -- in a marsh (wet meadow) or anywhere in the ring
        mw = ~dev & (cls == WATER)
        if mw.any():
            mw &= marsh_at(EE, NN) | in_ring(EE, NN)
        if mw.any():
            mw &= ~wet_at(EE, NN)
        if dev.any() or mw.any():
            devrows[j0] = (np.packbits(dev, axis=1), np.packbits(mw, axis=1))
            ndev += int(dev.sum())
            nmarsh += int(mw.sum())
    print('pass 1: %.1f%% of the block developed, %d marsh "water" cells (%.0f s)' %
          (100.0 * ndev / (W * H), nmarsh, time.time() - t0), flush=True)
    if not ndev and not nmarsh:
        return
    # -- THE MIX of each square, spread into the towns -----------------------------------------------------------------
    wt = cnt.sum(-1)
    for c in (WATER, SNOW, UNKNOWN):
        cnt[..., c] = 0
    pc = spread(cnt, wt)
    pc /= np.maximum(pc.sum(-1, keepdims=True), 1e-9)
    nd = spread(nds, wt) / np.maximum(spread(cnt, wt), 1e-9)
    pcol = spread(col, wt).reshape(gy, gx, NCLS, NCOL)
    pcol /= np.maximum(pcol.sum(-1, keepdims=True), 1e-9)
    cdf = np.cumsum(pc, -1).astype(np.float32)
    ccdf = np.cumsum(pcol, -1).astype(np.float32)
    nd = nd.astype(np.float32)
    # -- PASS 2: every developed cell drawn from its square's mix ------------------------------------------------------
    t1 = time.time()
    changed = np.zeros(NCLS, np.int64)
    pools = 0
    for j0, (packed, packedM) in devrows.items():
        j1 = min(H, j0 + STRIP)
        dev = np.unpackbits(packed, axis=1, count=W).astype(bool)
        c = np.array(cov[0, j0:j1])
        cls = c >> 4
        jj, ii = np.nonzero(dev)
        cl = cls[jj, ii]
        pool = (cl == WATER) & ~wet_at(e0 + ii + 0.5, n1 - (jj + j0) - 0.5)
        take = (cl != WATER) | pool
        jj, ii = jj[take], ii[take]
        pools += int(pool.sum())
        nDev = len(jj)
        jm, im = np.nonzero(np.unpackbits(packedM, axis=1, count=W).astype(bool))   # the marshes' wet meadow
        jj, ii = np.concatenate([jj, jm]), np.concatenate([ii, im])
        Ec, Nc = e0 + ii + 0.5, n1 - (jj + j0) - 0.5
        fy, fx = (jj + j0 + 0.5) / B, (ii + 0.5) / B
        u1 = uniform(Ec, Nc, 14.0, 41)
        nc = (bilerp(cdf, fy, fx) < u1[:, None]).sum(-1).clip(0, NCLS - 1)
        # a valley floor is laid as the valley: sagebrush, bare patches, some meadow -- not the hills' rock round it
        vl = valley_at(Ec, Nc) | (farm_at(Ec, Nc) & in_ring(Ec, Nc))   # (a farm square off the valley mask too)
        nc[vl] = np.where(u1[vl] < 0.7, DRY, np.where(u1[vl] < 0.95, BARE, MEADOW))   # (off the floodplain: sagebrush)
        # a valley's wet meadow is its river's floodplain (a ragged edge), not LANDFIRE's marsh squares -- those are its
        # irrigated fields; a stray water's ground off the valleys is meadow where LANDFIRE has marsh
        flood = vl & (field_at(11, Ec, Nc) + 0.5 * fbm(Ec, Nc, 60.0, 71) > 0.5)
        nc[flood] = np.where(u1[flood] < 0.85, MEADOW, DRY)
        ms = marsh_at(Ec, Nc) & ~vl
        ms[:nDev] = False
        nc[ms] = MEADOW
        u2 = uniform(Ec, Nc, 3.0, 53)   # the photo's own grain: a shrub, a stone, a bare patch a metre or two
        cc = bilerp(ccdf, fy, fx, nc)
        ncol = (cc < u2[:, None]).sum(-1).clip(0, NCOL - 1)
        nv = bilerp(nd, fy, fx, nc) + 0.12 * fbm(Ec, Nc, 6.0, 67)
        c[jj, ii] = ((nc << 4) | ncol).astype(np.uint8)
        cov[0, j0:j1] = c
        sh = np.array(cov[1, j0:j1])
        sh[jj, ii] = np.where(cls[jj, ii] == WATER, 0, sh[jj, ii])   # a pool's cells: land, no shore
        cov[1, j0:j1] = sh
        n = np.array(ndv[j0:j1])
        n[jj, ii] = np.clip(np.rint((nv + 1.0) * 127.5), 0, 255).astype(np.uint8)
        ndv[j0:j1] = n
        changed += np.bincount(nc, minlength=NCLS)
    cov.flush(), ndv.flush()
    names = ['unknown', 'forest', 'meadow', 'rock', 'snow', 'water', 'bare', 'dry', 'aspen floor']
    tot = max(1, changed.sum())
    print('pass 2: %d cells made natural (%s); %d pool cells made land (%.0f s)' %
          (tot, ', '.join('%s %.1f%%' % (names[k], 100.0 * changed[k] / tot) for k in range(NCLS) if changed[k]), pools,
           time.time() - t1), flush=True)


if __name__ == '__main__':
    run(sys.argv[1], float(sys.argv[2]), float(sys.argv[3]), sys.argv[4] if len(sys.argv) > 4 else None)
