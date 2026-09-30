"""LANDFIRE Existing Vegetation Type -> the engine's forest.vbveg.

    python tools/evt2veg.py SRCDIR OUT.vbveg [--cell 10] [--year 2025]

    python tools/evt2veg.py C:/voxelbit/source/landfire assets/dem/forest.vbveg

(Another agent's request 2026-09-27: "trees get their species from data instead
 of an elevation dice roll".)

WHAT IT READS. LANDFIRE EVT (Existing Vegetation Type, 30 m, CONUS, NAD83 /
Conus Albers EPSG:5070) through the public ArcGIS ImageServer on lfps.usgs.gov
-- no account, no GUI, no GDAL:

    https://lfps.usgs.gov/arcgis/rest/services/Landfire_LF{YEAR}/LF{YEAR}_EVT_CONUS/ImageServer/exportImage

one request per block, the bbox SNAPPED TO THE PRODUCT'S OWN 30 m LATTICE (cell
edges at 15 mod 30 in EPSG:5070) and the size set to one output pixel per
cell, so the server's nearest-neighbour "resampling" is the identity and every
value comes back exactly as published. The attribute table (VALUE -> EVT_NAME,
EVT_PHYS, EVT_GP_N, SAF_SRM, ...) is landfire.gov's CSV for the same year:

    https://www.landfire.gov/sites/default/files/CSV/LF{YEAR}/LF{YEAR}_EVT.csv   (2025)
    https://www.landfire.gov/sites/default/files/CSV/{YEAR}/LF{YEAR}_EVT.csv     (2024)

Raw downloads stay in SRCDIR (not in git): {block}_LF{YEAR}_EVT.tif,
LF{YEAR}_EVT.csv. Files already there are not fetched again.

LF 2025 IS RELEASED BY GEOAREA through 2026 (SW in April, NW in June, the rest
of CONUS -- North Central, which holds Minnesota -- in November), so a block
whose LF 2025 raster comes back mostly nodata falls back to the previous
year's. Which year each block used is printed and written into the group
table's provenance line.

THE WORLD'S FRAME. The --tahoe world is tools/vbjoin.cpp's join of three
rocky2vb blocks (2026-09-27: the oak block was added WEST of the other two),
each laid out on
    +proj=tmerc +lat_0=LAT0 +lon_0=LON0 +k=1 +datum=WGS84
x east, z SOUTH, centred on the block (tools/rockybridge/rocky2vb.cpp). The
joined grid is 16000 x 6000 m and the engine centres the world on it (shrink 1
under --tahoe). The block ranges are READ from the join's own sidecar,
assets/dem/forest.vbjoin (vbjoin writes it), so
    oak   (42.835 N, 88.4485 W, 5000 x 6000)   world x = tm_x - 5500   (-8000 .. -3000)
    bwca  (47.9483 N, 91.5368 W, 5000 x 6000)  world x = tm_x - 500    (-3000 ..  2000)
    tahoe (38.948 N, 120.127 W, 6000 x 6000)   world x = tm_x + 5000   ( 2000 ..  8000)
    all                                        world z = -tm_y         (-3000 ..  3000)
(before the oak block: bwca -5500..-500, tahoe -500..5500 -- the whole old
world moved +2500 when the grid grew west and re-centred). That is the same
chain lpc2trees.cpp uses for forest.vbtrees -- checked here against the
lon/lat and block x lpc2trees wrote into each block's *_trees.csv (always,
before anything is written). NAD83 is taken as WGS84 (about a metre; a
thirtieth of a cell).

THE OUTPUT GRID is world-aligned at --cell m (10 by default). The Albers
lattice is rotated against the world by the meridian convergence (about 14.6
degrees at Tahoe, 2.6 in Minnesota), so a 30 m world grid would alias it; each
10 m cell takes the EVT pixel under its centre (nearest), which keeps the
product's own class boundaries to within a cell. A cell reads the raster of
the block its world x falls in.

THE GROUPS. Every EVT class LANDFIRE maps in these windows is assigned to
one of <= 64 FOREST GROUPS (GROUPS below, by EVT value, per side), each with species
weights for the seven Sierra conifers pinegen draws (Jeffrey, lodgepole,
western white pine, red fir -- which also draws white fir --, sugar pine,
whitebark, mountain hemlock), a broadleaf share and an aspen share of it
(paper birch = the rest), and flags for what the ground is. EVERY group has
weights, not only the forests: a measured crown on a cliff or in chaparral is
real and needs a species. On the birch side the conifer weights name
LOOK-ALIKES (flag STANDIN) -- see the note over GROUPS. An EVT value with no
rule stops the tool BY NAME: it is a class nobody has given a species mix, and
guessing one is exactly the dice roll this file exists to replace.

THE OAK SIDE (Kettle Moraine, Wisconsin; 2026-09-27) carries a THIRD set of
weights, oak[6] -- white oak, bur oak, northern red oak, black oak, shagbark
hickory, other hardwood (black cherry / basswood / sugar maple / ash) -- for
its broadleaf trees, and the flag OAK: on an OAK group the broadleaf share is
aspen (`aspen` of it) and oak[] (the rest), NOT paper birch. Its conifer
weights are look-alikes (flag STANDIN) for the few conifers there: red pine
plantations -> Jeffrey, eastern white pine -> western white pine, tamarack
and eastern red cedar -> mountain hemlock. The oak side's EVT values are
mapped by their OWN table (OAK_EVT), so a class both regions share (ruderal
meadow, pasture) takes the oak side's group there and the boreal one in
Minnesota.

A SECOND LAYER holds, for every cell, the nearest FOREST group within NEAR_M
(300 m), never across a seam -- what a tree on rock, meadow, shore or road
ground takes its species from.

FORMAT (little-endian, packed; src/world/vegmap.h reads it):
    char     magic[8]    "VBVEG01" + NUL
    int32    version     2   (1: the same without oak[6] -- 92-byte records;
                              vegmap.h reads both)
    int32    w, h        cells east, south
    int32    groups      number of group records (<= 255; ids are 1-based)
    float    x0, z0      world metres of the grid's north-west corner (cell 0,0's edge)
    float    cell        metres per cell (world metres at shrink 1)
    float    nearM       reach of the nearest-forest layer
    char     source[64]  provenance, NUL-terminated
    uint8    id[w*h]     row-major, row 0 = north (smallest z); 0 = no data
    uint8    near[w*h]   nearest FOREST group within nearM, same side of the seam; 0 = none
    groups x record (116 bytes; 92 in version 1):
        char     name[48]    NUL-padded
        float    conifer[7]  Jeffrey, lodgepole, white pine, red fir, sugar pine, whitebark, hemlock
                             (sum 1; all 0 for water / developed)
        float    aspen       share of the broadleaf trees that are quaking aspen (paper birch the
                             rest -- or, on an OAK group, oak[] the rest)
        float    broadleaf   share of all trees that are broadleaf; 1 - this is conifer
        uint32   flags       1 FOREST, 2 WET, 4 BARE, 8 WATER, 16 SHRUB, 32 HERB,
                             64 DEVELOPED, 128 STANDIN, 256 OAK, 512 DESERT
        int32    evtCount    EVT classes folded into the group
        float    oak[6]      (version 2) white oak, bur oak, northern red oak, black oak,
                             shagbark hickory, other hardwood; sum 1 on OAK groups, else 0.
                             ON A DESERT GROUP the same six floats are the PLANT MIX
                             (desert.h's DesertMix): saguaro, organ pipe, cholla and prickly
                             pear, desert tree (palo verde / ironwood / mesquite), shrub
                             (creosote / bursage / brittlebush / jojoba), ocotillo and barrel
Group id g (1-based) is record g-1.
"""
import csv, math, os, struct, sys, urllib.parse, urllib.request, zlib

# ---------------------------------------------------------------- projections
A_WGS = 6378137.0
F_WGS = 1.0 / 298.257223563
F_GRS = 1.0 / 298.257222101   # GRS80 (NAD83)


class TMerc:
    """Transverse Mercator, Krueger series to n^4 (sub-millimetre within a few
    hundred km of the meridian): +proj=tmerc +lat_0 +lon_0 +k=1 on WGS84."""

    def __init__(self, lat0, lon0, a=A_WGS, f=F_WGS, k0=1.0):
        n = f / (2 - f)
        self.lon0 = math.radians(lon0)
        self.k0 = k0
        self.A = a / (1 + n) * (1 + n * n / 4 + n ** 4 / 64)
        self.e = math.sqrt(f * (2 - f))
        self.al = [n / 2 - 2 * n * n / 3 + 5 * n ** 3 / 16 + 41 * n ** 4 / 180,
                   13 * n * n / 48 - 3 * n ** 3 / 5 + 557 * n ** 4 / 1440,
                   61 * n ** 3 / 240 - 103 * n ** 4 / 140,
                   49561 * n ** 4 / 161280]
        self.be = [n / 2 - 2 * n * n / 3 + 37 * n ** 3 / 96 - n ** 4 / 360,
                   n * n / 48 + n ** 3 / 15 - 437 * n ** 4 / 1440,
                   17 * n ** 3 / 480 - 37 * n ** 4 / 840,
                   4397 * n ** 4 / 161280]
        self.de = [2 * n - 2 * n * n / 3 - 2 * n ** 3 + 116 * n ** 4 / 45,
                   7 * n * n / 3 - 8 * n ** 3 / 5 - 227 * n ** 4 / 45,
                   56 * n ** 3 / 15 - 136 * n ** 4 / 35,
                   4279 * n ** 4 / 630]
        self.y0 = 0.0
        self.y0 = self.fwd(lat0, lon0)[1]

    def fwd(self, lat, lon):
        phi, lam = math.radians(lat), math.radians(lon) - self.lon0
        e = self.e
        t = math.sinh(math.atanh(math.sin(phi)) - e * math.atanh(e * math.sin(phi)))
        xi_, eta_ = math.atan2(t, math.cos(lam)), math.atanh(math.sin(lam) / math.sqrt(1 + t * t))
        xi, eta = xi_, eta_
        for j, a in enumerate(self.al, 1):
            xi += a * math.sin(2 * j * xi_) * math.cosh(2 * j * eta_)
            eta += a * math.cos(2 * j * xi_) * math.sinh(2 * j * eta_)
        return self.k0 * self.A * eta, self.k0 * self.A * xi - self.y0

    def inv(self, x, y):
        xi, eta = (y + self.y0) / (self.k0 * self.A), x / (self.k0 * self.A)
        xi_, eta_ = xi, eta
        for j, b in enumerate(self.be, 1):
            xi_ -= b * math.sin(2 * j * xi) * math.cosh(2 * j * eta)
            eta_ -= b * math.cos(2 * j * xi) * math.sinh(2 * j * eta)
        chi = math.asin(math.sin(xi_) / math.cosh(eta_))
        phi = chi
        for j, d in enumerate(self.de, 1):
            phi += d * math.sin(2 * j * chi)
        lam = self.lon0 + math.atan2(math.sinh(eta_), math.cos(xi_))
        return math.degrees(phi), math.degrees(lam)


class Albers:
    """EPSG:5070, NAD83 / Conus Albers (Snyder 14-3..14-12, ellipsoidal)."""

    def __init__(self, lat1=29.5, lat2=45.5, lat0=23.0, lon0=-96.0, a=A_WGS, f=F_GRS):
        self.a, self.e2 = a, f * (2 - f)
        self.e = math.sqrt(self.e2)
        self.lon0 = math.radians(lon0)
        m1, m2 = self.m(math.radians(lat1)), self.m(math.radians(lat2))
        q1, q2, q0 = self.q(math.radians(lat1)), self.q(math.radians(lat2)), self.q(math.radians(lat0))
        self.n = (m1 * m1 - m2 * m2) / (q2 - q1)
        self.C = m1 * m1 + self.n * q1
        self.rho0 = a * math.sqrt(self.C - self.n * q0) / self.n

    def m(self, p):
        return math.cos(p) / math.sqrt(1 - self.e2 * math.sin(p) ** 2)

    def q(self, p):
        s, e = math.sin(p), self.e
        return (1 - self.e2) * (s / (1 - self.e2 * s * s) - 1 / (2 * e) * math.log((1 - e * s) / (1 + e * s)))

    def fwd(self, lat, lon):
        rho = self.a * math.sqrt(self.C - self.n * self.q(math.radians(lat))) / self.n
        th = self.n * (math.radians(lon) - self.lon0)
        return rho * math.sin(th), self.rho0 - rho * math.cos(th)


# ---------------------------------------------------------------- the blocks
# name, lat0, lon0, size x, size z, world x = tm_x + dx, world x range owned.
# dx and the range are FILLED IN FROM THE JOIN'S SIDECAR (read_join, below);
# the values here are the layout before the oak block, used only if there is
# no sidecar.
BLOCKS = [
    ["desert", 32.0450, -112.7250, 5000.0, 6000.0, None, None],   # Ajo Range, Organ Pipe Cactus NM
    ["swamp", 33.8000, -80.7900, 5000.0, 6000.0, None, None],     # Congaree National Park, SC (was Lake Fausse Pointe, LA)
    ["oak", 35.4700, -83.7200, 5000.0, 6000.0, None, None],   # Hazel Creek, Great Smoky Mountains
    ["bwca", 47.9483, -91.5368, 5000.0, 6000.0, -3000.0, (-5500.0, -500.0)],
    ["tahoe", 38.948, -120.127, 6000.0, 6000.0, 2500.0, (-500.0, 5500.0)],
]
WORLD_X0, WORLD_X1, WORLD_Z0, WORLD_Z1 = -5500.0, 5500.0, -3000.0, 3000.0
JOIN = "assets/dem/forest.vbjoin"
# lpc2trees' per-tree CSV for each block (lon/lat and block x of every crown):
# the world mapping is checked against it before anything is written.
TREE_CSV = {"desert": "C:/voxelbit/source/sonoran/lpc/desert_trees.csv",
            "swamp": "C:/voxelbit/source/congaree/lpc/swamp_trees.csv",   # Congaree since 2026-09-29
            "oak": "C:/voxelbit/source/smokies/lpc/oak_trees.csv",
            "bwca": "C:/voxelbit/source/bwca/lpc/bwca_trees.csv",
            "tahoe": "C:/voxelbit/source/tahoe/lpc/tahoe_trees.csv"}


def read_join(path):
    """Block world ranges from tools/vbjoin.cpp's sidecar (VBJOIN1)."""
    global BLOCKS, WORLD_X0, WORLD_X1, WORLD_Z0, WORLD_Z1
    if not os.path.exists(path):
        BLOCKS = [b for b in BLOCKS if b[5] is not None]
        print("join   %s missing -- the two-block layout" % path)
        return
    rng = {}
    with open(path) as f:
        head = f.readline().split()
        if not head or head[0] != "VBJOIN1":
            raise SystemExit("%s: not a VBJOIN1 sidecar" % path)
        gw, gh = float(head[1]), float(head[2])
        for line in f:
            p = line.split()
            if len(p) == 5 and p[0] == "block":
                rng[p[1]] = (float(p[3]), float(p[4]))
    keep = []
    for b in BLOCKS:
        if b[0] not in rng:
            continue
        x0, x1 = rng[b[0]]
        if abs((x1 - x0) - b[3]) > 0.5:
            raise SystemExit("%s: block %s is %.0f m wide in the join, %.0f here" % (path, b[0], x1 - x0, b[3]))
        b[5] = 0.5 * (x0 + x1)   # the block is centred on its own tmerc
        b[6] = (x0, x1)
        keep.append(b)
    BLOCKS = sorted(keep, key=lambda b: b[6][0])
    WORLD_X0, WORLD_X1, WORLD_Z0, WORLD_Z1 = -0.5 * gw, 0.5 * gw, -0.5 * gh, 0.5 * gh
    print("join   %s: %s" % (path, "  ".join("%s %.0f..%.0f" % (b[0], b[6][0], b[6][1]) for b in BLOCKS)))
MARGIN_M = 600.0
NEAR_M = 300.0   # how far vegForestNear reaches from a forest cell
# LANDFIRE'S OWN REGISTRATION, measured by tests/veg_probe.cpp: its Open Water
# against the .vbcov's water (the lidar's hydro-flattened lakes, good to half
# a metre), IoU over shifts of +-90 m in 5 m steps. The chain here is exact
# -- 40 of 40 class-boundary pixels agree with the service's own identify,
# and the Albers matches its GeometryServer to a metre (the NAD83 datum) --
# but at Tahoe the map's water sits 30 m WEST and 10 m NORTH of the lidar's,
# the same on the whole side (IoU 0.800 -> 0.860) and on the inland tarns
# alone (0.659 -> 0.742): a one-pixel Landsat offset on steep shaded granite.
# The Boundary Waters peak at (-10, -10), IoU 0.842 -> 0.852, i.e. none: under
# half a cell. So a world point (x, z) reads the raster at (x + dx, z + dz).
# Override with --shift NAME DX DZ.
SHIFT = {"desert": (0.0, 0.0), "swamp": (0.0, 0.0), "oak": (0.0, 0.0), "bwca": (0.0, 0.0), "tahoe": (-30.0, -10.0)}
ALB = Albers()

SVC = "https://lfps.usgs.gov/arcgis/rest/services/Landfire_LF{y}/LF{y}_EVT_CONUS/ImageServer/exportImage"
CSV_URLS = ["https://www.landfire.gov/sites/default/files/CSV/LF{y}/LF{y}_EVT.csv",
            "https://www.landfire.gov/sites/default/files/CSV/{y}/LF{y}_EVT.csv"]


def http(url, dst):
    if os.path.exists(dst) and os.path.getsize(dst) > 0:
        return
    req = urllib.request.Request(url, headers={"User-Agent": "voxelbit-evt2veg"})
    with urllib.request.urlopen(req, timeout=300) as r:
        data = r.read()
    with open(dst + ".part", "wb") as f:
        f.write(data)
    os.replace(dst + ".part", dst)


def block_bbox(b):
    """The block (plus MARGIN_M) in EPSG:5070, snapped OUT to LANDFIRE's lattice."""
    name, lat0, lon0, sx, sz, dx, _ = b
    tm = TMerc(lat0, lon0)
    xs, ys = [], []
    for k in range(41):
        t = k / 40.0
        for (x, y) in ((-sx / 2 - MARGIN_M + t * (sx + 2 * MARGIN_M), -sz / 2 - MARGIN_M),
                       (-sx / 2 - MARGIN_M + t * (sx + 2 * MARGIN_M), sz / 2 + MARGIN_M),
                       (-sx / 2 - MARGIN_M, -sz / 2 - MARGIN_M + t * (sz + 2 * MARGIN_M)),
                       (sx / 2 + MARGIN_M, -sz / 2 - MARGIN_M + t * (sz + 2 * MARGIN_M))):
            X, Y = ALB.fwd(*tm.inv(x, y))
            xs.append(X)
            ys.append(Y)
    snap_lo = lambda v: math.floor((v - 15.0) / 30.0) * 30.0 + 15.0
    snap_hi = lambda v: math.ceil((v - 15.0) / 30.0) * 30.0 + 15.0
    return snap_lo(min(xs)), snap_lo(min(ys)), snap_hi(max(xs)), snap_hi(max(ys))


# ---------------------------------------------------------------- a tiny TIFF reader
def read_tiff_s16(path):
    """Single-band int16 TIFF as exportImage writes it: strips or tiles,
    uncompressed / deflate / LZW, optional horizontal predictor."""
    d = open(path, "rb").read()
    bo = {b"II": "<", b"MM": ">"}[d[:2]]
    off = struct.unpack(bo + "I", d[4:8])[0]
    n = struct.unpack(bo + "H", d[off:off + 2])[0]
    tags = {}
    tsz = {1: 1, 2: 1, 3: 2, 4: 4, 16: 8}
    tfmt = {1: "B", 2: "c", 3: "H", 4: "I", 16: "Q"}
    for k in range(n):
        e = off + 2 + 12 * k
        tag, typ, cnt = struct.unpack(bo + "HHI", d[e:e + 8])
        if typ not in tsz:
            continue
        size = tsz[typ] * cnt
        p = e + 8 if size <= 4 else struct.unpack(bo + "I", d[e + 8:e + 12])[0]
        tags[tag] = struct.unpack(bo + tfmt[typ] * cnt, d[p:p + size]) if typ != 2 else d[p:p + size]
    W, H = tags[256][0], tags[257][0]
    bps = tags.get(258, (16,))[0]
    comp = tags.get(259, (1,))[0]
    pred = tags.get(317, (1,))[0]
    fmt = tags.get(339, (2,))[0]
    if bps != 16 or tags.get(277, (1,))[0] != 1:
        raise SystemExit("%s: expected one 16-bit band, got bps %d spp %d" % (path, bps, tags.get(277, (1,))[0]))

    def decode(raw):
        if comp == 1:
            return raw
        if comp in (8, 32946):
            return zlib.decompress(raw)
        if comp == 5:
            return lzw(raw)
        raise SystemExit("%s: TIFF compression %d not supported" % (path, comp))

    out = [-9999] * (W * H)
    sfmt = bo + ("h" if fmt == 2 else "H")
    if 322 in tags:   # tiles
        tw, th = tags[322][0], tags[323][0]
        offs, cnts = tags[324], tags[325]
        across = (W + tw - 1) // tw
        for t, (o, c) in enumerate(zip(offs, cnts)):
            if c == 0:   # a SPARSE tile: exportImage leaves tiles with no data out
                buf = struct.pack(bo + "h", -9999) * (tw * th)
            else:
                buf = decode(d[o:o + c])
            vals = list(struct.unpack(bo + ("h" if fmt == 2 else "H") * (tw * th), buf[:tw * th * 2]))
            if pred == 2:
                for r in range(th):
                    for q in range(1, tw):
                        vals[r * tw + q] = ((vals[r * tw + q] + vals[r * tw + q - 1] + 32768) & 0xFFFF) - 32768
            ty, tx = divmod(t, across)
            for r in range(th):
                y = ty * th + r
                if y >= H:
                    break
                for q in range(tw):
                    x = tx * tw + q
                    if x < W:
                        out[y * W + x] = vals[r * tw + q]
    else:
        rps = tags.get(278, (H,))[0]
        y = 0
        for o, c in zip(tags[273], tags[279]):
            buf = decode(d[o:o + c])
            rows = min(rps, H - y)
            vals = list(struct.unpack(bo + ("h" if fmt == 2 else "H") * (W * rows), buf[:W * rows * 2]))
            if pred == 2:
                for r in range(rows):
                    for q in range(1, W):
                        vals[r * W + q] = ((vals[r * W + q] + vals[r * W + q - 1] + 32768) & 0xFFFF) - 32768
            out[y * W:(y + rows) * W] = vals
            y += rows
    return W, H, out


def lzw(data):
    """TIFF LZW (MSB-first, early change)."""
    out = bytearray()
    table = [bytes([i]) for i in range(256)] + [b"", b""]
    width, bitpos, prev = 9, 0, None
    nbits = len(data) * 8
    while bitpos + width <= nbits:
        byte = bitpos >> 3
        chunk = int.from_bytes(data[byte:byte + 4].ljust(4, b"\0"), "big")
        code = (chunk >> (32 - (bitpos & 7) - width)) & ((1 << width) - 1)
        bitpos += width
        if code == 256:
            table = table[:258]
            width, prev = 9, None
            continue
        if code == 257:
            break
        if prev is None:
            entry = table[code]
        elif code < len(table):
            entry = table[code]
            table.append(prev + entry[:1])
        else:
            entry = prev + prev[:1]
            table.append(entry)
        out += entry
        prev = entry
        if len(table) + 1 >= (1 << width) and width < 12:
            width += 1
    return bytes(out)


# ---------------------------------------------------------------- the groups
# Species order for the conifer weights (pinegen kinds kPgJeffrey, kPgLodgepole,
# kPgWhitePine, kPgRedFir, kPgSugarPine, kPgWhitebark, kPgHemlock).
SPECIES = ["jeffrey", "lodgepole", "whitepine", "redfir", "sugarpine", "whitebark", "hemlock"]
# Flags: what the ground IS (LANDFIRE's physiognomy), so a caller can decide
# what to plant. Only FOREST means "a stand of trees"; every other group still
# carries weights for the scattered trees such ground does hold (a measured
# lidar crown on a cliff or in chaparral is real and needs a species).
FOREST, WET, BARE, WATER, SHRUB, HERB, DEVELOPED, STANDIN, OAK, DESERT, SWAMP = 1, 2, 4, 8, 16, 32, 64, 128, 256, 512, 2048
# THE SWAMP'S TREE MIX (Lake Fausse Pointe, Atchafalaya Basin, 2026-09-28), in
# the oak[] slots of a SWAMP group: bald cypress, water tupelo, live oak,
# bottomland hardwood (water oak, sweetgum, hackberry), red maple / black
# willow, dwarf palmetto.
SWAMP_MIX = ["cypress", "tupelo", "liveoak", "bottomland", "maple", "palmetto"]
# THE DESERT'S PLANT MIX, in the oak[] slots of a DESERT group -- see the header.
DESERT_MIX = ["saguaro", "organpipe", "cholla", "tree", "shrub", "ocotillo"]
# The oak side's broadleaf species (the oak-forest models' order): white oak,
# bur oak, northern red oak, black oak, shagbark hickory, other hardwood.
OAKS = ["white", "bur", "red", "black", "hickory", "other"]


def cw(**kw):
    v = [float(kw.get(s, 0.0)) for s in SPECIES]
    t = sum(v)
    return [x / t for x in v] if t else v


def ow(**kw):
    v = [float(kw.get(s, 0.0)) for s in OAKS]
    t = sum(v)
    return [x / t for x in v] if t else v


def sw(**kw):
    v = [float(kw.get(s, 0.0)) for s in SWAMP_MIX]
    t = sum(v)
    return [x / t for x in v] if t else v


def dw(**kw):
    v = [float(kw.get(s, 0.0)) for s in DESERT_MIX]
    t = sum(v)
    return [x / t for x in v] if t else v


# (name, conifer weights, aspen share of the broadleaf, broadleaf share of the stand, flags, EVT values)
#
# The weights are stand composition from each ecological system's own
# description (NatureServe, whose names LANDFIRE's EVT classes are; the SAF /
# SRM cover type LANDFIRE attaches is quoted) and the Sierra / Superior NF
# silvics. "Red fir" also draws WHITE fir (the mixed-conifer dominant) --
# the one fir model there is.
#
# BIRCH SIDE CONIFERS ARE STAND-INS (flag STANDIN): none of balsam fir, white
# and black spruce, jack, red and eastern white pine, tamarack or white cedar
# is among the seven models, so the conifer weights there name the nearest
# LOOK-ALIKE -- jack pine -> lodgepole (P. banksiana / P. contorta, both short
# two-needle pines), eastern white -> western white pine (both five-needle
# white pines), red pine -> Jeffrey (long-needled, plated red bark), balsam fir
# and white spruce -> red fir (dense narrow spire), black spruce, tamarack and
# cedar -> mountain hemlock (narrow, drooping). The real mix is in the comment.
GROUPS = [
    # --- Sierra Nevada (the tahoe side) ---------------------------------------------
    # 7032 Mediterranean California Red Fir Forest (SAF 207 Red Fir): red fir
    # dominant, western white pine and lodgepole the usual associates, mountain
    # hemlock at the upper edge, Jeffrey on dry granite openings.
    ("Sierra red fir", cw(redfir=0.70, whitepine=0.10, lodgepole=0.10, hemlock=0.05, jeffrey=0.05), 0.0, 0.0, FOREST, [7032]),
    # 7044 Northern California Mesic Subalpine Woodland (SAF 205 Mountain
    # Hemlock): the Desolation / Tahoe-rim hemlock forest -- mountain hemlock
    # with red fir, western white pine, lodgepole; whitebark at the top.
    ("Sierra mountain hemlock", cw(hemlock=0.45, redfir=0.20, whitepine=0.15, lodgepole=0.15, whitebark=0.05), 0.0, 0.0, FOREST, [7044]),
    # 7033 Mediterranean California Subalpine Woodland (SAF 256 California
    # Mixed Subalpine): whitebark, lodgepole, hemlock, western white pine.
    ("Sierra subalpine woodland", cw(whitebark=0.40, lodgepole=0.25, hemlock=0.20, whitepine=0.15), 0.0, 0.0, FOREST, [7033]),
    # 7058 Sierra Nevada Subalpine Lodgepole Pine Forest and Woodland (SAF 218):
    # near-pure lodgepole; fir / white pine / hemlock at the edges.
    ("Sierra subalpine lodgepole", cw(lodgepole=0.85, redfir=0.05, whitepine=0.05, hemlock=0.05), 0.0, 0.0, FOREST, [7058]),
    # 7031 California Montane Jeffrey Pine-(Ponderosa Pine) Woodland (SAF 247
    # Jeffrey Pine): Jeffrey dominant; white fir, lodgepole, sugar pine.
    ("Sierra Jeffrey pine", cw(jeffrey=0.75, redfir=0.10, lodgepole=0.07, sugarpine=0.05, whitepine=0.03), 0.0, 0.0, FOREST, [7031]),
    # 7028 Mediterranean California Mesic Mixed Conifer (SAF 211 White Fir):
    # white fir dominant with sugar pine, Jeffrey, incense cedar (drawn as fir).
    ("Sierra mesic mixed conifer", cw(redfir=0.55, sugarpine=0.20, jeffrey=0.15, lodgepole=0.05, whitepine=0.05), 0.0, 0.0, FOREST, [7028]),
    # 7027 Mediterranean California Dry-Mesic Mixed Conifer (SAF 243 Sierra
    # Nevada Mixed Conifer): Jeffrey / ponderosa, sugar pine, white fir.
    ("Sierra dry-mesic mixed conifer", cw(jeffrey=0.40, redfir=0.30, sugarpine=0.20, lodgepole=0.05, whitepine=0.05), 0.0, 0.0, FOREST, [7027]),
    # 7030 Mediterranean California Lower Montane Conifer, 7029 Mixed Oak
    # Woodland (SAF 246 California Black Oak): pine / white fir over black oak;
    # there is no oak model on this side, so the conifers only.
    ("Sierra lower montane conifer-oak", cw(jeffrey=0.45, redfir=0.30, sugarpine=0.25), 0.0, 0.0, FOREST, [7030, 7029]),
    # 7011 Rocky Mountain Aspen Forest and Woodland (SAF 217 Aspen): the Sierra
    # aspen groves, with a lodgepole / fir fringe.
    ("Sierra aspen", cw(lodgepole=0.60, redfir=0.40), 1.0, 0.80, FOREST | WET, [7011]),
    # 9129 Mediterranean California Foothill and Lower Montane Riparian
    # Woodland (SRM 203): willow, alder, black cottonwood, aspen along the
    # creeks under lodgepole / fir. Aspen is the one broadleaf tree drawn.
    ("Sierra riparian woodland", cw(lodgepole=0.60, redfir=0.30, jeffrey=0.10), 1.0, 0.60, FOREST | WET, [9129]),
    # 9629 ... Riparian Shrubland: willow / alder thicket; few trees.
    ("Sierra riparian shrubland", cw(lodgepole=0.70, redfir=0.30), 1.0, 0.50, SHRUB | WET, [9629]),
    # 7098 California Montane Woodland and Chaparral (SRM 209 Montane
    # Shrubland): huckleberry oak / greenleaf manzanita on granite, scattered
    # Jeffrey, white fir, western juniper (no model); 7105 dry-mesic chaparral;
    # 7062 curl-leaf mountain mahogany (a shrubby tree, drawn as the shrubland).
    ("Sierra montane chaparral", cw(jeffrey=0.55, redfir=0.20, lodgepole=0.15, whitepine=0.10), 0.0, 0.0, SHRUB, [7098, 7105, 7062]),
    # 7071 Sierra Nevada Alpine Dwarf-Shrubland, 7136 Alpine Dry Tundra (SRM 213):
    # above / at treeline -- whitebark krummholz, lodgepole, hemlock.
    ("Sierra alpine dwarf-shrub", cw(whitebark=0.50, lodgepole=0.30, hemlock=0.20), 0.0, 0.0, SHRUB, [7071, 7136]),
    # 7137 Mediterranean California Subalpine Meadow (SRM 216 Montane
    # Meadows), 9301 California Ruderal Grassland: lodgepole invades the edges.
    ("Sierra meadow", cw(lodgepole=0.80, redfir=0.10, whitepine=0.10), 0.0, 0.0, HERB, [7137, 9301]),
    # 9272 Temperate Pacific Subalpine-Montane Wet Meadow (SRM 217 Wetlands).
    ("Sierra wet meadow", cw(lodgepole=0.90, redfir=0.10), 1.0, 0.10, HERB | WET, [9272]),
    # 9213 Sierra Nevada Cliff and Canyon (LF 33 Sparsely Vegetated): the Emerald
    # Bay / Maggies walls -- Jeffrey, lodgepole, white fir, juniper in cracks.
    ("Sierra cliff and canyon", cw(jeffrey=0.40, lodgepole=0.25, redfir=0.15, whitepine=0.15, hemlock=0.05), 0.0, 0.0, BARE, [9213]),
    # 9125 Mediterranean California Alpine Bedrock and Scree: whitebark,
    # lodgepole and hemlock krummholz, western white pine.
    ("Sierra alpine bedrock and scree", cw(whitebark=0.35, lodgepole=0.30, hemlock=0.20, whitepine=0.15), 0.0, 0.0, BARE, [9125]),
    # --- Boundary Waters (the bwca side): conifer weights are STAND-INS -------------
    # 9089 Laurentian-Acadian Sub-boreal Mesic Balsam Fir-Spruce Forest (SAF 5
    # Balsam Fir): balsam fir, white spruce, some black spruce / cedar / white
    # pine; paper birch the characteristic hardwood, aspen with it.
    ("Sub-boreal fir-spruce-birch", cw(redfir=0.55, hemlock=0.35, whitepine=0.05, lodgepole=0.05), 0.40, 0.35, FOREST | STANDIN, [9089]),
    # 7301 Laurentian-Acadian Sub-boreal Aspen-Birch Forest (SAF 16 Aspen):
    # quaking aspen leading, paper birch; fir / spruce / white pine understory.
    ("Sub-boreal aspen-birch", cw(redfir=0.50, hemlock=0.30, whitepine=0.20), 0.65, 0.85, FOREST | STANDIN, [7301]),
    # 7302 Laurentian-Acadian Northern Hardwoods (Yellow Birch-Sugar Maple,
    # SAF 27), 7238 Northern Oak Forest: maple / yellow + paper birch /
    # basswood / red oak, aspen; birch leads what can be drawn.
    ("Laurentian northern hardwoods", cw(whitepine=0.40, redfir=0.30, hemlock=0.30), 0.35, 0.85, FOREST | STANDIN, [7302, 7238]),
    # 9112 Laurentian Jack Pine-Red Pine, 9088 Sub-boreal Dry-Mesic Pine-Black
    # Spruce (SAF 1 Jack Pine), 7407 Pine Barrens, 7243 Pine-Oak Barrens: jack
    # pine with red pine and black spruce; aspen / birch scattered.
    ("Jack pine-black spruce", cw(lodgepole=0.55, jeffrey=0.15, hemlock=0.25, redfir=0.05), 0.60, 0.15, FOREST | STANDIN, [9112, 9088, 7407, 7243]),
    # 9295 Sub-boreal Dry-Mesic Pine-Black Spruce-HARDWOOD: the same with aspen and birch mixed in.
    ("Jack pine-spruce-hardwood", cw(lodgepole=0.55, jeffrey=0.15, hemlock=0.25, redfir=0.05), 0.60, 0.45, FOREST | STANDIN, [9295]),
    # 7239 Northern Pine-(Oak), 7362 Northern Pine Forest (SAF 15 Red Pine):
    # red and eastern white pine, some jack pine / fir; aspen / birch / oak.
    ("Red pine-white pine", cw(jeffrey=0.45, whitepine=0.35, lodgepole=0.10, redfir=0.10), 0.50, 0.20, FOREST | STANDIN, [7239, 7362]),
    # 9056 Boreal-Laurentian Conifer Acidic Swamp and Treed Poor Fen (SAF 13
    # Black Spruce-Tamarack): black spruce, tamarack, a little cedar.
    ("Black spruce-tamarack swamp", cw(hemlock=1.0), 0.0, 0.05, FOREST | WET | STANDIN, [9056]),
    # 7481 Laurentian-Acadian Alkaline Conifer-Hardwood Swamp, 9117 Floodplain
    # Forest (SAF 39 Black Ash-Elm-Red Maple): white cedar, balsam fir, black
    # ash, paper birch.
    ("Cedar-ash swamp", cw(hemlock=0.60, redfir=0.40), 0.20, 0.40, FOREST | WET | STANDIN, [7481, 9117]),
    # Marsh, wet meadow, fens, shrub swamp, open bog, floodplain shrubland (LF 44).
    ("Boreal open wetland", cw(hemlock=0.80, lodgepole=0.20), 0.30, 0.20, HERB | WET | STANDIN, [9118, 9120, 9057, 9114, 9620, 9055, 9617]),
    # Ruderal meadow / shrubland, pasture (LF 52/54/80): old clearings, aspen coming in.
    ("Boreal ruderal opening", cw(lodgepole=0.50, redfir=0.50), 0.80, 0.70, HERB | STANDIN, [9817, 9317, 7977]),
    # --- either side ----------------------------------------------------------------
    ("Open water", cw(), 0.0, 0.0, WATER | WET, [7292]),
    # Roads, built land and LANDFIRE's "urban / developed forest" (a wooded lot
    # in a developed area) -- the caller should read vegForestNear.
    ("Developed", cw(), 0.0, 0.0, DEVELOPED, []),
    # --- Hazel Creek, Great Smoky Mountains (the oak side): flag OAK, oak[] ----------
    # (2026-09-27: "completely redo the oak biome ... recreate the Appalachian Oak
    # Forests". Pachaug CT was the oak side before; its groups are gone.)
    # Appended AFTER every existing group so the Tahoe and Boundary Waters ids do
    # not move. EVT values here are the OAK SIDE's own table (OAK_EVT2GROUP).
    # Weights from each system's NatureServe description (Southern Appalachian
    # Oak Forest CES202.886: chestnut, white, northern red, black and scarlet
    # oak, hickories, blackgum, red maple, white pine; the Cove Forest: tulip
    # poplar, hemlock, basswood, buckeye, silverbell). oak[] = white, CHESTNUT
    # (oakgen's kBur slot), red, SCARLET (drawn as black oak), hickory, other
    # (tulip poplar, red maple, blackgum, sourwood). STANDIN: eastern white pine
    # -> western white pine, Virginia / pitch / Table Mountain / shortleaf pine
    # -> Jeffrey, eastern hemlock -> mountain hemlock.
    #
    # 7315 Southern Appalachian Oak Forest (and the Central Appalachian dry-mesic
    # oak classes that reach this far south): the slopes' main wood.
    ("Smokies oak forest", cw(whitepine=0.6, jeffrey=0.4), 0.0, 0.92, FOREST | OAK | STANDIN, [7315, 7463, 7303, 7556, 9288],
     ow(bur=0.30, red=0.20, white=0.18, black=0.12, hickory=0.08, other=0.12)),
    # 7320 Central and Southern Appalachian Montane Oak Forest: the high ridges,
    # northern red oak and chestnut oak, gnarled and wind-pruned.
    ("Smokies montane oak", cw(whitepine=0.5, jeffrey=0.5), 0.0, 0.97, FOREST | OAK | STANDIN, [7320],
     ow(red=0.40, bur=0.30, white=0.10, black=0.05, hickory=0.05, other=0.10)),
    # 7318 Southern and Central Appalachian Cove Forest: the hollows -- tulip
    # poplar leads, with hemlock (most of it dead now), basswood, buckeye,
    # silverbell (other), red oak and hickory on the cove sides.
    ("Smokies cove forest", cw(hemlock=0.9, whitepine=0.1), 0.0, 0.85, FOREST | OAK | STANDIN, [7318],
     ow(other=0.60, red=0.15, white=0.10, hickory=0.10, bur=0.05)),
    # 7353 Southern Appalachian Low-Elevation Pine, 7502 Dry Oak-Pine, 7369 Dry
    # Pine, 7557 / 7377 Pine(-Oak) Rocky Woodland: Virginia, pitch and shortleaf
    # pine with chestnut and scarlet oak on the dry south-facing spurs.
    ("Smokies low-elevation pine", cw(jeffrey=0.6, whitepine=0.4), 0.0, 0.40, FOREST | OAK | STANDIN,
     [7353, 7502, 7369, 7557, 7377, 7354],
     ow(bur=0.30, black=0.30, white=0.15, red=0.10, other=0.15)),
    # 7352 Southern Appalachian Montane Pine Forest and Woodland: Table Mountain
    # and pitch pine on the rocky crests.
    ("Smokies montane pine", cw(jeffrey=0.8, whitepine=0.2), 0.0, 0.30, FOREST | OAK | STANDIN, [7352],
     ow(bur=0.50, black=0.30, red=0.20)),
    # 7309 Southern Appalachian Northern Hardwood, 7511 / 7512 Appalachian
    # (Hemlock-)Northern Hardwood: yellow birch, beech, sugar maple, buckeye
    # (other), northern red oak, hemlock.
    ("Smokies northern hardwood", cw(hemlock=0.8, whitepine=0.2), 0.0, 0.80, FOREST | OAK | STANDIN, [7309, 7511, 7512],
     ow(other=0.60, red=0.30, white=0.10)),
    # 7370 Appalachian Hemlock Forest.
    ("Smokies hemlock", cw(hemlock=1.0), 0.0, 0.30, FOREST | OAK | STANDIN, [7370],
     ow(other=0.6, red=0.3, white=0.1)),
    # 9060 Central Appalachian Stream and Riparian Woodland, 9059 River
    # Floodplain, 9224 Small Stream and Riparian Forest, swamps: sycamore, river
    # birch, tulip poplar, red maple (other) under hemlock, rhododendron below.
    ("Smokies riparian", cw(hemlock=0.7, whitepine=0.3), 0.0, 0.85, FOREST | WET | OAK | STANDIN,
     [9060, 9059, 9224, 9178, 9174, 9177, 9187, 9314, 9223, 9232],
     ow(other=0.8, red=0.1, white=0.1)),
    # 9315 Native Ruderal Forest and the fields and shrub of the old logging town
    # (Proctor, on Hazel Creek, gone since the lake came): old-field tulip
    # poplar, red maple, black locust (other), with oak coming in.
    ("Smokies young forest", cw(whitepine=0.7, jeffrey=0.3), 0.0, 0.85, FOREST | OAK | STANDIN, [9315, 9312],
     ow(other=0.50, red=0.15, bur=0.10, white=0.10, black=0.10, hickory=0.05)),
    ("Smokies field", cw(whitepine=0.5, jeffrey=0.5), 0.0, 0.70, HERB | OAK | STANDIN,
     [9817, 9317, 7977, 7974, 7975, 7978, 7976, 7973, 7970, 7972, 7971, 7979, 7980],
     ow(other=0.6, red=0.1, white=0.1, black=0.1, hickory=0.1)),
    # The reservoir's drawdown shore and the wet meadows at the creek mouths.
    ("Smokies wet meadow and shrub", cw(hemlock=1.0), 0.0, 0.85, HERB | WET | OAK | STANDIN,
     [9120, 9677, 9683, 9318, 9180, 9183, 9679, 9118], ow(other=0.9, white=0.1)),
    # --- the Ajo Range foothills, Organ Pipe Cactus NM (the desert side): flag DESERT ------
    # (user 2026-09-28: "implement the desert. use a real desert".) No conifers,
    # no broadleaf share: the six floats are the plant mix (dw), from the NPS
    # vegetation descriptions and NatureServe's for each system. EVT values
    # here are the DESERT SIDE's own table (DESERT_EVT2GROUP).
    #
    # The saguaro-palo verde bajada: saguaro, organ pipe on the rocky south
    # slopes, teddy-bear and chain-fruit cholla, foothill palo verde and
    # ironwood, bursage / brittlebush / creosote under them, ocotillo.
    ("Sonoran paloverde-cacti scrub", cw(), 0.0, 0.0, SHRUB | DESERT, [7109],
     dw(saguaro=0.22, organpipe=0.06, cholla=0.20, tree=0.16, shrub=0.30, ocotillo=0.06)),
    # The upper Ajo slopes: juniper and scrub oak over shrubs -- drawn as the
    # desert trees and shrubs, with a few saguaros where it meets the bajada.
    ("Madrean pinyon-juniper", cw(), 0.0, 0.0, SHRUB | DESERT, [7025],
     dw(saguaro=0.04, cholla=0.05, tree=0.40, shrub=0.46, ocotillo=0.05)),
    # Jojoba, shrub live oak and mixed shrubs on the mid slopes.
    ("Sonoran mid-elevation scrub", cw(), 0.0, 0.0, SHRUB | DESERT, [7091, 7108],
     dw(saguaro=0.08, organpipe=0.02, cholla=0.10, tree=0.12, shrub=0.58, ocotillo=0.10)),
    # Creosote and white bursage on the fine flats.
    ("Creosote-bursage flats", cw(), 0.0, 0.0, SHRUB | DESERT, [7087],
     dw(saguaro=0.05, cholla=0.06, tree=0.04, shrub=0.85)),
    # The washes: ironwood, blue palo verde and velvet mesquite in a line, desert
    # broom and burrobrush under them.
    ("Desert wash", cw(), 0.0, 0.0, SHRUB | WET | DESERT,
     [9654, 9534, 9827, 9327, 9152, 9034, 9652, 9533, 9154],
     dw(saguaro=0.03, cholla=0.04, tree=0.58, shrub=0.35)),
    # Bare rhyolite cliffs: organ pipe and barrel cactus in the cracks.
    ("Desert bedrock cliff", cw(), 0.0, 0.0, BARE | DESERT, [9147],
     dw(saguaro=0.15, organpipe=0.30, shrub=0.25, ocotillo=0.30)),
    ("Desert ruderal", cw(), 0.0, 0.0, HERB | DESERT, [9810, 9310, 9817],
     dw(cholla=0.10, tree=0.05, shrub=0.85)),
    # --- Lake Fausse Pointe (the swamp side): flag SWAMP, the mix in oak[] (sw) ---
    # The Bottomland Depression IS the cypress-tupelo swamp: standing water most of
    # the year, bald cypress and water tupelo in it, red maple at the edges.
    ("Cypress-tupelo swamp", cw(), 0.0, 0.0, FOREST | WET | SWAMP, [9138, 9332, 9320, 9050, 9041, 9042, 7468],
     sw(cypress=0.56, tupelo=0.34, maple=0.08, bottomland=0.02)),
    # The low floodplain: flooded in spring -- overcup and water oak, sweetgum,
    # green ash, red maple, with cypress in the sloughs.
    ("Bottomland low floodplain", cw(), 0.0, 0.0, FOREST | WET | SWAMP, [9140],
     sw(bottomland=0.45, maple=0.22, cypress=0.13, tupelo=0.08, palmetto=0.12)),
    # The natural levees and ridges: live oak dripping with moss, water oak,
    # hackberry, pecan; dwarf palmetto under them.
    ("Bottomland ridge", cw(), 0.0, 0.0, FOREST | SWAMP, [9139, 9321, 7381, 9322, 9639],
     sw(liveoak=0.32, bottomland=0.46, maple=0.07, palmetto=0.15)),
    ("Swamp marsh and meadow", cw(), 0.0, 0.0, HERB | WET | SWAMP,
     [9641, 9823, 9324, 7996, 9323, 9743, 9742, 9541, 9542, 7452, 7977, 7974, 7975, 7973, 7978],
     sw(maple=0.35, bottomland=0.25, palmetto=0.40)),
    # --- Congaree National Park (the swamp side since 2026-09-29) ------------------
    # The Large River Floodplain Forest is the whole Congaree bottom: sweetgum,
    # cherrybark and laurel oak, green ash, hackberry and red maple on the flats
    # and ridges, bald cypress and water tupelo down every slough and gut, dwarf
    # palmetto and cane under them.
    ("Congaree floodplain", cw(), 0.0, 0.0, FOREST | WET | SWAMP, [9242],
     sw(bottomland=0.46, cypress=0.20, tupelo=0.12, maple=0.12, palmetto=0.10)),
    # The bluff above it: mesic hardwoods (beech, white oak), dry oak, longleaf.
    ("Congaree bluff", cw(), 0.0, 0.0, FOREST | SWAMP, [7343, 7335, 7346, 7347, 7449],
     sw(bottomland=0.70, liveoak=0.15, maple=0.15)),
]
GROUPS = [g if len(g) == 7 else g + (ow(),) for g in GROUPS]
GID = {g[0]: i + 1 for i, g in enumerate(GROUPS)}
EVT2GROUP = {v: g[0] for g in GROUPS if not g[4] & (OAK | DESERT | SWAMP) for v in g[5]}
SWAMP_EVT2GROUP = {v: g[0] for g in GROUPS if g[4] & SWAMP for v in g[5]}
OAK_EVT2GROUP = {v: g[0] for g in GROUPS if g[4] & OAK for v in g[5]}
DESERT_EVT2GROUP = {v: g[0] for g in GROUPS if g[4] & DESERT for v in g[5]}
assert len(GROUPS) <= 64
assert len(EVT2GROUP) == sum(len(g[5]) for g in GROUPS if not g[4] & (OAK | DESERT | SWAMP))
assert len(DESERT_EVT2GROUP) == sum(len(g[5]) for g in GROUPS if g[4] & DESERT)
assert len(OAK_EVT2GROUP) == sum(len(g[5]) for g in GROUPS if g[4] & OAK)


def group_for(row, side):
    """EVT attribute row -> group name: the side's explicit table above, then
    LANDFIRE's own physiognomy for the classes whose meaning is the same
    anywhere (water, developed, quarries). Anything else is None, and the tool
    stops by name: a vegetation type nobody has assigned a species mix to."""
    v = int(row["VALUE"])
    g = (OAK_EVT2GROUP if side == "oak" else DESERT_EVT2GROUP if side == "desert"
         else SWAMP_EVT2GROUP if side == "swamp" else EVT2GROUP).get(v)
    if g:
        return g
    phys = row["EVT_PHYS"].lower()
    if phys == "open water":
        return "Open water"
    if phys.startswith("developed") or phys.startswith("quarries"):
        return "Developed"
    return None


# ---------------------------------------------------------------- main
def load_csv(path):
    with open(path, newline="", encoding="utf-8-sig", errors="replace") as f:
        return {int(r["VALUE"]): r for r in csv.DictReader(f)}


def fetch_block(src, b, year):
    x0, y0, x1, y1 = block_bbox(b)
    w, h = int(round((x1 - x0) / 30)), int(round((y1 - y0) / 30))
    q = {"bbox": "%.0f,%.0f,%.0f,%.0f" % (x0, y0, x1, y1), "bboxSR": 5070, "imageSR": 5070,
         "size": "%d,%d" % (w, h), "format": "tiff", "pixelType": "S16", "noData": -9999,
         "interpolation": "RSP_NearestNeighbor", "f": "image"}
    url = SVC.format(y=year) + "?" + urllib.parse.urlencode(q)
    dst = os.path.join(src, "%s_LF%d_EVT.tif" % (b[0], year))
    http(url, dst)
    with open(dst + ".url", "w") as f:
        f.write(url + "\n")
    W, H, v = read_tiff_s16(dst)
    if (W, H) != (w, h):
        raise SystemExit("%s: asked %dx%d, got %dx%d" % (dst, w, h, W, H))
    nod = sum(1 for p in v if p < 0) / float(len(v))
    return (x0, y1, w, h, v), nod, url


def check(src):
    """The world mapping against the lon/lat lpc2trees wrote for every tree."""
    worst = 0.0
    for b in BLOCKS:
        csvp = TREE_CSV.get(b[0], "")
        if not os.path.exists(csvp):
            print("check: %s missing, skipped" % csvp)
            continue
        name, lat0, lon0, sx, sz, dx, (bx0, bx1) = b
        tm = TMerc(lat0, lon0)
        side_worst = 0.0
        with open(csvp) as f:
            rd = csv.DictReader(f)
            for k, r in enumerate(rd):
                if k % 2000:
                    continue
                x, y = tm.fwd(float(r["lat"]), float(r["lon"]))
                wx_me, wz_me = x + dx, -y
                # block_x / block_z: metres east / south of the block's own NW corner
                wx_file = float(r["block_x"]) + bx0
                wz_file = float(r["block_z"]) - 0.5 * sz
                # lpc2trees applied --shift (0.45/-0.05 tahoe, 0.6/0.05 bwca) to the ground
                # it READ, not to the tree position, so these agree to rounding.
                side_worst = max(side_worst, abs(wx_me - wx_file), abs(wz_me - wz_file))
                la, lo = tm.inv(x, y)
                side_worst = max(side_worst, abs(la - float(r["lat"])) * 111e3, abs(lo - float(r["lon"])) * 80e3)
        print("check %-5s world mapping vs lpc2trees' lon/lat: worst %.3f m" % (name, side_worst))
        worst = max(worst, side_worst)
    return worst


def main():
    args = sys.argv[1:]
    if len(args) < 2:
        print(__doc__)
        return 2
    src, out = args[0], args[1]
    cell = float(args[args.index("--cell") + 1]) if "--cell" in args else 10.0
    year0 = int(args[args.index("--year") + 1]) if "--year" in args else 2025
    for k, a in enumerate(args):
        if a == "--shift":
            SHIFT[args[k + 1]] = (float(args[k + 2]), float(args[k + 3]))
    print("shift  " + "  ".join("%s %+.0f %+.0f m" % (n, v[0], v[1]) for n, v in SHIFT.items()))
    os.makedirs(src, exist_ok=True)
    read_join(args[args.index("--join") + 1] if "--join" in args else JOIN)
    if check(src) > 1.0:
        raise SystemExit("world mapping disagrees with lpc2trees by more than 1 m -- not writing")

    rasters, tables, used = {}, {}, {}
    for b in BLOCKS:
        for year in range(year0, year0 - 4, -1):
            r, nod, url = fetch_block(src, b, year)
            print("fetch %-5s LF%d  %dx%d px  nodata %.1f%%" % (b[0], year, r[2], r[3], 100 * nod))
            if nod < 0.01:
                break
        else:
            raise SystemExit("%s: no LANDFIRE year has this block" % b[0])
        rasters[b[0]] = r
        used[b[0]] = year
        if year not in tables:
            cp = os.path.join(src, "LF%d_EVT.csv" % year)
            for u in CSV_URLS:
                try:
                    http(u.format(y=year), cp)
                    tables[year] = load_csv(cp)
                    break
                except Exception:
                    if os.path.exists(cp):
                        os.remove(cp)
            if year not in tables:
                raise SystemExit("no attribute table for LF%d" % year)

    # EVT value -> group, per side.
    evt2g = {}
    report = {}
    for b in BLOCKS:
        side, year = b[0], used[b[0]]
        x0, ytop, w, h, v = rasters[side]
        seen = {}
        for p in v:
            seen[p] = seen.get(p, 0) + 1
        for val, cnt in sorted(seen.items(), key=lambda t: -t[1]):
            if val < 0:
                continue
            row = tables[year].get(val)
            if row is None:
                raise SystemExit("%s: EVT %d is not in LF%d_EVT.csv" % (side, val, year))
            g = group_for(row, side)
            if g is None:
                raise SystemExit("%s: no rule for EVT %d '%s' (%s / %s) -- add one to group_for"
                                 % (side, val, row["EVT_NAME"], row["EVT_PHYS"], row["EVT_GP_N"]))
            evt2g[(side, val)] = GID[g]
            report.setdefault(side, []).append((cnt, val, row["EVT_NAME"], row["EVT_PHYS"], g))
    for side, rows in report.items():
        tot = sum(r[0] for r in rows)
        print("\n%s (LF%d): EVT classes in the fetched window (with margin)" % (side, used[side]))
        for cnt, val, nm, ph, g in rows:
            print("  %5.1f%%  %4d  %-72s %-18s -> %s" % (100.0 * cnt / tot, val, nm[:72], ph[:18], g))

    # Resample onto the world grid.
    W, H = int(round((WORLD_X1 - WORLD_X0) / cell)), int(round((WORLD_Z1 - WORLD_Z0) / cell))
    ids = bytearray(W * H)
    for b in BLOCKS:
        side, lat0, lon0, sx, sz, dx, (bx0, bx1) = b
        tm = TMerc(lat0, lon0)
        ax0, aytop, aw, ah, v = rasters[side]
        # Exact projection on a 250 m lattice, bilinear between: the chain is
        # smooth to well under a millimetre per 250 m, and it is ~50x faster.
        L = 250.0
        nx, nz = int(math.ceil((bx1 - bx0) / L)) + 1, int(math.ceil((WORLD_Z1 - WORLD_Z0) / L)) + 1
        shx, shz = SHIFT[side]
        lat = [[ALB.fwd(*tm.inv(bx0 + i * L + shx - dx, -(WORLD_Z0 + j * L + shz))) for i in range(nx)] for j in range(nz)]
        for j in range(H):
            wz = WORLD_Z0 + (j + 0.5) * cell
            fj = (wz - WORLD_Z0) / L
            j0 = min(nz - 2, int(fj))
            tj = fj - j0
            for i in range(W):
                wx = WORLD_X0 + (i + 0.5) * cell
                if not (bx0 <= wx < bx1):
                    continue
                fi = (wx - bx0) / L
                i0 = min(nx - 2, int(fi))
                ti = fi - i0
                a, b_, c, d_ = lat[j0][i0], lat[j0][i0 + 1], lat[j0 + 1][i0], lat[j0 + 1][i0 + 1]
                X = (a[0] * (1 - ti) + b_[0] * ti) * (1 - tj) + (c[0] * (1 - ti) + d_[0] * ti) * tj
                Y = (a[1] * (1 - ti) + b_[1] * ti) * (1 - tj) + (c[1] * (1 - ti) + d_[1] * ti) * tj
                pi, pj = int((X - ax0) // 30), int((aytop - Y) // 30)
                if 0 <= pi < aw and 0 <= pj < ah:
                    val = v[pj * aw + pi]
                    if val >= 0:
                        ids[j * W + i] = evt2g[(side, val)]

    # THE NEAREST FOREST GROUP, for everything that is not forest: a measured
    # crown on a cliff, a meadow edge or a lakeshore takes the species of the
    # wood beside it. Multi-source BFS in 8-neighbour steps (a chessboard
    # distance), NEAR_M at most, never across the seam.
    near = bytearray(W * H)
    reach = int(NEAR_M / cell)
    def block_of(wx):
        for q, b in enumerate(BLOCKS):
            if wx < b[6][1]:
                return q
        return len(BLOCKS) - 1
    side_of = [block_of(WORLD_X0 + (i + 0.5) * cell) for i in range(W)]
    frontier = []
    for k in range(W * H):
        g = ids[k]
        if g and GROUPS[g - 1][4] & FOREST:
            near[k] = g
            frontier.append(k)
    for step in range(reach):
        nxt = []
        for k in frontier:
            j, i = divmod(k, W)
            for dj in (-1, 0, 1):
                jj = j + dj
                if jj < 0 or jj >= H:
                    continue
                for di in (-1, 0, 1):
                    ii = i + di
                    if 0 <= ii < W and side_of[ii] == side_of[i]:
                        kk = jj * W + ii
                        if not near[kk]:
                            near[kk] = near[k]
                            nxt.append(kk)
        frontier = nxt

    prov = "LANDFIRE EVT 30m: " + ", ".join(
        "%s LF%d%s" % (b[0], used[b[0]], (" %+.0f%+.0f" % SHIFT[b[0]]) if SHIFT.get(b[0], (0, 0)) != (0, 0) else "")
        for b in BLOCKS)
    nevt = {}
    for (side, val), g in evt2g.items():
        nevt[g] = nevt.get(g, 0) + 1
    with open(out, "wb") as f:
        f.write(struct.pack("<8siiiiffff64s", b"VBVEG01\0", 2, W, H, len(GROUPS),
                            WORLD_X0, WORLD_Z0, cell, NEAR_M, prov.encode()[:63]))
        f.write(bytes(ids))
        f.write(bytes(near))
        for gi, (nm, con, aspen, broad, flags, _, oak) in enumerate(GROUPS):
            f.write(struct.pack("<48s7fffIi6f", nm.encode()[:47], *con, aspen, broad, flags, nevt.get(gi + 1, 0), *oak))
    print("\nwrote %s  %dx%d cells at %.0f m, %d groups  (%s)" % (out, W, H, cell, len(GROUPS), prov))
    for sd, sname in enumerate(b[0] for b in BLOCKS):
        hist, tot = {}, 0
        for j in range(H):
            for i in range(W):
                if side_of[i] == sd:
                    g = ids[j * W + i]
                    hist[g] = hist.get(g, 0) + 1
                    tot += 1
        print("  %s side, world cells:" % sname)
        for g, c in sorted(hist.items(), key=lambda t: -t[1]):
            print("    %5.1f%%  %2d %s" % (100.0 * c / tot, g, GROUPS[g - 1][0] if g else "(no data)"))
    with open(os.path.join(src, "provenance.txt"), "w") as f:
        f.write(prov + "\n")
    return 0


if __name__ == "__main__":
    sys.exit(main())
