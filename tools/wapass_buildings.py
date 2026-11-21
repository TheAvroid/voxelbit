"""wapass_buildings.py -- WASHINGTON PASS'S BUILDINGS, ONES YOU GO INTO (user 2026-11-11: "make the buildings more
detailed. also there are no doors. the player cant go inside the buildings", for the 5 km streamed map wap5 on earth.bat).

    py -3 tools/wapass_buildings.py   -> game/assets/build/wapass/<n>.vox (+ <n>_door.vox/.txt), wapass_kinds.txt,
                                         wapass_houses.txt

WHAT IS REAL (the data decides where and what, the generator draws it):
  * every outline is OpenStreetMap's (Overpass, the 5 km square; cached source/places/wapass/osm_buildings.json)
  * every height is the lidar's -- WA_EasternCascades_6_2019 as tools/live_lidar_test.py --place wapass cached it
    (source/twin/livetest/points_wapass.npz): the ground round the outline (class 2) and the roof's own returns
  * THE VISITOR CENTRE'S ROOF IS A SHED: its returns rise steadily across the building, 5.1 m over the ground on the
    south wall to 6.9 m on the north, and are flat along it (measured 2026-11-11) -- Douglas Kelbaugh's rest facility
    for the Okanogan NF (1990-96), entered in the 1997 Wood Design Awards: timber. The high north wall carries a band of
    clerestory windows under the roof
  * an outline with no return standing over 1.5 m is not built (the 3.9 x 3.8 m "toilets" west of the lot: bare ground)
WHAT IS DRAWN (no photo of it was found -- CCA's Kelbaugh fonds have exterior views but none online): a granite base
course, board-and-batten cedar over it, heavy timber posts carrying the eaves, glulam beams under the roof, a lobby with
interpretive panels, a relief-map table and benches between two restrooms with stalls, toilets and sinks; the vault
toilets as the Forest Service's precast ones, a gable roof and a vent stack. Windows OPEN in frames (light into the
rooms -- the tracer's rooms are lit only through them). Each building's front door SWINGS (the cozy cabin's door,
HouseKind::doorModel): LMB opens and shuts it. Small outlines turned square to the grid (within 35 deg: a 3-voxel wall
on a slant is a staircase).

Each building is one house KIND (engine: V2_HOUSE_KINDS = wapass_kinds.txt, loadBuildHouse) stood by the map's houses
file (V2_HOUSES_FILE = wapass_houses.txt): "wapass x z baseASL 0.000 kind" -- x, z the model's north-west corner in
world metres (east of / south of the map's middle, places.py ce cn), the base its bottom voxel above sea level.
"""
import json
import math
import os
import struct
import sys
import time
import urllib.parse
import urllib.request

import numpy as np
from PIL import Image, ImageDraw
from pyproj import Transformer

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
sys.path.insert(0, os.path.join(ROOT, 'engine', 'tools'))
import places  # noqa: E402

P = places.PLACES['wapass']
CE, CN = P['ce'], P['cn']
V = 0.1
OUT = os.path.join(ROOT, 'game', 'assets', 'build', 'wapass')
KINDS = os.path.join(ROOT, 'game', 'assets', 'build', 'wapass_kinds.txt')
HOUSES = os.path.join(ROOT, 'game', 'assets', 'build', 'wapass_houses.txt')
OSMC = os.path.join(P['dir'], 'osm_buildings.json')
PTS = os.path.join(ROOT, 'source', 'twin', 'livetest', 'points_wapass.npz')
FIRST_KIND = 2                      # (houseKinds_ 0 the fire lookout, 1 the cozy cabin -- these follow)
UTM = Transformer.from_crs('EPSG:4326', 'EPSG:269%02d' % P['zone'], always_xy=True)   # (NAD83: the live map's, USGS's and LANDFIRE's)
R = 6378137.0


def log(s):
    print(s, flush=True)


# ------------------------------------------------------------------------------------------------------ the outlines
def osm_buildings():
    if os.path.exists(OSMC):
        return json.load(open(OSMC))
    inv = Transformer.from_crs('EPSG:269%02d' % P['zone'], 'EPSG:4326', always_xy=True)
    h = P['km'] * 500
    lo = inv.transform(CE - h, CN - h)
    hi = inv.transform(CE + h, CN + h)
    q = '[out:json][timeout:60];(way["building"](%.6f,%.6f,%.6f,%.6f););out geom tags;' % (lo[1], lo[0], hi[1], hi[0])
    for url in ['https://overpass-api.de/api/interpreter', 'https://overpass.kumi.systems/api/interpreter',
                'https://maps.mail.ru/osm/tools/overpass/api/interpreter']:
        try:
            req = urllib.request.Request(url, data=urllib.parse.urlencode({'data': q}).encode(),
                                         headers={'User-Agent': 'voxelbit-buildings'})
            d = json.loads(urllib.request.urlopen(req, timeout=90).read())
            json.dump(d, open(OSMC, 'w'))
            return d
        except Exception as e:
            log('overpass %s: %s' % (url, e))
            time.sleep(3)
    raise SystemExit('no Overpass server answered')


# ------------------------------------------------------------------------------------------------------- the lidar
def lidar_utm():
    """The cached live-test points (local Mercator metres round the live level's middle) -> UTM E, N, ASL, class."""
    import importlib.util
    f = np.load(PTS)
    lat0, lon0 = 48.5259, -120.6485                                   # (live_lidar_test.py PLACES['wapass'])
    K = math.cos(math.radians(lat0))
    XC = math.radians(lon0) * R
    YC = math.log(math.tan(math.pi / 4 + math.radians(lat0) / 2)) * R
    Xm, Ym = XC + f['X'] / K, YC + f['Y'] / K
    lon = np.degrees(Xm / R)
    lat = np.degrees(2 * np.arctan(np.exp(Ym / R)) - math.pi / 2)
    E, N = UTM.transform(lon, lat)
    return np.asarray(E), np.asarray(N), f['Z'].astype(np.float64), f['C']


# ------------------------------------------------------------------------------------------------------ the looks
def C(*a):
    return np.array(a, np.float32)


GRANITE = [C(150, 146, 138), C(132, 128, 122), C(164, 160, 150), C(118, 116, 112)]
CEDAR, CEDAR_D, BATTEN = C(122, 84, 56), C(104, 70, 46), C(92, 62, 40)
TIMBER, GLULAM = C(138, 98, 62), C(176, 132, 86)
ROOF_M, ROOF_RIB, FASCIA = C(70, 80, 74), C(92, 102, 96), C(60, 46, 34)
FLOOR_C, FLOOR_C2 = C(150, 144, 132), C(138, 132, 122)        # (sealed concrete, scored)
WALL_IN, TILE, TILE2 = C(214, 202, 178), C(196, 198, 194), C(176, 180, 178)
PORCELAIN, STEEL, MIRROR = C(236, 236, 230), C(156, 160, 164), C(186, 196, 204)
TRIM = C(58, 72, 60)
DOOR_W, DOOR_D = C(112, 76, 48), C(88, 58, 36)
CONC, CONC2 = C(190, 176, 150), C(172, 158, 134)            # (the vault toilets' precast "barnboard" concrete)
VENT = C(36, 36, 38)
PANEL = [C(64, 96, 70), C(196, 176, 120), C(70, 92, 120), C(150, 74, 52)]
MAP_G, MAP_W, MAP_B = C(84, 112, 76), C(232, 234, 236), C(70, 110, 150)
BENCH = C(126, 92, 60)


class Model:
    """A building's own volume: [x east, y south, z up], RGB a voxel (None = air)."""

    def __init__(self, sx, sy, sz):
        self.sx, self.sy, self.sz = sx, sy, sz
        self.c = np.zeros((sx, sy, sz, 3), np.float32)
        self.on = np.zeros((sx, sy, sz), bool)

    def box(self, x0, x1, y0, y1, z0, z1, rgb):
        """Fill [x0, x1) [y0, y1) [z0, z1) -- clipped; rgb a colour or a function (x, y, z grids) -> (n, 3)."""
        x0, y0, z0 = max(x0, 0), max(y0, 0), max(z0, 0)
        x1, y1, z1 = min(x1, self.sx), min(y1, self.sy), min(z1, self.sz)
        if x1 <= x0 or y1 <= y0 or z1 <= z0:
            return
        self.on[x0:x1, y0:y1, z0:z1] = True
        if callable(rgb):
            X, Y, Z = np.meshgrid(np.arange(x0, x1), np.arange(y0, y1), np.arange(z0, z1), indexing='ij')
            self.c[x0:x1, y0:y1, z0:z1] = rgb(X, Y, Z)
        else:
            self.c[x0:x1, y0:y1, z0:z1] = rgb

    def clear(self, x0, x1, y0, y1, z0, z1):
        x0, y0, z0 = max(x0, 0), max(y0, 0), max(z0, 0)
        self.on[x0:min(x1, self.sx), y0:min(y1, self.sy), z0:min(z1, self.sz)] = False

    def write(self, path):
        """MagicaVoxel: x, y as they are, z up (vox.h toWorldWhole: the model's y is the world's z -- south)."""
        xi, yi, zi = np.nonzero(self.on)
        cols = self.c[xi, yi, zi].clip(0, 255).astype(np.uint8)
        q = (cols // 4).astype(np.int32)                                # (quantise; <= 255 entries)
        key = q[:, 0] * 4096 + q[:, 1] * 64 + q[:, 2]
        uk, inv = np.unique(key, return_inverse=True)
        while len(uk) > 254:                                            # (coarser until it fits)
            q = q // 2 * 2
            key = q[:, 0] * 4096 + q[:, 1] * 64 + q[:, 2]
            uk, inv = np.unique(key, return_inverse=True)
        pal = np.zeros((256, 4), np.uint8)
        for k in range(len(uk)):
            sel = cols[inv == k]
            pal[k, :3] = sel.mean(0).astype(np.uint8)
            pal[k, 3] = 255
        size = struct.pack('<4sii3i', b'SIZE', 12, 0, self.sx, self.sy, self.sz)
        vox = np.stack([xi, yi, zi, inv + 1], 1).astype(np.uint8)
        xyzi = struct.pack('<4siii', b'XYZI', 4 + 4 * len(vox), 0, len(vox)) + vox.tobytes()
        rgba = struct.pack('<4sii', b'RGBA', 1024, 0) + pal.tobytes()
        body = size + xyzi + rgba
        with open(path, 'wb') as f:
            f.write(b'VOX ' + struct.pack('<i', 150) + struct.pack('<4sii', b'MAIN', 0, len(body)) + body)
        return len(vox), len(uk)


def granite(X, Y, Z):
    """Coursed granite: 0.3 m courses, stones 0.4-0.7 m, mortar a shade darker between."""
    h = (X * 73856093 ^ Y * 19349663 ^ (Z // 3) * 83492791) & 0xFFFF
    stone = ((X + Y + (Z // 3) * 5) // 6)
    k = (stone * 2654435761 + (Z // 3) * 40503) % 4
    base = np.stack([GRANITE[int(i)] for i in range(4)])[k]
    mortar = (Z % 3 == 0)[..., None]
    jit = (0.94 + 0.12 * (h % 7) / 6.0)[..., None]
    return np.where(mortar, base * 0.78, base * jit)


def board_batten(along):
    def f(X, Y, Z):
        a = along(X, Y)
        bat = (a % 4 == 0)[..., None]
        grain = (0.94 + 0.08 * (((Z // 7 + a) * 7919) % 5) / 4.0)[..., None]
        return np.where(bat, np.broadcast_to(BATTEN, X.shape + (3,)), CEDAR * grain)
    return f


# ------------------------------------------------------------------------------------------- THE VISITOR CENTRE
def visitor_centre(fp, gASL, eaveS, eaveN):
    """fp: the outline on the 0.1 m grid ([x east, y south] bool, with a margin). Shed roof: eaveS m over the ground on
    the south wall, eaveN on the north. Returns (model, door (vox model, at), floorZ)."""
    sx, sy = fp.shape
    xs, ys = np.nonzero(fp)
    bx0, bx1, by0, by1 = xs.min(), xs.max() + 1, ys.min(), ys.max() + 1     # the walls' box (north = by0)
    FND = 12                                       # the base: 1.2 m from the model's bottom to the slab
    floorZ = FND
    wallS, wallN = int(round(eaveS / V)), int(round(eaveN / V))           # (the eaves over the slab = over the ground)
    roofTop = FND + wallN + 6
    sz = roofTop + 4
    m = Model(sx, sy, sz)

    def roofZ(y):
        """the roof's underside at row y (north high, south low), slab-relative + FND"""
        t = (y - by0) / max(by1 - 1 - by0, 1)
        return FND + int(round(wallN + (wallS - wallN) * t))

    from scipy import ndimage
    din = ndimage.distance_transform_edt(fp)
    wall = fp & (din <= 3)
    inner = fp & (din > 3)
    # the foundation (granite from the bottom to the slab), the slab (scored concrete)
    fi, fj = np.nonzero(fp)
    for a, b in zip(fi, fj):
        m.box(a, a + 1, b, b + 1, 0, FND, granite)
    m.box(bx0, bx1, by0, by1, 0, 0, FLOOR_C)
    for a, b in zip(*np.nonzero(inner)):
        m.on[a, b, FND - 1] = True
        m.c[a, b, FND - 1] = FLOOR_C2 if ((a // 12 + b // 12) % 2) else FLOOR_C
    # the walls: a granite wainscot 0.9 m, cedar board-and-batten to the roof
    gi, gj = ndimage.sobel(din, 0), ndimage.sobel(din, 1)
    facesX = np.abs(gi) >= np.abs(gj)                                # the wall faces east/west (runs along y)
    for a, b in zip(*np.nonzero(wall)):
        top = roofZ(b)
        m.box(a, a + 1, b, b + 1, FND, FND + 9, granite)
        along = b if facesX[a, b] else a
        m.box(a, a + 1, b, b + 1, FND + 9, top, board_batten(lambda X, Y, al=along: np.full(X.shape, al)))
        # the inside face: plaster
        if din[a, b] > 2.0:
            m.c[a, b, FND:top] = WALL_IN
    # THE PLAN: west restroom | lobby | east restroom; partitions 0.2 m to the roof
    ix0, ix1 = bx0 + 3, bx1 - 3
    iy0, iy1 = by0 + 3, by1 - 3
    W = ix1 - ix0
    pw = int(W * 0.30)
    partA, partB = ix0 + pw, ix1 - pw - 2
    for px in (partA, partB):
        for b in range(iy0, iy1):
            if inner[px, b]:
                m.box(px, px + 2, b, b + 1, FND, roofZ(b), WALL_IN)
    # doorways from the lobby into each restroom, 0.9 m x 2.1 m, near the south end; a trim frame
    dyy = iy1 - 16
    for px in (partA, partB):
        m.clear(px, px + 2, dyy - 9, dyy, FND, FND + 21)
        m.box(px, px + 2, dyy - 10, dyy - 9, FND, FND + 22, TRIM)
        m.box(px, px + 2, dyy, dyy + 1, FND, FND + 22, TRIM)
        m.box(px, px + 2, dyy - 9, dyy, FND + 21, FND + 22, TRIM)
    # THE ROOF: a shed, 2 voxels of standing-seam metal, ribs every 0.5 m running down the slope (north-south), 0.6 m
    # of eave all round, a fascia board at its edge; glulam beams under it every 1.2 m, north to south
    for y in range(max(by0 - 6, 0), min(by1 + 6, sy)):
        z = roofZ(min(max(y, by0), by1 - 1)) + (1 if y < by0 else 0) - (1 if y >= by1 else 0)
        for x in range(max(bx0 - 6, 0), min(bx1 + 6, sx)):
            rib = (x - bx0) % 5 == 0
            m.box(x, x + 1, y, y + 1, z, z + 2, ROOF_RIB if rib else ROOF_M)
            if x in (bx0 - 6, bx1 + 5) or y in (max(by0 - 6, 0), min(by1 + 6, sy) - 1):
                m.box(x, x + 1, y, y + 1, z - 2, z, FASCIA)
    for x in range(bx0 + 6, bx1 - 3, 12):
        for y in range(by0, by1):
            z = roofZ(y)
            m.box(x, x + 2, y, y + 1, z - 3, z, GLULAM)
    # the eaves' timber posts: the south front every 3 m, and each corner, 0.3 m square, out at the eave's edge
    for x in list(range(bx0 - 4, bx1 + 3, 30)) + [bx1 + 2]:
        for y in (by0 - 4, by1 + 1):
            if 0 <= x < sx - 2 and 0 <= y < sy - 2:
                m.box(x, x + 3, y, y + 3, 0, roofZ(min(max(y, by0), by1 - 1)), TIMBER)
    # WINDOWS (open, framed): the lobby's south wall a run of tall ones (the view: the overlook is east and south), the
    # restrooms' high small ones, and THE CLERESTORY along the north wall under the roof
    def window(x0, x1, y0, y1, z0, z1, wallFacesX):
        m.clear(x0, x1, y0, y1, z0, z1)
        if wallFacesX:
            m.box(x0, x1, y0 - 1, y0, z0 - 1, z1 + 1, TRIM)
            m.box(x0, x1, y1, y1 + 1, z0 - 1, z1 + 1, TRIM)
            m.box(x0, x1, y0, y1, z0 - 1, z0, TRIM)
            m.box(x0, x1, y0, y1, z1, z1 + 1, TRIM)
            m.box(x0, x1, (y0 + y1) // 2, (y0 + y1) // 2 + 1, z0, z1, TRIM)   # (a mullion)
        else:
            m.box(x0 - 1, x0, y0, y1, z0 - 1, z1 + 1, TRIM)
            m.box(x1, x1 + 1, y0, y1, z0 - 1, z1 + 1, TRIM)
            m.box(x0, x1, y0, y1, z0 - 1, z0, TRIM)
            m.box(x0, x1, y0, y1, z1, z1 + 1, TRIM)
            m.box((x0 + x1) // 2, (x0 + x1) // 2 + 1, y0, y1, z0, z1, TRIM)
    for x in range(partA + 8, partB - 12, 16):                       # lobby, south
        window(x, x + 12, by1 - 3, by1, FND + 8, FND + 26, False)
    for x in list(range(ix0 + 6, partA - 10, 14)) + list(range(partB + 8, ix1 - 10, 14)):   # restrooms, south, high
        window(x, x + 8, by1 - 3, by1, FND + 20, FND + 27, False)
    zc = roofZ(by0) - 9                                              # the clerestory, north
    for x in range(bx0 + 8, bx1 - 14, 14):
        window(x, x + 10, by0, by0 + 3, zc, zc + 6, False)
    for y in range(iy0 + 8, iy1 - 14, 18):                           # the ends: one each restroom
        window(bx0, bx0 + 3, y, y + 10, FND + 20, FND + 27, True)
        window(bx1 - 3, bx1, y, y + 10, FND + 20, FND + 27, True)
    # THE FRONT DOOR: the north wall's middle (the lot is to the north-west), 1.0 m x 2.2 m, a swinging leaf; a
    # granite stoop and steps from the ground to the slab, 1.6 m wide
    dx0 = (partA + partB) // 2 - 5
    m.clear(dx0, dx0 + 10, by0, by0 + 3, FND, FND + 22)
    m.box(dx0 - 1, dx0, by0, by0 + 3, FND, FND + 23, TRIM)
    m.box(dx0 + 10, dx0 + 11, by0, by0 + 3, FND, FND + 23, TRIM)
    m.box(dx0, dx0 + 10, by0, by0 + 3, FND + 22, FND + 23, TRIM)
    for s in range(6):                                               # (steps: 0.2 m rise, 0.3 m tread, down from the slab)
        m.box(dx0 - 3, dx0 + 13, by0 - 3 - 3 * s, by0 - 3 * s, 0, FND - 2 * s, granite)
    door = Model(10, 1, 22)
    door.box(0, 10, 0, 1, 0, 22, lambda X, Y, Z: np.where(((X % 3) == 0)[..., None], DOOR_D, DOOR_W))
    door.on[3:7, 0, 13:19] = False                                   # (its window)
    door.box(8, 9, 0, 1, 10, 12, STEEL)                              # (its handle)
    doorAt = (dx0, FND, by0 + 1)                                     # engine voxels (x, up, z): in the wall's middle
    # A SECOND DOORWAY, open, south to the overlook path, the lobby's east end
    sx0 = partB - 16
    m.clear(sx0, sx0 + 10, by1 - 3, by1, FND, FND + 22)
    m.box(sx0 - 1, sx0, by1 - 3, by1, FND, FND + 23, TRIM)
    m.box(sx0 + 10, sx0 + 11, by1 - 3, by1, FND, FND + 23, TRIM)
    for s in range(6):
        m.box(sx0 - 3, sx0 + 13, by1 + 3 * s, by1 + 3 + 3 * s, 0, FND - 2 * s, granite)
    # THE LOBBY: interpretive panels on its walls, 1.2 m wide, 0.9 m high, 1.0 m up; a relief-map table; two benches
    k = 0
    for x in range(partA + 6, partB - 14, 16):
        if abs(x + 6 - (dx0 + 5)) < 10:
            continue
        col = PANEL[k % 4]
        m.box(x, x + 12, iy0, iy0 + 1, FND + 10, FND + 19, TRIM)
        m.box(x + 1, x + 11, iy0 + 1, iy0 + 2, FND + 11, FND + 18, lambda X, Y, Z, c=col: np.where(((Z % 3) == 0)[..., None] & ((X % 5) > 1)[..., None], MAP_W * 0.9, c))
        k += 1
    cx, cy = (partA + partB) // 2, (iy0 + iy1) // 2 + 2
    m.box(cx - 8, cx + 8, cy - 5, cy + 5, FND, FND + 8, TIMBER)                     # the table's base
    rng = np.random.default_rng(5)
    for a in range(cx - 7, cx + 7):                                                 # its top: the pass in relief
        for b in range(cy - 4, cy + 4):
            hgt = 1 + int(2.5 * (1 + math.sin(a * 0.7) * math.cos(b * 0.9)))
            col = MAP_W if hgt >= 4 else (MAP_B if (a + b) % 11 == 0 else MAP_G)
            m.box(a, a + 1, b, b + 1, FND + 8, FND + 8 + hgt, col)
    for x0 in (partA + 4, partB - 22):                                              # benches against the north wall
        m.box(x0, x0 + 18, iy0 + 3, iy0 + 7, FND + 4, FND + 5, BENCH)
        m.box(x0 + 1, x0 + 3, iy0 + 3, iy0 + 7, FND, FND + 4, TIMBER)
        m.box(x0 + 15, x0 + 17, iy0 + 3, iy0 + 7, FND, FND + 4, TIMBER)
    # THE RESTROOMS: tiled walls to 1.5 m; three stalls along the north wall (partitions 1.8 m, raised 0.3 m off the
    # floor, open fronts), a toilet in each; a counter of two basins with a mirror over it on the south wall
    for (r0, r1) in ((ix0, partA), (partB + 2, ix1)):
        for x in range(r0, r1):
            for y in range(iy0, iy1):
                if not inner[x, y]:
                    continue
                if x in (r0, r1 - 1) or y in (iy0, iy1 - 1):
                    m.c[x, y, FND:FND + 15] = np.where(((np.arange(15) + x + y) % 4 == 0)[:, None], TILE2, TILE)
        wst = (r1 - r0 - 2) // 3
        for s in range(3):
            sx0_ = r0 + 1 + s * wst
            if s:
                m.box(sx0_, sx0_ + 1, iy0, iy0 + 15, FND + 3, FND + 21, STEEL)
            tx = sx0_ + wst // 2 - 2
            m.box(tx, tx + 4, iy0, iy0 + 7, FND, FND + 4, PORCELAIN)                # bowl
            m.box(tx, tx + 4, iy0, iy0 + 2, FND + 4, FND + 8, PORCELAIN)            # tank
        m.box(r0 + 1, r1 - 1, iy0 + 15, iy0 + 16, FND + 18, FND + 21, STEEL)       # the stalls' head rail
        m.box(r0 + 3, r1 - 3, iy1 - 6, iy1, FND + 8, FND + 9, C(150, 150, 146))    # the counter
        m.box(r0 + 3, r1 - 3, iy1 - 6, iy1, FND, FND + 8, CEDAR_D)
        for bx in (r0 + 6, r1 - 10):
            m.box(bx, bx + 4, iy1 - 5, iy1 - 2, FND + 8, FND + 9, PORCELAIN)
            m.on[bx + 1:bx + 3, iy1 - 4:iy1 - 3, FND + 8] = False                  # (its bowl)
            m.box(bx + 1, bx + 3, iy1 - 2, iy1 - 1, FND + 9, FND + 11, STEEL)       # (its tap)
        m.box(r0 + 3, r1 - 3, iy1 - 1, iy1, FND + 12, FND + 20, MIRROR)
    return m, (door, doorAt), FND


# ----------------------------------------------------------------------------------------------- THE VAULT TOILET
def vault_toilet(fp, eave, ridge, longX):
    """A precast vault toilet: barnboard concrete walls, a metal gable roof (its ridge along the long way), a steel
    door and a vent stack; a riser inside, a grab bar, a small screened window high in the gable."""
    from scipy import ndimage
    sx, sy = fp.shape
    xs, ys = np.nonzero(fp)
    bx0, bx1, by0, by1 = xs.min(), xs.max() + 1, ys.min(), ys.max() + 1
    FND = 5
    wallH = int(round(min(eave, 2.6) / V))
    rise = int(round(max(ridge - eave, 0.6) / V))
    sz = FND + wallH + rise + 16
    m = Model(sx, sy, sz)
    din = ndimage.distance_transform_edt(fp)
    wall = fp & (din <= 2)
    for a, b in zip(*np.nonzero(fp)):
        m.box(a, a + 1, b, b + 1, 0, FND, CONC2)
    for a, b in zip(*np.nonzero(wall)):
        m.box(a, a + 1, b, b + 1, FND, FND + wallH,
              lambda X, Y, Z: np.where(((Z % 4) == 0)[..., None], CONC2, CONC))
    # the gable roof: rises from both long walls to the ridge, 0.4 m of eave
    half = ((by1 - by0) if longX else (bx1 - bx0)) / 2.0
    for x in range(max(bx0 - 4, 0), min(bx1 + 4, sx)):
        for y in range(max(by0 - 4, 0), min(by1 + 4, sy)):
            d = abs((y - (by0 + by1 - 1) / 2.0) if longX else (x - (bx0 + bx1 - 1) / 2.0))
            z = FND + wallH + int(round(rise * (1 - d / (half + 4))))
            m.box(x, x + 1, y, y + 1, z, z + 2, ROOF_RIB if ((x if longX else y) % 5 == 0) else C(96, 70, 52))
            # the gable ends filled under it
            if (x in (bx0, bx1 - 1) and longX) or (y in (by0, by1 - 1) and not longX):
                if bx0 <= x < bx1 and by0 <= y < by1:
                    m.box(x, x + 1, y, y + 1, FND + wallH, z, CONC)
    # THE DOOR: the middle of a long wall -- the north one, so it swings in (the engine's door opens toward +z)
    dx0 = (bx0 + bx1) // 2 - 4
    m.clear(dx0, dx0 + 9, by0, by0 + 2, FND, FND + 21)
    for s in range(3):
        m.box(dx0 - 2, dx0 + 11, by0 - 3 - 3 * s, by0 - 3 * s, 0, FND - 2 * s, CONC2)
    door = Model(9, 1, 21)
    door.box(0, 9, 0, 1, 0, 21, lambda X, Y, Z: np.where(((Z % 5) == 0)[..., None], C(70, 84, 76), C(84, 100, 90)))
    door.box(7, 8, 0, 1, 9, 11, STEEL)
    doorAt = (dx0, FND, by0 + 1)
    # inside: the riser, a grab bar, the vent stack through the roof behind it
    cx, cy = (bx0 + bx1) // 2, by1 - 6
    m.box(cx - 3, cx + 3, cy - 3, cy + 3, FND, FND + 4, PORCELAIN * 0.9)
    m.box(bx1 - 3, bx1 - 2, cy - 6, cy + 2, FND + 8, FND + 9, STEEL)
    m.box(cx + 4, cx + 6, by1 - 3, by1 - 1, FND, sz - 2, VENT)
    # a screened vent high on the gable's south side
    m.clear(cx - 3, cx + 3, by1 - 2, by1, FND + wallH - 5, FND + wallH - 2)
    return m, (door, doorAt), FND


# -------------------------------------------------------------------------------------------------------- main
def main():
    os.makedirs(OUT, exist_ok=True)
    osm = osm_buildings()
    E, N, Z, CL = lidar_utm()
    log('lidar: %d points (the live test\'s cache)' % len(E))
    kinds, houses = [], []
    for el in osm.get('elements', []):
        g = el.get('geometry')
        tags = el.get('tags') or {}
        if not g or len(g) < 4:
            continue
        ring = np.array([UTM.transform(p['lon'], p['lat']) for p in g])
        cxE, cyN = ring[:, 0].mean(), ring[:, 1].mean()
        # its long way, and turned square to the grid when within 35 deg of it
        d = np.diff(ring, axis=0)
        L = np.hypot(d[:, 0], d[:, 1])
        ang = math.atan2(d[np.argmax(L), 1], d[np.argmax(L), 0])
        a90 = (ang + math.pi / 4) % (math.pi / 2) - math.pi / 4          # (off the nearest grid axis)
        turn = -a90 if abs(a90) <= math.radians(35) else 0.0
        cs, sn = math.cos(turn), math.sin(turn)
        loc = np.stack([(ring[:, 0] - cxE) * cs - (ring[:, 1] - cyN) * sn, (ring[:, 0] - cxE) * sn + (ring[:, 1] - cyN) * cs], 1)
        # its lidar: ground round it, returns inside it (in its own turned frame)
        pe, pn = E - cxE, N - cyN
        near = (np.abs(pe) < 30) & (np.abs(pn) < 30)
        if near.sum() < 50:
            log('%s: outside the cached lidar -- skipped' % (tags.get('name') or tags.get('amenity') or 'building'))
            continue
        qe, qn = pe[near] * cs - pn[near] * sn, pe[near] * sn + pn[near] * cs
        from matplotlib.path import Path
        inside = Path(loc).contains_points(np.c_[qe, qn])
        zn, cn_ = Z[near], CL[near]
        gr = (cn_ == 2) & ~inside & (np.hypot(qe, qn) < 25)
        gASL = float(np.percentile(zn[gr], 20)) if gr.sum() > 20 else float(np.percentile(zn, 5))
        gTop = float(np.percentile(zn[gr], 90)) if gr.sum() > 20 else gASL
        hin = zn[inside] - gASL
        stand = hin[hin > 1.5]
        name = tags.get('name') or ('vault toilet' if tags.get('amenity') == 'toilets' else 'building')
        if len(stand) < 30:
            log('%s at E %.0f N %.0f: nothing standing in the lidar (%d returns over 1.5 m) -- not built' % (name, cxE, cyN, len(stand)))
            continue
        # the grid: 0.1 m, x east, y SOUTH, a margin for eaves, posts and steps
        MG = 26
        mn, mx = loc.min(0), loc.max(0)
        sx = int(math.ceil((mx[0] - mn[0]) / V)) + 2 * MG
        sy = int(math.ceil((mx[1] - mn[1]) / V)) + 2 * MG
        img = Image.new('1', (sx, sy), 0)
        ImageDraw.Draw(img).polygon([((p[0] - mn[0]) / V + MG, (mx[1] - p[1]) / V + MG) for p in loc], fill=1)
        fp = np.array(img, bool).T                                      # [x, y]
        if 'Visitor' in name:
            # the shed: its returns' height across the building (north -> south), the eaves at each wall
            top = inside & (zn - gASL > 1.5)
            ry = qn[top]
            span = mx[1] - mn[1]
            north = np.percentile(zn[top][ry > mx[1] - 0.25 * span], 90) - gASL
            south = np.percentile(zn[top][ry < mn[1] + 0.25 * span], 90) - gASL
            eaveN, eaveS = float(north) - 0.25, float(south) - 0.25     # (the returns are the roof's top: its underside)
            model, (door, dAt), fnd = visitor_centre(fp, gASL, eaveS, eaveN)
            desc = 'shed roof %.1f m (south) -> %.1f m (north)' % (eaveS, eaveN)
        else:
            ridge = float(np.percentile(stand, 95))
            eave = float(np.clip(np.percentile(stand, 20), 2.3, ridge - 0.5))
            longX = (mx[0] - mn[0]) >= (mx[1] - mn[1])
            model, (door, dAt), fnd = vault_toilet(fp, eave, ridge, longX)
            desc = 'gable, eaves %.1f m, ridge %.1f m' % (eave, ridge)
        k = len(kinds)
        fn = '%d_%s' % (k, name.lower().replace(' ', '_'))
        nv, npal = model.write(os.path.join(OUT, fn + '.vox'))
        door.write(os.path.join(OUT, fn + '_door.vox'))
        with open(os.path.join(OUT, fn + '_door.txt'), 'w', newline='\n') as f:
            f.write('# %s\'s front door: its corner in the building\'s engine voxels (x, up, z) -- tools/wapass_buildings.py\n' % name)
            f.write('%d %d %d\n' % dAt)
        kinds.append('%s|game/assets/build/wapass/%s.vox|0|game/assets/build/wapass/%s_door.vox|game/assets/build/wapass/%s_door.txt'
                     % (name, fn, fn, fn))
        # its place: the model's north-west corner in world metres (x = E - ce, z = cn - N), its bottom above sea level --
        # the slab at the ground's high side round it (no hill inside), the base FND voxels under that
        x0E = cxE + mn[0] - MG * V
        y0N = cyN + mx[1] + MG * V
        slab = max(gTop, gASL) + 0.15
        base = slab - fnd * V
        houses.append('wapass %.2f %.2f %.2f 0.000 %d' % (x0E - CE, CN - y0N, base, FIRST_KIND + k))
        log('%-30s kind %d: %.1f x %.1f m, %s, turned %.0f deg, ground %.1f m ASL, %d voxels (%d colours) -> %s.vox'
            % (name, FIRST_KIND + k, mx[0] - mn[0], mx[1] - mn[1], desc, math.degrees(turn), gASL, nv, npal, fn))
    with open(KINDS, 'w', newline='\n') as f:
        f.write('# Washington Pass\'s buildings as house kinds, from %d on (name|model|footVox|door model|door place) -- '
                'tools/wapass_buildings.py\n' % FIRST_KIND)
        f.write('\n'.join(kinds) + '\n')
    with open(HOUSES, 'w', newline='\n') as f:
        f.write('\n'.join(houses) + '\n')
    log('%d buildings -> %s, %s' % (len(kinds), KINDS, HOUSES))


if __name__ == '__main__':
    main()
