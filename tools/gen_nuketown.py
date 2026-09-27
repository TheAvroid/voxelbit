"""NUKETOWN HD -- a hyper-detailed rebuild of Black Ops' Nuketown, at 10 cm.

(user 2026-09-26: "remove the waterpark. I want you to try to create a
hyperdetailed version of nuketown." -- then, rightly: "did you even scan the
internet for how nuketown looks?")

WHAT IT IS BUILT FROM -- the Call of Duty wiki's text, minimap, bird's-eye view,
loading screen and sign (callofduty.fandom.com/wiki/Nuketown_(map) and /Trivia):

  * A CUL-DE-SAC in the middle, the end of Trinity Ave, which runs east out of the
    map. Around it: the school bus (a flat-fronted 1950s transit type, "SCHOOL BUS"
    over the windscreen, silver roof) parked across the circle, the red 1950
    Peterbilt cab-over moving truck with a silver box, and a military jeep parked
    in front of them.
  * The WELCOME TO NUKETOWN sign -- a red board on concrete pillars, "Population
    01" on flip cards -- at the west end, and behind it, out of bounds, the
    DOOMSDAY CLOCK on a lattice tower.
  * TWO HOUSES facing each other across the circle, "nearly symmetrical": two
    storeys, the lower in colour (the YELLOW house, Woods, no. 11; the GREEN
    house, Mason, no. 13) and the upper in white siding, under a shallow grey
    roof; an attached white garage with a grey door on the street side; a big
    upper window over the centre; a deck at the back with a wooden stair from the
    yard to the upper floor -- the upper floor has three ways in: that stair, the
    stair inside, and climbing in through the front window.
  * BACKYARDS -- the spawns -- behind brown wooden fences: the yellow yard has
    the shed, the swing set and garden beds; the green yard has the fallout
    shelter. Front yards with white picket fences, hedges, mailboxes (WOODS,
    MASON), tall white street lamps, telephone poles and wire.
  * Outside the fences: desert, rocks and brush, and more houses out of bounds.

THE GRID -- 56 x 90 m, x east, z north. The street runs along x at z = 45 m,
the cul-de-sac's circle is at x = 23 m. The house pair is MIRRORED across the
street (z -> NZ - z), as the real map is, so both garages are on the east; the
yards, the vehicles and the landmarks are placed per side.

THE PLAYER IS 2 m (Player::eye), so storeys are 4 m and doors 3 m.
"""
import math
import os
import struct

import numpy as np
from scipy import ndimage

NX, NY, NZ = 560, 300, 900
G = 12                            # the ground's top row
S = 40                            # a storey
MID = NZ // 2                     # the street's centre line
CX, CZ = 230, MID                 # the cul-de-sac
SEED = 1961
MODELS = os.path.join(os.path.dirname(os.path.dirname(os.path.abspath(__file__))), 'source', 'gen',
                      'models.bin')

PAL = []
IDX = {}


def col(name, rgb):
    if isinstance(rgb, str):
        IDX[name] = IDX[rgb]
        return
    IDX[name] = len(PAL) + 1
    PAL.append(tuple(int(v) for v in rgb))


for n, c in [
    # ground
    ('lawn', (74, 122, 58)), ('sand1', (198, 176, 136)), ('sand2', (178, 156, 118)),
    ('dirt', (116, 88, 62)), ('rock', (150, 132, 112)), ('brush', (118, 100, 72)),
    ('asphalt1', (66, 66, 70)), ('asphalt2', (78, 78, 80)), ('concrete', (182, 178, 170)),
    ('concrete2', (160, 156, 148)), ('line_y', (226, 192, 70)),
    # the houses
    ('yel', (232, 200, 104)), ('yel2', (212, 180, 88)), ('grn', (86, 180, 150)), ('grn2', (70, 160, 132)),
    ('white', (234, 232, 224)), ('white2', (214, 212, 204)), ('roof1', (104, 106, 112)),
    ('roof2', (118, 120, 126)), ('roof3', (88, 90, 96)), ('gdoor', (158, 158, 154)),
    ('door_r', (150, 44, 38)), ('glass', (54, 70, 84)), ('found', (140, 138, 132)),
    ('brick1', (150, 80, 62)), ('brick2', (126, 66, 52)),
    # inside
    ('wall_in', (222, 210, 186)), ('wall_in2', (190, 208, 214)), ('floor_w', (150, 106, 68)),
    ('floor_w2', (134, 92, 58)), ('tile_k', (32, 32, 36)), ('mint', (154, 206, 190)),
    ('sofa', (196, 118, 128)), ('rug', (118, 62, 70)), ('steel', (168, 172, 176)), ('black', (28, 28, 30)),
    ('book1', (120, 40, 40)), ('book2', (46, 70, 120)),
    # yards
    ('fence', (148, 108, 72)), ('fence2', (128, 92, 60)), ('hedge', (66, 96, 50)), ('hedge2', (80, 106, 60)),
    ('wood', (140, 104, 70)), ('wood_dk', (96, 70, 50)), ('canvas', (220, 212, 190)), ('blue', (64, 110, 180)),
    ('shelter', (120, 122, 110)), ('hazard', (220, 180, 40)),
    # vehicles
    ('bus_y', (228, 176, 40)), ('bus_roof', (212, 212, 204)), ('chrome', (204, 208, 212)),
    ('tyre', (34, 34, 36)), ('truck_r', (150, 36, 34)), ('box_g', (170, 172, 170)),
    ('jeep', (84, 90, 58)), ('car_g', (170, 204, 176)), ('light', (248, 232, 160)),
    # the sign, the clock, people
    ('sign_r', (150, 46, 38)), ('letter', (214, 222, 218)), ('skin', (232, 210, 186)),
    ('pink', (224, 150, 166)),
]:
    col(n, c)

rng = np.random.default_rng(SEED)
V = np.zeros((NX, NY, NZ), np.uint8)


def I(name):
    return np.uint8(IDX[name])


def hsh(*a):
    with np.errstate(over='ignore'):
        return _hsh(*a)


def _hsh(*a):
    h = np.uint64(1469598103934665603)
    for v in a:
        h = (h ^ np.asarray(v).astype(np.uint64)) * np.uint64(1099511628211)
        h ^= h >> np.uint64(29)
    return (h & np.uint64(0xFFFFFF)).astype(np.float64) / float(0xFFFFFF)


# EVERY DRAWING CALL GOES THROUGH V, WHICH IS SWAPPED FOR A SMALL CANVAS WHILE
# A VEHICLE IS BUILT -- so the bus is drawn axis-aligned in its own grid and then
# stamped into the map turned to the angle the real one sits at.
def clip_box(x0, x1, y0, y1, z0, z1):
    sx, sy, sz = V.shape
    return (max(0, int(x0)), min(sx, int(x1)), max(0, int(y0)), min(sy, int(y1)), max(0, int(z0)),
            min(sz, int(z1)))


def box(x0, x1, y0, y1, z0, z1, c):
    x0, x1, y0, y1, z0, z1 = clip_box(x0, x1, y0, y1, z0, z1)
    if x1 > x0 and y1 > y0 and z1 > z0:
        V[x0:x1, y0:y1, z0:z1] = c


def air(x0, x1, y0, y1, z0, z1):
    box(x0, x1, y0, y1, z0, z1, 0)


def boxf(x0, x1, y0, y1, z0, z1, f):
    x0, x1, y0, y1, z0, z1 = clip_box(x0, x1, y0, y1, z0, z1)
    if x1 <= x0 or y1 <= y0 or z1 <= z0:
        return
    X, Y, Z = np.ogrid[x0:x1, y0:y1, z0:z1]
    V[x0:x1, y0:y1, z0:z1] = np.broadcast_to(f(X, Y, Z), (x1 - x0, y1 - y0, z1 - z0))


def disc(cx, y0, cz, r, c, y1=None):
    y1 = y0 + 1 if y1 is None else y1
    ri = int(math.ceil(r)) + 1
    a0, a1, b0, b1, c0, c1 = clip_box(cx - ri, cx + ri + 1, y0, y1, cz - ri, cz + ri + 1)
    if a1 <= a0 or b1 <= b0 or c1 <= c0:
        return
    X, Z = np.ogrid[a0:a1, c0:c1]
    m = (X - cx) ** 2 + (Z - cz) ** 2 <= r * r
    for yy in range(b0, b1):
        V[a0:a1, yy, c0:c1][m] = c


def wheel_x(cx, cy, cz, r):
    """A wheel on an x axle: tyre, whitewall ring on the outer face, a hub."""
    for d in range(-2, 2):
        X = cx + d
        Y, Z = np.ogrid[cy - int(r) - 1:cy + int(r) + 2, cz - int(r) - 1:cz + int(r) + 2]
        q = (Y - cy) ** 2 + (Z - cz) ** 2
        c = np.where(q <= 2.2, IDX['chrome'], IDX['tyre']).astype(np.uint8)
        a0, a1, b0, b1, c0, c1 = clip_box(X, X + 1, cy - int(r) - 1, cy + int(r) + 2, cz - int(r) - 1,
                                          cz + int(r) + 2)
        if a1 <= a0 or b1 <= b0 or c1 <= c0:
            continue
        m = q <= r * r
        sub = V[X, b0:b1, c0:c1]
        mm = m[b0 - (cy - int(r) - 1):b1 - (cy - int(r) - 1), c0 - (cz - int(r) - 1):c1 - (cz - int(r) - 1)]
        cc = c[b0 - (cy - int(r) - 1):b1 - (cy - int(r) - 1), c0 - (cz - int(r) - 1):c1 - (cz - int(r) - 1)]
        sub[mm] = cc[mm]


# ===========================================================================
# THE WOOD'S FLOWERS -- in the beds and the window boxes
# ===========================================================================
def _fold(c, tol):
    for k, p in enumerate(PAL):
        if (p[0] - c[0]) ** 2 + (p[1] - c[1]) ** 2 + (p[2] - c[2]) ** 2 <= tol * tol:
            return k + 1
    PAL.append(tuple(c))
    return len(PAL)


FLOWERS = []


def import_flowers():
    if not os.path.exists(MODELS):
        return
    b = open(MODELS, 'rb').read()
    o = 4
    for _ in range(struct.unpack_from('<I', b, 0)[0]):
        L = struct.unpack_from('<I', b, o)[0]
        o += 4
        name = b[o:o + L].decode()
        o += L
        sx, sy, sz = struct.unpack_from('<3i', b, o)
        o += 12
        m = np.frombuffer(b, np.uint8, sx * sy * sz, o).reshape(sz, sy, sx)
        o += sx * sy * sz
        pal = np.frombuffer(b, np.uint8, 1020, o).reshape(255, 4)
        o += 1020
        if not name.startswith('flower'):
            continue
        lut = np.zeros(256, np.uint8)
        for v in np.unique(m[m > 0]):
            r, g, bb = (int(x) for x in pal[v - 1][:3])
            if g > r + 24 and g > bb + 24:
                r = g - 24
            lut[v] = _fold((r, g, bb), 44)
        FLOWERS.append(lut[m.transpose(2, 0, 1)])


def flower(x, y, z, k):
    if not FLOWERS:
        return
    m = FLOWERS[k % len(FLOWERS)]
    sx, sy, sz = m.shape
    x0, z0 = x - sx // 2, z - sz // 2
    a0, a1, b0, b1, c0, c1 = clip_box(x0, x0 + sx, y, y + sy, z0, z0 + sz)
    if a1 <= a0 or b1 <= b0 or c1 <= c0:
        return
    src = m[a0 - x0:a1 - x0, b0 - y:b1 - y, c0 - z0:c1 - z0]
    dst = V[a0:a1, b0:b1, c0:c1]
    dst[src > 0] = src[src > 0]


# ===========================================================================
# THE HOUSE -- the south one (the yellow house); the green one is its mirror
# ===========================================================================
HX0, HX1, HZ0, HZ1 = 130, 290, 206, 306        # the main block, front (the circle) at +z
GX0, GX1, GZ0, GZ1 = 290, 370, 224, 306        # the garage, east, its door at +z
FB = G + 5
T = 3
TOP = FB + 2 * S


def two_tone(lower, lower2):
    """The lower storey in the house's colour, the upper in white -- both as
    boards whose bottom row is a shade darker (the shadow under the lap)."""
    a, b, w1, w2 = IDX[lower], IDX[lower2], IDX['white'], IDX['white2']

    def f(X, Y, Z):
        lip = ((Y - FB) % 3) == 0
        up = Y >= FB + S
        return np.where(up, np.where(lip, w2, w1), np.where(lip, b, a)).astype(np.uint8)
    return f


def clapboard_lip(x0, x1, z0, z1, y0, y1, lower2):
    """THE BOARDS STAND PROUD: every third row one voxel out, all the way round --
    real relief, merged by the mesher into long strips."""
    for y in range(y0, y1):
        if (y - FB) % 3 != 0:
            continue
        c = I('white2') if y >= FB + S else I(lower2)
        box(x0 - 1, x1 + 1, y, y + 1, z0 - 1, z0, c)
        box(x0 - 1, x1 + 1, y, y + 1, z1, z1 + 1, c)
        box(x0 - 1, x0, y, y + 1, z0 - 1, z1 + 1, c)
        box(x1, x1 + 1, y, y + 1, z0 - 1, z1 + 1, c)


def window(side, u, yb, rect, w=16, h=18, panes=(2, 2), box_flowers=False, trim='white'):
    """Opening, a frame proud of the boards, head cap, sill, mullions, glass set
    back a voxel -- and, if asked, a window box of the wood's flowers."""
    x0, x1, z0, z1 = rect
    tr = I(trim)
    ys, ye = yb, yb + h
    if side in 'NS':
        zi0, zi1 = (z0, z0 + T) if side == 'S' else (z1 - T, z1)
        zo = zi0 - 2 if side == 'S' else zi1 + 1
        dz = -1 if side == 'S' else 1
        a0, a1 = u - w // 2, u + w // 2
        air(a0, a1, ys, ye, min(zi0, zo) , max(zi1, zo) + 1)
        box(a0 - 2, a1 + 2, ys - 2, ye + 2, zo, zo + 1, tr)
        air(a0, a1, ys, ye, zo, zo + 1)
        box(a0 - 3, a1 + 3, ye + 2, ye + 4, min(zo, zo + dz), max(zo, zo + dz) + 1, tr)
        box(a0 - 3, a1 + 3, ys - 3, ys - 2, min(zo, zo + 2 * dz), max(zo, zo + 2 * dz) + 1, tr)
        zm = zi0 + 1
        for k in range(1, panes[0]):
            xx = a0 + k * w // panes[0]
            box(xx, xx + 1, ys, ye, zm, zm + 1, tr)
        for k in range(1, panes[1]):
            yy = ys + k * h // panes[1]
            box(a0, a1, yy, yy + 1, zm, zm + 1, tr)
        if box_flowers:
            box(a0 - 1, a1 + 1, ys - 6, ys - 3, min(zo, zo + 3 * dz), max(zo, zo + 3 * dz) + 1, I('wood'))
            for k in range(a0, a1, 3):
                flower(k, ys - 3, zo + 2 * dz, k)
    else:
        xi0, xi1 = (x0, x0 + T) if side == 'W' else (x1 - T, x1)
        xo = xi0 - 2 if side == 'W' else xi1 + 1
        dx = -1 if side == 'W' else 1
        a0, a1 = u - w // 2, u + w // 2
        air(min(xi0, xo), max(xi1, xo) + 1, ys, ye, a0, a1)
        box(xo, xo + 1, ys - 2, ye + 2, a0 - 2, a1 + 2, tr)
        air(xo, xo + 1, ys, ye, a0, a1)
        box(min(xo, xo + dx), max(xo, xo + dx) + 1, ye + 2, ye + 4, a0 - 3, a1 + 3, tr)
        box(min(xo, xo + 2 * dx), max(xo, xo + 2 * dx) + 1, ys - 3, ys - 2, a0 - 3, a1 + 3, tr)
        xm = xi0 + 1
        for k in range(1, panes[0]):
            zz = a0 + k * w // panes[0]
            box(xm, xm + 1, ys, ye, zz, zz + 1, tr)
        for k in range(1, panes[1]):
            yy = ys + k * h // panes[1]
            box(xm, xm + 1, yy, yy + 1, a0, a1, tr)


def door(side, u, yb, rect, colour, w=16, h=30):
    """An opening in a trimmed frame, the panelled leaf swung open inside."""
    x0, x1, z0, z1 = rect
    tr = I('white')
    if side in 'NS':
        zi0, zi1 = (z0, z0 + T) if side == 'S' else (z1 - T, z1)
        zo = zi0 - 2 if side == 'S' else zi1 + 1
        a0, a1 = u - w // 2, u + w // 2
        air(a0, a1, yb, yb + h, min(zi0, zo), max(zi1, zo) + 1)
        box(a0 - 3, a0, yb, yb + h + 3, zo, zo + 1, tr)
        box(a1, a1 + 3, yb, yb + h + 3, zo, zo + 1, tr)
        box(a0 - 3, a1 + 3, yb + h, yb + h + 3, zo, zo + 1, tr)
        leaf = zi1 if side == 'S' else zi0 - 14
        box(a1 - 2, a1, yb, yb + h, leaf, leaf + 14, colour)
        for py in (yb + 4, yb + 17):
            box(a1 - 3, a1 - 2, py, py + 9, leaf + 3, leaf + 11, colour)
    else:
        xi0, xi1 = (x0, x0 + T) if side == 'W' else (x1 - T, x1)
        xo = xi0 - 2 if side == 'W' else xi1 + 1
        a0, a1 = u - w // 2, u + w // 2
        air(min(xi0, xo), max(xi1, xo) + 1, yb, yb + h, a0, a1)
        box(xo, xo + 1, yb, yb + h + 3, a0 - 3, a0, tr)
        box(xo, xo + 1, yb, yb + h + 3, a1, a1 + 3, tr)
        box(xo, xo + 1, yb + h, yb + h + 3, a0 - 3, a1 + 3, tr)
        leaf = xi1 if side == 'W' else xi0 - 14
        box(leaf, leaf + 14, yb, yb + h, a1 - 2, a1, colour)


def low_roof(x0, x1, z0, z1, y0, over=8, gable_fn=None):
    """THE SHALLOW GABLE the Nuketown houses have: the ridge along x, a rise of
    one voxel for every two in, shingle courses in two shades with offset tab
    joints, a fascia board and a gutter along both eaves."""
    ra, rb, rd = IDX['roof1'], IDX['roof2'], IDX['roof3']
    span = z1 - z0
    k = 0
    while True:
        y = y0 + k - over // 2
        za, zb = z0 - over + 2 * k, z1 + over - 2 * k
        if zb - za < 2:
            break
        xs = np.arange(x0 - over, x1 + over)
        course = k // 2
        tab = ((xs + course * 4) % 8 == 0)
        rowc = np.where(tab, rd, ra if course % 2 == 0 else rb).astype(np.uint8)
        xa, xb = max(0, x0 - over), min(V.shape[0], x1 + over)
        for zz in (za, za + 1, zb - 2, zb - 1):
            if 0 <= y < V.shape[1] and 0 <= zz < V.shape[2]:
                V[xa:xb, y, zz] = rowc[xa - (x0 - over):xb - (x0 - over)]
        # the underside is closed, and the gable ends are filled with siding
        if y >= y0 and gable_fn is not None:
            boxf(x0, x0 + T, y, y + 1, max(za, z0), min(zb, z1), gable_fn)
            boxf(x1 - T, x1, y, y + 1, max(za, z0), min(zb, z1), gable_fn)
        k += 1
    for zz, dz in ((z0 - over, -1), (z1 + over - 1, 1)):
        ye = y0 - over // 2
        box(x0 - over, x1 + over, ye - 2, ye, zz, zz + 1, I('white'))
        box(x0 - over, x1 + over, ye - 3, ye - 2, zz + dz, zz + dz + 1, I('white'))
        box(x0 - over, x1 + over, ye - 2, ye - 1, zz + 2 * dz, zz + 2 * dz + 1, I('white'))
    ridge = y0 + span // 4 + 1
    box(x0 - over, x1 + over, ridge - 1, ridge + 1, (z0 + z1) // 2 - 2, (z0 + z1) // 2 + 2, rd)
    return ridge


def brick_fn(X, Y, Z):
    course = Y // 2
    b = (X + Z + (course % 2) * 3) // 6
    s = np.where(hsh(b, course) > 0.5, IDX['brick1'], IDX['brick2'])
    m = ((X + Z + (course % 2) * 3) % 6 == 0) | (Y % 2 == 0)
    return np.where(m, IDX['concrete'], s).astype(np.uint8)


def plank_fn(X, Y, Z):
    return np.where((X // 3) % 2 == 0, IDX['floor_w'], IDX['floor_w2']).astype(np.uint8)


def checker_fn(X, Y, Z):
    return np.where(((X // 4) + (Z // 4)) % 2 == 0, IDX['white'], IDX['tile_k']).astype(np.uint8)


def house(lower, lower2):
    x0, x1, z0, z1 = HX0, HX1, HZ0, HZ1
    rect = (x0, x1, z0, z1)
    f = two_tone(lower, lower2)
    # foundation, the ground floor, the upper floor
    box(x0 - 2, x1 + 2, G - 2, FB, z0 - 2, z1 + 2, I('found'))
    boxf(x0 + T, x1 - T, FB - 1, FB, z0 + T, z1 - T, plank_fn)
    boxf(x0 + T, x1 - T, FB + S - 3, FB + S, z0 + T, z1 - T, plank_fn)
    boxf(x0, x1, FB, TOP, z0, z0 + T, f)
    boxf(x0, x1, FB, TOP, z1 - T, z1, f)
    boxf(x0, x0 + T, FB, TOP, z0, z1, f)
    boxf(x1 - T, x1, FB, TOP, z0, z1, f)
    clapboard_lip(x0, x1, z0, z1, FB + 3, TOP - 3, lower2)
    for cx_, cz_ in ((x0 - 2, z0 - 2), (x1 - 1, z0 - 2), (x0 - 2, z1 - 1), (x1 - 1, z1 - 1)):
        box(cx_, cx_ + 3, FB, TOP, cz_, cz_ + 3, I('white'))
    # the belt between the storeys: a white band, proud, all the way round
    for (a, b) in ((FB + S - 2, FB + S + 1), (TOP - 3, TOP)):
        box(x0 - 2, x1 + 2, a, b, z0 - 2, z0, I('white'))
        box(x0 - 2, x1 + 2, a, b, z1, z1 + 2, I('white'))
        box(x0 - 2, x0, a, b, z0 - 2, z1 + 2, I('white'))
        box(x1, x1 + 2, a, b, z0 - 2, z1 + 2, I('white'))
    # plaster inside
    boxf(x0 + T, x1 - T, FB, TOP, z0 + T, z0 + T + 1,
         lambda X, Y, Z: np.where(Y < FB + S, IDX['wall_in'], IDX['wall_in2']).astype(np.uint8))
    boxf(x0 + T, x1 - T, FB, TOP, z1 - T - 1, z1 - T,
         lambda X, Y, Z: np.where(Y < FB + S, IDX['wall_in'], IDX['wall_in2']).astype(np.uint8))
    # the partition: living room west, kitchen east, a doorway through
    px = x0 + 90
    box(px, px + 2, FB, TOP, z0 + T, z1 - T, I('wall_in'))
    air(px, px + 2, FB, FB + 28, z0 + 30, z0 + 50)
    air(px, px + 2, FB + S, FB + S + 28, z0 + 30, z0 + 50)
    boxf(px + 2, x1 - T, FB - 1, FB, z0 + T, z1 - T, checker_fn)
    # THE FRONT (the circle): a door, the picture window, the big window upstairs
    door('N', x0 + 110, FB, rect, I('door_r'))
    window('N', x0 + 48, FB + 8, rect, w=40, h=20, panes=(4, 1), box_flowers=True)
    window('N', x0 + 140, FB + 10, rect, w=14, h=16)
    window('N', x0 + 70, FB + S + 8, rect, w=56, h=20, panes=(4, 2))       # over the centre
    window('N', x0 + 132, FB + S + 10, rect, w=16, h=16)
    # the back: the kitchen door and window, the deck door and windows upstairs
    door('S', x0 + 130, FB, rect, I('door_r'))
    window('S', x0 + 105, FB + 12, rect, w=12, h=12, panes=(2, 1))
    window('S', x0 + 40, FB + 10, rect, w=16, h=16)
    door('S', x0 + 40, FB + S, rect, I('door_r'))
    window('S', x0 + 110, FB + S + 10, rect, w=16, h=16)
    # the ends
    for yb in (FB + 10, FB + S + 10):
        window('W', (z0 + z1) // 2, yb, rect, w=16, h=16)
    # the front stoop and the little roof over the door
    box(x0 + 98, x0 + 122, G, FB, z1 + 2, z1 + 14, I('concrete'))
    box(x0 + 100, x0 + 120, G, FB - 3, z1 + 14, z1 + 18, I('concrete2'))
    box(x0 + 96, x0 + 124, FB + 34, FB + 36, z1 + 1, z1 + 16, I('white'))
    box(x0 + 95, x0 + 125, FB + 36, FB + 37, z1 + 1, z1 + 17, I('roof1'))
    for px_ in (x0 + 97, x0 + 121):
        for k in range(8):
            box(px_ + (k % 2), px_ + 2, FB + 26 + k, FB + 27 + k, z1 + 1, z1 + 2, I('white'))
    box(x0 + 108, x0 + 112, FB + 30, FB + 33, z1 + 1, z1 + 2, I('light'))
    # THE DECK AT THE BACK, and its wooden stair up from the yard (west end)
    dz0 = z0 - 30
    box(x0 - 2, x0 + 80, FB + S - 3, FB + S, dz0, z0, I('wood'))
    for k in range(x0 - 2, x0 + 80, 3):
        box(k, k + 1, FB + S - 3, FB + S, dz0, z0, I('wood_dk'))
    for px_ in (x0 - 2, x0 + 38, x0 + 77):
        box(px_, px_ + 3, G, FB + S - 3, dz0, dz0 + 3, I('wood_dk'))
    for k in range(x0 - 2, x0 + 80):
        if (k - x0) % 6 == 0:
            box(k, k + 1, FB + S, FB + S + 11, dz0, dz0 + 1, I('wood'))
    box(x0 - 2, x0 + 80, FB + S + 10, FB + S + 12, dz0, dz0 + 2, I('wood'))
    box(x0 + 78, x0 + 80, FB + S, FB + S + 12, dz0, z0, I('wood'))
    # the lattice skirt under the deck -- the crossed slats the bird's-eye shows
    for k in range(0, 80, 2):
        for y in range(G + 1, FB + S - 3):
            if (k + y) % 8 == 0 or (k - y) % 8 == 0:
                box(x0 - 2 + k, x0 - 1 + k, y, y + 1, dz0, dz0 + 1, I('wood'))
    # the stair: down from a landing at the deck's west end, away from the house
    n = (FB + S - 3 - G) // 3
    sx0 = x0 - 20
    for s_ in range(n):
        top_ = FB + S - 3 - s_ * 3
        box(sx0, sx0 + 16, G, top_, dz0 - (s_ + 1) * 4, dz0 - s_ * 4, I('wood'))
        box(sx0 - 2, sx0, top_, top_ + 11, dz0 - (s_ + 1) * 4, dz0 - s_ * 4, I('wood_dk'))
    box(sx0, sx0 + 18, FB + S - 3, FB + S, dz0, dz0 + 20, I('wood'))            # the landing
    box(sx0 - 2, sx0, FB + S, FB + S + 12, dz0, dz0 + 20, I('wood'))
    # inside, downstairs
    y = FB
    box(x0 + 12, x0 + 44, y, y + 5, z1 - T - 14, z1 - T - 4, I('sofa'))       # the sofa
    box(x0 + 12, x0 + 44, y + 5, y + 11, z1 - T - 6, z1 - T - 4, I('sofa'))
    box(x0 + 22, x0 + 38, y, y + 11, z0 + T + 20, z0 + T + 28, I('wood_dk'))  # the TV set
    box(x0 + 24, x0 + 36, y + 3, y + 10, z0 + T + 28, z0 + T + 29, I('glass'))
    for k in range(6):
        V[x0 + 29 - k, y + 12 + k, z0 + T + 24] = I('chrome')
        V[x0 + 30 + k, y + 12 + k, z0 + T + 24] = I('chrome')
    box(x0 + 16, x0 + 50, y, y + 1, z0 + T + 36, z1 - T - 20, I('rug'))
    box(x0 + 4, x0 + 10, y, y + 30, z0 + T + 40, z0 + T + 70, I('wood'))       # the bookshelf
    for yy in (y + 6, y + 13, y + 20, y + 27):
        box(x0 + 4, x0 + 10, yy, yy + 1, z0 + T + 40, z0 + T + 70, I('wood_dk'))
        for kk in range(z0 + T + 41, z0 + T + 69, 2):
            box(x0 + 6, x0 + 9, yy + 1, yy + 5, kk, kk + 1, I('book1') if kk % 4 else I('book2'))
    box(px + 6, x1 - T - 2, y, y + 9, z0 + T + 1, z0 + T + 8, I('mint'))       # counters
    box(px + 6, x1 - T - 2, y + 9, y + 10, z0 + T, z0 + T + 8, I('white'))
    for k in range(px + 7, x1 - T - 3, 7):
        box(k, k + 5, y + 2, y + 8, z0 + T + 8, z0 + T + 9, I('mint'))
    box(x1 - T - 12, x1 - T - 2, y, y + 22, z0 + T + 20, z0 + T + 29, I('mint'))   # the fridge
    box(x1 - T - 13, x1 - T - 12, y + 6, y + 13, z0 + T + 22, z0 + T + 23, I('chrome'))
    box(px + 30, px + 46, y + 8, y + 9, z0 + T + 40, z0 + T + 52, I('white'))  # the table
    box(px + 37, px + 39, y, y + 8, z0 + T + 45, z0 + T + 47, I('chrome'))
    # the stairs up, along the partition, the floor opened above them
    for s in range(S // 3):
        zz = z1 - T - 4 - s * 4
        box(px - 16, px, FB, FB + (s + 1) * 3, zz, zz + 4, I('floor_w'))
    air(px - 16, px, FB + S - 3, FB + S, z1 - T - 4 - (S // 3) * 4 + 8, z1 - T)
    # upstairs: two beds and a desk
    y = FB + S
    for bx in (x0 + 110, x0 + 135):
        box(bx, bx + 16, y, y + 5, z0 + T + 20, z0 + T + 42, I('wood'))
        box(bx + 1, bx + 15, y + 5, y + 7, z0 + T + 21, z0 + T + 41, I('blue'))
        box(bx + 2, bx + 14, y + 7, y + 8, z0 + T + 36, z0 + T + 40, I('white'))
        box(bx, bx + 16, y, y + 12, z0 + T + 41, z0 + T + 43, I('wood_dk'))
    box(x0 + 10, x0 + 30, y + 8, y + 9, z0 + T + 10, z0 + T + 20, I('wood'))
    box(x0 + 10, x0 + 12, y, y + 8, z0 + T + 10, z0 + T + 20, I('wood_dk'))
    box(x0 + 28, x0 + 30, y, y + 8, z0 + T + 10, z0 + T + 20, I('wood_dk'))
    # the roof and the chimney
    ridge = low_roof(x0, x1, z0, z1, TOP, gable_fn=lambda X, Y, Z: np.where(
        ((Y - FB) % 3) == 0, IDX['white2'], IDX['white']).astype(np.uint8))
    boxf(x0 + 20, x0 + 32, FB, ridge + 12, (z0 + z1) // 2 - 6, (z0 + z1) // 2 + 6, brick_fn)
    box(x0 + 19, x0 + 33, ridge + 12, ridge + 14, (z0 + z1) // 2 - 7, (z0 + z1) // 2 + 7, I('concrete2'))
    air(x0 + 23, x0 + 29, ridge + 6, ridge + 14, (z0 + z1) // 2 - 3, (z0 + z1) // 2 + 3)
    # -- the garage: white boards, a grey sectional door rolled up, a shallow roof
    g0, g1, h0, h1 = GX0, GX1, GZ0, GZ1
    grect = (g0, g1, h0, h1)
    gtop = FB + 34
    wf = two_tone('white', 'white2')
    box(g0 - 2, g1 + 2, G - 2, G + 1, h0 - 2, h1 + 2, I('found'))
    box(g0, g1, G + 1, gtop, h0, h1, 0)
    boxf(g0, g1, G + 1, gtop, h0, h0 + T, wf)
    boxf(g0, g1, G + 1, gtop, h1 - T, h1, wf)
    boxf(g1 - T, g1, G + 1, gtop, h0, h1, wf)
    clapboard_lip(g0, g1, h0, h1, FB + 3, gtop - 3, 'white2')
    box(g0 + T, g1 - T, G, G + 1, h0 + T, h1 - T, I('concrete'))
    dx0, dx1 = g0 + 10, g1 - 10
    box(dx0, dx1, G + 1, gtop - 4, h1 - T, h1, I('gdoor'))
    air(dx0, dx1, G + 1, G + 26, h1 - T - 1, h1 + 1)
    for y in range(G + 26, gtop - 4):
        if (y - G) % 6 == 0:
            box(dx0, dx1, y, y + 1, h1, h1 + 1, I('concrete2'))
    box(dx0 - 3, dx0, G + 1, gtop - 2, h1, h1 + 1, I('white'))
    box(dx1, dx1 + 3, G + 1, gtop - 2, h1, h1 + 1, I('white'))
    door('S', g0 + 60, G + 1, grect, I('door_r'))
    low_roof(g0, g1 + 2, h0, h1, gtop, over=6, gable_fn=lambda X, Y, Z: np.full(np.broadcast(X, Y, Z).shape,
                                                                               IDX['white'], np.uint8))
    # the workbench, shelves, the "Scientific Beef" cans, a flag on the wall
    box(g1 - T - 10, g1 - T, G + 1, G + 10, h0 + 8, h0 + 50, I('wood'))
    for k in range(6):
        box(g1 - T - 6, g1 - T - 3, G + 10, G + 13, h0 + 10 + k * 6, h0 + 13 + k * 6,
            I(['steel', 'door_r', 'steel', 'blue', 'steel', 'hazard'][k]))
    box(g0 + T, g0 + T + 8, G + 1, G + 26, h0 + 8, h0 + 50, I('wood_dk'))
    for y in (G + 8, G + 16, G + 24):
        box(g0 + T, g0 + T + 8, y, y + 1, h0 + 8, h0 + 50, I('wood'))
        for k in range(4):
            box(g0 + T + 1, g0 + T + 6, y + 1, y + 6, h0 + 10 + k * 9, h0 + 16 + k * 9, I('canvas'))
    for k in range(10):
        box(g0 + T + 30, g0 + T + 50, G + 16 + k, G + 17 + k, h0 + T, h0 + T + 1,
            I('door_r') if k % 2 else I('white'))
    box(g0 + T + 30, g0 + T + 40, G + 21, G + 26, h0 + T, h0 + T + 1, I('blue'))


# ===========================================================================
# THE VEHICLES -- each drawn in its own canvas, then stamped turned
# ===========================================================================
class Canvas:
    def __init__(self, sx, sy, sz):
        self.a = np.zeros((sx, sy, sz), np.uint8)

    def __enter__(self):
        global V
        self._saved = V
        V = self.a
        return self

    def __exit__(self, *exc):
        global V
        V = self._saved


def stamp_turned(a, cx, y, cz, deg):
    """Place canvas `a` (x = length, z = width) with its centre at (cx, cz),
    turned `deg` degrees about y. Nearest-neighbour, so voxels stay voxels."""
    sx, sy, sz = a.shape
    t = math.radians(deg)
    c, s = math.cos(t), math.sin(t)
    R = int(math.ceil(math.hypot(sx, sz) / 2)) + 1
    X, Z = np.meshgrid(np.arange(cx - R, cx + R + 1), np.arange(cz - R, cz + R + 1), indexing='ij')
    dx, dz = X - cx, Z - cz
    lx = np.round(c * dx + s * dz + sx / 2 - 0.5).astype(np.int64)
    lz = np.round(-s * dx + c * dz + sz / 2 - 0.5).astype(np.int64)
    ok = (lx >= 0) & (lx < sx) & (lz >= 0) & (lz < sz) & (X >= 0) & (X < NX) & (Z >= 0) & (Z < NZ)
    xs, zs, lxs, lzs = X[ok], Z[ok], lx[ok], lz[ok]
    for yy in range(sy):
        if y + yy >= NY:
            break
        v = a[lxs, yy, lzs]
        put = v > 0
        V[xs[put], y + yy, zs[put]] = v[put]


def bus_canvas():
    """The transit-style school bus: flat front, 'SCHOOL BUS' over the screen,
    a silver roof, two black rub rails, the window row, seats inside."""
    L, W, H = 110, 26, 34
    cv = Canvas(L + 4, H + 8, W + 4)
    with cv:
        o = 2
        box(o, o + L, 4, H - 4, o, o + W, I('bus_y'))
        air(o + 2, o + L - 2, 6, H - 6, o + 2, o + W - 2)
        for k in range(8):                                              # the rounded silver roof
            inset = max(0, k - 4)
            box(o + inset // 2, o + L - inset // 2, H - 4 + k // 2, H - 3 + k // 2, o + inset, o + W - inset,
                I('bus_roof'))
        for yy in (12, 17):
            box(o - 1, o + L + 1, yy, yy + 1, o - 1, o + W + 1, I('black'))
        for k in range(10):                                             # the windows, both sides
            wx = o + 14 + k * 9
            if wx + 7 > o + L - 10:
                break
            air(wx, wx + 7, 19, 28, o - 1, o + 2)
            air(wx, wx + 7, 19, 28, o + W - 2, o + W + 1)
            box(wx, wx + 7, 23, 24, o, o + 1, I('chrome'))
            box(wx, wx + 7, 23, 24, o + W - 1, o + W, I('chrome'))
        for k in range(9):                                              # the seats
            sx = o + 16 + k * 9
            for sz0 in (o + 3, o + W - 11):
                box(sx, sx + 5, 6, 10, sz0, sz0 + 8, I('door_r'))
                box(sx, sx + 2, 10, 17, sz0, sz0 + 8, I('door_r'))
        # the flat front: the split windscreen, the sign, lamps, bumper, grille
        fx = o + L - 2
        air(fx, fx + 2, 18, 29, o + 2, o + W - 2)
        box(fx + 1, fx + 2, 18, 29, (o + o + W) // 2, (o + o + W) // 2 + 1, I('chrome'))
        box(fx, fx + 2, 29, 32, o + 3, o + W - 3, I('black'))
        for k in range(0, W - 8, 2):                                    # "SCHOOL BUS", abstracted
            box(fx + 1, fx + 2, 30, 31, o + 4 + k, o + 5 + k, I('bus_y'))
        for lz in (o + 2, o + W - 5):
            box(fx + 1, fx + 2, 8, 11, lz, lz + 3, I('light'))
            box(fx + 1, fx + 2, 30, 32, lz - 1, lz + 1, I('door_r'))
        box(fx + 2, fx + 4, 4, 7, o - 1, o + W + 1, I('black'))
        box(fx + 1, fx + 2, 6, 12, o + 8, o + W - 8, I('chrome'))
        # the door on the right side, the stop sign folded to the left
        air(o + L - 12, o + L - 4, 4, 28, o + W - 2, o + W)
        box(o + L - 12, o + L - 4, 4, 28, o + W - 3, o + W - 2, I('glass'))
        box(o + L - 20, o + L - 19, 16, 22, o - 3, o, I('door_r'))
        box(o, o + 1, 8, 12, o + 3, o + 7, I('door_r'))                  # tail lamps
        box(o, o + 1, 8, 12, o + W - 7, o + W - 3, I('door_r'))
        for wx in (o + 18, o + L - 18):
            for side in (o, o + W - 1):
                wheel_x(wx, 5, side, 5.2) if False else None
        # wheels on a z axle: draw as discs in the x-y plane
        for wx in (o + 18, o + L - 18):
            for zz in (o - 1, o, o + W - 1, o + W):
                X, Y = np.ogrid[wx - 6:wx + 7, 0:12]
                q = (X - wx) ** 2 + (Y - 5) ** 2
                m = q <= 30
                sub = V[wx - 6:wx + 7, 0:12, zz]
                sub[m] = np.where(q[m] <= 3, IDX['chrome'], IDX['tyre'])
    return cv.a


def truck_canvas():
    """The 1950 Peterbilt cab-over: a red cab with a chrome grille and big round
    lamps, and a tall silver box body behind."""
    L, W = 104, 28
    cv = Canvas(L + 4, 50, W + 4)
    with cv:
        o = 2
        box(o, o + 72, 8, 44, o, o + W, I('box_g'))                   # the box
        for k in range(o, o + 72, 8):
            box(k, k + 1, 8, 44, o - 1, o + W + 1, I('steel'))          # ribs
        box(o, o + 72, 43, 45, o, o + W, I('steel'))
        box(o, o + 1, 10, 42, o + 2, o + W - 2, I('steel'))             # the rear doors
        box(o, o + 1, 10, 42, o + W // 2, o + W // 2 + 1, I('black'))
        c0 = o + 74
        box(c0, c0 + 26, 6, 34, o + 1, o + W - 1, I('truck_r'))          # the cab
        for k in range(4):
            box(c0 + k, c0 + 26 - k, 34 + k, 35 + k, o + 1 + k, o + W - 1 - k, I('truck_r'))
        air(c0 + 22, c0 + 26, 22, 32, o + 3, o + W - 3)                 # the windscreen
        box(c0 + 23, c0 + 24, 22, 32, o + 3, o + W - 3, I('glass'))
        box(c0 + 24, c0 + 25, 22, 32, (o + o + W) // 2, (o + o + W) // 2 + 1, I('truck_r'))
        for sz0 in (o + 1, o + W - 2):                                  # side windows
            box(c0 + 8, c0 + 20, 22, 31, sz0, sz0 + 1, I('glass'))
        box(c0 + 26, c0 + 28, 8, 20, o + 7, o + W - 7, I('chrome'))     # the grille
        for yy in range(9, 20, 2):
            box(c0 + 27, c0 + 28, yy, yy + 1, o + 8, o + W - 8, I('black'))
        for lz in (o + 2, o + W - 6):                                    # round headlamps
            box(c0 + 26, c0 + 28, 12, 17, lz, lz + 4, I('chrome'))
            box(c0 + 27, c0 + 28, 13, 16, lz + 1, lz + 3, I('light'))
        box(c0 + 26, c0 + 30, 4, 8, o - 1, o + W + 1, I('chrome'))       # the bumper
        for side in (o - 1, o + W):                                     # fuel tank, steps
            box(c0 + 2, c0 + 14, 6, 12, side, side + 1, I('chrome'))
        for wx in (o + 12, o + 22, c0 + 14):
            for zz in (o - 1, o, o + W - 1, o + W):
                X, Y = np.ogrid[wx - 6:wx + 7, 0:12]
                q = (X - wx) ** 2 + (Y - 5) ** 2
                m = q <= 30
                sub = V[wx - 6:wx + 7, 0:12, zz]
                sub[m] = np.where(q[m] <= 3, IDX['chrome'], IDX['tyre'])
    return cv.a


def jeep_canvas():
    """The olive military jeep: an open tub, the fold-flat windscreen frame, the
    slotted grille, a spare wheel on the tail, a white star on the hood."""
    L, W = 36, 18
    cv = Canvas(L + 6, 22, W + 4)
    with cv:
        o = 3
        box(o, o + L, 4, 11, o, o + W, I('jeep'))
        air(o + 2, o + 24, 7, 11, o + 2, o + W - 2)
        box(o + 4, o + 10, 7, 11, o + 3, o + 8, I('jeep'))              # seats
        box(o + 4, o + 10, 7, 11, o + 10, o + 15, I('jeep'))
        box(o + 3, o + 5, 11, 14, o + 3, o + 8, I('jeep'))
        box(o + 3, o + 5, 11, 14, o + 10, o + 15, I('jeep'))
        box(o + 24, o + 25, 11, 18, o + 1, o + W - 1, I('jeep'))         # windscreen frame
        air(o + 24, o + 25, 12, 17, o + 2, o + W - 2)
        box(o + L - 1, o + L, 5, 10, o + 3, o + W - 3, I('jeep'))
        for k in range(o + 4, o + W - 4, 2):
            box(o + L - 1, o + L, 6, 10, k, k + 1, I('black'))
        box(o + 28, o + 32, 11, 12, o + 7, o + 11, I('white'))           # the star
        disc(o - 2, 5, o + W // 2, 0, I('tyre'))
        for wx in (o + 7, o + L - 7):
            for zz in (o - 1, o, o + W - 1, o + W):
                X, Y = np.ogrid[wx - 5:wx + 6, 0:10]
                q = (X - wx) ** 2 + (Y - 4) ** 2
                m = q <= 20
                sub = V[wx - 5:wx + 6, 0:10, zz]
                sub[m] = np.where(q[m] <= 2, IDX['jeep'], IDX['tyre'])
        X, Y = np.ogrid[0:1, 4:14]
        for yy in range(4, 14):
            for zz in range(o + W // 2 - 5, o + W // 2 + 5):
                if (yy - 9) ** 2 + (zz - (o + W // 2)) ** 2 <= 22:
                    V[o - 1, yy, zz] = I('tyre')
    return cv.a


def sedan_canvas(body):
    """A 1950s two-door in one colour with a white top, chrome, whitewalls."""
    L, W = 50, 20
    cv = Canvas(L + 4, 22, W + 4)
    with cv:
        o = 2
        box(o, o + L, 3, 10, o, o + W, I(body))
        box(o + 16, o + 38, 10, 16, o + 1, o + W - 1, I('glass'))
        box(o + 18, o + 36, 16, 17, o + 2, o + W - 2, I('white'))
        box(o + 20, o + 34, 10, 16, o + 2, o + W - 2, I('white'))
        air(o + 21, o + 26, 11, 15, o + 1, o + W - 1)
        air(o + 28, o + 33, 11, 15, o + 1, o + W - 1)
        box(o - 1, o + L + 1, 7, 8, o - 1, o + W + 1, I('chrome'))
        box(o - 1, o + 1, 2, 5, o - 1, o + W + 1, I('chrome'))
        box(o + L - 1, o + L + 1, 2, 5, o - 1, o + W + 1, I('chrome'))
        for lz in (o + 2, o + W - 5):
            box(o + L, o + L + 1, 6, 9, lz, lz + 3, I('light'))
            box(o - 1, o, 6, 9, lz, lz + 3, I('door_r'))
        for wx in (o + 9, o + L - 11):
            for zz in (o - 1, o, o + W - 1, o + W):
                X, Y = np.ogrid[wx - 5:wx + 6, 0:10]
                q = (X - wx) ** 2 + (Y - 4) ** 2
                m = q <= 20
                sub = V[wx - 5:wx + 6, 0:10, zz]
                ring = (q >= 8) & (q <= 13) & (zz in (o - 1, o + W))
                sub[m] = np.where(q[m] <= 2, IDX['chrome'], np.where(ring[m], IDX['white'], IDX['tyre']))
    return cv.a


# ===========================================================================
# THE STREET, THE CIRCLE, THE SIGN, THE CLOCK
# ===========================================================================
def street():
    Xg, Zg = np.meshgrid(np.arange(NX), np.arange(NZ), indexing='ij')
    circ = (Xg - CX) ** 2 + (Zg - CZ) ** 2
    road = (circ <= 100 ** 2) | ((Xg >= CX) & (np.abs(Zg - CZ) <= 42))
    walk = ((circ <= 130 ** 2) | ((Xg >= CX) & (np.abs(Zg - CZ) <= 70))) & ~road
    kerb = ((circ <= 103 ** 2) | ((Xg >= CX) & (np.abs(Zg - CZ) <= 45))) & ~road
    patch = hsh(Xg // 14 * 92821 + Zg // 14 * 68917 + 7) > 0.82
    V[:, G, :] = np.where(road, np.where(patch, IDX['asphalt2'], IDX['asphalt1']),
                          np.where(walk, np.where((Xg % 16 == 0) | (Zg % 16 == 0), IDX['concrete2'],
                                                  IDX['concrete']), V[:, G, :])).astype(np.uint8)
    xs, zs = np.nonzero(walk)
    V[xs, G + 1, zs] = np.where(kerb[xs, zs], IDX['concrete2'], IDX['concrete'])
    # the grass strip between the walk and the kerb round the circle
    strip = (circ > 108 ** 2) & (circ <= 118 ** 2) & ~((Xg > CX) & (np.abs(Zg - CZ) <= 70))
    xs, zs = np.nonzero(strip)
    V[xs, G + 1, zs] = 0
    V[xs, G, zs] = I('lawn')
    # the centre line up Trinity Ave
    for x in range(CX + 130, NX, 32):
        box(x, x + 18, G, G + 1, CZ - 1, CZ + 1, I('line_y'))
    # the street lamps: tall white posts with a lantern head
    for (lx, lz) in ((CX + 20, CZ - 126), (CX + 20, CZ + 124), (CX + 250, CZ - 66), (CX + 250, CZ + 64)):
        box(lx - 2, lx + 3, G + 2, G + 8, lz - 2, lz + 3, I('white'))
        box(lx, lx + 2, G + 8, G + 52, lz, lz + 2, I('white'))
        for k in range(4):
            box(lx - 2 + k // 2, lx + 4 - k // 2, G + 52 + k, G + 53 + k, lz - 2 + k // 2, lz + 4 - k // 2,
                I('white'))
        box(lx - 1, lx + 3, G + 46, G + 52, lz - 1, lz + 3, I('light'))
    # the Trinity Ave street sign
    box(CX + 150, CX + 152, G + 2, G + 30, CZ + 48, CZ + 50, I('steel'))
    box(CX + 140, CX + 162, G + 28, G + 32, CZ + 49, CZ + 50, I('grn2'))
    box(CX + 150, CX + 151, G + 32, G + 36, CZ + 38, CZ + 60, I('grn2'))


FONT = {
    'N': ["10001", "11001", "10101", "10011", "10001"], 'U': ["10001", "10001", "10001", "10001", "01110"],
    'K': ["10010", "10100", "11000", "10100", "10010"], 'E': ["11111", "10000", "11110", "10000", "11111"],
    'T': ["11111", "00100", "00100", "00100", "00100"], 'O': ["01110", "10001", "10001", "10001", "01110"],
    'W': ["10001", "10001", "10101", "11011", "10001"], 'P': ["11110", "10001", "11110", "10000", "10000"],
    'L': ["10000", "10000", "10000", "10000", "11111"], 'A': ["01110", "10001", "11111", "10001", "10001"],
    'I': ["11111", "00100", "00100", "00100", "11111"], 'C': ["01111", "10000", "10000", "10000", "01111"],
    'M': ["10001", "11011", "10101", "10001", "10001"], 'S': ["01111", "10000", "01110", "00001", "11110"],
    'D': ["11110", "10001", "10001", "10001", "11110"], '0': ["01110", "10011", "10101", "11001", "01110"],
    '1': ["00100", "01100", "00100", "00100", "01110"], '3': ["11110", "00001", "01110", "00001", "11110"],
    ' ': ["00000"] * 5,
}


def text_x(x, y, z, s, c, scale=1, dz=0):
    """Letters on a plane facing +x (constant x), reading along +z."""
    cz = z
    for ch in s:
        g = FONT.get(ch, FONT[' '])
        for r_, row in enumerate(g):
            for c_, bit in enumerate(row):
                if bit == '1':
                    box(x, x + 1, y + (4 - r_) * scale, y + (5 - r_) * scale, cz + c_ * scale,
                        cz + (c_ + 1) * scale, c)
        cz += 6 * scale


def welcome_sign():
    """At the west end of the circle, facing east down the street: two concrete
    pillars, the red board, WELCOME TO NUKETOWN, and the flip cards."""
    x = CX - 138
    z0, z1 = CZ - 40, CZ + 40
    for pz in (z0, z1 - 10):
        box(x - 4, x + 6, G + 1, G + 44, pz, pz + 10, I('concrete'))
        box(x - 6, x + 8, G + 44, G + 47, pz - 2, pz + 12, I('concrete2'))
        box(x - 6, x + 8, G + 1, G + 4, pz - 2, pz + 12, I('concrete2'))
    box(x - 2, x + 2, G + 10, G + 42, z0 + 10, z1 - 10, I('sign_r'))
    box(x - 2, x + 3, G + 14, G + 16, z0 + 10, z1 - 10, I('concrete2'))
    text_x(x + 2, G + 32, z0 + 14, 'WELCOME', I('letter'))
    text_x(x + 2, G + 22, z0 + 12, 'NUKETOWN', I('letter'), scale=1)
    box(x + 2, x + 3, G + 16, G + 21, z0 + 44, z0 + 49, I('black'))            # POPULATION 0 1
    box(x + 2, x + 3, G + 16, G + 21, z0 + 50, z0 + 55, I('black'))
    text_x(x + 3, G + 16, z0 + 44, '0', I('white'))
    text_x(x + 3, G + 16, z0 + 50, '1', I('white'))
    box(x + 2, x + 3, G + 11, G + 13, z0 + 50, z0 + 56, I('hazard'))          # the shelter plate
    # the fence behind it
    for zz in range(CZ - 110, CZ + 110):
        if zz % 4 == 0:
            box(x - 20, x - 19, G + 1, G + 20, zz, zz + 3, I('fence'))
    box(x - 20, x - 19, G + 16, G + 17, CZ - 110, CZ + 110, I('fence2'))


def doomsday_clock():
    """The lattice tower out west with the clock on top, facing east."""
    x, z = 34, CZ
    y = G + 1
    legs = [(x - 14, z - 14), (x + 12, z - 14), (x - 14, z + 12), (x + 12, z + 12)]
    top = 170
    for lx, lz in legs:
        for yy in range(y, y + top):
            t = (yy - y) / top
            ox = int((x - lx) * t * 0.55)
            oz = int((z - lz) * t * 0.55)
            box(lx + ox, lx + ox + 2, yy, yy + 1, lz + oz, lz + oz + 2, I('steel'))
    for h in range(10, top, 24):
        t = h / top
        for (ax, az), (bx, bz) in zip(legs, legs[1:] + legs[:1]):
            for k in range(0, 24):
                u = k / 24.0
                yy = y + h + int(20 * u)
                tt = (yy - y) / top
                px = int(ax + (bx - ax) * u + (x - (ax + (bx - ax) * u)) * tt * 0.55)
                pz = int(az + (bz - az) * u + (z - (az + (bz - az) * u)) * tt * 0.55)
                box(px, px + 1, yy, yy + 1, pz, pz + 1, I('steel'))
    # the clock: a white disc facing east with a black ring and hands at 11:58
    cy = y + top + 20
    for dy in range(-20, 21):
        for dz in range(-20, 21):
            q = dy * dy + dz * dz
            if q <= 400:
                c = I('black') if q >= 330 else I('white')
                box(x + 6, x + 9, cy + dy, cy + dy + 1, z + dz, z + dz + 1, c)
    for k in range(15):
        box(x + 9, x + 10, cy + k, cy + k + 1, z, z + 1, I('black'))            # the minute hand, near 12
        box(x + 9, x + 10, cy + int(k * 0.6), cy + int(k * 0.6) + 1, z - k // 3, z - k // 3 + 1, I('black'))
    box(x - 16, x + 16, y + top - 2, y + top, z - 16, z + 16, I('steel'))


# ===========================================================================
# THE YARDS
# ===========================================================================
def wood_fence(x0, z0, x1, z1, gaps=(), h=20):
    L = max(abs(x1 - x0), abs(z1 - z0))
    for k in range(L):
        x = x0 + (k if x1 != x0 else 0) * (1 if x1 >= x0 else -1)
        z = z0 + (k if z1 != z0 else 0) * (1 if z1 >= z0 else -1)
        u = x if x1 != x0 else z
        if any(a <= u < b for a, b in gaps):
            continue
        c = I('fence') if (k // 3) % 2 == 0 else I('fence2')
        box(x, x + 1, G + 1, G + h, z, z + 1, c)
        if k % 24 == 0:
            box(x - 1, x + 2, G + 1, G + h + 1, z - 1, z + 2, I('fence2'))


def picket(x0, z0, x1, z1, gaps=()):
    L = max(abs(x1 - x0), abs(z1 - z0))
    for k in range(L):
        x = x0 + (k if x1 != x0 else 0) * (1 if x1 >= x0 else -1)
        z = z0 + (k if z1 != z0 else 0) * (1 if z1 >= z0 else -1)
        u = x if x1 != x0 else z
        if any(a <= u < b for a, b in gaps):
            continue
        if k % 3 == 0:
            box(x, x + 1, G + 1, G + 10, z, z + 1, I('white'))
            if k % 6 == 0:
                box(x, x + 1, G + 10, G + 11, z, z + 1, I('white'))
        box(x, x + 1, G + 4, G + 5, z, z + 1, I('white'))
        box(x, x + 1, G + 7, G + 8, z, z + 1, I('white'))


def hedge(x0, x1, z0, z1, h=10):
    x0, x1, y0, y1, z0, z1 = clip_box(x0, x1, G + 1, G + 1 + h, z0, z1)
    X, Y, Z = np.ogrid[x0:x1, y0:y1, z0:z1]
    n = hsh(X // 2, Y // 2, Z // 2)
    c = np.where(n > 0.5, IDX['hedge'], IDX['hedge2']).astype(np.uint8)
    edge = (n > 0.82) & ((X == x0) | (X == x1 - 1) | (Z == z0) | (Z == z1 - 1) | (Y == y1 - 1))
    V[x0:x1, y0:y1, z0:z1] = np.broadcast_to(np.where(edge, 0, c), (x1 - x0, y1 - y0, z1 - z0))


def garden(x0, x1, z0, z1):
    """Raised beds of turned dirt, rows of greens, the wood's flowers at the ends."""
    box(x0, x1, G + 1, G + 3, z0, z1, I('wood'))
    box(x0 + 1, x1 - 1, G + 1, G + 3, z0 + 1, z1 - 1, I('dirt'))
    for zz in range(z0 + 3, z1 - 2, 5):
        for xx in range(x0 + 2, x1 - 2, 3):
            box(xx, xx + 2, G + 3, G + 4 + int(hsh(xx, zz) * 3), zz, zz + 2, I('hedge2'))
    for xx in range(x0 + 2, x1 - 2, 4):
        flower(xx, G + 3, z0 + 1, xx)
        flower(xx, G + 3, z1 - 2, xx + 1)


def swingset(x, z):
    for dz in (0, 44):
        for dx in (-12, 12):
            for k in range(28):
                xx = x + int(dx * (1 - k / 28.0))
                box(xx, xx + 2, G + 1 + k, G + 2 + k, z + dz, z + dz + 2, I('steel'))
    box(x - 1, x + 2, G + 28, G + 30, z, z + 46, I('steel'))
    for sz_ in (z + 10, z + 28):
        for d in (0, 6):
            box(x, x + 1, G + 8, G + 28, sz_ + d, sz_ + d + 1, I('steel'))
        box(x - 3, x + 4, G + 7, G + 8, sz_, sz_ + 7, I('door_r'))


def shed(x, z):
    box(x, x + 40, G, G + 1, z, z + 32, I('concrete'))
    wf = two_tone('white', 'white2')
    boxf(x, x + 40, G + 1, G + 26, z, z + 32, wf)
    air(x + 3, x + 37, G + 1, G + 24, z + 3, z + 29)
    air(x + 14, x + 26, G + 1, G + 22, z + 31, z + 32)
    box(x + 13, x + 27, G + 22, G + 23, z + 31, z + 33, I('white'))
    low_roof(x, x + 40, z, z + 32, G + 26, over=4)
    box(x + 4, x + 12, G + 1, G + 14, z + 4, z + 12, I('steel'))           # the clock's power-up crate
    box(x + 5, x + 11, G + 14, G + 15, z + 5, z + 11, I('hazard'))


def fallout_shelter(x, z):
    """A grassed concrete mound with a stair down and the yellow-black sign."""
    for k in range(10):
        box(x - 20 + k * 2, x + 20 - k * 2, G + 1 + k, G + 2 + k, z - 16 + k, z + 16 - k,
            I('lawn') if k == 9 else I('shelter'))
    box(x - 8, x + 8, G + 1, G + 12, z + 16, z + 18, I('shelter'))
    air(x - 5, x + 5, G + 1, G + 10, z + 10, z + 18)
    box(x - 5, x + 5, G + 1, G + 2, z + 10, z + 18, I('concrete2'))
    for k in range(10):
        box(x - 8 + k * 2, x - 7 + k * 2, G + 12, G + 14, z + 18, z + 19, I('hazard') if k % 2 else I('black'))
    box(x - 1, x + 1, G + 10, G + 22, z - 2, z, I('steel'))                  # the vent


def picnic(x, z):
    box(x, x + 30, G + 8, G + 9, z, z + 12, I('wood'))
    for bz in (z - 6, z + 14):
        box(x, x + 30, G + 5, G + 6, bz, bz + 4, I('wood'))
    for lx in (x + 3, x + 25):
        box(lx, lx + 2, G + 1, G + 8, z - 5, z + 17, I('wood_dk'))


def firewood(x, z, L=40):
    for yy in range(G + 1, G + 12, 3):
        for zz in range(z, z + L, 3):
            disc(x, yy, zz + 1, 1.3, I('wood') if (yy + zz) % 2 else I('wood_dk'), yy + 3)
    box(x - 4, x + 4, G + 1, G + 2, z, z + L, I('wood_dk'))


def trashcan(x, z):
    disc(x, G + 1, z, 4, I('steel'), G + 12)
    disc(x, G + 12, z, 5, I('steel'), G + 13)


def mailbox(x, z, name_colour):
    box(x, x + 2, G + 1, G + 12, z, z + 2, I('wood_dk'))
    box(x - 3, x + 5, G + 12, G + 17, z - 4, z + 6, I(name_colour))
    box(x + 5, x + 6, G + 14, G + 20, z + 3, z + 4, I('door_r'))


def mannequin(x, z, shirt, pants, facing='z', arm=0):
    """The residents: pale, jointed, dressed; heads and arms are what come off."""
    y = G + 1
    sk = I('skin')
    if facing == 'z':
        for lx in (x - 2, x + 1):
            box(lx, lx + 2, y, y + 9, z, z + 2, I(pants))
        box(x - 3, x + 4, y + 9, y + 16, z - 1, z + 3, I(shirt))
        box(x - 5, x - 3, y + 9, y + 16, z, z + 2, I(shirt))
        box(x + 4, x + 6, y + 9 + 4 * arm, y + 16, z, z + 2, I(shirt))
        box(x - 5, x - 3, y + 7, y + 9, z, z + 2, sk)
        box(x + 4, x + 6, y + 7 + 4 * arm, y + 9 + 4 * arm, z, z + 2, sk)
        box(x - 1, x + 2, y + 16, y + 17, z, z + 2, sk)
        box(x - 2, x + 3, y + 17, y + 21, z - 1, z + 3, sk)
    else:
        for lz in (z - 2, z + 1):
            box(x, x + 2, y, y + 9, lz, lz + 2, I(pants))
        box(x - 1, x + 3, y + 9, y + 16, z - 3, z + 4, I(shirt))
        box(x, x + 2, y + 9, y + 16, z - 5, z - 3, I(shirt))
        box(x, x + 2, y + 9, y + 16, z + 4, z + 6, I(shirt))
        box(x, x + 2, y + 16, y + 17, z - 1, z + 2, sk)
        box(x - 1, x + 3, y + 17, y + 21, z - 2, z + 3, sk)


def pole(x, z):
    box(x, x + 3, G + 1, G + 92, z, z + 3, I('wood_dk'))
    box(x - 16, x + 19, G + 84, G + 86, z, z + 3, I('wood_dk'))
    for dx in (-14, 1, 16):
        box(x + dx, x + dx + 1, G + 86, G + 88, z + 1, z + 2, I('white'))
    box(x + 3, x + 8, G + 72, G + 80, z, z + 4, I('steel'))
    return [(x - 14, G + 88, z + 1), (x + 1, G + 88, z + 1), (x + 16, G + 88, z + 1)]


def wire(a, b, sag=10):
    (ax, ay, az), (bx, by, bz) = a, b
    L = int(max(abs(bx - ax), abs(bz - az), abs(by - ay))) + 1
    for k in range(L):
        t = k / max(1, L - 1)
        x = int(round(ax + (bx - ax) * t))
        z = int(round(az + (bz - az) * t))
        y = int(round(ay + (by - ay) * t - sag * 4 * t * (1 - t)))
        if 0 <= x < NX and 0 <= y < NY and 0 <= z < NZ:
            V[x, y, z] = I('black')


def desert():
    Xg, Zg = np.meshgrid(np.arange(NX), np.arange(NZ), indexing='ij')
    n = ndimage.gaussian_filter(rng.standard_normal((NX, NZ)), 5)
    V[:, :G + 1, :] = I('found')
    V[:, G, :] = np.where(n > 0.0, IDX['sand1'], IDX['sand2']).astype(np.uint8)
    inside = (Xg >= 60) & (Xg < NX - 10) & (Zg >= 60) & (Zg < NZ - 60)
    V[:, G, :][inside] = I('lawn')
    r = np.random.default_rng(SEED + 3)
    for _ in range(70):
        x, z = int(r.integers(0, NX)), int(r.integers(0, NZ))
        if inside[x, z]:
            continue
        s = int(r.integers(3, 10))
        X, Y, Z = np.ogrid[x - s:x + s, G - 2:G + s + 2, z - s:z + s]
        m = ((X - x) / s) ** 2 + ((Y - G) / (s * 0.8)) ** 2 + ((Z - z) / s) ** 2 <= 1
        a0, a1, b0, b1, c0, c1 = clip_box(x - s, x + s, G - 2, G + s + 2, z - s, z + s)
        mm = m[a0 - (x - s):a1 - (x - s), :b1 - b0, c0 - (z - s):c1 - (z - s)]
        V[a0:a1, b0:b1, c0:c1][mm] = I('rock')
    for _ in range(90):                                                        # dry brush
        x, z = int(r.integers(0, NX)), int(r.integers(0, NZ))
        if inside[x, z]:
            continue
        for k in range(6):
            a = r.random() * 2 * math.pi
            for t in range(6):
                xx, zz = x + int(math.cos(a) * t * 0.7), z + int(math.sin(a) * t * 0.7)
                if 0 <= xx < NX and 0 <= zz < NZ:
                    V[xx, G + 1 + t // 2, zz] = I('brush')


# ===========================================================================
# ASSEMBLE
# ===========================================================================
SWAP = {'yel': 'grn', 'yel2': 'grn2'}


def mirror_south_to_north():
    """The houses mirror across the street -- both garages stay east."""
    lut = np.arange(256, dtype=np.uint8)
    for a, b in SWAP.items():
        lut[IDX[a]] = IDX[b]
    south = V[:, :, :MID]
    V[:, :, NZ - MID:] = np.maximum(V[:, :, NZ - MID:], lut[south[:, :, ::-1]])


def yards():
    r = np.random.default_rng(SEED + 5)
    for side in (0, 1):
        def zz(z):
            return z if side == 0 else NZ - 1 - z
        zb, zf = (60, HZ0 - 30) if side == 0 else (NZ - 1 - (HZ0 - 30), NZ - 60)
        # the brown fence round the backyard, with the gaps a player runs through
        fz = zz(60)
        wood_fence(60, fz, NX - 90, fz, gaps=((70, 100), (300, 330)))
        wood_fence(60, zz(60), 60, zz(HZ1 + 20) if side == 0 else zz(HZ1 + 20))
        wood_fence(NX - 90, zz(60), NX - 90, zz(HZ0 - 10))
        # the front: picket fences either side of the walk, hedges, mailboxes
        pz = zz(HZ1 + 34)
        picket(HX0 - 20, pz, HX0 + 90, pz)
        hedge(HX0 - 20, HX0 + 60, min(pz, zz(HZ1 + 24)) + (2 if side == 0 else -8),
              max(pz, zz(HZ1 + 24)) + (-2 if side == 0 else 8), h=8)
        mailbox(HX0 + 130, zz(HZ1 + 40), 'blue' if side == 0 else 'door_r')
        box(HX0 + 60, HX0 + 70, FB + 30, FB + 36, zz(HZ1) + (1 if side == 0 else -2),
            zz(HZ1) + (2 if side == 0 else -1), I('white'))                   # house numbers plate
        # the driveway
        box(GX0 + 6, GX1 - 6, G, G + 1, min(zz(GZ1), zz(GZ1 + 60)), max(zz(GZ1), zz(GZ1 + 60)) + 1,
            I('concrete'))
        # the backyard: the patio, a table, a grill, trash cans, firewood
        box(HX0 + 90, HX0 + 160, G, G + 1, min(zz(HZ0 - 36), zz(HZ0 - 1)), max(zz(HZ0 - 36), zz(HZ0 - 1)),
            I('concrete'))
        picnic(HX0 + 100, zz(HZ0 - 30) - (0 if side == 0 else 12))
        trashcan(GX1 + 10, zz(GZ0 - 10))
        trashcan(GX1 + 20, zz(GZ0 - 12))
        firewood(GX1 + 30, min(zz(GZ0), zz(GZ0 + 60)))
        garden(90, 170, min(zz(80), zz(140)), max(zz(80), zz(140)))
        garden(330, 420, min(zz(80), zz(130)), max(zz(80), zz(130)))
        if side == 0:
            shed(250, 80)                   # the yellow yard: the shed, the swing set
            swingset(190, 70)
        else:
            fallout_shelter(270, NZ - 120)  # the green yard: the fallout shelter
            swingset(190, NZ - 120)
        for k in range(3):
            mannequin(160 + k * 70, zz(170 + k * 12), ['blue', 'door_r', 'pink'][k], ['black', 'canvas', 'blue'][k],
                      arm=k % 2)
    # the house numbers, big: 11 and 13
    text_x(0, 0, 0, '', I('black'))


def generate():
    import_flowers()
    desert()
    house('yel', 'yel2')
    mirror_south_to_north()
    street()
    yards()
    welcome_sign()
    doomsday_clock()
    # the vehicles, where the loading screen has them
    # 26.565 deg: a 2:1 slope, so the voxel steps along the sides are regular
    stamp_turned(bus_canvas(), CX - 24, G + 1, CZ + 6, -26.565)
    stamp_turned(truck_canvas(), CX + 130, G + 1, CZ - 18, 180)
    stamp_turned(jeep_canvas(), CX + 196, G + 1, CZ + 16, 180)
    stamp_turned(sedan_canvas('car_g'), GX0 + 40, G + 1, NZ - 1 - (GZ1 + 32), 90)   # the green driveway
    stamp_turned(sedan_canvas('pink'), GX0 + 40, G + 1, GZ1 + 32, -90)               # the yellow one's
    # the poles and their wire, down both sides of the street and round the back
    for zline in (CZ - 110, CZ + 108):
        pts = [pole(x, zline) for x in range(CX + 60, NX, 110)]
        for a, b in zip(pts, pts[1:]):
            for k in range(3):
                wire(a[k], b[k])
    for zline in (30, NZ - 33):
        pts = [pole(x, zline) for x in range(20, NX, 120)]
        for a, b in zip(pts, pts[1:]):
            for k in range(3):
                wire(a[k], b[k])
    # people in the street
    mannequin(CX + 60, CZ + 60, 'white', 'black', facing='x')
    mannequin(CX - 60, CZ - 70, 'pink', 'canvas', arm=1)
    print('  nuketown hd  %d colours' % len(PAL))
    return V, PAL, G, 0


if __name__ == '__main__':
    import time
    t = time.time()
    v, pal, g, b = generate()
    print('solid %d voxels, %d colours, %.0f s' % (int((v > 0).sum()), len(pal), time.time() - t))
