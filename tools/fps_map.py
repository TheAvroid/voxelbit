"""fps_map.py -- FPS.BAT'S MAP: an original 3-lane shooter map built voxel by voxel at the engine's 10 cm grid
(user 2026-11-08: "create me a call of duty style map made of the 10cm cubes using the same engine as the game. call it,
fps.bat. give me the classic 3 lane map style").

OUR LAYOUT on the generic 3-lane plan -- not a copy of any real game's map (see memory arcade-bat-three-lane-map: the
user's earlier ask to rip a real CoD map was turned down; the plan itself -- two spawns, three lanes, cross paths at the
thirds -- is a genre convention, not anyone's level).

    py -3 tools/fps_map.py      -> game/assets/level/fps1.vox  + fps1.maps + fps1_preview.png

THE PLAN (metres; x across the lanes 0..64, z spawn to spawn 0..96; point-symmetric about the middle, so both sides
are the same map turned round):

    z 86..96  spawn A (red)            z 0..10  spawn B (blue)
    lanes:    x  3..15  the park lane (grass path, trees, fences)
              x 26..38  the middle lane (asphalt, crates, the fountain court at the centre)
              x 49..61  the street lane (road, parked cars, barriers, kerbs)
    blocks between the lanes (x 15..26 and 38..49), broken by cross alleys at z 26..30 / 46..50 / 66..70:
              a two-storey house (stairs, upstairs windows over the middle), a warehouse you can run through,
              a shop with a door on the middle lane, a roofless ruin with blown-out walls

The engine loads it as THE LEVEL (World::kLevelVox -> V2_LEVEL_VOX=game/assets/level/fps1.vox, which fps.bat sets) with
the arcade's rules: no animals, the assault rifle in the hand and the pistol in the next slot, both loaded
(ForestApp::standInLevel). World::levelSpawn puts the player at the middle of the +z end: spawn A, facing down the map.
Writer = tools/voxelize_arcade.py's multi-piece .vox (pieces of at most 256 a side, nTRN/nGRP/nSHP).
"""
import math
import os
import struct

import numpy as np
from PIL import Image

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
OUT = os.path.join(ROOT, 'game', 'assets', 'level', 'fps1.vox')
MAPSFILE = os.path.join(ROOT, 'game', 'assets', 'level', 'fps1.maps')
V = 0.1                                  # 10 cm
W_M, L_M, H_M = 64.0, 96.0, 11.0
NX, NZ, NY = int(W_M / V), int(L_M / V), int(H_M / V)
GROUND = 4                               # rows 0..3 are the slab; you stand at y = 0.4 m
MAX_AXIS = 256

# -- THE PALETTE: each material three shades (0.92 / 1 / 1.08, picked per voxel by a hash -- a voxel texture, not noise
#    you can see from across the map) --------------------------------------------------------------------------------
BASE = {
    'slab': (120, 120, 118), 'concrete': (158, 158, 152), 'pave': (176, 172, 162), 'asphalt': (66, 68, 72),
    'paint': (226, 206, 92), 'kerb': (186, 186, 180), 'grass': (86, 126, 56), 'grass2': (104, 142, 64), 'dirt': (128, 100, 70),
    'brick': (150, 72, 54), 'brick2': (128, 60, 46), 'plaster': (208, 194, 164), 'plaster2': (172, 182, 192),
    'roof': (62, 62, 68), 'trim': (226, 226, 220), 'wood': (138, 98, 58), 'wood2': (104, 72, 42), 'metal': (112, 118, 124),
    'rust': (140, 84, 52), 'sand': (172, 156, 114), 'barrier': (196, 196, 190), 'stripe': (210, 64, 50),
    'red': (196, 52, 44), 'blue': (52, 92, 186), 'car1': (196, 56, 46), 'car2': (58, 88, 156), 'car3': (222, 222, 216),
    'tyre': (30, 30, 32), 'glass': (44, 58, 72), 'water': (70, 120, 150), 'stone': (132, 132, 126), 'bark': (92, 66, 44),
    'leaf': (70, 118, 48), 'leaf2': (92, 138, 58),
}
NAMES = list(BASE)
SHADE = (0.92, 1.0, 1.08)
PAL = []
for n in NAMES:
    for k in SHADE:
        PAL.append(tuple(min(255, int(round(c * k))) for c in BASE[n]))
assert len(PAL) <= 255
MID = {n: i for i, n in enumerate(NAMES)}

g = np.zeros((NX, NY, NZ), dtype=np.uint8)     # palette index + 1 (0 = air); axes x, height, z


def vx(m):
    return int(round(m / V))


def shade_grid(x0, x1, y0, y1, z0, z1):
    xs = np.arange(x0, x1)[:, None, None]
    ys = np.arange(y0, y1)[None, :, None]
    zs = np.arange(z0, z1)[None, None, :]
    h = (xs * 73856093) ^ (ys * 19349663) ^ (zs * 83492791)
    h = (h ^ (h >> 13)) * 1274126177
    return ((h >> 9) % 3).astype(np.uint8)


def box(xa, xb, za, zb, ya, yb, mat):
    """Fill metres [xa,xb) x [za,zb), heights [ya,yb) metres above the ground (ya None = from the slab top)."""
    x0, x1 = max(0, vx(min(xa, xb))), min(NX, vx(max(xa, xb)))
    z0, z1 = max(0, vx(min(za, zb))), min(NZ, vx(max(za, zb)))
    y0, y1 = max(0, GROUND + vx(ya)), min(NY, GROUND + vx(yb))
    if x1 <= x0 or z1 <= z0 or y1 <= y0:
        return
    if mat is None:
        g[x0:x1, y0:y1, z0:z1] = 0
        return
    g[x0:x1, y0:y1, z0:z1] = 1 + MID[mat] * 3 + shade_grid(x0, x1, y0, y1, z0, z1)


def ground(xa, xb, za, zb, mat):
    """Re-surface the top slab row with another material."""
    x0, x1 = max(0, vx(xa)), min(NX, vx(xb))
    z0, z1 = max(0, vx(za)), min(NZ, vx(zb))
    if x1 > x0 and z1 > z0:
        g[x0:x1, GROUND - 1:GROUND, z0:z1] = 1 + MID[mat] * 3 + shade_grid(x0, x1, GROUND - 1, GROUND, z0, z1)


def cyl(cx, cz, r, ya, yb, mat, r_in=0.0):
    """A disc / ring of radius r (inner r_in), heights [ya, yb) -- the voxels whose middles fall inside it."""
    x0, x1 = max(0, vx(cx - r) - 1), min(NX, vx(cx + r) + 1)
    z0, z1 = max(0, vx(cz - r) - 1), min(NZ, vx(cz + r) + 1)
    y0, y1 = max(0, GROUND + vx(ya)), min(NY, GROUND + vx(yb))
    if x1 <= x0 or z1 <= z0 or y1 <= y0:
        return
    xs = (np.arange(x0, x1) + 0.5) * V - cx
    zs = (np.arange(z0, z1) + 0.5) * V - cz
    d = np.hypot(xs[:, None], zs[None, :])
    m = (d >= r_in) & (d <= r)
    val = 1 + MID[mat] * 3 + shade_grid(x0, x1, y0, y1, z0, z1)
    sub = g[x0:x1, y0:y1, z0:z1]
    mm = np.broadcast_to(m[:, None, :], sub.shape)
    sub[mm] = val[mm]


def walls(xa, xb, za, zb, h, mat, t=0.3, roof=None, floor2=None):
    """A hollow building: four walls t thick, h tall; a roof slab; an optional upper floor at floor2 metres."""
    box(xa, xb, za, za + t, 0, h, mat); box(xa, xb, zb - t, zb, 0, h, mat)
    box(xa, xa + t, za, zb, 0, h, mat); box(xb - t, xb, za, zb, 0, h, mat)
    for a, b, c, d in ((xa, xb, za, za + t), (xa, xb, zb - t, zb), (xa, xa + t, za, zb), (xb - t, xb, za, zb)):
        box(a, b, c, d, h, h + 0.1, 'trim')                                    # a cap along the wall tops only
    if roof:
        box(xa, xb, za, zb, h - 0.3, h, roof)
    if floor2 is not None:
        box(xa + t, xb - t, za + t, zb - t, floor2 - 0.3, floor2, 'wood2')


def door(xa, xb, za, zb, h=2.4, y=0.0):
    box(xa, xb, za, zb, y, y + h, None)


def crate(x, z, s=1.2, y=0.0):
    box(x, x + s, z, z + s, y, y + s, 'wood')
    box(x - 0.01, x + s + 0.01, z + s * 0.45, z + s * 0.55, y, y + s, 'wood2')   # a band round it
    box(x + s * 0.45, x + s * 0.55, z - 0.01, z + s + 0.01, y, y + s, 'wood2')


def barrier(xa, xb, z):
    box(xa, xb, z, z + 0.6, 0, 0.3, 'barrier')
    box(xa, xb, z + 0.15, z + 0.45, 0.3, 0.9, 'barrier')
    box(xa, xb, z + 0.1, z + 0.5, 0.55, 0.65, 'stripe')


def sandbags(xa, xb, z, h=1.0):
    box(xa, xb, z, z + 0.7, 0, h, 'sand')


def car(x, z, col, along_z=True):
    L, Wd = 4.4, 1.9
    dx, dz = (Wd, L) if along_z else (L, Wd)
    box(x, x + dx, z, z + dz, 0.3, 1.0, col)                                     # body
    if along_z:
        box(x + 0.15, x + dx - 0.15, z + 1.2, z + 3.4, 1.0, 1.5, 'glass')        # cabin
        box(x + 0.2, x + dx - 0.2, z + 1.4, z + 3.2, 1.5, 1.6, col)               # roof
        for wz in (z + 0.6, z + dz - 1.2):
            box(x - 0.05, x + 0.25, wz, wz + 0.6, 0, 0.6, 'tyre'); box(x + dx - 0.25, x + dx + 0.05, wz, wz + 0.6, 0, 0.6, 'tyre')
    else:
        box(x + 1.2, x + 3.4, z + 0.15, z + dz - 0.15, 1.0, 1.5, 'glass')
        box(x + 1.4, x + 3.2, z + 0.2, z + dz - 0.2, 1.5, 1.6, col)
        for wx in (x + 0.6, x + dx - 1.2):
            box(wx, wx + 0.6, z - 0.05, z + 0.25, 0, 0.6, 'tyre'); box(wx, wx + 0.6, z + dz - 0.25, z + dz + 0.05, 0, 0.6, 'tyre')


def tree(x, z, h=5.5, r=2.0):
    box(x - 0.25, x + 0.25, z - 0.25, z + 0.25, 0, h - 1.0, 'bark')
    for yy in np.arange(h - 2.6, h + 1.2, 0.1):
        rr = r * math.sqrt(max(0.0, 1.0 - ((yy - (h - 0.6)) / 1.9) ** 2))
        if rr > 0.2:
            cyl(x, z, rr, yy, yy + 0.1, 'leaf' if int(yy * 10) % 3 else 'leaf2')


def fence(xa, xb, za, zb, h=1.1):
    box(xa, xb, za, zb, h - 0.15, h, 'wood')
    box(xa, xb, za, zb, 0.4, 0.55, 'wood')
    n = int(max(abs(xb - xa), abs(zb - za)) / 1.5) + 1
    for i in range(n + 1):
        t = i / max(1, n)
        px, pz = xa + (xb - xa) * t, za + (zb - za) * t
        box(px - 0.08, px + 0.08, pz - 0.08, pz + 0.08, 0, h + 0.1, 'wood2')


# ------------------------------------------------------------------------------------------------- THE SLAB + GROUND
g[:, 0:GROUND, :] = 1 + MID['slab'] * 3 + shade_grid(0, NX, 0, GROUND, 0, NZ)

# ------------------------------------------------------------------------------- HALF B (z 0..48), mirrored after
HZ = 48.0
ground(0, 64, 0, 12, 'pave')                                   # spawn plaza
ground(3, 15, 12, HZ, 'grass')                                 # the park lane
ground(7, 11, 12, HZ, 'dirt')                                  #   its path
ground(26, 38, 12, HZ, 'asphalt')                              # the middle lane
ground(31.9, 32.1, 14, 38, 'paint')                            #   a centre line, dashed below
ground(49, 51, 12, HZ, 'pave'); ground(59, 61, 12, HZ, 'pave')  # the street's pavements
ground(51, 59, 12, HZ, 'asphalt')
for zz in np.arange(14, HZ, 4.0):
    ground(54.9, 55.1, zz, zz + 2.0, 'paint')
for xa, xb in ((15, 26), (38, 49)):                            # the blocks' yards + the cross alleys
    ground(xa, xb, 12, HZ, 'concrete')
box(49, 51, 12, HZ, 0, 0.15, 'kerb'); box(59, 61, 12, HZ, 0, 0.15, 'kerb')      # kerbs
box(0, 3, 12, HZ, 0, 0.1, 'grass2')

# spawn B: its cover -- low walls with gaps across the plaza's edge, blue banners on the back wall
for xa, xb in ((4, 12), (20, 29), (35, 44), (52, 60)):
    box(xa, xb, 10.4, 11.0, 0, 1.1, 'concrete')
box(26, 38, 0.6, 1.0, 1.0, 4.0, 'blue')
box(6, 9, 0.6, 1.0, 1.0, 3.0, 'blue'); box(55, 58, 0.6, 1.0, 1.0, 3.0, 'blue')
crate(2.0, 5.0); crate(60.5, 3.0); crate(60.5, 4.2, 1.0, 0.0)

# BLOCK LEFT (x 15..26): the two-storey house (z 12..26), the warehouse (z 30..46)
walls(15, 26, 12, 26, 7.0, 'brick', roof='roof', floor2=3.6)
door(15, 15.31, 16, 17.4)                                      # the park lane door
door(25.69, 26, 21, 22.4)                                      # the middle lane door
door(18, 19.4, 25.69, 26)                                      # to the cross alley
for wz in (14, 17.5, 21, 24):                                  # upstairs windows over the middle lane
    box(25.69, 26, wz, wz + 1.1, 4.6, 5.8, None)
for wz in (14.5, 19.5):                                        # ...and over the park
    box(15, 15.31, wz, wz + 1.1, 4.6, 5.8, None)
for i in range(36):                                            # stairs up the back wall: 10 cm a step, 25 cm deep
    box(15.3, 16.6, 13.0 + i * 0.25, 13.25 + i * 0.25, 0, (i + 1) * 0.1, 'wood')
box(15.3, 16.6, 13.0, 22.0, 3.3, 3.6, None)                    # the stairwell through the upper floor
crate(23.4, 13.0); crate(17.5, 23.5, 1.0)

walls(15, 26, 30, 46, 4.6, 'metal', roof='roof')
box(15, 15.3, 33, 43, 0, 3.4, None)                            # big doors both sides: run straight through
box(25.7, 26, 33, 43, 0, 3.4, None)
crate(19.0, 34.0); crate(19.0, 35.2, 1.2); crate(19.6, 34.6, 1.0, 1.2)
crate(22.0, 40.0); crate(17.0, 41.5, 1.0)
box(20.5, 21.1, 31.0, 45.0, 0, 1.0, 'rust')                    # a low counter down the middle
box(15.3, 25.7, 37.6, 38.4, 4.0, 4.3, 'metal')                 # a gantry beam

# BLOCK RIGHT (x 38..49): the shop (z 12..26), the ruin (z 30..46)
walls(38, 49, 12, 26, 5.5, 'plaster', roof='roof')
door(38, 38.31, 17.5, 19.0)                                    # door on the middle lane
door(48.69, 49, 14.0, 15.4)                                    # back door to the street
for wz in (13.0, 21.0, 23.5):
    box(38, 38.31, wz, wz + 1.4, 1.0, 2.2, None)               # shop windows on the middle
box(40.0, 46.0, 22.0, 23.0, 0, 1.1, 'wood')                    # the shop counter
box(38.3, 48.7, 12.3, 12.6, 0, 2.0, 'wood2')                   # shelves on the back wall

walls(38, 49, 30, 46, 3.2, 'plaster2')                         # the ruin: roofless, walls blown out
box(38, 38.3, 32, 36, 0.0, 3.4, None); box(38, 38.3, 39, 41, 1.2, 3.4, None)
box(48.7, 49, 34, 39, 0.0, 3.4, None); box(48.7, 49, 42, 44, 1.6, 3.4, None)
box(41, 45, 30, 30.3, 1.8, 3.4, None); box(42, 46, 45.7, 46, 0.0, 3.4, None)
box(43.0, 44.2, 33.0, 34.2, 0, 0.6, 'stone'); box(40.5, 41.4, 41.0, 42.4, 0, 0.4, 'stone')   # rubble
box(39.0, 43.0, 37.0, 37.6, 0, 1.4, 'plaster2')                 # a standing stub of an inner wall

# THE CROSS ALLEYS: z 26..30 and the middle one z 46..50 (only the half below 48 is drawn here)
crate(16.5, 27.0); crate(46.5, 28.2, 1.0); sandbags(40, 43, 27.6)
crate(20.0, 46.6, 1.0); crate(43.5, 47.0, 1.0)

# THE MIDDLE LANE: crates down it, the fountain court at the centre (32, 48)
crate(29.0, 19.0); crate(34.2, 24.0, 1.0); crate(28.0, 33.0); crate(28.0, 34.2, 1.2); crate(28.6, 33.6, 1.0, 1.2)
sandbags(33.5, 36.5, 30.0)
ground(26, 38, 40, HZ, 'pave')
cyl(32, 48, 4.2, 0, 0.8, 'stone', r_in=3.6)                     # the basin's wall
cyl(32, 48, 3.6, -0.1, 0.4, 'water')                            # its water, a little under the rim
cyl(32, 48, 0.6, 0, 2.6, 'stone')                               # the column in the middle
cyl(32, 48, 1.3, 2.2, 2.5, 'stone')                             # its dish
for bx in (26.6, 36.4):
    box(bx - 0.4, bx + 0.4, 42.0, 45.0, 0, 0.5, 'wood')         # benches

# THE STREET LANE: parked cars, barriers, a bus shelter
car(52.0, 16.0, 'car2'); car(56.5, 27.0, 'car3'); car(52.2, 38.5, 'car1')
barrier(53.5, 57.5, 22.0); barrier(51.5, 54.5, 33.5); barrier(55.0, 58.0, 44.0)
box(59.4, 61.0, 30.0, 34.0, 2.4, 2.55, 'metal')                 # the bus shelter's roof
box(59.4, 59.6, 30.0, 30.2, 0, 2.4, 'metal'); box(59.4, 59.6, 33.8, 34.0, 0, 2.4, 'metal')
box(60.8, 61.0, 30.0, 34.0, 0, 2.4, 'glass')

# THE PARK LANE: trees, a fence along the house, rocks, a shed
tree(5.0, 19.0); tree(12.5, 30.5, 6.0, 2.2); tree(4.5, 42.0, 5.0, 1.8)
fence(13.6, 13.6, 13.0, 25.0)
box(8.0, 9.6, 36.0, 37.2, 0, 0.9, 'stone'); box(9.2, 10.4, 37.0, 37.8, 0, 0.6, 'stone')
walls(3.4, 7.4, 26.0, 29.0, 2.6, 'wood', roof='roof')           # a shed with a door on the path
door(7.1, 7.4, 27.0, 28.2, 2.0)
sandbags(9.0, 12.0, 45.0)

# ------------------------------------------------------------------- MIRROR: the A half is the B half turned round
hz = vx(HZ)
g[:, :, hz:] = g[::-1, :, hz - 1::-1][:, :, :NZ - hz]
# ...and its banners red: the blue shades in the A half become the red ones
blue = [1 + MID['blue'] * 3 + k for k in range(3)]
red = [1 + MID['red'] * 3 + k for k in range(3)]
half = g[:, :, hz:]
for b, r in zip(blue, red):
    half[half == b] = r

# THE PERIMETER: a 5 m wall all round (drawn after the mirror -- it is symmetric anyway)
box(0, 64, 0, 0.6, 0, 5.0, 'brick2'); box(0, 64, 95.4, 96, 0, 5.0, 'brick2')
box(0, 0.6, 0, 96, 0, 5.0, 'brick2'); box(63.4, 64, 0, 96, 0, 5.0, 'brick2')
box(0, 64, 0, 0.6, 5.0, 5.1, 'trim'); box(0, 64, 95.4, 96, 5.0, 5.1, 'trim')
box(0, 0.6, 0, 96, 5.0, 5.1, 'trim'); box(63.4, 64, 0, 96, 5.0, 5.1, 'trim')

# ------------------------------------------------------------------------------------------------ WRITE THE .VOX
def chunk(cid, content, children=b''):
    return cid + struct.pack('<II', len(content), len(children)) + content + children


def s_dict(dct):
    out = struct.pack('<i', len(dct))
    for k, v in dct.items():
        out += struct.pack('<i', len(k)) + k + struct.pack('<i', len(v)) + v
    return out


def cuts(n):
    k = int(math.ceil(n / float(MAX_AXIS)))
    edges = [int(round(i * n / float(k))) for i in range(k + 1)]
    return [(edges[i], edges[i + 1]) for i in range(k)]


vgrid = np.transpose(g, (0, 2, 1))           # (x, height, z) -> .vox (x, y = world z, z = up)
VX, VY, VZ = vgrid.shape
pieces = []
for x0, x1 in cuts(VX):
    for y0, y1 in cuts(VY):
        for z0, z1 in cuts(VZ):
            sub = vgrid[x0:x1, y0:y1, z0:z1]
            nz = np.nonzero(sub)
            if not len(nz[0]):
                continue
            pieces.append((x0, y0, z0, x1 - x0, y1 - y0, z1 - z0,
                           np.stack([nz[0], nz[1], nz[2], sub[nz].astype(np.int64)], axis=1)))
body = b''
for (_x0, _y0, _z0, sx, sy, sz, vox) in pieces:
    body += chunk(b'SIZE', struct.pack('<III', sx, sy, sz))
    body += chunk(b'XYZI', struct.pack('<I', len(vox)) + vox.astype(np.uint8).tobytes())
if len(pieces) > 1:
    body += chunk(b'nTRN', struct.pack('<i', 0) + s_dict({}) + struct.pack('<iiii', 1, -1, -1, 1) + s_dict({}))
    kids = [2 + 2 * i for i in range(len(pieces))]
    body += chunk(b'nGRP', struct.pack('<i', 1) + s_dict({}) + struct.pack('<i', len(kids)) +
                  b''.join(struct.pack('<i', k) for k in kids))
    for i, (x0, y0, z0, sx, sy, sz, _v) in enumerate(pieces):
        t = b'%d %d %d' % (x0 + sx // 2, y0 + sy // 2, z0 + sz // 2)
        body += chunk(b'nTRN', struct.pack('<i', 2 + 2 * i) + s_dict({}) +
                      struct.pack('<iiii', 3 + 2 * i, -1, 0, 1) + s_dict({b'_t': t}))
        body += chunk(b'nSHP', struct.pack('<i', 3 + 2 * i) + s_dict({}) + struct.pack('<i', 1) +
                      struct.pack('<i', i) + s_dict({}))
    for layer in range(8):
        body += chunk(b'LAYR', struct.pack('<i', layer) + s_dict({b'_name': b'', b'_hidden': b'0'}) + struct.pack('<i', -1))
rgba = b''
for i in range(256):
    c = PAL[i] if i < len(PAL) else (0, 0, 0)
    rgba += struct.pack('<BBBB', int(c[0]), int(c[1]), int(c[2]), 255)
body += chunk(b'RGBA', rgba)
open(OUT, 'wb').write(b'VOX ' + struct.pack('<I', 150) + chunk(b'MAIN', b'', body))
print('wrote %s -- %d x %d x %d voxels (%.0f x %.0f x %.0f m), %d pieces, %.1f MB, %d solid'
      % (OUT, VX, VY, VZ, VX * V, VY * V, VZ * V, len(pieces), os.path.getsize(OUT) / 1e6, int((g > 0).sum())))

with open(MAPSFILE, 'w', newline='\n') as f:
    f.write('# fps.bat\'s map, in grid VOXELS: name x0 z0 x1 z1 -- written by tools/fps_map.py (do not hand-edit)\n')
    f.write('fps1 0 0 %d %d\n' % (NX, NZ))
print('wrote', MAPSFILE)

# the plan from above + a front elevation, for a look without the engine
solid = g > 0
occ = solid[:, ::-1, :]
first = np.argmax(occ, axis=1)
flat = np.take_along_axis(g[:, ::-1, :], first[:, None, :], 1)[:, 0, :]
img = np.zeros(flat.shape + (3,), dtype=np.uint8)
hit = flat > 0
img[hit] = np.array(PAL, dtype=np.uint8)[flat[hit] - 1]
plan = np.transpose(img, (1, 0, 2))[::-1]
Image.fromarray(plan).resize((plan.shape[1], plan.shape[0])).save(os.path.splitext(OUT)[0] + '_preview.png')
print('preview', os.path.splitext(OUT)[0] + '_preview.png')
