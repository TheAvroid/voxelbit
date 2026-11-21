"""fps_map3.py -- FPS.BAT'S MAP, THE THIRD: "HALVARD CHEMICAL WORKS" -- an original industrial 3-lane shooter map built
voxel by voxel at the engine's 10 cm grid (user 2026-11-09: "build me an original one" -- after asking for a real game's
industrial level, which was declined; this is OUR design: our name, layout, buildings and props).

    py -3 tools/fps_map3.py      -> game/assets/level/fps3.vox + fps3.maps + fps3.bulbs + fps3_preview.png

THE PLAN (metres; x across 0..80, z spawn to spawn 0..112; the LAYOUT mirrored about z = 56 for balance, the dressing
varied per side after the mirror):

    z 0..14   spawn B: the staff car park + the gatehouse        z 98..112 spawn A: the same, turned round
    WEST LANE    x  2..20   the RESERVOIR: a channel cut 1.2 m into the ground (a trench you can drop into), the
                            retaining wall, a big pipe run along the walkway, the pump house, a sluice bridge
    MIDDLE LANE  x 32..48   the PIPE RACK: steel portal frames carrying a bundle of pipes, a catwalk on top reached by
                            switchback stairs, reactor skids, IBC totes, drums; the DISTILLATION COLUMN at the centre
    EAST LANE    x 58..78   the TANK FARM: two storage tanks in concrete bunds (walls you fight over), a road with a
                            tanker on it
    between the lanes (x 20..32 / x 48..58), cut by alleys and the centre cross street (z 50..62):
        the LAB + OFFICES   two storeys: lab benches and fume hoods below, desks above, stairs inside
        the CONTROL ROOM    panels and screens behind a long window on the pipe rack, a switch room, the chimney
        the PROCESS HALL    a clad steel shed: mixers, a conveyor, a mezzanine
        the DRUM STORE      an open canopy of racks and drum stacks

The engine loads it as THE LEVEL (World::kLevelVox <- V2_LEVEL_VOX=game/assets/level/fps3.vox, fps.bat), the
arcade's rules: assault rifle in the hand, the pistol one scroll up. ENGINE TRAPS this file obeys (found on fps2,
2026-11-09): a level colour with g > r+24 and g > b+24 becomes the wood's GRASS (tone() keeps greens off it); daylight
exposure ~2x (tone()'s curve); ~107 level colours (35 materials x 3 shades); rooms need the ENGINE's lamps (.bulbs).
"""
import math
import os
import struct

import numpy as np
from PIL import Image

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
NAME = 'fps3'
OUT = os.path.join(ROOT, 'game', 'assets', 'level', NAME + '.vox')
MAPSFILE = os.path.join(ROOT, 'game', 'assets', 'level', NAME + '.maps')
V = 0.1
W_M, L_M = 80.0, 112.0
GROUND = 16                              # the slab is 1.6 m: the reservoir is cut 1.2 m into it
NX, NZ = int(round(W_M / V)), int(round(L_M / V))
NY = GROUND + 206                        # 20.6 m over the ground: the chimneys' tops
HZ = L_M / 2
MAX_AXIS = 256
T = 0.3

BASE = {
    'slab': (104, 104, 102), 'concrete': (150, 150, 144), 'conc2': (128, 126, 118), 'asphalt': (60, 62, 66),
    'paint': (226, 196, 60), 'white': (214, 214, 208), 'red': (186, 48, 40), 'blue': (48, 88, 176), 'navy': (40, 54, 84),
    'green': (70, 116, 76), 'orange': (226, 120, 36), 'brick': (140, 70, 52), 'brick2': (110, 58, 46),
    'plaster': (192, 186, 170), 'roof': (70, 72, 78), 'trim': (200, 200, 194), 'corr': (126, 140, 150),
    'cream': (196, 186, 156), 'steel': (66, 70, 76), 'metal': (128, 134, 140), 'silver': (186, 190, 192),
    'rust': (140, 80, 48), 'glass': (58, 78, 94), 'water': (44, 92, 104), 'wood': (146, 104, 62),
    'tyre': (28, 28, 30), 'grass': (96, 120, 62), 'leaf': (88, 120, 56), 'lamp': (255, 246, 214),
    'tile': (178, 182, 176), 'carpet': (82, 88, 100), 'screen': (40, 96, 120), 'tankw': (204, 204, 196),
}
NAMES = list(BASE)
SHADE = (0.9, 1.0, 1.1)


def tone(n, k):
    """A palette entry as the ENGINE wants it (see the docstring): the bulb glass exact, a curve against the
    exposure, greens kept off the grass rule."""
    if n == 'lamp':
        return BASE[n]
    c = [229.5 * (min(255.0, v * k) / 255.0) ** 1.35 for v in BASE[n]]
    c = [int(round(v)) for v in c]
    if c[1] > c[0] + 20 and c[1] > c[2] + 20:
        c[0] = c[1] - 20
    return tuple(c)


PAL = [tone(n, k) for n in NAMES for k in SHADE]
assert len(PAL) <= 255, len(PAL)
MID = {n: i for i, n in enumerate(NAMES)}
DEFPAT = {'brick': 'brick', 'brick2': 'brick', 'concrete': 'panel', 'conc2': 'stain', 'wood': 'plank_h',
          'corr': 'corr', 'cream': 'corr', 'rust': 'corr', 'tile': 'tile', 'asphalt': 'stain', 'slab': 'stain',
          'grass': 'cobble', 'leaf': 'cobble', 'silver': 'band', 'tankw': 'band', 'carpet': 'cobble'}

g = np.zeros((NX, NY, NZ), dtype=np.uint8)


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
    u = xs if (x1 - x0) >= (z1 - z0) else zs
    if pat == 'brick':                               # 80 x 30 cm, half-lapped
        c = ys // 3
        s = hsh((u + (c % 2) * 4) // 8, c, 7) % 3
    elif pat == 'panel':                             # cast concrete: 2.4 m panels, a dark joint
        s = np.where((u % 24 == 0) | (ys % 30 == 0), 0, 1 + hsh(u // 24, ys // 30, 3) % 2)
    elif pat == 'stain':                             # weathered ground: big soft patches + fine grain
        s = (hsh(xs // 9, zs // 9, 11) % 3 + hsh(xs, ys, zs) % 2) % 3
    elif pat == 'plank_h':
        s = hsh(ys // 2, u // 24, 3) % 3
    elif pat == 'plank_v':
        s = hsh(u // 2, 0, 5) % 3
    elif pat == 'corr':                              # cladding: a ridge every other voxel
        s = (u % 2) * 2
    elif pat == 'tile':                              # 60 cm floor tiles
        s = np.where((xs % 6 == 0) | (zs % 6 == 0), 0, 1 + hsh(xs // 6, zs // 6, 17) % 2)
    elif pat == 'cobble':
        s = hsh(xs // 2, zs // 2, 19) % 3
    elif pat == 'band':                              # insulated cladding: a seam every metre up
        s = np.where(ys % 10 == 0, 0, 1 + hsh(u // 8, ys // 10, 29) % 2)
    elif pat == 'grate':                             # grating: dark every other voxel
        s = ((xs + zs) % 2) * 2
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
    x0, x1, y0, y1, z0, z1 = idx(xa, xb, za, zb, ya, yb)
    if x1 <= x0 or z1 <= z0 or y1 <= y0:
        return
    if mat is None:
        g[x0:x1, y0:y1, z0:z1] = 0
        return
    g[x0:x1, y0:y1, z0:z1] = 1 + MID[mat] * 3 + shades(x0, x1, y0, y1, z0, z1, pat or DEFPAT.get(mat))


def ground(xa, xb, za, zb, mat, pat=None):
    box(xa, xb, za, zb, -0.1, 0, mat, pat)


def net(xa, xb, za, zb, ya, yb, mat='metal', step=3):
    """A see-through mesh (chain-link fence, a cage): only the voxels on a grid every `step`."""
    x0, x1, y0, y1, z0, z1 = idx(xa, xb, za, zb, ya, yb)
    if x1 <= x0 or z1 <= z0 or y1 <= y0:
        return
    xs = np.arange(x0, x1)[:, None, None]
    ys = np.arange(y0, y1)[None, :, None]
    zs = np.arange(z0, z1)[None, None, :]
    u = xs if (x1 - x0) >= (z1 - z0) else zs
    m = np.broadcast_to(((u + ys) % step == 0) | ((u - ys) % step == 0), (x1 - x0, y1 - y0, z1 - z0))
    sub = g[x0:x1, y0:y1, z0:z1]
    sub[m] = 1 + MID[mat] * 3 + 1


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


def pipe_z(cx, cy, za, zb, r, mat, flange=6.0):
    """A pipe lying along z: its axis at x = cx, cy metres up; flanges every `flange` metres."""
    x0, x1, y0, y1, z0, z1 = idx(cx - r - 0.2, cx + r + 0.2, za, zb, cy - r - 0.2, cy + r + 0.2)
    if x1 <= x0 or z1 <= z0 or y1 <= y0:
        return
    xs = (np.arange(x0, x1) + 0.5) * V - cx
    ys = (np.arange(y0, y1) - GROUND + 0.5) * V - cy
    d = np.hypot(xs[:, None], ys[None, :])
    body = np.broadcast_to((d <= r)[:, :, None], (x1 - x0, y1 - y0, z1 - z0)).copy()
    if flange:
        zz = (np.arange(z0, z1) + 0.5) * V
        fl = (np.mod(zz - za, flange) < 0.2)[None, None, :]
        body |= (d <= r + 0.1)[:, :, None] & fl
    sub = g[x0:x1, y0:y1, z0:z1]
    sub[body] = (1 + MID[mat] * 3 + shades(x0, x1, y0, y1, z0, z1, 'band' if mat in ('silver', 'tankw') else 'flat'))[body]


def pipe_x(cz, cy, xa, xb, r, mat, flange=6.0):
    """A pipe lying along x."""
    x0, x1, y0, y1, z0, z1 = idx(xa, xb, cz - r - 0.2, cz + r + 0.2, cy - r - 0.2, cy + r + 0.2)
    if x1 <= x0 or z1 <= z0 or y1 <= y0:
        return
    zs = (np.arange(z0, z1) + 0.5) * V - cz
    ys = (np.arange(y0, y1) - GROUND + 0.5) * V - cy
    d = np.hypot(ys[:, None], zs[None, :])
    body = np.broadcast_to((d <= r)[None, :, :], (x1 - x0, y1 - y0, z1 - z0)).copy()
    if flange:
        xx = (np.arange(x0, x1) + 0.5) * V
        fl = (np.mod(xx - xa, flange) < 0.2)[:, None, None]
        body |= (d <= r + 0.1)[None, :, :] & fl
    sub = g[x0:x1, y0:y1, z0:z1]
    sub[body] = (1 + MID[mat] * 3 + shades(x0, x1, y0, y1, z0, z1, 'band' if mat in ('silver', 'tankw') else 'flat'))[body]


def wheel_z(x, z, r=0.35, w=0.3, y0=0.0, mat='tyre'):
    """A disc in the y-z plane (a car's wheel; a valve wheel), its centre r above y0."""
    x0, x1, ya, yb, z0, z1 = idx(x, x + w, z - r, z + r, y0, y0 + 2 * r)
    ys = (np.arange(ya, yb) - GROUND + 0.5) * V - (y0 + r)
    zs = (np.arange(z0, z1) + 0.5) * V - z
    d = np.hypot(ys[:, None], zs[None, :])
    sub = g[x0:x1, ya:yb, z0:z1]
    sub[np.broadcast_to((d <= r)[None, :, :], sub.shape)] = 1 + MID[mat] * 3 + 1
    if mat == 'tyre':
        sub[np.broadcast_to((d <= r * 0.4)[None, :, :], sub.shape)] = 1 + MID['metal'] * 3 + 2


# ----------------------------------------------------------------------------------------------------- THE PARTS
def shell(xa, xb, za, zb, ya, yb, mat, pat=None):
    box(xa, xb, za, za + T, ya, yb, mat, pat); box(xa, xb, zb - T, zb, ya, yb, mat, pat)
    box(xa, xa + T, za, zb, ya, yb, mat, pat); box(xb - T, xb, za, zb, ya, yb, mat, pat)


def band(xa, xb, za, zb, ya, yb, mat, out=0.1):
    box(xa - out, xb + out, za - out, za, ya, yb, mat, 'flat'); box(xa - out, xb + out, zb, zb + out, ya, yb, mat, 'flat')
    box(xa - out, xa, za, zb, ya, yb, mat, 'flat'); box(xb, xb + out, za, zb, ya, yb, mat, 'flat')


def door_x(xw, za, zb, h=2.3, y=0.0, frame='steel'):
    box(xw, xw + T, za, zb, y, y + h, None)
    box(xw - 0.1, xw + T + 0.1, za - 0.1, zb + 0.1, y + h, y + h + 0.15, frame, 'flat')


def door_z(zw, xa, xb, h=2.3, y=0.0, frame='steel'):
    box(xa, xb, zw, zw + T, y, y + h, None)
    box(xa - 0.1, xb + 0.1, zw - 0.1, zw + T + 0.1, y + h, y + h + 0.15, frame, 'flat')


def win_x(xw, za, zb, ya, yb, glass=False, bars=False):
    box(xw, xw + T, za, zb, ya, yb, None)
    box(xw - 0.1, xw + T + 0.1, za - 0.1, zb + 0.1, ya - 0.1, ya, 'trim', 'flat')
    if glass:
        box(xw + 0.1, xw + 0.2, za, zb, ya, yb, 'glass', 'flat')
    if bars:
        for bz in np.arange(za + 0.2, zb - 0.05, 0.3):
            box(xw + 0.1, xw + 0.2, bz, bz + 0.1, ya, yb, 'steel', 'flat')


def win_z(zw, xa, xb, ya, yb, glass=False, bars=False):
    box(xa, xb, zw, zw + T, ya, yb, None)
    box(xa - 0.1, xb + 0.1, zw - 0.1, zw + T + 0.1, ya - 0.1, ya, 'trim', 'flat')
    if glass:
        box(xa, xb, zw + 0.1, zw + 0.2, ya, yb, 'glass', 'flat')
    if bars:
        for bx in np.arange(xa + 0.2, xb - 0.05, 0.3):
            box(bx, bx + 0.1, zw + 0.1, zw + 0.2, ya, yb, 'steel', 'flat')


def stairs(axis, start, pa, pb, n, y0=0.0, mat='steel', pat='grate'):
    """n steps (10 cm up, 25 cm deep) from `start` along 'x+','x-','z+','z-'; pa..pb across. Solid under each step."""
    sg = 1 if axis[1] == '+' else -1
    for i in range(n):
        a, b = start + sg * i * 0.25, start + sg * (i + 1) * 0.25
        if axis[0] == 'x':
            box(a, b, pa, pb, y0 + i * 0.1, y0 + (i + 1) * 0.1, mat, pat); box(a, b, pa, pb, y0, y0 + i * 0.1, 'steel', 'flat') if i else None
        else:
            box(pa, pb, a, b, y0 + i * 0.1, y0 + (i + 1) * 0.1, mat, pat); box(pa, pb, a, b, y0, y0 + i * 0.1, 'steel', 'flat') if i else None


def rail_x(xa, xb, z, y, h=1.0, mat='paint'):
    box(xa, xb, z, z + 0.1, y + h - 0.1, y + h, mat, 'flat'); box(xa, xb, z, z + 0.1, y + h * 0.5 - 0.05, y + h * 0.5 + 0.05, mat, 'flat')
    for px in list(np.arange(min(xa, xb), max(xa, xb), 1.5)) + [max(xa, xb) - 0.1]:
        box(px, px + 0.1, z, z + 0.1, y, y + h, mat, 'flat')


def rail_z(x, za, zb, y, h=1.0, mat='paint'):
    box(x, x + 0.1, za, zb, y + h - 0.1, y + h, mat, 'flat'); box(x, x + 0.1, za, zb, y + h * 0.5 - 0.05, y + h * 0.5 + 0.05, mat, 'flat')
    for pz in list(np.arange(min(za, zb), max(za, zb), 1.5)) + [max(za, zb) - 0.1]:
        box(x, x + 0.1, pz, pz + 0.1, y, y + h, mat, 'flat')


def drum(x, z, y=0.0, mat='blue'):
    cyl(x, z, 0.3, y, y + 0.9, mat, pat='flat')
    for hy in (0.3, 0.6):
        cyl(x, z, 0.32, y + hy, y + hy + 0.05, mat, r_in=0.26, pat='flat')
    cyl(x, z, 0.26, y + 0.85, y + 0.9, 'steel', pat='flat')


def drums(x, z, nx, nz, y=0.0, mats=('blue', 'blue', 'orange', 'navy')):
    box(x - 0.1, x + nx * 0.7, z - 0.1, z + nz * 0.7, y, y + 0.15, 'wood', 'plank_v')        # a pallet
    for i in range(nx):
        for j in range(nz):
            drum(x + 0.3 + i * 0.7, z + 0.3 + j * 0.7, y + 0.15, mats[hsh(i, j, int(x * 10 + z)) % len(mats)])


def tote(x, z, y=0.0):
    """An IBC tote: a white tank in a steel cage on a pallet."""
    box(x, x + 1.2, z, z + 1.0, y, y + 0.15, 'steel', 'flat')
    box(x + 0.1, x + 1.1, z + 0.1, z + 0.9, y + 0.15, y + 1.1, 'tankw', 'flat')
    for gx in np.arange(x, x + 1.21, 0.3):
        box(gx, gx + 0.05, z, z + 0.05, y + 0.15, y + 1.2, 'metal', 'flat'); box(gx, gx + 0.05, z + 0.95, z + 1.0, y + 0.15, y + 1.2, 'metal', 'flat')
    for gz in np.arange(z, z + 1.01, 0.33):
        box(x, x + 0.05, gz, gz + 0.05, y + 0.15, y + 1.2, 'metal', 'flat'); box(x + 1.15, x + 1.2, gz, gz + 0.05, y + 0.15, y + 1.2, 'metal', 'flat')
    for gy in (0.6, 1.15):
        band(x + 0.05, x + 1.15, z + 0.05, z + 0.95, y + gy, y + gy + 0.05, 'metal', out=0.05)
    cyl(x + 0.6, z + 0.5, 0.15, y + 1.1, y + 1.25, 'steel', pat='flat')


def crate(x, z, s=1.2, y=0.0):
    box(x, x + s, z, z + s, y, y + s, 'wood', 'plank_v')
    for (a, c) in ((x, z), (x + s - 0.1, z), (x, z + s - 0.1), (x + s - 0.1, z + s - 0.1)):
        box(a, a + 0.1, c, c + 0.1, y, y + s, 'rust', 'flat')


def cylinders(x, z, n=4, mat='green'):
    """Gas cylinders chained to a rack."""
    for i in range(n):
        cyl(x + i * 0.32, z, 0.13, 0, 1.4, mat, pat='flat'); cyl(x + i * 0.32, z, 0.06, 1.4, 1.55, 'metal', pat='flat')
    box(x - 0.2, x + n * 0.32, z + 0.15, z + 0.2, 0, 1.3, 'steel', 'flat')
    box(x - 0.2, x + n * 0.32, z - 0.15, z + 0.2, 1.0, 1.05, 'steel', 'flat')


def valve_x(x, z, y, r=0.3):
    """A hand wheel facing +-x on a stem, at height y."""
    wheel_z(x, z, r, 0.1, y - r, 'red')
    wheel_z(x, z, r * 0.7, 0.1, y - r * 0.7, None) if False else None
    box(x, x + 0.1, z - 0.04, z + 0.04, y - r, y + r, 'red', 'flat')


def panel(xa, xb, z, h=1.8, face=1, mat='navy'):
    """A control panel along x, facing +z (face 1) or -z: lit buttons and a screen."""
    zb = z + 0.6
    box(xa, xb, z, zb, 0, h, mat, 'flat')
    zf = zb if face > 0 else z - 0.1
    box(xa, xb, zf, zf + 0.1, 0.9, 1.0, 'steel', 'flat')                                 # the desk edge
    for i, bx in enumerate(np.arange(xa + 0.2, xb - 0.2, 0.3)):
        box(bx, bx + 0.1, zf, zf + 0.1, 1.2, 1.3, ('red', 'green', 'paint', 'white')[i % 4], 'flat')
    box(xa + 0.3, xb - 0.3, zf, zf + 0.1, 1.4, h - 0.1, 'screen', 'flat')


def desk(x, z, w=1.6, d=0.8, monitor=True):
    box(x, x + w, z, z + d, 0.7, 0.8, 'wood', 'plank_v')
    for (a, c) in ((x, z), (x + w - 0.1, z), (x, z + d - 0.1), (x + w - 0.1, z + d - 0.1)):
        box(a, a + 0.1, c, c + 0.1, 0, 0.7, 'steel', 'flat')
    if monitor:
        box(x + w / 2 - 0.3, x + w / 2 + 0.3, z + d - 0.2, z + d - 0.1, 0.9, 1.3, 'navy', 'flat')
        box(x + w / 2 - 0.25, x + w / 2 + 0.25, z + d - 0.21, z + d - 0.2, 0.95, 1.25, 'screen', 'flat')
        box(x + w / 2 - 0.05, x + w / 2 + 0.05, z + d - 0.2, z + d - 0.1, 0.8, 0.9, 'steel', 'flat')
    box(x + w / 2 - 0.25, x + w / 2 + 0.25, z - 0.6, z - 0.1, 0.4, 0.5, 'navy', 'flat')     # the chair
    box(x + w / 2 - 0.25, x + w / 2 + 0.25, z - 0.7, z - 0.6, 0.4, 1.0, 'navy', 'flat')
    box(x + w / 2 - 0.05, x + w / 2 + 0.05, z - 0.4, z - 0.3, 0, 0.4, 'steel', 'flat')


def lockers(xa, xb, z, mat='blue'):
    box(xa, xb, z, z + 0.5, 0, 1.9, mat, 'flat')
    for bx in np.arange(xa, xb, 0.4):
        box(bx, bx + 0.05, z - 0.01, z + 0.5, 0, 1.9, 'steel', 'flat')
        box(bx + 0.1, bx + 0.3, z - 0.02, z, 1.6, 1.65, 'steel', 'flat')


def lab_bench(xa, xb, z, d=0.8):
    box(xa, xb, z, z + d, 0, 0.85, 'white', 'flat'); box(xa, xb, z, z + d, 0.85, 0.95, 'steel', 'flat')
    for i, bx in enumerate(np.arange(xa + 0.3, xb - 0.2, 0.5)):                          # glassware
        cyl(bx, z + d / 2, 0.08 + 0.04 * (i % 2), 0.95, 1.2 + 0.1 * (i % 3), 'glass', pat='flat')
    box(xa, xb, z + d - 0.15, z + d, 0.95, 1.6, 'white', 'flat')                           # the shelf back
    box(xa, xb, z + d - 0.4, z + d, 1.5, 1.6, 'white', 'flat')


def fume_hood(x, z):
    box(x, x + 1.4, z, z + 0.9, 0, 0.9, 'white', 'flat'); box(x, x + 1.4, z, z + 0.9, 0.9, 2.3, 'metal', 'flat')
    box(x + 0.1, x + 1.3, z - 0.01, z + 0.7, 1.0, 1.9, None); box(x + 0.1, x + 1.3, z, z + 0.05, 1.3, 1.9, 'glass', 'flat')
    box(x + 0.5, x + 0.9, z + 0.3, z + 0.7, 2.3, 4.0, 'metal', 'flat')                     # its duct up


def car(x, z, col, nose=1):
    L, Wd = 4.4, 1.8
    box(x, x + Wd, z + 0.1, z + L - 0.1, 0.3, 0.9, col, 'flat'); box(x + 0.1, x + Wd - 0.1, z, z + L, 0.4, 0.8, col, 'flat')
    box(x, x + Wd, z, z + L, 0.3, 0.4, 'steel', 'flat')
    ca, cb = (z + 1.3, z + 3.3) if nose > 0 else (z + 1.1, z + 3.1)
    box(x + 0.1, x + Wd - 0.1, ca, cb, 0.9, 1.4, 'glass', 'flat'); box(x + 0.1, x + Wd - 0.1, ca + 0.2, cb - 0.2, 1.4, 1.5, col, 'flat')
    zf, zr = (z + L - 0.1, z) if nose > 0 else (z, z + L - 0.1)
    for lx in (x + 0.1, x + Wd - 0.4):
        box(lx, lx + 0.3, zf, zf + 0.1, 0.6, 0.8, 'white', 'flat'); box(lx, lx + 0.3, zr, zr + 0.1, 0.6, 0.8, 'red', 'flat')
    for wz in (z + 0.9, z + L - 0.9):
        wheel_z(x - 0.05, wz); wheel_z(x + Wd - 0.25, wz)


def tanker(x, z, nose=1):
    """A road tanker along z: a cab and a silver barrel tank."""
    Wd, L = 2.4, 9.0
    box(x, x + Wd, z, z + L, 0.6, 0.9, 'steel', 'flat')
    c0, c1 = (z + L - 2.3, z + L) if nose > 0 else (z, z + 2.3)
    t0, t1 = (z, z + L - 2.4) if nose > 0 else (z + 2.4, z + L)
    box(x, x + Wd, c0, c1, 0.9, 2.8, 'red', 'flat')
    box(x + 0.1, x + Wd - 0.1, c0 - 0.01, c1 + 0.01, 1.8, 2.6, 'glass', 'flat')
    box(x - 0.01, x + Wd + 0.01, c0 + 0.4, c1 - 0.4, 1.8, 2.6, 'glass', 'flat')
    pipe_z(x + Wd / 2, 2.0, t0, t1, 1.15, 'silver', flange=0)
    box(x + 0.6, x + Wd - 0.6, t0 + 1.0, t1 - 1.0, 3.1, 3.2, 'steel', 'grate')             # its walkway on top
    for wz in (z + 1.2, z + 2.4, z + L - 1.4):
        wheel_z(x - 0.05, wz, 0.5); wheel_z(x + Wd - 0.25, wz, 0.5)
    box(x + Wd - 0.01, x + Wd + 0.01, t0 + 2.0, t0 + 3.2, 1.2, 1.8, 'paint', 'flat')       # its hazard plate


def forklift(x, z):
    box(x, x + 1.2, z, z + 2.2, 0.2, 1.1, 'orange', 'flat'); box(x + 0.1, x + 1.1, z + 0.2, z + 1.2, 1.1, 2.1, 'steel', 'grate')
    box(x + 0.1, x + 1.1, z + 0.2, z + 1.2, 2.1, 2.2, 'steel', 'flat')
    box(x, x + 1.2, z + 2.2, z + 2.3, 0, 2.4, 'steel', 'flat')
    box(x + 0.2, x + 0.3, z + 2.3, z + 3.3, 0.1, 0.2, 'steel', 'flat'); box(x + 0.9, x + 1.0, z + 2.3, z + 3.3, 0.1, 0.2, 'steel', 'flat')
    for wz in (z + 0.4, z + 1.8):
        wheel_z(x - 0.1, wz, 0.3, 0.2); wheel_z(x + 1.1, wz, 0.3, 0.2)


def lamp_post(x, z, dx=0, dz=0, h=6.0):
    cyl(x, z, 0.14, 0, h, 'steel', pat='flat')
    ax, az = x + dx * 1.4, z + dz * 1.4
    box(min(x, ax) - 0.05, max(x, ax) + 0.05, min(z, az) - 0.05, max(z, az) + 0.05, h, h + 0.1, 'steel', 'flat')
    box(ax - 0.3, ax + 0.3, az - 0.2, az + 0.2, h - 0.15, h, 'white', 'flat')


def sign(xa, xb, z, y0, y1, bg, fg):
    """A painted sign board facing -z/+z, a stripe of the second colour across it."""
    box(xa, xb, z, z + 0.1, y0, y1, bg, 'flat')
    box(xa + 0.2, xb - 0.2, z - 0.01, z + 0.11, (y0 + y1) / 2 - 0.1, (y0 + y1) / 2 + 0.1, fg, 'flat')


def hazard(xa, xb, za, zb, y=0.0):
    """Yellow and black hazard stripes laid on a floor."""
    for i, s in enumerate(np.arange(min(xa, xb), max(xa, xb), 0.3)):
        box(s, s + 0.3, za, zb, y - 0.1, y, 'paint' if i % 2 == 0 else 'steel', 'flat')


def ladder_cage(x, z, y0, y1, face='x'):
    """A caged ladder up a vessel (decor): rails, rungs, hoops."""
    if face == 'x':
        box(x, x + 0.1, z - 0.25, z - 0.15, y0, y1, 'steel', 'flat'); box(x, x + 0.1, z + 0.15, z + 0.25, y0, y1, 'steel', 'flat')
        for ry in np.arange(y0 + 0.3, y1, 0.3):
            box(x, x + 0.1, z - 0.15, z + 0.15, ry, ry + 0.05, 'steel', 'flat')
        for hy in np.arange(y0 + 2.2, y1, 0.9):
            box(x + 0.1, x + 0.8, z - 0.4, z - 0.35, hy, hy + 0.05, 'steel', 'flat'); box(x + 0.1, x + 0.8, z + 0.35, z + 0.4, hy, hy + 0.05, 'steel', 'flat')
            box(x + 0.75, x + 0.8, z - 0.4, z + 0.4, hy, hy + 0.05, 'steel', 'flat')


def shrub(x, z, r=0.8, h=1.0):
    x0, x1, y0, y1, z0, z1 = idx(x - r, x + r, z - r, z + r, 0, h)
    xs = ((np.arange(x0, x1) + 0.5) * V - x)[:, None, None] / r
    ys = ((np.arange(y0, y1) - GROUND + 0.5) * V)[None, :, None] / h
    zs = ((np.arange(z0, z1) + 0.5) * V - z)[None, None, :] / r
    n = hsh(np.arange(x0, x1, dtype=np.int64)[:, None, None], np.arange(y0, y1, dtype=np.int64)[None, :, None],
            np.arange(z0, z1, dtype=np.int64)[None, None, :])
    m = (xs * xs + ys * ys + zs * zs) <= 1.0 - (n % 7) * 0.04
    sub = g[x0:x1, y0:y1, z0:z1]
    sub[m] = (1 + MID['leaf'] * 3 + (n % 3)).astype(np.uint8)[m]


# =============================================================================================== THE SLAB + GROUND
g[:, 0:GROUND, :] = 1 + MID['slab'] * 3 + shades(0, NX, 0, GROUND, 0, NZ, 'stain')
ground(0, W_M, 0, HZ, 'conc2')
ground(32, 48, 14, HZ, 'concrete', 'stain')                                    # the process street
for lx in (33.0, 46.8):                                                          # its painted walkway lines
    ground(lx, lx + 0.2, 14, HZ, 'paint', 'flat')
ground(58, 64, 14, HZ, 'asphalt'); box(57.8, 58.0, 14, HZ, 0, 0.1, 'trim', 'flat'); box(64.0, 64.2, 14, HZ, 0, 0.1, 'trim', 'flat')
for zz in np.arange(16.0, HZ - 1, 4.0):
    ground(60.9, 61.1, zz, zz + 2.0, 'white', 'flat')
ground(0.6, 2.2, 14, HZ, 'grass')

# ======================================================================================= SPAWN B: CAR PARK + GATEHOUSE
ground(0.6, W_M - 0.6, 0.6, 14, 'asphalt')
for bx in np.arange(4.0, 30.0, 2.6):                                           # parking bays
    ground(bx, bx + 0.1, 1.0, 5.6, 'white', 'flat')
for bx in np.arange(50.0, 77.0, 2.6):
    ground(bx, bx + 0.1, 1.0, 5.6, 'white', 'flat')
car(6.5, 1.0, 'blue', 1); car(14.3, 1.2, 'white', 1); car(53.0, 1.0, 'red', 1); car(66.0, 1.1, 'navy', 1)
GX = 49.0                                                                       # the gatehouse, beside the lane (not on the spawn line)
box(GX, GX + 4.0, 9.4, 12.6, 0, 3.0, 'plaster', 'flat'); box(GX - 0.2, GX + 4.2, 9.2, 12.8, 3.0, 3.2, 'roof', 'flat')
box(GX, GX + 4.0, 9.4, 12.6, 0, 0.5, 'brick')
win_x(GX - 0.0, 9.9, 12.1, 1.1, 2.3, glass=True); win_z(12.3, GX + 0.5, GX + 3.5, 1.1, 2.3, glass=True)
door_x(GX + 3.7, 10.2, 11.2, 2.2)
box(GX - 0.6, GX - 0.2, 10.8, 11.2, 0, 1.0, 'paint', 'flat')                    # the barrier: its post and its arm across the lane
for i, ax in enumerate(np.arange(GX - 6.6, GX - 0.6, 0.3)):
    box(ax, ax + 0.3, 10.9, 11.1, 0.9, 1.05, 'red' if i % 2 == 0 else 'white', 'flat')
for xa, xb in ((3, 12), (18, 30), (56, 62), (66, 76)):                         # low walls at the yard's mouth
    box(xa, xb, 12.6, 13.1, 0, 1.1, 'concrete', 'panel'); box(xa - 0.05, xb + 0.05, 12.55, 13.15, 1.1, 1.2, 'trim', 'flat')
box(26, 54, 0.6, 0.8, 2.0, 4.6, 'blue', 'flat')                                 # the team's colours on the back wall
sign(30.0, 50.0, 0.8, 4.8, 6.0, 'white', 'navy')                                # the works' name board over it
lamp_post(24.0, 8.0, 0, 1); lamp_post(56.0, 8.0, 0, 1)
shrub(2.5, 8.0, 1.2, 1.1); shrub(77.0, 9.0, 1.0, 1.0)

# =========================================================================================== WEST LANE: THE RESERVOIR
box(3.0, 10.0, 14.0, HZ, -1.2, 0, None)                                         # the channel, 1.2 m deep
box(3.0, 10.0, 14.0, HZ, -1.3, -1.2, 'water', 'cobble')
box(2.6, 3.0, 14.0, HZ, -1.3, 0.3, 'concrete', 'panel')                         # its far wall, a kerb above the bank
box(10.0, 10.4, 14.0, HZ, -1.3, 0.0, 'concrete', 'panel')                       # the retaining wall
box(3.0, 10.0, 14.0, 14.4, -1.3, 0, 'concrete', 'panel')
rail_z(10.1, 14.4, 42.0, 0.0, 1.1)
rail_z(10.1, 47.0, HZ, 0.0, 1.1)
ground(10.4, 20.0, 14.0, HZ, 'concrete', 'stain')
# steps down into the channel (two flights, at the pump house and near the centre)
stairs('x-', 9.95, 24.0, 25.4, 12, y0=-1.2, mat='concrete', pat='flat')
box(9.95 - 12 * 0.25, 9.95, 24.0, 25.4, -1.2, 0, None) if False else None
stairs('x-', 9.95, 51.0, 52.4, 12, y0=-1.2, mat='concrete', pat='flat')
# the sluice: a bridge over the channel with its gate under it
box(3.0, 10.0, 42.0, 47.0, -0.4, 0.0, 'concrete', 'panel')
rail_x(3.0, 10.1, 42.0, 0.0, 1.1); rail_x(3.0, 10.1, 46.9, 0.0, 1.1)
box(6.0, 7.0, 44.0, 45.0, 0.0, 2.6, 'steel', 'flat')                            # the gate's screw tower and its wheel
wheel_z(6.0, 44.5, 0.45, 0.1, 2.0, 'red')
box(3.0, 10.0, 44.3, 44.7, -1.2, -0.4, 'rust', 'corr')                          # the gate itself, down in the water
# the big pipe run along the walkway, on saddles: knee-high cover the whole way
pipe_z(18.6, 0.75, 14.5, 49.0, 0.55, 'silver', flange=6.0)
pipe_z(17.3, 0.45, 14.5, 49.0, 0.3, 'green', flange=6.0)
for sz in np.arange(16.0, 49.0, 4.0):
    box(16.8, 19.4, sz, sz + 0.3, 0, 0.3, 'steel', 'flat')
# the pump house
box(11.5, 16.5, 29.0, 36.0, -0.1, 0, 'conc2')
shell(11.5, 16.5, 29.0, 36.0, 0, 3.6, 'brick')
box(11.3, 16.7, 28.8, 36.2, 3.6, 3.9, 'roof', 'flat')
door_x(16.2, 31.5, 33.0, 2.3)
win_z(29.0, 12.5, 15.5, 1.6, 2.6, glass=False, bars=True); win_z(35.7, 12.5, 15.5, 1.6, 2.6, glass=False, bars=True)
cyl(13.6, 32.5, 0.7, 0, 1.2, 'blue', pat='flat'); box(13.0, 14.2, 31.9, 33.1, 1.2, 1.5, 'steel', 'flat')     # the pump
pipe_x(32.5, 0.6, 11.5, 13.0, 0.25, 'blue', flange=0); pipe_x(32.5, 0.6, 9.0, 11.6, 0.25, 'blue', flange=0)
box(14.5, 15.8, 34.6, 35.6, 0, 1.8, 'navy', 'flat')                             # its starter cabinet
box(16.5, 16.6, 33.4, 34.2, 1.2, 1.8, 'paint', 'flat')                          # a warning plate by the door
crate(11.0, 20.0); crate(11.2, 21.3, 1.0); tote(13.4, 39.0); tote(13.4, 40.2)
cylinders(12.0, 45.6, 4, 'green')
lamp_post(19.6, 27.0, -1, 0); lamp_post(19.6, 46.0, -1, 0)

# =================================================================================== MIDDLE LANE: THE PIPE RACK
RZ0, RZ1, RY = 16.0, 44.0, 5.0                                                   # the rack's run and its beam height
for fz in np.arange(RZ0, RZ1 + 0.1, 7.0):                                        # portal frames
    box(33.4, 33.8, fz, fz + 0.4, 0, RY + 1.6, 'steel', 'flat'); box(46.2, 46.6, fz, fz + 0.4, 0, RY + 1.6, 'steel', 'flat')
    box(33.4, 46.6, fz, fz + 0.4, RY - 0.4, RY, 'steel', 'flat')
    box(33.4, 33.8, fz, fz + 0.4, 0, 0.5, 'concrete', 'flat'); box(46.2, 46.6, fz, fz + 0.4, 0, 0.5, 'concrete', 'flat')
for i, (px, r, m) in enumerate(((35.0, 0.45, 'silver'), (36.3, 0.3, 'red'), (37.4, 0.35, 'paint'), (38.7, 0.45, 'silver'),
                                (40.0, 0.25, 'green'), (41.0, 0.4, 'silver'), (42.3, 0.3, 'blue'), (43.4, 0.25, 'orange'))):
    pipe_z(px, RY + r, RZ0 - 1.0, RZ1 + 1.4, r, m, flange=7.0)
box(43.9, 46.2, RZ0, RZ1 + 0.4, RY + 0.6, RY + 0.7, 'steel', 'grate')           # the catwalk along the rack's east edge
rail_z(46.1, RZ0, RZ1 + 0.4, RY + 0.7, 1.0); rail_z(43.9, RZ0, RZ1 + 0.4, RY + 0.7, 1.0)
rail_x(43.9, 46.2, RZ1 + 0.3, RY + 0.7, 1.0)
# its stairs: two flights against the east frames, rising toward the centre, a landing between
stairs('z+', 16.5, 44.2, 45.6, 28, y0=0.0)                                       # 0 -> 2.8 m
box(44.2, 45.6, 23.5, 25.0, 2.7, 2.8, 'steel', 'grate')
stairs('z-', 24.9, 42.6, 44.0, 28, y0=2.8) if False else None
stairs('x-', 44.1, 23.5, 25.0, 1, y0=2.7) if False else None
stairs('z+', 25.0, 44.2, 45.6, 30, y0=2.8)                                       # 2.8 -> 5.8 m
box(44.2, 45.6, 32.4, 33.5, 5.6, 5.8, 'steel', 'grate')
box(43.9, 44.2, RZ0, 32.4, RY + 0.6, RY + 0.7, None)                             # (the catwalk's floor starts past the stairs' top)
rail_z(45.7, 16.5, 32.4, 0.0, 1.0) if False else None
box(44.0, 44.2, 16.5, 32.4, 0, 0.0, None)
# cover down the street: reactor skids, totes, drums, a forklift
for (sx, sz) in ((36.0, 22.0), (39.5, 37.0)):
    box(sx - 1.5, sx + 1.5, sz - 1.5, sz + 1.5, 0, 0.3, 'steel', 'grate')         # the skid
    cyl(sx, sz, 1.1, 0.9, 3.6, 'tankw', pat='band')                               # the vessel on its legs
    cyl(sx, sz, 0.7, 3.6, 3.9, 'tankw', pat='band'); cyl(sx, sz, 0.2, 3.9, 4.4, 'steel', pat='flat')
    for (lx, lz) in ((-0.8, -0.8), (0.7, -0.8), (-0.8, 0.7), (0.7, 0.7)):
        box(sx + lx, sx + lx + 0.15, sz + lz, sz + lz + 0.15, 0.3, 0.9, 'steel', 'flat')
    pipe_x(sz + 0.6, 1.2, sx + 1.0, sx + 2.4, 0.15, 'red', flange=0)
    valve_x(sx + 1.9, sz + 0.6, 1.6)
    box(sx + 1.0, sx + 1.4, sz - 1.4, sz - 0.9, 0, 1.4, 'navy', 'flat')            # its local panel
tote(39.0, 18.5); tote(40.3, 18.5); tote(39.6, 18.6, 1.25)
drums(34.0, 29.0, 3, 2); drums(42.0, 25.0, 2, 3, mats=('orange', 'blue'))
forklift(42.2, 40.0)
box(35.0, 37.6, 44.6, 45.4, 0, 1.0, 'concrete', 'flat')                           # jersey blocks at the street's end
box(42.4, 45.0, 47.0, 47.8, 0, 1.0, 'concrete', 'flat')
for ex in (33.9, 46.0):
    box(ex, ex + 0.1, 30.0, 30.6, 1.0, 1.6, 'red', 'flat')                        # fire points on the frames
hazard(33.0, 47.0, 14.6, 15.0)

# ============================================================================ WEST BLOCK: THE LAB + OFFICES (z 15..30)
LX0, LX1, LZ0, LZ1 = 20.5, 31.5, 15.0, 30.0
FL2 = 3.6
box(LX0 + T, LX1 - T, LZ0 + T, LZ1 - T, -0.1, 0, 'tile')
shell(LX0, LX1, LZ0, LZ1, 0, 7.4, 'concrete', 'panel')
band(LX0, LX1, LZ0, LZ1, 0, 0.6, 'conc2'); band(LX0, LX1, LZ0, LZ1, 3.4, 3.6, 'trim'); band(LX0, LX1, LZ0, LZ1, 7.2, 7.5, 'trim')
box(LX0, LX1, LZ0, LZ1, 7.1, 7.4, 'roof', 'flat')
box(LX0 + T, LX1 - T, LZ0 + T, LZ1 - T, FL2 - 0.3, FL2, 'conc2', 'flat')
box(LX0 + T, LX1 - T, LZ0 + T, LZ1 - T, FL2, FL2 + 0.05, 'carpet')
# window strips: the ribbon windows of a works office, glass on the ground floor, open above (fight through them)
for xw in (LX0, LX1 - T):
    for (za, zb) in ((16.0, 19.0), (20.5, 23.5), (25.0, 28.0)):
        win_x(xw, za, zb, 1.0, 2.4, glass=(xw == LX0))
        win_x(xw, za, zb, FL2 + 1.0, FL2 + 2.3, glass=False)
win_z(LZ1 - T, 22.0, 25.0, FL2 + 1.0, FL2 + 2.3)
door_x(LX1 - T, 23.8, 25.2, 2.3); door_x(LX0, 28.4, 29.6, 2.3); door_z(LZ1 - T, 27.0, 28.4, 2.3); door_z(LZ0, 28.0, 29.4, 2.3)
# the stairs inside, along the south wall, rising east; the well through the first floor over the top half
stairs('x+', 21.0, LZ0 + T, LZ0 + T + 1.3, 36, y0=0.0, mat='conc2', pat='flat')
box(25.0, 30.1, LZ0 + T, LZ0 + T + 1.3, FL2 - 0.3, FL2 + 0.05, None)
rail_x(25.0, 30.1, LZ0 + T + 1.35, FL2, 1.0, 'steel')
# downstairs: the lab
lab_bench(21.0, 25.0, 25.5); lab_bench(26.0, 30.0, 25.5)
lab_bench(23.0, 27.5, 19.6, 0.9)
fume_hood(29.8, 18.6); fume_hood(29.8, 20.2)
box(21.0, 22.0, 17.4, 18.0, 0, 1.9, 'white', 'flat'); box(21.05, 21.95, 17.39, 17.4, 0.3, 1.8, 'glass', 'flat')   # a chemicals cupboard
cylinders(21.4, 23.2, 3, 'orange')
box(LX0 + T, LX0 + T + 0.1, 20.5, 21.2, 1.4, 1.8, 'red', 'flat')                 # an eyewash sign...
box(LX0 + T, LX0 + T + 0.2, 20.7, 21.0, 1.0, 1.4, 'green', 'flat')
# upstairs: the offices, a partition, desks, filing, lockers
box(25.8, 26.0, 17.0, 29.7, FL2, FL2 + 2.6, 'plaster', 'flat'); box(25.8, 26.0, 21.0, 22.2, FL2, FL2 + 2.2, None)
desk(21.4, 22.6); desk(21.4, 26.6); desk(27.0, 25.4); desk(27.6, 21.6, 1.4)
for d in (22.6, 26.6, 25.4, 21.6):
    pass
box(LX1 - T - 0.5, LX1 - T, 17.6, 19.6, FL2, FL2 + 1.3, 'metal', 'flat')         # filing cabinets
lockers(21.2, 24.0, LZ1 - T - 0.5, 'blue')
for k in range(4):                                                               # (desks and lockers sit on the first floor)
    pass
# AC units and a vent on the roof
box(22.0, 24.0, 18.0, 19.6, 7.4, 8.6, 'metal', 'corr'); box(27.0, 29.0, 25.0, 26.6, 7.4, 8.4, 'metal', 'corr')
pipe_z(30.6, 8.0, 16.0, 29.0, 0.25, 'silver', flange=4.0)
sign(22.0, 30.0, LZ0 - 0.1, 5.6, 6.6, 'navy', 'white')                           # the building's name board

# ====================================================================== WEST BLOCK: THE CONTROL ROOM + CHIMNEY (z 34..50)
CX0, CX1, CZ0, CZ1 = 20.5, 31.5, 34.0, 50.0
box(CX0 + T, CX1 - T, CZ0 + T, CZ1 - T, -0.1, 0, 'tile')
shell(CX0, CX1, CZ0, CZ1, 0, 4.6, 'brick')
band(CX0, CX1, CZ0, CZ1, 4.4, 4.7, 'conc2')
box(CX0, CX1, CZ0, CZ1, 4.3, 4.6, 'roof', 'flat')
box(CX0 + T, CX1 - T, 41.8, 42.1, 0, 4.3, 'brick')                               # the wall between the control room and the switch room
door_z(41.8, 25.0, 26.4, 2.3)
# the control room (z 34..42): the long window on the pipe rack, panels facing it, a desk of screens
for (za, zb) in ((35.0, 38.0), (38.6, 41.4)):
    win_x(CX1 - T, za, zb, 1.1, 2.6, glass=False)
door_x(CX1 - T, 43.0, 44.4, 2.3)
door_z(CZ0, 22.0, 23.4, 2.3)
panel(21.2, 25.6, 40.8, 2.0, face=-1); panel(26.2, 29.4, 40.8, 2.0, face=-1)
box(26.5, 30.0, 36.0, 37.0, 0.7, 0.8, 'steel', 'flat'); box(26.5, 30.0, 36.8, 37.0, 0.8, 1.4, 'navy', 'flat')
box(26.7, 29.8, 36.79, 36.8, 0.85, 1.35, 'screen', 'flat')
for cxx in (27.2, 29.0):
    box(cxx, cxx + 0.5, 35.4, 35.9, 0.4, 0.5, 'navy', 'flat'); box(cxx, cxx + 0.5, 35.3, 35.4, 0.4, 1.0, 'navy', 'flat')
box(21.0, 22.0, 34.6, 35.4, 0, 1.0, 'white', 'flat'); cyl(21.5, 35.0, 0.15, 1.0, 1.4, 'glass', pat='flat')   # the water cooler
# the switch room (z 42..50): cabinets in rows -- tight cover, a back way out
for zz in (43.0, 45.4):
    box(21.4, 28.0, zz, zz + 0.6, 0, 2.1, 'metal', 'flat')
    for bx in np.arange(21.6, 27.8, 0.8):
        box(bx, bx + 0.6, zz + 0.6, zz + 0.61, 0.3, 1.9, 'steel', 'flat'); box(bx + 0.45, bx + 0.5, zz + 0.61, zz + 0.65, 1.0, 1.2, 'paint', 'flat')
win_x(CX0, 45.0, 47.0, 1.6, 2.6, bars=True)
# the chimney, in the corner yard behind (outside the walls): brick, banded, 20 m
cyl(22.0, 52.4, 1.3, 0, 20.4, 'brick', pat='brick')
cyl(22.0, 52.4, 0.9, 1.0, 20.5, None)
for by in (6.0, 12.0, 18.0, 20.0):
    cyl(22.0, 52.4, 1.4, by, by + 0.3, 'conc2', r_in=1.2, pat='flat')
box(21.0, 23.0, 51.0, 51.15, 0, 1.6, None)                                        # a soot door at its foot
pipe_x(51.0, 2.4, 22.0, 24.2, 0.35, 'rust', flange=0)                              # the flue in from the control room
box(24.0, 24.4, 50.0, 51.2, 0, 2.8, 'steel', 'flat')

# ==================================================================== EAST BLOCK: THE PROCESS HALL (x 48.5..57.5, z 15..33)
PX0, PX1, PZ0, PZ1 = 48.5, 57.5, 15.0, 33.0
box(PX0 + T, PX1 - T, PZ0 + T, PZ1 - T, -0.1, 0, 'concrete', 'stain')
shell(PX0, PX1, PZ0, PZ1, 0, 1.2, 'conc2', 'panel'); shell(PX0, PX1, PZ0, PZ1, 1.2, 7.2, 'cream', 'corr')
for cz in np.arange(PZ0, PZ1 + 0.1, 4.5):                                         # its frame showing outside
    box(PX0 - 0.2, PX0, cz, cz + 0.3, 0, 7.4, 'steel', 'flat'); box(PX1, PX1 + 0.2, cz, cz + 0.3, 0, 7.4, 'steel', 'flat')
box(PX0 - 0.3, PX1 + 0.3, PZ0 - 0.3, PZ1 + 0.3, 7.2, 7.5, 'roof', 'flat')
box(PX0 - 0.3, PX1 + 0.3, PZ0 - 0.3, PZ1 + 0.3, 7.5, 7.6, 'steel', 'flat')
for (za, zb) in ((17.0, 20.0), (27.0, 30.0)):                                     # roof lights
    box(51.0, 55.0, za, zb, 7.2, 7.7, 'glass', 'flat')
for xw in (PX0, PX1 - T):                                                         # the big doors, both sides: run through
    box(xw, xw + T, 21.5, 25.5, 0, 4.0, None)
    box(xw - 0.15, xw + T + 0.15, 21.3, 25.7, 4.0, 4.3, 'paint', 'flat')
    hazard(xw - 0.4, xw + T + 0.4, 21.5, 25.5) if False else None
box(PX1, PX1 + 0.1, 25.5, 29.5, 0, 4.0, 'steel', 'corr')                          # the roller door, slid open
door_z(PZ0, 54.0, 55.4, 2.3); door_z(PZ1 - T, 50.0, 51.4, 2.3)
for (za, zb) in ((16.6, 19.4), (28.2, 31.0)):
    win_x(PX0, za, zb, 3.2, 4.2, glass=False)
# inside: two mixing vessels on a plinth, a conveyor, pallets, the mezzanine along the east wall
for (mx, mz) in ((51.6, 18.2), (51.6, 29.6)):
    box(mx - 1.6, mx + 1.6, mz - 1.6, mz + 1.6, 0, 0.6, 'concrete', 'flat')
    cyl(mx, mz, 1.3, 0.6, 3.4, 'silver', pat='band'); cyl(mx, mz, 1.0, 3.4, 3.7, 'silver', pat='band')
    box(mx - 0.15, mx + 0.15, mz - 0.15, mz + 0.15, 3.7, 4.6, 'blue', 'flat'); box(mx - 0.4, mx + 0.4, mz - 0.3, mz + 0.3, 4.6, 5.0, 'blue', 'flat')   # its motor
    pipe_x(mz, 1.0, mx + 1.2, mx + 3.0, 0.15, 'paint', flange=0)
box(49.6, 50.6, 21.0, 27.0, 0.7, 0.9, 'steel', 'flat')                            # the conveyor
for cz in np.arange(21.0, 27.0, 0.3):
    box(49.6, 50.6, cz, cz + 0.2, 0.9, 0.95, 'tyre', 'flat')
for lz in (21.2, 26.6):
    box(49.6, 49.8, lz, lz + 0.2, 0, 0.7, 'steel', 'flat'); box(50.4, 50.6, lz, lz + 0.2, 0, 0.7, 'steel', 'flat')
box(49.8, 50.4, 22.0, 22.6, 0.95, 1.3, 'wood', 'plank_v'); box(49.8, 50.4, 24.6, 25.2, 0.95, 1.3, 'wood', 'plank_v')
box(55.0, PX1 - T, PZ0 + T, PZ1 - T, 3.2, 3.4, 'steel', 'grate')                  # the mezzanine
for cz in (18.0, 22.0, 26.0, 30.0):
    box(55.0, 55.2, cz, cz + 0.2, 0, 3.2, 'steel', 'flat')
rail_z(54.9, PZ0 + T, 21.0, 3.4, 1.0); rail_z(54.9, 25.5, PZ1 - T, 3.4, 1.0)
stairs('z+', 21.0, 54.9 - 1.3, 54.9, 0, y0=0.0) if False else None
stairs('z-', 31.0, 53.4, 54.8, 32, y0=0.0)                                         # up from the north end, rising south
box(53.4, 55.0, 22.6, 23.1, 3.0, 3.4, 'steel', 'grate')
box(55.6, 57.0, 17.0, 18.6, 3.4, 4.6, 'navy', 'flat')                              # a panel up there
drums(55.4, 27.6, 2, 2, y=3.4, mats=('orange',))
tote(55.6, 24.0, 3.4)
crate(52.0, 23.0); crate(53.3, 23.2, 1.0)
sign(50.0, 56.0, PZ0 - 0.1, 5.2, 6.4, 'paint', 'steel')                            # "PROCESS 2" board (a hazard yellow)

# =========================================================================== EAST BLOCK: THE DRUM STORE (z 37..50)
DX0, DX1, DZ0, DZ1 = 48.5, 57.5, 37.0, 50.0
box(DX0, DX1, DZ0, DZ1, -0.1, 0, 'concrete', 'stain')
box(DX0, DX1, DZ0, DZ0 + 0.3, 0, 0.4, 'concrete', 'flat'); box(DX0, DX1, DZ1 - 0.3, DZ1, 0, 0.4, 'concrete', 'flat')   # its spill kerb
for cx_ in (DX0, DX1 - 0.3):
    for cz in (DZ0, 43.4, DZ1 - 0.3):
        box(cx_, cx_ + 0.3, cz, cz + 0.3, 0, 4.6, 'steel', 'flat')
box(DX0 - 0.4, DX1 + 0.4, DZ0 - 0.4, DZ1 + 0.4, 4.6, 4.8, 'corr', 'corr')         # the canopy
box(DX0 - 0.4, DX1 + 0.4, DZ0 - 0.4, DZ1 + 0.4, 4.4, 4.6, 'steel', 'flat')
box(DX0 + 0.3, DX1 - 0.3, DZ0 + 0.3, DZ1 - 0.3, 4.4, 4.6, None)
for cz in (DZ0, DZ1 - 0.2):
    box(DX0, DX1, cz, cz + 0.2, 4.0, 4.4, 'steel', 'flat')
# pallet racks along the middle (two bays with a gap), drums stacked to the ceiling on them, loose stacks round
for (ra, rb) in ((49.5, 52.6), (54.0, 57.0)):
    for rx in (ra, rb - 0.15):
        box(rx, rx + 0.15, 41.0, 41.15, 0, 3.6, 'orange', 'flat'); box(rx, rx + 0.15, 42.4, 42.55, 0, 3.6, 'orange', 'flat')
    for ry in (1.2, 2.4):
        box(ra, rb, 41.0, 42.55, ry, ry + 0.1, 'blue', 'flat')
    drums(ra + 0.1, 41.1, 4, 2, 0.0, mats=('blue', 'navy'))
    drums(ra + 0.1, 41.1, 4, 2, 1.3, mats=('orange', 'paint'))
drums(49.4, 46.0, 2, 2); drums(55.6, 38.0, 2, 2, mats=('red', 'blue')); drums(52.4, 47.6, 3, 1, mats=('orange',))
tote(55.4, 46.4); tote(55.4, 47.6)
sign(DX1 + 0.4, DX1 + 0.5, 43.0, 2.0, 2.8, 'red', 'white') if False else box(DX1 + 0.4, DX1 + 0.5, 43.0, 44.0, 2.0, 2.8, 'red', 'flat')

# ============================================================================== EAST LANE: THE TANK FARM + ROAD
def tank(cx, cz, r, h, bund):
    bx0, bx1, bz0, bz1 = bund
    box(bx0, bx1, bz0, bz1, -0.1, 0, 'conc2')
    for (a, b, c, d) in ((bx0, bx1, bz0, bz0 + 0.4), (bx0, bx1, bz1 - 0.4, bz1), (bx0, bx0 + 0.4, bz0, bz1), (bx1 - 0.4, bx1, bz0, bz1)):
        box(a, b, c, d, 0, 1.2, 'concrete', 'panel')                                 # the bund wall: chest-high cover
    box(cx - r - 0.3, cx + r + 0.3, cz - r - 0.3, cz + r + 0.3, 0, 0.3, None)
    cyl(cx, cz, r + 0.4, 0, 0.4, 'concrete', pat='flat')                             # its ring footing
    cyl(cx, cz, r, 0.4, h, 'tankw', pat='band')
    cyl(cx, cz, r - 0.3, 0.6, h - 0.1, None)
    for k in range(10):                                                              # a shallow cone roof
        cyl(cx, cz, r - k * r / 10.0, h + k * 0.1, h + (k + 1) * 0.1, 'tankw', pat='band')
    cyl(cx, cz, r + 0.05, h - 0.1, h, 'steel', r_in=r - 0.05, pat='flat')
    ladder_cage(cx - r - 0.1, cz, 0.4, h + 0.2) if False else None
    for k in range(int(h / 0.3)):                                                    # a stair spiralling round it (decor)
        a = 0.35 * k
        sx, sz = cx + (r + 0.45) * math.cos(a), cz + (r + 0.45) * math.sin(a)
        box(sx - 0.35, sx + 0.35, sz - 0.35, sz + 0.35, 0.4 + k * 0.3, 0.5 + k * 0.3, 'steel', 'grate')
    pipe_x(cz, 0.8, bx0 - 2.0, cx - r, 0.3, 'silver', flange=3.0)                    # its outlet, a valve on it
    valve_x(cx - r - 1.2, cz, 1.6)
    box(cx - 0.6, cx + 0.6, cz - r - 0.1, cz - r, 3.0, 4.2, 'paint', 'flat')         # the hazard diamond...
    box(cx - 0.3, cx + 0.3, cz - r - 0.15, cz - r - 0.05, 3.3, 3.9, 'steel', 'flat')
    # steps over the bund at two places
    for (sx_, sz_) in ((bx0, cz + r * 0.2),):
        box(sx_ - 0.8, sx_ + 0.8, sz_ - 0.7, sz_ + 0.7, 0, 0.6, 'concrete', 'flat')
        box(sx_ - 0.4, sx_ + 0.4, sz_ - 0.7, sz_ + 0.7, 0.6, 1.2, 'concrete', 'flat')


tank(70.5, 24.0, 4.6, 8.5, (64.5, 77.4, 16.6, 31.4))
tank(71.0, 44.2, 3.6, 7.0, (64.5, 77.4, 38.4, 50.0))
box(64.5, 77.4, 33.8, 34.6, 0, 1.0, 'concrete', 'flat')                            # a wall between the bunds (the gap behind it)
pipe_x(36.2, 2.6, 58.0, 77.4, 0.35, 'silver', flange=4.0)                           # a pipe bridge over the road
for px in (58.4, 64.0, 77.0):
    box(px, px + 0.3, 36.0, 36.4, 0, 2.6, 'steel', 'flat')
tanker(59.0, 20.0, 1)
box(58.6, 63.4, 42.0, 42.6, 0, 1.0, 'concrete', 'flat')                             # a road block, staggered
box(59.4, 63.6, 30.0, 30.6, 0, 1.0, 'concrete', 'flat') if False else None
for cz in (31.0, 47.5):
    cyl(63.0, cz, 0.2, 0, 0.1, 'orange', pat='flat'); cyl(63.0, cz, 0.12, 0.1, 0.6, 'orange', pat='flat')
lamp_post(58.2, 28.0, 1, 0); lamp_post(58.2, 48.0, 1, 0)
shrub(78.6, 34.0, 0.9, 1.0)

# ======================================================================================== THE ALLEYS + CROSS STREETS
ground(20.0, 32.0, 30.0, 34.0, 'concrete', 'stain'); ground(48.0, 58.0, 33.0, 37.0, 'concrete', 'stain')
ground(10.4, 64.0, 50.0, HZ, 'concrete', 'stain')
crate(28.4, 31.0); crate(29.7, 31.2, 1.0); drums(21.0, 31.0, 2, 1, mats=('red',))
box(49.0, 50.8, 34.0, 35.2, 0.1, 1.3, 'green', 'corr'); box(48.95, 50.85, 33.95, 35.25, 1.3, 1.4, 'steel', 'flat')   # a skip
tote(56.0, 33.8)
# the centre cross street's west mouth: a low wall and an electrical kiosk
box(12.0, 15.0, 53.4, 54.0, 0, 1.1, 'concrete', 'panel')
box(16.6, 18.2, 51.0, 52.2, 0, 1.6, 'metal', 'flat'); box(16.55, 18.25, 50.95, 52.25, 1.6, 1.7, 'steel', 'flat')

# ===================================================================================== THE ROOMS' LIGHTS (the engine's)
BULBS = []
for (lx, lz) in ((23.0, 22.0), (28.5, 22.0), (25.5, 27.5)):                        # the lab
    BULBS.append((lx, FL2 - 0.4, lz))
for (lx, lz) in ((23.0, 24.0), (28.5, 23.0)):                                      # the offices
    BULBS.append((lx, 6.8, lz))
for (lx, lz) in ((24.0, 38.0), (28.5, 38.0), (24.5, 46.0)):                        # the control room, the switch room
    BULBS.append((lx, 4.0, lz))
for (lx, lz) in ((52.0, 21.0), (52.0, 27.0)):                                      # the process hall
    BULBS.append((lx, 6.8, lz))
BULBS.append((56.3, 2.9, 24.0))                                                    # ...under its mezzanine
for (lx, lz) in ((51.0, 44.0), (55.5, 39.5)):                                      # the drum store's canopy
    BULBS.append((lx, 4.2, lz))
BULBS.append((14.0, 3.3, 32.5))                                                    # the pump house
BULBS.append((51.0, 2.8, 11.0))                                                    # the gatehouse

# ================================================================================================= THE MIRROR (z)
hz = NZ // 2
g[:, :, hz:] = g[:, :, hz - 1::-1]
half = g[:, :, hz:]                                                                 # spawn A's colours
for k in range(3):
    half[half == 1 + MID['blue'] * 3 + k] = 1 + MID['red'] * 3 + k

# ============================================================================ THE CENTRE: THE DISTILLATION COLUMN
CXc, CZc = 40.0, 56.0
for k, rr in enumerate((3.2, 2.8)):
    cyl(CXc, CZc, rr, k * 0.6, (k + 1) * 0.6, 'concrete', pat='panel')              # its plinth: two steps of cover
cyl(CXc, CZc, 1.7, 1.2, 3.0, 'steel', pat='flat')                                     # the skirt
box(CXc - 0.5, CXc + 0.5, CZc - 1.8, CZc - 1.5, 1.2, 2.6, None)                       # an access hole in it
cyl(CXc, CZc, 1.55, 3.0, 18.0, 'silver', pat='band')                                  # the column
for k in range(6):
    cyl(CXc, CZc, 1.55 - k * 0.25, 18.0 + k * 0.1, 18.1 + k * 0.1, 'silver', pat='band')
cyl(CXc, CZc, 0.25, 18.6, 19.6, 'steel', pat='flat')
for py in (7.0, 12.5):                                                                # ring platforms with railings
    cyl(CXc, CZc, 2.9, py, py + 0.1, 'steel', r_in=1.55, pat='grate')
    cyl(CXc, CZc, 2.9, py + 0.9, py + 1.0, 'paint', r_in=2.8, pat='flat')
    for a in np.arange(0, 2 * math.pi, math.pi / 6):
        px_, pz_ = CXc + 2.85 * math.cos(a), CZc + 2.85 * math.sin(a)
        box(px_ - 0.05, px_ + 0.05, pz_ - 0.05, pz_ + 0.05, py, py + 1.0, 'paint', 'flat')
ladder_cage(CXc + 1.55, CZc, 3.0, 17.8)
for (oy, oz, m) in ((15.0, 1, 'red'), (9.0, -1, 'paint'), (4.5, 1, 'green')):          # lines off it, down to the street
    pipe_z(CXc - 1.2, oy, CZc + (1.5 if oz > 0 else -6.0), CZc + (6.0 if oz > 0 else -1.5), 0.25, m, flange=0)
# its reflux drum and pump: cover on the column's west side
pipe_z(34.0, 1.4, 53.5, 58.5, 0.9, 'silver', flange=0)
for sz in (54.0, 58.0):
    box(33.4, 34.6, sz - 0.2, sz + 0.2, 0, 0.6, 'concrete', 'flat')
cyl(36.0, 56.0, 0.5, 0, 0.9, 'blue', pat='flat'); pipe_x(56.0, 0.5, 34.6, 35.6, 0.15, 'blue', flange=0)
# a pipe bridge across the centre street, east of the column -- something to duck under, a beam to hear footsteps on
for pz in (52.0, 60.0):
    box(46.2, 46.6, pz, pz + 0.4, 0, 5.4, 'steel', 'flat'); box(46.2, 46.6, pz, pz + 0.4, 0, 0.5, 'concrete', 'flat')
box(46.0, 46.8, 52.0, 60.4, 5.0, 5.4, 'steel', 'flat')
for i, (px, m) in enumerate(((46.4, 'silver'),)):
    pipe_z(px, 5.8, 46.0, 66.0, 0.35, m, flange=0) if False else None
# planters at the centre's corners: low cover, a little green in the steel
for (px, pz) in ((30.6, 51.0), (30.6, 59.4), (48.6, 51.0), (48.6, 59.4)):
    box(px - 0.8, px + 0.8, pz - 0.6, pz + 0.6, 0, 0.6, 'concrete', 'flat')
    shrub(px, pz, 0.7, 1.4)
hazard(37.0, 43.0, 59.4, 59.8); hazard(37.0, 43.0, 52.2, 52.6)

# ===================================================================== PER-SIDE DRESSING (after the mirror: not balanced)
crate(13.6, 66.0); crate(14.9, 66.3, 1.0); drums(12.0, 70.0, 2, 2, mats=('green', 'orange'))     # A side's quay clutter
car(10.8, 79.0, 'paint', -1) if False else None
box(60.0, 61.6, 66.0, 67.2, 0, 1.0, 'wood', 'plank_v'); box(60.2, 61.4, 66.2, 67.0, 1.0, 1.6, 'wood', 'plank_v')
shrub(1.5, 80.0, 1.0, 1.2); shrub(1.5, 30.0, 0.9, 1.1)
cylinders(57.0, 72.4, 3, 'red')

# ============================================================================================== THE PERIMETER WALL
PW = 4.2
for (a, b, c, d) in ((0, W_M, 0, 0.6), (0, W_M, L_M - 0.6, L_M), (0, 0.6, 0, L_M), (W_M - 0.6, W_M, 0, L_M)):
    box(a, b, c, d, -1.4, PW, 'concrete', 'panel'); box(a, b, c, d, PW, PW + 0.15, 'trim', 'flat')
for pz in np.arange(4.0, L_M - 2, 4.0):
    box(0.6, 0.8, pz - 0.2, pz + 0.2, 0, PW, 'conc2', 'flat'); box(W_M - 0.8, W_M - 0.6, pz - 0.2, pz + 0.2, 0, PW, 'conc2', 'flat')
    box(0.0, 0.2, pz - 0.05, pz + 0.05, PW, PW + 1.4, 'steel', 'flat'); box(W_M - 0.2, W_M, pz - 0.05, pz + 0.05, PW, PW + 1.4, 'steel', 'flat')
net(0.0, 0.1, 0, L_M, PW + 0.15, PW + 1.4); net(W_M - 0.1, W_M, 0, L_M, PW + 0.15, PW + 1.4)            # the fence on top
for px in np.arange(4.0, W_M - 2, 4.0):
    box(px - 0.05, px + 0.05, 0.0, 0.2, PW, PW + 1.4, 'steel', 'flat'); box(px - 0.05, px + 0.05, L_M - 0.2, L_M, PW, PW + 1.4, 'steel', 'flat')
net(0, W_M, 0.0, 0.1, PW + 0.15, PW + 1.4); net(0, W_M, L_M - 0.1, L_M, PW + 0.15, PW + 1.4)
for (bx, bz) in ((26.0, 0.6), (26.0, L_M - 0.8)):                                    # the team colours on the back walls, again
    pass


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


vgrid = np.transpose(g, (0, 2, 1))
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
print('wrote %s -- %d x %d x %d voxels (%.0f x %.0f x %.1f m), %d pieces, %.1f MB, %d solid, %d colours used'
      % (OUT, VX, VY, VZ, VX * V, VY * V, VZ * V, len(pieces), os.path.getsize(OUT) / 1e6, int((g > 0).sum()),
         len(np.unique(g)) - 1))

with open(MAPSFILE, 'w', newline='\n') as f:
    f.write('# fps.bat\'s map, in grid VOXELS: name x0 z0 x1 z1 -- written by tools/fps_map3.py (do not hand-edit)\n')
    f.write('%s 0 0 %d %d\n' % (NAME, NX, NZ))
with open(os.path.splitext(OUT)[0] + '.bulbs', 'w', newline='\n') as f:
    f.write("# fps.bat's lamps: map x y z (metres from the map's corner, y above its ground) -- tools/fps_map3.py\n")
    for (lx, ly, lz) in BULBS:
        f.write('%s %.2f %.2f %.2f\n' % (NAME, lx, ly, lz))
        f.write('%s %.2f %.2f %.2f\n' % (NAME, lx, ly, L_M - lz))
print('wrote', MAPSFILE, 'and %d lamps' % (2 * len(BULBS)))

first = np.argmax(g[:, ::-1, :] > 0, axis=1)
flat = np.take_along_axis(g[:, ::-1, :], first[:, None, :], 1)[:, 0, :]
hgt = (NY - 1 - first).astype(np.float32)
img = np.zeros(flat.shape + (3,), dtype=np.float32)
hit = flat > 0
img[hit] = np.array(PAL, dtype=np.float32)[flat[hit] - 1]
img *= (0.7 + 0.5 * np.clip((hgt - GROUND) / 100.0, 0, 1))[:, :, None]
plan = np.transpose(np.clip(img, 0, 255).astype(np.uint8), (1, 0, 2))[::-1]
Image.fromarray(plan).save(os.path.splitext(OUT)[0] + '_preview.png')
print('preview', os.path.splitext(OUT)[0] + '_preview.png')
