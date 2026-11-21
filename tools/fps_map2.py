"""fps_map2.py -- FPS.BAT'S MAP, THE SECOND: "QUAY" -- an original 3-lane shooter map built voxel by voxel at the
engine's 10 cm grid (user 2026-11-09, after "erase the current map" on fps.bat: "build a new cod inspired map. classic 3
lanes. high quality").

OUR OWN LAYOUT AND ART on the genre's 3-lane plan (two spawns, three lanes, cross streets) -- not a copy of any real
game's map (memory arcade-bat-three-lane-map).

    py -3 tools/fps_map2.py      -> game/assets/level/fps2.vox + fps2.maps + fps2_preview.png

THE PLAN (metres; x across the lanes 0..72, z spawn to spawn 0..108; MIRRORED about z = 54, so each lane keeps its
character from end to end and both teams get the same map):

    z 0..14 spawn B (blue)                         z 94..108 spawn A (red)
    WEST LANE    x  2..17   the QUAY: a sunk canal you can drop into (a trench), moored boats, bollards, cargo,
                            a shipping container to run through
    MIDDLE LANE  x 30..42   the MARKET STREET: cobbles, stalls under striped awnings, the CLOCK TOWER at the centre
    EAST LANE    x 55..69   the ROAD: asphalt, kerbs, parked cars, a box truck, a bus shelter, barriers
    the blocks between (x 17..30, x 42..55), cut by an alley (z 28..33) and the centre cross street (z 50..58):
        the INN        two storeys, stairs inside, a balcony over the market, a tiled gable roof
        the WAREHOUSE  run-through doors, a mezzanine with windows over the cross street
        the CAFE       glass front + awning, a flat roof you climb to by the alley stairs
        the BUILD SITE an open concrete frame, a second floor by its stairs, scaffolding

The engine loads it as THE LEVEL (World::kLevelVox <- V2_LEVEL_VOX=game/assets/level/fps2.vox, set by fps.bat), the
arcade's rules: assault rifle in the hand, the pistol one scroll up, both loaded. World::levelSpawn = open ground at the
middle of the +z end: spawn A, facing down the market street.
"""
import math
import os
import struct

import numpy as np
from PIL import Image

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
NAME = 'fps2'
OUT = os.path.join(ROOT, 'game', 'assets', 'level', NAME + '.vox')
MAPSFILE = os.path.join(ROOT, 'game', 'assets', 'level', NAME + '.maps')
V = 0.1
W_M, L_M, H_M = 72.0, 108.0, 14.6
NX, NZ, NY = int(round(W_M / V)), int(round(L_M / V)), int(round(H_M / V))
GROUND = 6                               # rows 0..5 are the slab (0.6 m): the canal is cut 0.4 m into it
HZ = L_M / 2
MAX_AXIS = 256
T = 0.3                                  # a wall

BASE = {
    'slab': (112, 112, 110), 'pave': (168, 164, 154), 'plaza': (156, 148, 132), 'cobble': (124, 118, 110),
    'asphalt': (62, 64, 68), 'paint': (224, 206, 96), 'white': (210, 210, 204), 'kerb': (184, 184, 178),
    'quay': (148, 142, 130), 'water': (52, 108, 132), 'grass': (88, 128, 58), 'soil': (96, 74, 52),
    'brick': (152, 76, 56), 'brick2': (126, 62, 48), 'stone': (150, 144, 132), 'plaster': (206, 186, 150),
    'plaster2': (170, 190, 194), 'teal': (64, 132, 128), 'terra': (176, 86, 52), 'roof': (64, 64, 70),
    'trim': (214, 212, 204), 'wood': (146, 104, 62), 'wood2': (104, 72, 44), 'metal': (120, 128, 134),
    'corr': (96, 120, 138), 'rust': (148, 84, 50), 'steel': (70, 74, 80), 'concrete': (164, 164, 158),
    'block': (178, 176, 168), 'sand': (186, 168, 120), 'barrier': (200, 200, 194), 'stripe': (214, 66, 50),
    'orange': (232, 128, 40), 'red': (196, 52, 44), 'blue': (52, 92, 186), 'navy': (40, 58, 96),
    'car1': (190, 54, 46), 'car2': (56, 90, 160), 'car3': (224, 224, 218), 'car4': (60, 120, 86),
    'tyre': (28, 28, 30), 'glass': (58, 78, 94), 'lamp': (255, 246, 214), 'bark': (92, 66, 44),
    'leaf': (84, 128, 50), 'leaf2': (112, 152, 64), 'gold': (212, 176, 74), 'green': (58, 110, 70),
}
NAMES = list(BASE)
SHADE = (0.9, 1.0, 1.1)


def tone(n, k):
    """A palette entry as the ENGINE wants it. Two rules found in the first shots (2026-11-09):
    - the level's daylight exposure lifts everything ~2x: pale stone and plaster burnt out to white, so every colour
      goes through a curve (gamma 1.35, x0.9) that keeps the darks and pulls the lights down;
    - World::loadLevel hands any entry with g > r + 24 and g > b + 24 to the wood's GRASS material (blades and all --
      the tree crowns came out as white spikes), so a green keeps its red within 20 of its green: leaves stay OURS."""
    if n == 'lamp':     # EXACTLY the engine's bulb glass (World::loadLevelBulb): every voxel of it GLOWS -- the rooms' light
        return BASE[n]
    c = [min(255.0, v * k) for v in BASE[n]]
    if True:
        c = [229.5 * (v / 255.0) ** 1.35 for v in c]
    c = [int(round(v)) for v in c]
    if c[1] > c[0] + 20 and c[1] > c[2] + 20:
        c[0] = c[1] - 20
    return tuple(c)


PAL = [tone(n, k) for n in NAMES for k in SHADE]
assert len(PAL) <= 255, len(PAL)
MID = {n: i for i, n in enumerate(NAMES)}
# (what each material looks like by default -- a voxel texture: bricks, planks, corrugation, paving)
DEFPAT = {'brick': 'brick', 'brick2': 'brick', 'stone': 'block', 'block': 'block', 'quay': 'block', 'wood': 'plank_h',
          'wood2': 'plank_h', 'corr': 'corr', 'rust': 'corr', 'pave': 'tile', 'plaza': 'tile', 'cobble': 'cobble',
          'terra': 'rooftile', 'sand': 'bag', 'kerb': 'block', 'concrete': 'panel'}

g = np.zeros((NX, NY, NZ), dtype=np.uint8)     # palette index + 1 (0 = air); axes x, height, z


def vx(m):
    return int(round(m / V))


def hsh(a, b, c):
    h = (a * 73856093) ^ (b * 19349663) ^ (c * 83492791)
    h = (h ^ (h >> 13)) * 1274126177
    return (h >> 9) & 0xffff


def shades(x0, x1, y0, y1, z0, z1, pat):
    xs = np.arange(x0, x1, dtype=np.int64)[:, None, None]
    ys = np.arange(y0, y1, dtype=np.int64)[None, :, None]
    zs = np.arange(z0, z1, dtype=np.int64)[None, None, :]
    shp = (x1 - x0, y1 - y0, z1 - z0)
    u = xs if (x1 - x0) >= (z1 - z0) else zs          # along the wall
    if pat == 'brick':                               # 80 x 30 cm bricks, half-lapped, each its own shade
        c = ys // 3
        s = hsh((u + (c % 2) * 4) // 8, c, 7) % 3
    elif pat == 'block':                             # 100 x 40 cm blocks
        c = ys // 4
        s = hsh((u + (c % 2) * 5) // 10, c, 11) % 3
    elif pat == 'bag':                               # sandbags, 60 x 30 cm
        c = ys // 3
        s = hsh((u + (c % 2) * 3) // 6, c, 13) % 3
    elif pat == 'plank_h':
        s = hsh(ys // 2, u // 24, 3) % 3
    elif pat == 'plank_v':
        s = hsh(u // 2, 0, 5) % 3
    elif pat == 'corr':                              # corrugated sheet: a ridge every other voxel
        s = (u % 2) * 2
    elif pat == 'tile':                              # 60 cm pavers with a dark joint
        s = np.where((xs % 6 == 0) | (zs % 6 == 0), 0, 1 + hsh(xs // 6, zs // 6, 17) % 2)
    elif pat == 'cobble':
        s = hsh(xs // 2, zs // 2, 19) % 3
    elif pat == 'rooftile':
        s = hsh(u // 3, ys, 23) % 3
    elif pat == 'panel':                             # cast concrete: faint 1.2 m panels
        s = np.where((u % 12 == 0) | (ys % 12 == 0), 0, 1)
    elif pat == 'flat':
        s = np.ones((1, 1, 1), dtype=np.int64)
    else:
        s = hsh(xs, ys, zs) % 3
    return np.broadcast_to(s, shp).astype(np.uint8)


def idx(xa, xb, za, zb, ya, yb):
    x0, x1 = max(0, vx(min(xa, xb))), min(NX, vx(max(xa, xb)))
    z0, z1 = max(0, vx(min(za, zb))), min(NZ, vx(max(za, zb)))
    y0, y1 = max(0, GROUND + vx(min(ya, yb))), min(NY, GROUND + vx(max(ya, yb)))
    return x0, x1, y0, y1, z0, z1


def box(xa, xb, za, zb, ya, yb, mat, pat=None):
    """Fill metres [xa,xb) x [za,zb), heights [ya,yb) above the ground's top (mat None = air)."""
    x0, x1, y0, y1, z0, z1 = idx(xa, xb, za, zb, ya, yb)
    if x1 <= x0 or z1 <= z0 or y1 <= y0:
        return
    if mat is None:
        g[x0:x1, y0:y1, z0:z1] = 0
        return
    g[x0:x1, y0:y1, z0:z1] = 1 + MID[mat] * 3 + shades(x0, x1, y0, y1, z0, z1, pat or DEFPAT.get(mat))


def ground(xa, xb, za, zb, mat, pat=None):
    box(xa, xb, za, zb, -0.1, 0, mat, pat)


def cyl(cx, cz, r, ya, yb, mat, r_in=0.0, pat=None):
    x0, x1, y0, y1, z0, z1 = idx(cx - r - V, cx + r + V, cz - r - V, cz + r + V, ya, yb)
    if x1 <= x0 or z1 <= z0 or y1 <= y0:
        return
    xs = (np.arange(x0, x1) + 0.5) * V - cx
    zs = (np.arange(z0, z1) + 0.5) * V - cz
    d = np.hypot(xs[:, None], zs[None, :])
    m = (d >= r_in) & (d <= r)
    sub = g[x0:x1, y0:y1, z0:z1]
    mm = np.broadcast_to(m[:, None, :], sub.shape)
    if mat is None:
        sub[mm] = 0
        return
    val = 1 + MID[mat] * 3 + shades(x0, x1, y0, y1, z0, z1, pat or DEFPAT.get(mat))
    sub[mm] = val[mm]


def blob(cx, cy, cz, rx, ry, rz, mat, mat2=None):
    """An ellipsoid (a tree's crown, a shrub) -- its voxels hashed between two leaf colours."""
    x0, x1, y0, y1, z0, z1 = idx(cx - rx, cx + rx, cz - rz, cz + rz, cy - ry, cy + ry)
    if x1 <= x0 or z1 <= z0 or y1 <= y0:
        return
    xs = ((np.arange(x0, x1) + 0.5) * V - cx)[:, None, None] / rx
    ys = ((np.arange(y0, y1) - GROUND + 0.5) * V - cy)[None, :, None] / ry
    zs = ((np.arange(z0, z1) + 0.5) * V - cz)[None, None, :] / rz
    xi = np.arange(x0, x1, dtype=np.int64)[:, None, None]
    yi = np.arange(y0, y1, dtype=np.int64)[None, :, None]
    zi = np.arange(z0, z1, dtype=np.int64)[None, None, :]
    n = hsh(xi // 2, yi // 2, zi // 2)
    m = (xs * xs + ys * ys + zs * zs) <= 1.0 - (n % 7) * 0.03          # a ragged edge
    val = 1 + np.where((n >> 4) % 3 == 0, MID[mat2 or mat], MID[mat]) * 3 + (hsh(xi, yi, zi) % 3)
    sub = g[x0:x1, y0:y1, z0:z1]
    sub[m] = val.astype(np.uint8)[m]


# ----------------------------------------------------------------------------------------------------- THE PARTS
def shell(xa, xb, za, zb, ya, yb, mat, pat=None):
    box(xa, xb, za, za + T, ya, yb, mat, pat); box(xa, xb, zb - T, zb, ya, yb, mat, pat)
    box(xa, xa + T, za, zb, ya, yb, mat, pat); box(xb - T, xb, za, zb, ya, yb, mat, pat)


def band(xa, xb, za, zb, ya, yb, mat, out=0.1):
    """A course standing proud of the four walls (a plinth, a string course, a cornice)."""
    box(xa - out, xb + out, za - out, za, ya, yb, mat, 'flat'); box(xa - out, xb + out, zb, zb + out, ya, yb, mat, 'flat')
    box(xa - out, xa, za, zb, ya, yb, mat, 'flat'); box(xb, xb + out, za, zb, ya, yb, mat, 'flat')


def door_x(xw, za, zb, h=2.3, y=0.0, out=1, frame='trim'):
    """A doorway through the wall whose low face is at x = xw; out = +1 when the outside is +x."""
    box(xw, xw + T, za, zb, y, y + h, None)
    xo = (xw + T, xw + T + 0.1) if out > 0 else (xw - 0.1, xw)
    box(xo[0], xo[1], za - 0.1, zb + 0.1, y + h, y + h + 0.2, frame, 'flat')
    box(xo[0], xo[1], za - 0.1, za, y, y + h, frame, 'flat'); box(xo[0], xo[1], zb, zb + 0.1, y, y + h, frame, 'flat')


def door_z(zw, xa, xb, h=2.3, y=0.0, out=1, frame='trim'):
    box(xa, xb, zw, zw + T, y, y + h, None)
    zo = (zw + T, zw + T + 0.1) if out > 0 else (zw - 0.1, zw)
    box(xa - 0.1, xb + 0.1, zo[0], zo[1], y + h, y + h + 0.2, frame, 'flat')
    box(xa - 0.1, xa, zo[0], zo[1], y, y + h, frame, 'flat'); box(xb, xb + 0.1, zo[0], zo[1], y, y + h, frame, 'flat')


def win_x(xw, za, zb, ya, yb, out=1, shut=None, glass=False, frame='trim'):
    """A window through the x = xw wall: the opening, a sill and a lintel outside, shutters folded back beside it."""
    box(xw, xw + T, za, zb, ya, yb, None)
    if glass:
        box(xw + 0.1, xw + 0.2, za, zb, ya, yb, 'glass', 'flat')
    xo = (xw + T, xw + T + 0.1) if out > 0 else (xw - 0.1, xw)
    box(xo[0], xo[1], za - 0.1, zb + 0.1, ya - 0.1, ya, frame, 'flat')
    box(xo[0], xo[1], za - 0.1, zb + 0.1, yb, yb + 0.1, frame, 'flat')
    if shut:
        box(xo[0], xo[1], za - 0.6, za - 0.1, ya, yb, shut, 'plank_h'); box(xo[0], xo[1], zb + 0.1, zb + 0.6, ya, yb, shut, 'plank_h')


def win_z(zw, xa, xb, ya, yb, out=1, shut=None, glass=False, frame='trim'):
    box(xa, xb, zw, zw + T, ya, yb, None)
    if glass:
        box(xa, xb, zw + 0.1, zw + 0.2, ya, yb, 'glass', 'flat')
    zo = (zw + T, zw + T + 0.1) if out > 0 else (zw - 0.1, zw)
    box(xa - 0.1, xb + 0.1, zo[0], zo[1], ya - 0.1, ya, frame, 'flat')
    box(xa - 0.1, xb + 0.1, zo[0], zo[1], yb, yb + 0.1, frame, 'flat')
    if shut:
        box(xa - 0.6, xa - 0.1, zo[0], zo[1], ya, yb, shut, 'plank_h'); box(xb + 0.1, xb + 0.6, zo[0], zo[1], ya, yb, shut, 'plank_h')


def stairs(axis, start, pa, pb, n, y0=0.0, mat='wood2', rise=0.1, run=0.25):
    """n steps (10 cm up, 25 cm deep -- walked without a jump) from `start` along 'x+','x-','z+','z-'; pa..pb across."""
    sg = 1 if axis[1] == '+' else -1
    for i in range(n):
        a, b = start + sg * i * run, start + sg * (i + 1) * run
        if axis[0] == 'x':
            box(a, b, pa, pb, y0, y0 + (i + 1) * rise, mat, 'flat')
        else:
            box(pa, pb, a, b, y0, y0 + (i + 1) * rise, mat, 'flat')


def gable(xa, xb, za, zb, y0, rise, mat, wall, over=0.4):
    """A pitched roof, ridge along z, on the walls' top at y0: tiles outside, the two end walls carried up in `wall`."""
    half = (xb - xa) / 2 + over
    n = vx(rise)
    for k in range(n + 2):
        ins = half * k / float(n + 1)
        ya, yb = y0 + k * V, y0 + (k + 1) * V
        box(xa - over + ins, xb + over - ins, za - over, zb + over, ya, yb, mat)
        if xb - ins - (xa + ins) > 2 * T + 0.2:                                 # the attic is hollow
            box(xa + ins + T, xb - ins - T, za + T, zb - T, ya, yb, None)
        box(max(xa, xa - over + ins), min(xb, xb + over - ins), za, za + T, ya, yb, wall)
        box(max(xa, xa - over + ins), min(xb, xb + over - ins), zb - T, zb, ya, yb, wall)
    box(xa + (xb - xa) / 2 - 0.15, xa + (xb - xa) / 2 + 0.15, za - over, zb + over, y0 + (n + 1) * V, y0 + (n + 2) * V, 'roof', 'flat')


def rail_x(xa, xb, z, y, h=1.0, mat='steel'):
    box(xa, xb, z, z + 0.1, y + h - 0.1, y + h, mat, 'flat'); box(xa, xb, z, z + 0.1, y + h * 0.5 - 0.05, y + h * 0.5 + 0.05, mat, 'flat')
    for px in np.arange(min(xa, xb), max(xa, xb) + 0.01, 1.2):
        box(px, px + 0.1, z, z + 0.1, y, y + h, mat, 'flat')
    box(max(xa, xb) - 0.1, max(xa, xb), z, z + 0.1, y, y + h, mat, 'flat')


def rail_z(x, za, zb, y, h=1.0, mat='steel'):
    box(x, x + 0.1, za, zb, y + h - 0.1, y + h, mat, 'flat'); box(x, x + 0.1, za, zb, y + h * 0.5 - 0.05, y + h * 0.5 + 0.05, mat, 'flat')
    for pz in np.arange(min(za, zb), max(za, zb) + 0.01, 1.2):
        box(x, x + 0.1, pz, pz + 0.1, y, y + h, mat, 'flat')
    box(x, x + 0.1, max(za, zb) - 0.1, max(za, zb), y, y + h, mat, 'flat')


def crate(x, z, s=1.2, y=0.0, mat='wood'):
    box(x, x + s, z, z + s, y, y + s, mat, 'plank_v')
    e = 0.1
    for (a, b, c, d) in ((x, x + s, z, z + e), (x, x + s, z + s - e, z + s), (x, x + e, z, z + s), (x + s - e, x + s, z, z + s)):
        box(a, b, c, d, y, y + e, 'wood2', 'flat'); box(a, b, c, d, y + s - e, y + s, 'wood2', 'flat')
    for (a, c) in ((x, z), (x + s - e, z), (x, z + s - e), (x + s - e, z + s - e)):
        box(a, a + e, c, c + e, y, y + s, 'wood2', 'flat')


def barrel(x, z, y=0.0, mat='rust'):
    cyl(x, z, 0.35, y, y + 0.9, mat, pat='plank_v')
    for hy in (0.1, 0.4, 0.7):
        cyl(x, z, 0.38, y + hy, y + hy + 0.1, 'steel', r_in=0.3, pat='flat')


def sandbags(xa, xb, za, zb, h=1.0):
    box(xa, xb, za, zb, 0, h, 'sand')
    box(xa + 0.1, xb - 0.1, za + 0.1, zb - 0.1, h, h + 0.1, 'sand')


def barrier_x(xa, xb, z):
    """A concrete road barrier running along x, striped."""
    box(xa, xb, z, z + 0.6, 0, 0.3, 'barrier', 'flat'); box(xa, xb, z + 0.15, z + 0.45, 0.3, 1.0, 'barrier', 'flat')
    for sx in np.arange(xa, xb - 0.39, 0.8):
        box(sx, sx + 0.4, z + 0.1, z + 0.5, 0.6, 0.8, 'stripe', 'flat')


def barrier_z(x, za, zb):
    box(x, x + 0.6, za, zb, 0, 0.3, 'barrier', 'flat'); box(x + 0.15, x + 0.45, za, zb, 0.3, 1.0, 'barrier', 'flat')
    for sz in np.arange(za, zb - 0.39, 0.8):
        box(x + 0.1, x + 0.5, sz, sz + 0.4, 0.6, 0.8, 'stripe', 'flat')


def wheel_z(x, z, r=0.35, w=0.3):
    """A wheel on a car that runs along z: a disc in the y-z plane, w thick in x."""
    x0, x1, y0, y1, z0, z1 = idx(x, x + w, z - r, z + r, 0, 2 * r)
    ys = (np.arange(y0, y1) - GROUND + 0.5) * V - r
    zs = (np.arange(z0, z1) + 0.5) * V - z
    m = np.hypot(ys[:, None], zs[None, :]) <= r
    sub = g[x0:x1, y0:y1, z0:z1]
    sub[np.broadcast_to(m[None, :, :], sub.shape)] = 1 + MID['tyre'] * 3 + 1
    hub = np.hypot(ys[:, None], zs[None, :]) <= r * 0.4
    sub[np.broadcast_to(hub[None, :, :], sub.shape)] = 1 + MID['metal'] * 3 + 2


def car(x, z, col, nose=1):
    """A saloon parked along z (4.4 x 1.8 m); nose = +1 when its bonnet points to +z."""
    L, Wd = 4.4, 1.8
    box(x, x + Wd, z + 0.1, z + L - 0.1, 0.3, 0.9, col, 'flat')                     # body
    box(x + 0.1, x + Wd - 0.1, z, z + L, 0.4, 0.8, col, 'flat')                      # bumpers' roundness
    box(x, x + Wd, z, z + L, 0.3, 0.4, 'steel', 'flat')                              # sill + bumper line
    ca, cb = (z + 1.3, z + 3.3) if nose > 0 else (z + 1.1, z + 3.1)
    box(x + 0.1, x + Wd - 0.1, ca, cb, 0.9, 1.4, 'glass', 'flat')                    # the cabin's glass
    box(x + 0.1, x + Wd - 0.1, ca + 0.2, cb - 0.2, 1.4, 1.5, col, 'flat')             # roof
    for pz in (ca, ca + 0.9, cb - 0.1):                                              # pillars
        box(x + 0.1, x + 0.2, pz, pz + 0.1, 0.9, 1.4, col, 'flat'); box(x + Wd - 0.2, x + Wd - 0.1, pz, pz + 0.1, 0.9, 1.4, col, 'flat')
    zf, zr = (z + L - 0.1, z) if nose > 0 else (z, z + L - 0.1)
    for lx in (x + 0.1, x + Wd - 0.4):
        box(lx, lx + 0.3, zf, zf + 0.1, 0.6, 0.8, 'lamp', 'flat'); box(lx, lx + 0.3, zr, zr + 0.1, 0.6, 0.8, 'red', 'flat')
    for wz in (z + 0.9, z + L - 0.9):
        wheel_z(x - 0.05, wz); wheel_z(x + Wd - 0.25, wz)


def truck(x, z, nose=1):
    """A box truck along z (2.4 x 7.2 m, 3.2 m tall): tall cover, a cab, a white box with a stripe."""
    Wd, L = 2.4, 7.2
    b0, b1 = (z, z + 5.0) if nose > 0 else (z + 2.2, z + L)
    c0, c1 = (z + 5.1, z + L) if nose > 0 else (z, z + 2.1)
    box(x, x + Wd, z, z + L, 0.5, 0.8, 'steel', 'flat')                               # chassis
    box(x, x + Wd, b0, b1, 0.8, 3.2, 'car3', 'corr')                                  # the box
    box(x - 0.01, x + Wd + 0.01, b0, b1, 1.6, 1.9, 'teal', 'flat')
    box(x, x + Wd, c0, c1, 0.8, 2.4, 'navy', 'flat')                                  # cab
    box(x + 0.1, x + Wd - 0.1, c0 - 0.01, c1 + 0.01, 1.5, 2.2, 'glass', 'flat')
    box(x - 0.01, x + Wd + 0.01, c0 + 0.4, c1 - 0.4, 1.5, 2.2, 'glass', 'flat')
    for wz in (z + 1.0, z + 2.0, z + L - 1.0):
        wheel_z(x - 0.05, wz, 0.5); wheel_z(x + Wd - 0.25, wz, 0.5)


def tree(x, z, h=6.0, r=2.2):
    cyl(x, z, 0.22, 0, h - r * 0.9, 'bark', pat='plank_v')
    blob(x, h - r * 0.55, z, r, r * 0.8, r, 'leaf', 'leaf2')
    blob(x + r * 0.45, h - r * 0.9, z - r * 0.3, r * 0.6, r * 0.5, r * 0.6, 'leaf2', 'leaf')
    blob(x - r * 0.4, h - r * 0.8, z + r * 0.35, r * 0.65, r * 0.5, r * 0.65, 'leaf', 'leaf2')


def planter(xa, xb, za, zb, h=0.6, shrub=True, mat='stone'):
    box(xa, xb, za, zb, 0, h, mat); box(xa + 0.1, xb - 0.1, za + 0.1, zb - 0.1, h - 0.1, h, 'soil')
    if shrub:
        cx, cz = (xa + xb) / 2, (za + zb) / 2
        blob(cx, h + 0.35, cz, (xb - xa) / 2 - 0.05, 0.5, (zb - za) / 2 - 0.05, 'leaf', 'leaf2')


def lamp(x, z, dx=0, dz=0, h=4.6):
    """A street lamp: the post, an arm out along (dx, dz), the lantern under it."""
    cyl(x, z, 0.16, 0, 0.5, 'steel', pat='flat'); cyl(x, z, 0.08, 0.5, h, 'steel', pat='flat')
    ax, az = x + dx * 1.2, z + dz * 1.2
    box(min(x, ax) - 0.05, max(x, ax) + 0.05, min(z, az) - 0.05, max(z, az) + 0.05, h, h + 0.1, 'steel', 'flat')
    box(ax - 0.2, ax + 0.2, az - 0.2, az + 0.2, h - 0.3, h, 'lamp', 'flat')
    box(ax - 0.25, ax + 0.25, az - 0.25, az + 0.25, h, h + 0.1, 'steel', 'flat')


def bollard(x, z):
    cyl(x, z, 0.16, 0, 0.7, 'steel', pat='flat'); cyl(x, z, 0.2, 0.7, 0.8, 'steel', pat='flat')


def bench_z(x, z, L=2.0):
    box(x, x + 0.5, z, z + L, 0.4, 0.5, 'wood', 'plank_v'); box(x, x + 0.1, z, z + L, 0.5, 0.9, 'wood', 'plank_v')
    for bz in (z + 0.1, z + L - 0.2):
        box(x, x + 0.5, bz, bz + 0.1, 0, 0.4, 'steel', 'flat')


def stall(xa, za, w=3.0, d=2.2, c1='red', c2='white'):
    """A market stall: four posts, a table of goods, a striped awning."""
    xb, zb = xa + w, za + d
    for (px, pz) in ((xa, za), (xb - 0.1, za), (xa, zb - 0.1), (xb - 0.1, zb - 0.1)):
        box(px, px + 0.1, pz, pz + 0.1, 0, 2.5, 'wood2', 'flat')
    box(xa + 0.1, xb - 0.1, za + 0.3, zb - 0.3, 0.8, 0.9, 'wood', 'plank_v')            # the table
    box(xa + 0.1, xb - 0.1, za + 0.3, za + 0.4, 0, 0.8, 'wood2'); box(xa + 0.1, xb - 0.1, zb - 0.4, zb - 0.3, 0, 0.8, 'wood2')
    for i, gx in enumerate(np.arange(xa + 0.3, xb - 0.6, 0.6)):                       # crates of goods on it
        box(gx, gx + 0.4, za + 0.6, zb - 0.6, 0.9, 1.1, ('orange', 'green', 'red', 'gold')[i % 4], 'cobble')
    for i, sx in enumerate(np.arange(xa - 0.3, xb + 0.29, 0.3)):                      # the awning, sloped a step
        col = c1 if i % 2 == 0 else c2
        box(sx, sx + 0.3, za - 0.4, (za + zb) / 2, 2.4, 2.5, col, 'flat')
        box(sx, sx + 0.3, (za + zb) / 2, zb + 0.4, 2.5, 2.6, col, 'flat')
        box(sx, sx + 0.3, za - 0.4, za - 0.3, 2.2, 2.4, col, 'flat')


def dumpster(x, z):
    box(x, x + 1.8, z, z + 1.1, 0.1, 1.2, 'green', 'corr'); box(x - 0.05, x + 1.85, z - 0.05, z + 1.15, 1.2, 1.3, 'steel', 'flat')
    for (a, c) in ((x + 0.1, z), (x + 1.5, z), (x + 0.1, z + 0.9), (x + 1.5, z + 0.9)):
        box(a, a + 0.2, c, c + 0.2, 0, 0.1, 'tyre', 'flat')


def container(xa, za, col='rust', L=6.0):
    """A shipping container along z, both ends open: run through it, or shelter in it."""
    xb, zb = xa + 2.4, za + L
    box(xa, xb, za, zb, 0, 2.6, col, 'corr')
    box(xa + 0.1, xb - 0.1, za, zb, 0.1, 2.5, None)
    box(xa, xb, za, za + 0.1, 2.3, 2.6, 'steel', 'flat'); box(xa, xb, zb - 0.1, zb, 2.3, 2.6, 'steel', 'flat')
    for cx in (xa, xb - 0.1):
        box(cx, cx + 0.1, za, za + 0.1, 0, 2.6, 'steel', 'flat'); box(cx, cx + 0.1, zb - 0.1, zb, 0, 2.6, 'steel', 'flat')


def boat(cx, cz, L=5.0, Wd=1.8, y=-0.4, col='wood'):
    """A moored skiff in the canal: cover you can crouch behind, or stand in."""
    x0, x1, y0, y1, z0, z1 = idx(cx - Wd / 2, cx + Wd / 2, cz - L / 2, cz + L / 2, y, y + 0.7)
    xs = ((np.arange(x0, x1) + 0.5) * V - cx) / (Wd / 2)
    zs = ((np.arange(z0, z1) + 0.5) * V - cz) / (L / 2)
    d = np.abs(xs[:, None]) ** 2.0 + np.abs(zs[None, :]) ** 2.6
    hull = d <= 1.0
    inner = d <= 0.72
    sub = g[x0:x1, y0:y1, z0:z1]
    val = 1 + MID[col] * 3 + shades(x0, x1, y0, y1, z0, z1, 'plank_h')
    for k in range(y1 - y0):
        m = hull if k < 2 else (hull & ~inner)
        sub[:, k, :][m] = val[:, k, :][m]
    box(cx - Wd / 2 + 0.2, cx + Wd / 2 - 0.2, cz - 0.15, cz + 0.15, y + 0.4, y + 0.5, 'wood2', 'flat')   # the thwart


# =============================================================================================== THE SLAB + GROUND
g[:, 0:GROUND, :] = 1 + MID['slab'] * 3 + shades(0, NX, 0, GROUND, 0, NZ, None)
ground(0, W_M, 0, HZ, 'pave')
ground(0, W_M, 0, 14, 'plaza')                                              # the spawn plaza
ground(30, 42, 14, HZ, 'cobble')                                            # the market street
ground(29.7, 30, 14, HZ, 'kerb'); ground(42, 42.3, 14, HZ, 'kerb')
ground(17, 30, 28, 33, 'cobble'); ground(42, 55, 28, 33, 'cobble')          # the alleys
ground(8.5, 55, 50, HZ, 'cobble')                                           # the centre cross street
# THE ROAD (east lane): asphalt between kerbs, a dashed centre line, a zebra crossing at the alley and the centre
ground(58, 66, 14, HZ, 'asphalt')
box(57.7, 58, 14, HZ, 0, 0.1, 'kerb'); box(66, 66.3, 14, HZ, 0, 0.1, 'kerb')
for zz in np.arange(16, HZ - 2, 4.0):
    ground(61.9, 62.1, zz, zz + 2.0, 'paint', 'flat')
for zc in (28.5, 51.5):
    for xx in np.arange(58.3, 65.7, 1.0):
        ground(xx, xx + 0.5, zc, zc + 2.4, 'white', 'flat')
for (mx, mz) in ((60.2, 21.0), (63.8, 40.0)):                               # manhole covers
    cyl(mx, mz, 0.45, -0.1, 0, 'steel', pat='cobble')
# THE CANAL (west lane): cut 0.4 m into the slab, water in its bed, a dressed stone edge, steps down at the cross streets
box(2.5, 8.5, 14, HZ, -0.4, 0, None)
box(2.5, 8.5, 14, HZ, -0.5, -0.4, 'water', 'cobble')
box(8.5, 8.9, 14, HZ, -0.5, 0, 'quay'); box(2.1, 2.5, 14, HZ, -0.5, 0, 'quay')
box(2.5, 8.5, 14, 14.4, -0.5, 0, 'quay')
ground(8.9, 17, 14, HZ, 'quay')
ground(0.6, 2.1, 14, HZ, 'grass', 'cobble')
for zs_ in (30.0, 52.0):                                                    # two steps down into the canal
    box(7.7, 8.5, zs_, zs_ + 1.4, -0.4, -0.2, 'quay'); box(8.1, 8.5, zs_, zs_ + 1.4, -0.2, -0.1, 'quay')

# ====================================================================================================== SPAWN B
for xa, xb in ((5, 13), (19, 27), (45, 53), (59, 67)):                      # cover walls across the plaza's mouth
    box(xa, xb, 11.6, 12.1, 0, 1.2, 'stone'); box(xa - 0.05, xb + 0.05, 11.55, 12.15, 1.2, 1.3, 'trim', 'flat')
box(33.5, 38.5, 12.4, 13.0, 0, 1.2, 'stone'); box(33.45, 38.55, 12.35, 13.05, 1.2, 1.3, 'trim', 'flat')
box(27, 45, 0.6, 0.8, 1.6, 4.6, 'blue', 'flat')                             # the team's banner on the back wall
box(27, 45, 0.6, 0.8, 4.6, 4.8, 'gold', 'flat'); box(27, 45, 0.6, 0.8, 1.4, 1.6, 'gold', 'flat')
for bx in (8, 62):
    box(bx, bx + 3, 0.6, 0.8, 1.6, 4.0, 'blue', 'flat')
planter(14.5, 17.5, 4.0, 7.0, 0.7, shrub=False); tree(16.0, 5.5, 6.5, 2.4)
planter(54.5, 57.5, 4.0, 7.0, 0.7, shrub=False); tree(56.0, 5.5, 6.5, 2.4)
crate(3.0, 3.0); crate(3.0, 4.3, 1.0); crate(67.6, 3.2); barrel(66.8, 3.0); barrel(67.0, 5.0)
bench_z(22.0, 3.0); bench_z(49.5, 3.0)
lamp(24.0, 9.0, 0, 1); lamp(48.0, 9.0, 0, 1)

# ============================================================================ WEST BLOCK: THE INN (x 17..30, z 14..28)
IX0, IX1, IZ0, IZ1 = 17.0, 30.0, 14.0, 28.0
shell(IX0, IX1, IZ0, IZ1, 0, 3.4, 'stone')                                  # a stone ground floor
shell(IX0, IX1, IZ0, IZ1, 3.4, 6.8, 'plaster', 'flat')                      # plaster above
band(IX0, IX1, IZ0, IZ1, 0, 0.4, 'stone'); band(IX0, IX1, IZ0, IZ1, 3.3, 3.5, 'trim'); band(IX0, IX1, IZ0, IZ1, 6.6, 6.8, 'trim')
box(IX0 + T, IX1 - T, IZ0 + T, IZ1 - T, 3.1, 3.4, 'wood2', 'plank_v')         # the upper floor
box(IX0 + T, IX1 - T, IZ0 + T, IZ1 - T, -0.1, 0, 'wood', 'plank_v')           # boards downstairs
gable(IX0, IX1, IZ0, IZ1, 6.8, 2.6, 'terra', 'plaster')
door_x(IX0, 20.0, 21.4, out=-1)                                             # the quay door
door_x(IX1 - T, 17.0, 18.4, out=1)                                          # the market door
door_z(IZ1 - T, 22.0, 23.4, out=1)                                          # the alley door
for (za, zb) in ((21.0, 22.8), (24.4, 26.2)):                               # ground windows on the market
    win_x(IX1 - T, za, zb, 1.0, 2.3, out=1, shut='teal')
for (za, zb) in ((15.6, 17.4), (23.6, 25.4)):                               # ...and on the quay
    win_x(IX0, za, zb, 1.0, 2.3, out=-1, shut='teal')
for (za, zb) in ((15.4, 16.8), (24.6, 26.0)):                               # upstairs over the market
    win_x(IX1 - T, za, zb, 4.3, 5.6, out=1, shut='teal')
for (za, zb) in ((16.0, 17.4), (20.0, 21.4), (24.4, 25.8)):                 # upstairs over the quay
    win_x(IX0, za, zb, 4.3, 5.6, out=-1, shut='teal')
win_z(IZ1 - T, 19.0, 20.4, 4.3, 5.6, out=1, shut='teal'); win_z(IZ1 - T, 26.0, 27.4, 4.3, 5.6, out=1, shut='teal')
# the balcony over the market street: a door upstairs, a slab on brackets, a rail
door_x(IX1 - T, 19.8, 21.2, h=2.2, y=3.4, out=1)
box(IX1, IX1 + 1.5, 18.4, 23.0, 3.2, 3.4, 'stone', 'flat')
for bz in (18.6, 20.6, 22.6):
    box(IX1, IX1 + 1.2, bz, bz + 0.2, 2.9, 3.2, 'stone', 'flat'); box(IX1, IX1 + 0.6, bz, bz + 0.2, 2.6, 2.9, 'stone', 'flat')
rail_z(IX1 + 1.4, 18.4, 23.0, 3.4, 1.0); rail_x(IX1, IX1 + 1.5, 18.4, 3.4, 1.0); rail_x(IX1, IX1 + 1.5, 22.9, 3.4, 1.0)
# the stairs up, along the south wall, rising west; the well through the floor over their top half
stairs('x-', 29.2, IZ0 + T, IZ0 + T + 1.3, 34)
box(20.5, 26.0, IZ0 + T, IZ0 + T + 1.3, 3.0, 3.4, None)
rail_x(20.5, 26.0, IZ0 + T + 1.3, 3.4, 1.0, 'wood2')
# inside: the bar and its shelves, tables, upstairs beds and a wardrobe
box(19.0, 25.0, 25.2, 25.9, 0, 1.1, 'wood2'); box(18.8, 25.2, 25.1, 26.0, 1.1, 1.2, 'wood', 'plank_v')
box(19.0, 25.0, IZ1 - T - 0.4, IZ1 - T, 0, 2.2, 'wood2'); box(19.2, 21.6, IZ1 - T - 0.45, IZ1 - T - 0.4, 1.3, 2.0, 'glass', 'cobble')
for (tx, tz) in ((26.0, 21.6), (22.2, 18.6), (18.6, 22.6)):
    cyl(tx, tz, 0.55, 0.7, 0.8, 'wood', pat='flat'); cyl(tx, tz, 0.1, 0, 0.7, 'wood2', pat='flat')
    for (sx, sz) in ((tx + 0.8, tz), (tx - 0.8, tz)):
        box(sx - 0.2, sx + 0.2, sz - 0.2, sz + 0.2, 0, 0.45, 'wood2', 'flat')
for bz in (17.0, 22.4):
    box(26.6, 28.6, bz, bz + 1.0, 3.4, 3.8, 'wood2', 'flat'); box(26.7, 28.5, bz, bz + 1.0, 3.8, 3.9, 'white', 'flat')
    box(28.2, 28.6, bz + 0.1, bz + 0.9, 3.9, 4.0, 'plaster2', 'flat')
box(17.4, 18.0, 25.6, 27.4, 3.4, 5.4, 'wood2', 'plank_v')
box(19.5, 24.0, 18.0, 21.0, 3.4, 3.5, 'red', 'cobble')                       # a rug
box(IX1 + 0.1, IX1 + 0.2, 16.6, 18.8, 2.6, 3.1, 'navy', 'flat'); box(IX1 + 0.2, IX1 + 0.3, 16.9, 18.5, 2.75, 2.95, 'gold', 'flat')   # the inn's sign
box(27.4, 28.4, IZ1 - T - 0.2, IZ1 - T, 8.2, 9.0, None)                      # (keeps the attic's end sealed either way)

# ====================================================================== WEST BLOCK: THE WAREHOUSE (x 17..30, z 33..50)
WX0, WX1, WZ0, WZ1 = 17.0, 30.0, 33.0, 50.0
shell(WX0, WX1, WZ0, WZ1, 0, 1.0, 'brick2'); shell(WX0, WX1, WZ0, WZ1, 1.0, 6.0, 'corr')
band(WX0, WX1, WZ0, WZ1, 5.8, 6.0, 'steel')
gable(WX0, WX1, WZ0, WZ1, 6.0, 1.3, 'rust', 'corr', over=0.3)
box(WX0 + T, WX1 - T, WZ0 + T, WZ1 - T, -0.1, 0, 'concrete')
for xw, o in ((WX0, -1), (WX1 - T, 1)):                                      # the run-through doors, 4 m wide
    box(xw, xw + T, 39.0, 43.0, 0, 3.4, None)
    xo = (xw + T, xw + T + 0.1) if o > 0 else (xw - 0.1, xw)
    box(xo[0], xo[1], 38.8, 43.2, 3.4, 3.7, 'steel', 'flat')
    box(xo[0], xo[1], 43.0, 45.4, 0, 3.4, 'steel', 'corr')                   # the door itself, slid open along the wall
door_z(WZ0, 26.0, 27.4, out=-1, frame='steel')                               # the alley door
door_z(WZ1 - T, 19.0, 20.4, out=1, frame='steel')                            # the cross-street door, under the mezzanine
# the mezzanine along the north wall, its stairs rising east beside it, windows over the centre cross street
box(WX0 + T, WX1 - T, 46.5, WZ1 - T, 2.8, 3.0, 'steel', 'cobble')
for px in (20.0, 24.0, 28.0):
    box(px, px + 0.2, 46.5, 46.7, 0, 2.8, 'steel', 'flat')
stairs('x+', 18.0, 45.3, 46.5, 30, mat='steel')
rail_x(WX0 + T, 25.5, 46.5, 3.0, 1.0); rail_x(26.9, WX1 - T, 46.5, 3.0, 1.0)
for (xa, xb) in ((21.0, 23.0), (25.0, 27.0)):
    win_z(WZ1 - T, xa, xb, 4.0, 5.2, out=1, frame='steel')
for (xa, xb) in ((19.0, 21.0), (23.0, 25.0)):                                # high glazing on the alley side (light, not a lane)
    win_z(WZ0, xa, xb, 4.2, 5.4, out=-1, glass=True, frame='steel')
# cargo: stacked crates, a pallet rack, barrels, a forklift's worth of cover
crate(18.0, 34.0); crate(19.3, 34.0); crate(18.6, 34.1, 1.1, 1.2); crate(18.0, 35.3, 1.0)
crate(27.5, 35.5); crate(27.5, 36.8); crate(27.6, 36.0, 1.0, 1.2)
box(22.0, 22.2, 34.5, 38.0, 0, 3.0, 'steel', 'flat'); box(24.4, 24.6, 34.5, 38.0, 0, 3.0, 'steel', 'flat')    # the rack
for ry in (0.9, 1.9):
    box(22.0, 24.6, 34.5, 38.0, ry, ry + 0.1, 'wood', 'plank_v')
box(22.3, 23.3, 34.8, 35.8, 1.0, 1.8, 'wood', 'plank_v'); box(23.2, 24.2, 36.4, 37.4, 2.0, 2.8, 'block'); box(22.4, 24.2, 35.0, 37.5, 0, 0.7, 'sand')
barrel(28.6, 44.2); barrel(28.7, 45.1); barrel(27.9, 44.7); barrel(28.4, 44.6, 0.9, 'corr')
crate(21.5, 41.5); crate(22.8, 41.2, 1.0)
box(25.2, 26.4, 40.0, 42.2, 0.2, 1.1, 'gold', 'flat'); box(25.3, 26.3, 40.2, 41.2, 1.1, 2.1, 'steel', 'cobble')   # a forklift
box(25.4, 25.5, 42.2, 43.2, 0.1, 0.2, 'steel', 'flat'); box(26.1, 26.2, 42.2, 43.2, 0.1, 0.2, 'steel', 'flat')
box(25.3, 26.3, 42.2, 42.3, 0, 2.3, 'steel', 'flat')
box(22.0, 25.0, WZ1 + 0.1, WZ1 + 0.2, 2.6, 3.4, 'white', 'flat'); box(22.3, 24.7, WZ1 + 0.2, WZ1 + 0.3, 2.85, 3.15, 'navy', 'flat')    # a sign

# ============================================================================= EAST BLOCK: THE CAFE (x 42..55, z 14..28)
CX0, CX1, CZ0, CZ1 = 42.0, 55.0, 14.0, 28.0
shell(CX0, CX1, CZ0, CZ1, 0, 4.0, 'plaster2', 'flat')
band(CX0, CX1, CZ0, CZ1, 0, 0.5, 'teal'); band(CX0, CX1, CZ0, CZ1, 3.8, 4.0, 'trim')
box(CX0, CX1, CZ0, CZ1, 3.7, 4.0, 'concrete')                                # the flat roof
shell(CX0, CX1, CZ0, CZ1, 4.0, 5.0, 'plaster2', 'flat')                      # its parapet
band(CX0, CX1, CZ0, CZ1, 4.9, 5.0, 'trim')
box(CX0 + T, CX1 - T, CZ0 + T, CZ1 - T, -0.1, 0, 'white', 'tile')
door_x(CX0, 20.3, 21.9, out=-1)                                             # the front door on the market
for (za, zb) in ((15.6, 19.2), (23.0, 26.6)):                               # the glass front: open sills you can fire over
    win_x(CX0, za, zb, 0.9, 2.7, out=-1)
    box(CX0 + 0.1, CX0 + 0.2, za, zb, 2.2, 2.7, 'glass', 'flat')             # a fixed light above the opening
for i, sz in enumerate(np.arange(15.0, 27.0, 0.4)):                          # the awning over the pavement
    col = 'teal' if i % 2 == 0 else 'white'
    box(CX0 - 1.6, CX0 - 0.8, sz, sz + 0.4, 2.8, 2.9, col, 'flat'); box(CX0 - 0.8, CX0, sz, sz + 0.4, 2.9, 3.0, col, 'flat')
    box(CX0 - 1.7, CX0 - 1.6, sz, sz + 0.4, 2.6, 2.9, col, 'flat')
door_x(CX1 - T, 24.0, 25.4, out=1)                                           # the back door on the road
win_x(CX1 - T, 16.5, 18.5, 1.1, 2.3, out=1, shut='teal')
box(46.0, 47.0, 16.0, 26.0, 0, 1.1, 'wood2'); box(45.9, 47.1, 15.9, 26.1, 1.1, 1.2, 'stone', 'flat')   # the counter
box(47.0, 47.1, 16.0, 26.0, 0.1, 1.0, 'teal', 'flat')
box(54.2, 54.7, 15.0, 22.0, 0, 2.4, 'wood2'); box(54.1, 54.2, 15.3, 21.7, 1.2, 2.2, 'glass', 'cobble')    # shelves behind it
box(48.2, 49.2, 17.0, 18.6, 1.2, 1.9, 'steel', 'flat')                       # the espresso machine... on a back bench
box(48.0, 49.4, 16.8, 18.8, 0, 1.2, 'wood2')
for (tx, tz) in ((43.6, 17.4), (43.8, 24.8), (44.2, 21.0)):
    cyl(tx, tz, 0.45, 0.7, 0.8, 'white', pat='flat'); cyl(tx, tz, 0.08, 0, 0.7, 'steel', pat='flat')
for (tx, tz) in ((40.6, 17.2), (40.6, 24.6)):                                # tables out under the awning
    cyl(tx, tz, 0.45, 0.7, 0.8, 'white', pat='flat'); cyl(tx, tz, 0.08, 0, 0.7, 'steel', pat='flat')
    box(tx - 0.2, tx + 0.2, tz + 0.7, tz + 1.1, 0, 0.45, 'teal', 'flat'); box(tx - 0.2, tx + 0.2, tz - 1.1, tz - 0.7, 0, 0.45, 'teal', 'flat')
box(CX0 - 0.2, CX0 - 0.1, 19.6, 22.6, 3.1, 3.7, 'teal', 'flat'); box(CX0 - 0.3, CX0 - 0.2, 20.0, 22.2, 3.25, 3.55, 'white', 'flat')   # its sign
# the roof: reached by the stairs in the alley (rising west along the north wall), cover up there, notched parapets
stairs('x-', 54.0, CZ1, CZ1 + 1.2, 40, mat='concrete')
box(44.0, 54.0, CZ1 + 1.2, CZ1 + 1.3, 0, 0.1, 'kerb', 'flat')
box(42.8, 44.0, CZ1, CZ1 + 1.2, 3.7, 4.0, 'concrete')                        # the landing
box(42.8, 44.0, CZ1 - T, CZ1, 4.0, 5.0, None)                                # the gap in the parapet
rail_z(42.7, CZ1, CZ1 + 1.2, 4.0, 1.0); rail_x(42.8, 44.0, CZ1 + 1.1, 4.0, 1.0)
for (za, zb) in ((17.0, 18.2), (23.6, 24.8)):                                # notches over the market and the road
    box(CX0, CX0 + T, za, zb, 4.5, 5.0, None); box(CX1 - T, CX1, za, zb, 4.5, 5.0, None)
box(46.0, 48.0, 16.0, 17.6, 4.0, 5.2, 'metal', 'corr'); box(46.2, 47.8, 16.2, 17.4, 5.2, 5.3, 'steel', 'flat')    # an air unit
box(50.0, 51.6, 21.0, 22.6, 4.0, 5.1, 'metal', 'corr')
cyl(52.6, 16.4, 0.9, 4.4, 6.2, 'wood', pat='plank_v'); cyl(52.6, 16.4, 1.0, 6.2, 6.3, 'steel', pat='flat')            # a water tank on legs
for (lx, lz) in ((52.0, 15.8), (53.1, 15.8), (52.0, 16.9), (53.1, 16.9)):
    box(lx, lx + 0.1, lz, lz + 0.1, 4.0, 4.4, 'steel', 'flat')
box(47.0, 49.6, 23.2, 25.4, 4.0, 4.3, 'trim', 'flat'); box(47.2, 49.4, 23.4, 25.2, 4.3, 4.4, 'glass', 'flat')       # a skylight

# ====================================================================== EAST BLOCK: THE BUILD SITE (x 42..55, z 33..50)
BX0, BX1, BZ0, BZ1 = 42.0, 55.0, 33.0, 50.0
box(BX0, BX1, BZ0, BZ1, -0.1, 0, 'concrete')
cols_x = (42.0, 46.2, 50.3, 54.5)
cols_z = (33.0, 37.2, 41.3, 45.4, 49.5)
for cxx in cols_x:                                                           # the frame: columns to the roof slab
    for czz in cols_z:
        box(cxx, cxx + 0.5, czz, czz + 0.5, 0, 6.8, 'concrete', 'flat')
box(BX0, BX1, BZ0, BZ1, 3.1, 3.4, 'concrete')                                # the first floor slab...
box(BX0, 46.2, 41.8, BZ1, 3.1, 3.4, None)                                    # ...not yet poured over the NW bay
box(BX0, BX1, 41.3, BZ1, 6.5, 6.8, 'concrete')                               # the roof slab over the north half only
for czz in cols_z:
    box(BX0, BX1, czz + 0.1, czz + 0.4, 6.4, 6.8, 'concrete', 'flat')         # beams
for cxx in cols_x:
    box(cxx + 0.1, cxx + 0.4, BZ0, BZ1, 6.4, 6.8, 'concrete', 'flat')
# block walls going up: waist-high round the ground floor with gaps, chest-high bits upstairs
for (a, b) in ((42.5, 46.2), (50.8, 54.5)):
    box(a, b, BZ0, BZ0 + 0.2, 0, 1.2, 'block'); box(a, b, BZ1 - 0.2, BZ1, 0, 1.2, 'block')
for (a, b, hh) in ((33.5, 37.2, 1.2), (41.8, 45.4, 2.0), (45.9, 49.5, 1.2)):
    box(BX0, BX0 + 0.2, a, b, 0, hh, 'block')
for (a, b, hh) in ((37.7, 41.3, 1.6), (45.9, 49.5, 1.2)):
    box(BX1 - 0.2, BX1, a, b, 0, hh, 'block')
box(BX0, BX0 + 0.2, 33.5, 37.2, 3.4, 4.6, 'block'); box(BX0, BX0 + 0.2, 37.7, 41.3, 3.4, 4.2, 'block')
box(46.7, 50.3, BZ1 - 0.2, BZ1, 3.4, 4.6, 'block'); box(50.8, 54.5, BZ1 - 0.2, BZ1, 3.4, 4.4, 'block')
box(46.7, 50.3, BZ0, BZ0 + 0.2, 3.4, 4.4, 'block')
box(46.2, 46.4, 37.7, 41.3, 0, 2.6, 'block'); box(46.7, 50.3, 41.3, 41.5, 0, 2.0, 'block')       # partitions inside
# the stairs to the first floor (rising north along the east side) and the orange rails round every open edge
stairs('z+', 33.6, 53.2, 54.5, 34, mat='concrete')
box(53.2, 54.5, 36.0, 42.1, 3.1, 3.4, None)
rail_z(53.1, 36.0, 42.1, 3.4, 1.0, 'orange'); rail_z(BX1 - 0.1, 37.7, 49.5, 3.4, 1.0, 'orange')
rail_x(46.7, 53.2, BZ0, 3.4, 1.0, 'orange'); rail_x(50.8, 54.5, BZ0, 3.4, 1.0, 'orange')
rail_x(BX0 + 0.5, 46.2, 41.7, 3.4, 1.0, 'orange'); rail_z(46.2, 41.8, 49.5, 3.4, 1.0, 'orange')
# scaffolding on the market face: poles, two decks of planks, a diagonal
for sz in (33.2, 36.4, 39.6, 42.8, 46.0, 49.2):
    box(40.4, 40.5, sz, sz + 0.1, 0, 5.6, 'steel', 'flat'); box(41.7, 41.8, sz, sz + 0.1, 0, 5.6, 'steel', 'flat')
    for dy in (2.2, 4.4):
        box(40.4, 41.8, sz, sz + 0.1, dy - 0.1, dy, 'steel', 'flat')
for dy in (2.2, 4.4):
    box(40.5, 41.7, 33.2, 49.3, dy, dy + 0.1, 'wood', 'plank_v')
    box(40.4, 40.5, 33.2, 49.3, dy + 0.9, dy + 1.0, 'steel', 'flat')
box(40.4, 40.5, 33.2, 49.3, 5.5, 5.6, 'steel', 'flat')
for i in range(22):                                                          # a net down one bay
    box(40.35, 40.4, 42.9, 46.0, 2.3 + i * 0.1, 2.4 + i * 0.1, 'orange' if i % 2 == 0 else 'green', 'cobble')
# the site's clutter: a sand heap, stacked blocks on pallets, a mixer, rebar, a skip, cones
for k in range(8):
    cyl(48.6, 36.0, 1.9 - k * 0.22, k * 0.1, (k + 1) * 0.1, 'sand', pat='cobble')
for (px, pz, n) in ((43.2, 38.6, 3), (51.4, 44.0, 4), (47.4, 46.6, 2)):
    box(px, px + 1.2, pz, pz + 1.0, 0, 0.1, 'wood2', 'flat')
    box(px + 0.05, px + 1.15, pz + 0.05, pz + 0.95, 0.1, 0.1 + n * 0.4, 'block')
cyl(51.6, 35.0, 0.5, 0.5, 1.4, 'orange', pat='flat'); box(51.3, 51.9, 34.4, 35.6, 0, 0.5, 'steel', 'flat')            # the mixer
box(43.0, 43.6, 46.2, 49.2, 0.1, 0.3, 'rust', 'corr'); box(42.9, 43.7, 46.8, 47.0, 0, 0.1, 'wood2', 'flat'); box(42.9, 43.7, 48.4, 48.6, 0, 0.1, 'wood2', 'flat')
dumpster(48.0, 30.6)
for (cx_, cz_) in ((41.2, 32.4), (41.0, 50.6), (55.6, 41.5)):
    cyl(cx_, cz_, 0.2, 0, 0.1, 'orange', pat='flat'); cyl(cx_, cz_, 0.12, 0.1, 0.4, 'orange', pat='flat'); cyl(cx_, cz_, 0.07, 0.4, 0.6, 'white', pat='flat')
crate(48.5, 44.0, 1.0, 3.4); box(44.0, 45.6, 35.0, 35.8, 3.4, 4.3, 'block'); sandbags(50.6, 53.0, 46.0, 46.6, 1.0)
box(47.0, 47.6, 34.0, 36.4, 3.4, 4.4, 'wood', 'plank_v')                      # a stack of boards upstairs

# ============================================================================================ THE WEST LANE: THE QUAY
for bz in np.arange(16.0, HZ, 4.0):
    bollard(9.3, bz)
boat(5.6, 21.0, 5.2, 1.9); boat(4.4, 38.5, 4.6, 1.7, col='wood2'); boat(6.6, 47.0, 4.0, 1.6)
container(11.5, 34.5, 'rust'); container(13.2, 43.0, 'corr', 5.0)
crate(10.2, 17.0); crate(10.2, 18.3, 1.0); crate(15.2, 22.6); crate(15.4, 23.9, 1.0); crate(15.25, 23.0, 1.0, 1.2)
barrel(10.4, 25.6); barrel(11.2, 25.9); barrel(10.8, 26.6)
sandbags(11.0, 14.0, 29.8, 30.5, 1.0)
box(15.4, 16.8, 30.0, 31.2, 0, 0.1, 'wood2', 'flat'); box(15.5, 16.7, 30.1, 31.1, 0.1, 0.9, 'sand')    # sacks on a pallet
lamp(16.2, 26.6, -1, 0); lamp(16.2, 48.6, -1, 0)
planter(12.0, 15.0, 14.6, 16.0, 0.6)
tree(1.4, 24.0, 5.5, 1.6); tree(1.4, 44.0, 6.0, 1.7)
bench_z(16.3, 35.0)
box(9.8, 10.0, 49.0, 49.2, 0, 2.6, 'steel', 'flat'); box(9.5, 10.5, 49.05, 49.15, 2.0, 2.6, 'navy', 'flat')       # a harbour sign
box(10.0, 11.6, 51.5, 53.0, 0, 1.0, 'wood', 'plank_v'); box(11.8, 13.0, 52.0, 53.2, 0, 0.6, 'wood2')              # cargo at the centre mouth

# ================================================================================== THE MIDDLE LANE: THE MARKET STREET
stall(30.4, 22.0, 3.2, 2.2, 'red', 'white')
stall(38.4, 31.4, 3.2, 2.2, 'blue', 'white')
stall(30.4, 40.5, 3.2, 2.2, 'gold', 'white')
crate(37.0, 16.0); crate(38.3, 16.2, 1.0); crate(33.0, 27.0); crate(34.3, 27.2, 1.0); crate(33.4, 27.3, 1.0, 1.2)
barrel(30.9, 35.0); barrel(31.7, 35.4)
box(35.0, 37.4, 36.6, 37.8, 0.5, 1.3, 'wood', 'plank_v')                      # a handcart: bed, wheels, shafts
wheel_z(34.8, 37.2, 0.5, 0.2); wheel_z(37.4, 37.2, 0.5, 0.2)
box(35.2, 35.3, 37.8, 39.2, 0.9, 1.0, 'wood2', 'flat'); box(37.1, 37.2, 37.8, 39.2, 0.9, 1.0, 'wood2', 'flat')
sandbags(36.6, 39.4, 44.0, 44.7, 1.0); sandbags(32.2, 34.8, 19.0, 19.7, 1.0)
planter(34.6, 37.4, 46.6, 47.8, 0.7)
lamp(30.3, 29.0, 1, 0); lamp(41.7, 38.0, -1, 0); lamp(30.3, 47.6, 1, 0)
bench_z(41.3, 42.0)
for bz in np.arange(15.0, 49.0, 6.8):                                        # bunting across the street
    for i, bx in enumerate(np.arange(30.0, 42.0, 0.4)):
        sag = 0.5 * math.sin(math.pi * (bx - 30.0) / 12.0)
        box(bx, bx + 0.2, bz, bz + 0.1, 5.6 - sag, 5.8 - sag, ('red', 'gold', 'blue', 'white')[i % 4], 'flat')

# ========================================================================================= THE EAST LANE: THE ROAD
car(58.3, 17.0, 'car2', 1); car(63.9, 24.0, 'car3', -1); car(58.3, 35.2, 'car1', 1); car(63.9, 45.0, 'car4', -1)
truck(63.4, 33.0, -1)
barrier_x(59.0, 62.0, 22.2); barrier_x(62.4, 65.4, 30.6); barrier_x(59.2, 62.2, 42.6); barrier_z(61.7, 46.5, 49.5)
# the bus shelter on the far pavement: posts, a roof, a glass back, a bench, the stop's sign
box(66.6, 68.6, 19.0, 23.0, 2.5, 2.6, 'steel', 'flat')
for sz in (19.0, 22.9):
    box(66.6, 66.7, sz, sz + 0.1, 0, 2.5, 'steel', 'flat'); box(68.5, 68.6, sz, sz + 0.1, 0, 2.5, 'steel', 'flat')
box(68.5, 68.6, 19.1, 22.9, 0.3, 2.3, 'glass', 'flat'); bench_z(67.9, 19.8, 2.4)
cyl(66.9, 24.0, 0.06, 0, 2.6, 'steel', pat='flat'); box(66.7, 67.1, 23.95, 24.05, 2.2, 2.7, 'blue', 'flat')
lamp(57.2, 20.0, 1, 0); lamp(66.9, 38.0, -1, 0); lamp(57.2, 47.0, 1, 0)
dumpster(55.4, 30.0); crate(56.0, 44.0, 1.0); barrel(56.4, 22.6)
box(66.8, 67.6, 41.0, 41.8, 0, 1.9, 'red', 'flat'); box(66.75, 66.8, 41.1, 41.7, 1.0, 1.7, 'glass', 'flat')            # a vending machine
planter(67.0, 68.6, 28.0, 31.0, 0.6); planter(67.0, 68.6, 47.0, 50.0, 0.6)
tree(70.4, 16.0, 6.5, 1.5); tree(70.4, 36.0, 6.0, 1.4)

# ============================================================================== THE ROOMS' LIGHTS (the engine's lamps)
# World::dressLevel hangs one of ITS lamps (they light the room) at every line of <level>.bulbs -- x, y, z in metres,
# y above the ground; each is hung on the ceiling over it. Drawn here for the B half; the A half's are the mirror.
BULBS = []
for (lx, lz) in ((23.5, 19.5), (26.5, 24.0), (20.0, 23.0)):                  # the inn, downstairs
    BULBS.append((lx, 2.8, lz))
for lz in (18.0, 24.0):                                                      # ...and upstairs, under the ridge
    BULBS.append((23.5, 8.6, lz))
for (lx, lz) in ((44.6, 18.0), (44.6, 24.5), (50.5, 20.5), (50.5, 25.5)):    # the cafe
    BULBS.append((lx, 3.4, lz))
for (lx, lz) in ((23.5, 36.5), (23.5, 42.5)):                                # the warehouse, under its ridge
    BULBS.append((lx, 6.8, lz))
for lx in (21.0, 26.5):                                                      # ...and under its mezzanine
    BULBS.append((lx, 2.5, 48.2))
for (lx, lz) in ((48.4, 39.0), (52.0, 47.2), (48.4, 47.2)):                  # the build site's work lights
    BULBS.append((lx, 2.8, lz))
BULBS.append((48.4, 6.2, 45.5)); BULBS.append((52.0, 6.2, 43.5))
with open(os.path.splitext(OUT)[0] + '.bulbs', 'w', newline='\n') as f:
    f.write("# fps.bat's lamps: map x y z (metres from the map's corner, y above its ground) -- tools/fps_map2.py\n")
    for (lx, ly, lz) in BULBS:
        f.write('%s %.2f %.2f %.2f\n' % (NAME, lx, ly, lz))
        f.write('%s %.2f %.2f %.2f\n' % (NAME, lx, ly, L_M - lz))
print('wrote %d lamps' % (2 * len(BULBS)))

# ================================================================================================= THE MIRROR (z)
hz = NZ // 2
g[:, :, hz:] = g[:, :, hz - 1::-1]
half = g[:, :, hz:]                                                          # spawn A's colours: blue -> red
for k in range(3):
    half[half == 1 + MID['blue'] * 3 + k] = 1 + MID['red'] * 3 + k

# ========================================================================== THE CENTRE: THE CLOCK TOWER (36, 54)
TX, TZ = 36.0, 54.0
for k, r in enumerate((3.4, 3.0, 2.6)):                                      # three round steps
    cyl(TX, TZ, r, k * 0.2, (k + 1) * 0.2, 'stone', pat='cobble')
box(TX - 1.5, TX + 1.5, TZ - 1.5, TZ + 1.5, 0.6, 3.2, 'stone')               # the base
band(TX - 1.5, TX + 1.5, TZ - 1.5, TZ + 1.5, 0.6, 0.9, 'stone'); band(TX - 1.5, TX + 1.5, TZ - 1.5, TZ + 1.5, 3.0, 3.2, 'trim')
box(TX - 1.2, TX + 1.2, TZ - 1.2, TZ + 1.2, 3.2, 9.6, 'plaster', 'flat')     # the shaft
for cxx, czz in ((TX - 1.2, TZ - 1.2), (TX + 0.9, TZ - 1.2), (TX - 1.2, TZ + 0.9), (TX + 0.9, TZ + 0.9)):
    box(cxx, cxx + 0.3, czz, czz + 0.3, 3.2, 9.6, 'stone')                    # quoins
band(TX - 1.2, TX + 1.2, TZ - 1.2, TZ + 1.2, 9.4, 9.8, 'trim', out=0.2)
box(TX - 1.3, TX + 1.3, TZ - 1.3, TZ + 1.3, 9.8, 11.4, 'plaster', 'flat')    # the clock stage
for (dx, dz) in ((1, 0), (-1, 0), (0, 1), (0, -1)):                          # a dial on every face
    for yy in np.arange(9.9, 11.3, 0.1):
        for uu in np.arange(-0.7, 0.7, 0.1):
            rr = math.hypot(uu + 0.05, yy + 0.05 - 10.6)
            if rr > 0.68:
                continue
            m = 'navy' if rr > 0.55 else 'white'
            if (abs(uu + 0.05) < 0.06 and 10.6 <= yy < 11.05) or (abs(yy + 0.05 - 10.6) < 0.06 and 0 <= uu < 0.35):
                m = 'navy'                                                    # the hands: ten past twelve... three o'clock
            if dx:
                xo = TX + dx * 1.3 if dx > 0 else TX - 1.4
                box(xo, xo + 0.1, TZ + uu, TZ + uu + 0.1, yy, yy + 0.1, m, 'flat')
            else:
                zo = TZ + dz * 1.3 if dz > 0 else TZ - 1.4
                box(TX + uu, TX + uu + 0.1, zo, zo + 0.1, yy, yy + 0.1, m, 'flat')
band(TX - 1.3, TX + 1.3, TZ - 1.3, TZ + 1.3, 11.3, 11.5, 'trim', out=0.2)
for k in range(20):                                                          # the spire
    ins = 1.5 * k / 20.0
    box(TX - 1.5 + ins, TX + 1.5 - ins, TZ - 1.5 + ins, TZ + 1.5 - ins, 11.5 + k * 0.1, 11.6 + k * 0.1, 'terra')
box(TX - 0.05, TX + 0.05, TZ - 0.05, TZ + 0.05, 13.5, 14.0, 'gold', 'flat')
for (dx, dz) in ((1, 0), (-1, 0)):                                           # an arch niche east and west, a bench in each
    xo = TX + 1.2 if dx > 0 else TX - 1.5
    box(xo, xo + 0.3, TZ - 0.6, TZ + 0.6, 0.9, 2.6, 'navy', 'flat')
# the centre's cover: low planters and sandbags on the diagonals, so no lane sees end to end through the middle
planter(31.0, 33.0, 50.0, 51.2, 0.8); planter(39.0, 41.0, 56.8, 58.0, 0.8)
planter(39.0, 41.0, 50.0, 51.2, 0.8); planter(31.0, 33.0, 56.8, 58.0, 0.8)

# ============================================================================================== THE PERIMETER WALL
PW = 6.0
for (a, b, c, d) in ((0, W_M, 0, 0.6), (0, W_M, L_M - 0.6, L_M), (0, 0.6, 0, L_M), (W_M - 0.6, W_M, 0, L_M)):
    box(a, b, c, d, 0, PW, 'brick'); box(a, b, c, d, 0, 0.6, 'stone'); box(a, b, c, d, PW, PW + 0.2, 'trim', 'flat')
for pz in np.arange(6.0, L_M - 3, 6.0):                                      # piers along the long walls
    box(0.6, 0.8, pz - 0.4, pz + 0.4, 0, PW, 'brick2'); box(W_M - 0.8, W_M - 0.6, pz - 0.4, pz + 0.4, 0, PW, 'brick2')
for px in np.arange(6.0, W_M - 3, 6.0):
    if 26 < px < 46:
        continue                                                             # (the banners hang there)
    box(px - 0.4, px + 0.4, 0.6, 0.8, 0, PW, 'brick2'); box(px - 0.4, px + 0.4, L_M - 0.8, L_M - 0.6, 0, PW, 'brick2')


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
print('wrote %s -- %d x %d x %d voxels (%.0f x %.0f x %.0f m), %d pieces, %.1f MB, %d solid, %d colours used'
      % (OUT, VX, VY, VZ, VX * V, VY * V, VZ * V, len(pieces), os.path.getsize(OUT) / 1e6, int((g > 0).sum()),
         len(np.unique(g)) - 1))

with open(MAPSFILE, 'w', newline='\n') as f:
    f.write('# fps.bat\'s map, in grid VOXELS: name x0 z0 x1 z1 -- written by tools/fps_map2.py (do not hand-edit)\n')
    f.write('%s 0 0 %d %d\n' % (NAME, NX, NZ))
print('wrote', MAPSFILE)

# the plan from above, for a look without the engine (north = spawn A at the top)
first = np.argmax(g[:, ::-1, :] > 0, axis=1)
flat = np.take_along_axis(g[:, ::-1, :], first[:, None, :], 1)[:, 0, :]
hgt = (NY - 1 - first).astype(np.float32)
img = np.zeros(flat.shape + (3,), dtype=np.float32)
hit = flat > 0
img[hit] = np.array(PAL, dtype=np.float32)[flat[hit] - 1]
img *= (0.75 + 0.35 * np.clip((hgt - GROUND) / 70.0, 0, 1))[:, :, None]      # higher = lighter
plan = np.transpose(np.clip(img, 0, 255).astype(np.uint8), (1, 0, 2))[::-1]
Image.fromarray(plan).save(os.path.splitext(OUT)[0] + '_preview.png')
print('preview', os.path.splitext(OUT)[0] + '_preview.png')
