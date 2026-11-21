"""fps_map9.py -- "SPLASHDOWN": fps.bat's map, a tropical outdoor WATERPARK made for a shooter (user 2026-11-14: "restart
on fps.bat. I want you to design a high quality waterpark perfect for a fps game. just remove the current fps map and
begin").

    py -3 tools/fps_map9.py        -> source/levels/waterpark/waterpark_map.npz (+ waterpark_plan.png) and fpsmaps.bulbs/.trees
    py -3 tools/fps_maps.py        -> fpsmaps.vox (the waterpark FIRST, the platform + bus after)

THE PLAN (100 x 100 m, x east, z north; spawns at the SOUTH gate and the NORTH service yard):
  middle  -- the WAVE POOL, a kidney 36 x 24 m with a beach entry from the south (dry to 1.8 m deep over 11 m): the open,
             dangerous middle; lifeguard towers, rows of loungers and umbrellas round it for cover
  west    -- the LAZY RIVER, a winding loop 4 m wide and 1 m deep round an island of palms and a cabana, two wooden
             bridges over it: the organic lane
  east    -- the SLIDE TOWER: three platforms (4.2 / 8.4 / 12.6 m) on blue steel, the stairs wrapping round it outside,
             railings, a striped roof -- the vantage; the 14 m orange SPIRAL beside it down into the splash pool; the kids'
             splash zone south of it with the kids' slide and floaties
  south   -- the entrance plaza: ticket kiosk, turnstiles, the CHANGING ROOMS (walk-in, lit) beside it
  north   -- the SNACK BAR (walk-in counter, striped awning) with picnic tables and umbrellas, and the pump house in the
             service yard
  round   -- a 3 m stucco wall with a teal band, palms along it
POOLS ARE REAL WATER: one sentinel colour, (2,104,200), becomes the engine's water (World::buildLevelPalette) -- a sheet one
voxel thick under the coping, AIR down to the tiled floor (the floor seen through it; player.h levelLakeAt swims you).
THE ASSETS (CC-BY 4.0, Sketchfab, game/assets/level/CREDITS.txt) voxelised with their textures by compound_assets.py into
source/levels/waterpark/cache: coconut palms, beach umbrella, lifeguard tower, loungers, duck floatie, picnic table,
kids' pool slide, kiosk, cabana (cropped off its beach), the spiral slide (untextured: painted orange).
"""
import os
import sys

import numpy as np
from PIL import Image
from scipy import ndimage

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import fps_map7 as m7  # noqa: E402

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
SRC = os.path.join(ROOT, 'source', 'levels', 'waterpark')
CACHE = os.path.join(SRC, 'cache')
LEVEL = os.path.join(ROOT, 'game', 'assets', 'level')
m7.CACHE = CACHE
V = 0.1
W_M = 100.0
NX = NZ = int(W_M / V)
NY = 230
DECK = 24                 # rows 0..DECK-1 solid: the deck's top face is at 2.4 m; pools are cut down into it (1.6 was too
                          # thin: the wave pool's 1.8 m deep end went under the grid's floor and its slice wrapped -- dry)
GROUND = DECK             # (fps_maps' GROUND: the row you stand on)
WATER_RGB = (2, 104, 200)
KCOL = 46                 # the models' shared colours
rng = np.random.default_rng(5)

# ---------------------------------------------------------------------------------------------------- the named colours
NAMED = {
    'soil': (120, 112, 100), 'paver1': (214, 200, 176), 'paver2': (202, 188, 164), 'paver3': (224, 212, 190),
    'joint': (160, 150, 134), 'coping': (240, 238, 230), 'tile1': (150, 214, 226), 'tile2': (128, 198, 214),
    'tileline': (96, 170, 196), 'lane': (24, 70, 150), 'grass1': (88, 150, 62), 'grass2': (100, 164, 70),
    'grass3': (76, 136, 56), 'stucco': (238, 226, 204), 'band': (0, 160, 160), 'band2': (250, 120, 60),
    'steel': (30, 110, 200), 'grate': (150, 156, 162), 'rail': (240, 240, 240), 'roofA': (240, 70, 60),
    'roofB': (250, 230, 80), 'wood': (150, 104, 66), 'wood2': (124, 84, 52), 'wallw': (246, 246, 242),
    'wallt': (60, 190, 200), 'floor': (190, 196, 200), 'dark': (60, 62, 66), 'awnA': (240, 60, 110),
    'awnB': (255, 255, 255), 'sand': (232, 214, 170), 'sand2': (220, 200, 156), 'orange': (250, 110, 30),
    'yellow': (252, 210, 40), 'counter': (200, 80, 40), 'metal': (170, 174, 180), 'drum': (40, 120, 190),
    'hedge': (54, 110, 50), 'hedge2': (64, 124, 58),
}
NAMES = list(NAMED)
IX = {n: i + 1 for i, n in enumerate(NAMES)}      # 1-based; the water and the models' colours after
WATER_I = len(NAMES) + 1

G = np.zeros((NX, NY, NZ), np.uint8)
MODEL_P, MODEL_C = [], []          # model voxels (x, y, z) and their rgb -- coloured after the k-means
TREES_OUT, BULBS = [], []


def mi(xm):
    return int(round(xm / V))


def box(x0, y0, z0, x1, y1, z1, c):
    """metres, half-open; y is metres over the grid's bottom"""
    G[max(0, mi(x0)):mi(x1), max(0, mi(y0)):mi(y1), max(0, mi(z0)):mi(z1)] = IX[c] if isinstance(c, str) else c


def smooth01(x):
    x = np.clip(x, 0.0, 1.0)
    return x * x * (3 - 2 * x)


X, Z = np.meshgrid((np.arange(NX) + 0.5) * V, (np.arange(NZ) + 0.5) * V, indexing='ij')
TOP = DECK * V            # the deck's surface, metres


# ---------------------------------------------------------------------------------------------------- the ground: deck
def deck():
    G[:, :DECK, :] = IX['soil']
    # 0.6 m pavers in three tones, a joint line round each
    ix, iz = np.arange(NX)[:, None], np.arange(NZ)[None, :]
    cell = ((ix // 6) * 7 + (iz // 6) * 13) % 3
    top = np.where(cell == 0, IX['paver1'], np.where(cell == 1, IX['paver2'], IX['paver3'])).astype(np.uint8)
    top[(ix % 6 == 0) | (iz % 6 == 0)] = IX['joint']
    G[:, DECK - 1, :] = top


def lawn(mask):
    n = rng.random(mask.shape)
    c = np.where(n < 0.4, IX['grass1'], np.where(n < 0.75, IX['grass2'], IX['grass3'])).astype(np.uint8)
    G[:, DECK - 1, :][mask] = c[mask]


# ---------------------------------------------------------------------------------------------------- pools
def pool(mask, depth_m, coping=True, lanes=False, beach=None):
    """mask: the pool's columns; depth_m a number or an (NX, NZ) field; the floor tiled, walls tiled, a water sheet at the
    surface, a coping round it"""
    depth = np.where(mask, depth_m, 0.0) if np.isscalar(depth_m) else np.where(mask, depth_m, 0.0)
    dv = np.round(depth / V).astype(np.int32)
    surf_row = DECK - 2                      # the water's voxel (its top face 0.1 m under the deck's)
    floor_top = np.maximum(1, surf_row - dv)  # the floor's top solid row (never under the grid's floor)
    ix, iz = np.nonzero(mask)
    for x, z in zip(ix, iz):
        ft = floor_top[x, z]
        G[x, ft + 1:DECK, z] = 0             # out to the air
        if dv[x, z] >= 1:
            G[x, surf_row, z] = WATER_I      # the sheet
        if ft + 1 <= surf_row - 1 and dv[x, z] >= 1:
            pass
        # the floor's tiles
        t = IX['tile1'] if ((x // 5 + z // 5) % 2) else IX['tile2']
        if x % 5 == 0 or z % 5 == 0:
            t = IX['tileline']
        if lanes and (z % 50 in (24, 25, 26)) and dv[x, z] > 10:
            t = IX['lane']
        G[x, max(0, ft), z] = t
    # the walls: every solid voxel beside the pool's air, under the deck -- tiled
    air = np.zeros((NX, NZ), bool)
    air[mask] = True
    ring = ndimage.binary_dilation(air, iterations=1) & ~air
    rx, rz = np.nonzero(ring)
    for x, z in zip(rx, rz):
        G[x, DECK - 6:DECK - 1, z] = np.where(G[x, DECK - 6:DECK - 1, z] > 0, IX['tile2'], 0)
    if coping:
        cop = ndimage.binary_dilation(air, iterations=4) & ~air
        G[:, DECK - 1, :][cop] = IX['coping']


# ---------------------------------------------------------------------------------------------------- structures
def railing(x0, z0, x1, z1, y, h=1.05, c='rail'):
    """posts every metre and a top rail between (x0,z0) and (x1,z1) at floor height y (m)"""
    n = int(max(abs(x1 - x0), abs(z1 - z0)) / V) + 1
    for k in range(n):
        t = k / max(1, n - 1)
        x, z = x0 + (x1 - x0) * t, z0 + (z1 - z0) * t
        if k % 10 == 0 or k == n - 1:
            box(x, y, z, x + 0.1, y + h, z + 0.1, c)
        box(x, y + h - 0.1, z, x + 0.1, y + h, z + 0.1, c)
        box(x, y + 0.5, z, x + 0.1, y + 0.6, z + 0.1, c)


def stairs(x0, z0, axis, sign, width, y0, y1, c='grate', side_c='steel'):
    """a flight from (x0, z0) at height y0 up to y1, running along `axis` ('x' or 'z') in `sign` direction, `width` m
    across; 0.2 m risers on 0.3 m treads, a stringer and a rail each side"""
    steps = int(round((y1 - y0) / 0.2))
    for s in range(steps):
        a = s * 0.3
        h = y0 + (s + 1) * 0.2
        if axis == 'x':
            xa = x0 + sign * a
            xs = (xa, xa + 0.3) if sign > 0 else (xa - 0.3, xa)
            box(xs[0], h - 0.2, z0, xs[1], h, z0 + width, c)
            box(xs[0], h - 0.4, z0 - 0.1, xs[1], h + 0.1, z0, side_c)
            box(xs[0], h - 0.4, z0 + width, xs[1], h + 0.1, z0 + width + 0.1, side_c)
        else:
            za = z0 + sign * a
            zs = (za, za + 0.3) if sign > 0 else (za - 0.3, za)
            box(x0, h - 0.2, zs[0], x0 + width, h, zs[1], c)
            box(x0 - 0.1, h - 0.4, zs[0], x0, h + 0.1, zs[1], side_c)
            box(x0 + width, h - 0.4, zs[0], x0 + width + 0.1, h + 0.1, zs[1], side_c)
    run = steps * 0.3
    if axis == 'x':
        xe = x0 + sign * run
        railing(min(x0, xe), z0 - 0.1, max(x0, xe), z0 - 0.1, y0 + 0.2) if False else None
    return run


def tower(x0, z0, size=7.0):
    """the slide tower: corner columns, three grated platforms, the stairs wrapping round it outside (south face up east,
    east face up north, north face up west), railings, a striped roof"""
    x1, z1 = x0 + size, z0 + size
    levels = [TOP + 4.2, TOP + 8.4, TOP + 12.6]
    for cx, cz in ((x0, z0), (x1 - 0.4, z0), (x0, z1 - 0.4), (x1 - 0.4, z1 - 0.4)):
        box(cx, TOP, cz, cx + 0.4, levels[-1] + 3.2, cz + 0.4, 'steel')
    for i, y in enumerate(levels):
        box(x0, y - 0.3, z0, x1, y, z1, 'grate')
        box(x0, y - 0.5, z0, x1, y - 0.3, z0 + 0.2, 'steel')
        box(x0, y - 0.5, z1 - 0.2, x1, y - 0.3, z1, 'steel')
    # flight 1: along the south face, outside it, rising east to platform 1
    w = 1.3
    stairs(x0 - 0.3, z0 - w - 0.1, 'x', +1, w, TOP, levels[0])
    box(x1 - 0.5, levels[0] - 0.3, z0 - w - 0.1, x1 + w + 0.1, levels[0], z0, 'grate')      # its landing, the SE corner
    # flight 2: along the east face, rising north from that landing to platform 2
    stairs(x1 + 0.1, z0 - 0.3, 'z', +1, w, levels[0], levels[1])
    box(x1, levels[1] - 0.3, z1 - 0.5, x1 + w + 0.1, levels[1], z1 + w + 0.1, 'grate')      # the NE landing
    # flight 3: along the north face, rising west to the top
    stairs(x1 + 0.3, z1 + 0.1, 'x', -1, w, levels[1], levels[2])
    box(x0 - w - 0.1, levels[2] - 0.3, z1, x0 + 0.5, levels[2], z1 + w + 0.1, 'grate')      # the NW landing
    # railings round each platform (the stair sides left open where a flight arrives)
    for y in levels:
        railing(x0, z0, x0, z1, y)
        if y != levels[0]:
            railing(x0, z0, x1, z0, y)
    railing(x1, z1, x0, z1, levels[0])
    # the roof: a striped canopy on the columns
    yr = levels[-1] + 3.0
    for k in range(int(size / 0.5) + 2):
        box(x0 - 0.5 + k * 0.5, yr, z0 - 0.5, x0 + k * 0.5, yr + 0.3, z1 + 0.5, 'roofA' if k % 2 else 'roofB')
    return levels


def building(x0, z0, x1, z1, h, wall='wallw', band='wallt', doors=(), roof='stucco', lamps=1):
    """a walk-in block: 0.3 m walls with a coloured band, doorways (side, along 0..1, width), a flat roof with a parapet,
    a tiled floor, `lamps` lamps inside"""
    box(x0, TOP, z0, x1, TOP + h, z1, wall)
    box(x0 + 0.3, TOP, z0 + 0.3, x1 - 0.3, TOP + h - 0.3, z1 - 0.3, 0)             # hollow
    G[mi(x0 + 0.3):mi(x1 - 0.3), DECK - 1, mi(z0 + 0.3):mi(z1 - 0.3)] = IX['floor']
    box(x0, TOP + 1.0, z0, x1, TOP + 1.3, z0 + 0.3, band); box(x0, TOP + 1.0, z1 - 0.3, x1, TOP + 1.3, z1, band)
    box(x0, TOP + 1.0, z0, x0 + 0.3, TOP + 1.3, z1, band); box(x1 - 0.3, TOP + 1.0, z0, x1, TOP + 1.3, z1, band)
    box(x0, TOP + h, z0, x1, TOP + h + 0.3, z1, roof)
    box(x0, TOP + h + 0.3, z0, x1, TOP + h + 0.7, z0 + 0.2, band); box(x0, TOP + h + 0.3, z1 - 0.2, x1, TOP + h + 0.7, z1, band)
    box(x0, TOP + h + 0.3, z0, x0 + 0.2, TOP + h + 0.7, z1, band); box(x1 - 0.2, TOP + h + 0.3, z0, x1, TOP + h + 0.7, z1, band)
    for side, along, width in doors:
        if side in ('s', 'n'):
            c = x0 + (x1 - x0) * along
            zz = (z0 - 0.1, z0 + 0.4) if side == 's' else (z1 - 0.4, z1 + 0.1)
            box(c - width / 2, TOP, zz[0], c + width / 2, TOP + 2.4, zz[1], 0)
        else:
            c = z0 + (z1 - z0) * along
            xx = (x0 - 0.1, x0 + 0.4) if side == 'w' else (x1 - 0.4, x1 + 0.1)
            box(xx[0], TOP, c - width / 2, xx[1], TOP + 2.4, c + width / 2, 0)
    for k in range(lamps):
        t = (k + 0.5) / lamps
        BULBS.append((x0 + (x1 - x0) * t, h - 0.5, (z0 + z1) / 2))


# ---------------------------------------------------------------------------------------------------- the models
ASSETS = {}


def asset(name, scale=1.0, **kw):
    if name not in ASSETS:
        if name == 'cabana_c':
            d = np.load(os.path.join(CACHE, 'cabana.npz'))
            v, c = d['vox'].astype(np.int64), d['rgb']
            k = (v[:, 0] >= 96) & (v[:, 0] < 137) & (v[:, 2] >= 214) & (v[:, 2] < 256) & (v[:, 1] >= 16)
            np.savez_compressed(os.path.join(CACHE, 'cabana_c.npz'), vox=v[k].astype(np.int16), rgb=c[k])
        ASSETS[name] = m7.load_asset(name, scale, **kw)
    return ASSETS[name]


def place(name, cx, cz, yaw=0.0, y=None, sink=0.0, tree=False, **kw):
    occ, col = asset(name, **kw)
    sx, sy, sz = occ.shape
    th = np.radians(yaw)
    c, s = np.cos(th), np.sin(th)
    R = int(np.ceil(0.5 * np.hypot(sx, sz))) + 1
    gx0, gz0 = mi(cx) - R, mi(cz) - R
    tx, tz = np.meshgrid(np.arange(2 * R + 1), np.arange(2 * R + 1), indexing='ij')
    rx, rz = (tx - R + 0.5), (tz - R + 0.5)
    ux = c * rx + s * rz + sx / 2.0
    uz = -s * rx + c * rz + sz / 2.0
    ix, iz = np.floor(ux).astype(int), np.floor(uz).astype(int)
    ok = (ix >= 0) & (ix < sx) & (iz >= 0) & (iz < sz)
    gx, gz = tx + gx0, tz + gz0
    ok &= (gx >= 0) & (gx < NX) & (gz >= 0) & (gz < NZ)
    ix, iz, gx, gz = ix[ok], iz[ok], gx[ok], gz[ok]
    base = (DECK if y is None else mi(y)) - mi(sink)
    pts, cols = [], []
    for j in range(sy):
        on = occ[ix, j, iz]
        if not on.any():
            continue
        yy = base + j
        if yy < 0 or yy >= NY:
            continue
        pts.append(np.stack([gx[on], np.full(int(on.sum()), yy), gz[on]], 1))
        cols.append(col[ix[on], j, iz[on]])
    MODEL_P.append(np.concatenate(pts).astype(np.int32))
    MODEL_C.append(np.concatenate(cols).astype(np.uint8))
    if tree:
        TREES_OUT.append((mi(cx), mi(cz), base, sy, int(0.5 * max(sx, sz)) + 2))


def orange(rgb):
    lum = np.clip(rgb.mean(1) / 160.0, 0.6, 1.15)
    return np.array([250.0, 110.0, 30.0])[None, :] * lum[:, None]


# ---------------------------------------------------------------------------------------------------- THE MAP
def main():
    deck()
    # -- the lawns: the lazy river's island and the beds along the wall
    edge = np.minimum.reduce([X, Z, W_M - X, W_M - Z])
    lawn((edge > 0.3) & (edge < 4.5))
    # -- THE LAZY RIVER: a closed winding loop round the island (west)
    t = np.linspace(0, 2 * np.pi, 400, endpoint=False)
    rr = 1.0 + 0.12 * np.sin(3 * t + 0.6) + 0.07 * np.sin(5 * t)
    lx, lz = 21.0 + 11.5 * rr * np.cos(t), 52.0 + 27.0 * rr * np.sin(t)
    m = np.zeros((NX, NZ), bool)
    m[np.clip((lx / V).astype(int), 0, NX - 1), np.clip((lz / V).astype(int), 0, NZ - 1)] = True
    # (the loop drawn densely, then 2 m round it)
    tt = np.linspace(0, 2 * np.pi, 6000, endpoint=False)
    rr2 = 1.0 + 0.12 * np.sin(3 * tt + 0.6) + 0.07 * np.sin(5 * tt)
    lx2, lz2 = 21.0 + 11.5 * rr2 * np.cos(tt), 52.0 + 27.0 * rr2 * np.sin(tt)
    m[:] = False
    m[np.clip((lx2 / V).astype(int), 0, NX - 1), np.clip((lz2 / V).astype(int), 0, NZ - 1)] = True
    river = ndimage.distance_transform_edt(~m) * V <= 2.0
    # the island inside the loop: grass
    filled = ndimage.binary_fill_holes(river)
    island = filled & ~river
    lawn(island)
    pool(river, 1.0)
    # two wooden bridges over the river (east and north-west), 2.6 m wide, arched 0.6 m
    for (bx, bz, ax) in ((21.0 + 11.5 * 1.07, 52.0, 'x'), (21.0, 52.0 - 27.0 * 0.95, 'z')):
        L = 7.0
        for k in range(int(L / V)):
            u = k * V - L / 2
            yb = TOP + 0.6 * (1 - (2 * u / L) ** 2)
            if ax == 'x':
                box(bx + u, yb - 0.25, bz - 1.3, bx + u + V, yb, bz + 1.3, 'wood' if k % 3 else 'wood2')
                box(bx + u, yb, bz - 1.3, bx + u + V, yb + (1.0 if k % 8 == 0 else 0.0), bz - 1.2, 'wood2')
                box(bx + u, yb + 0.9, bz - 1.3, bx + u + V, yb + 1.0, bz - 1.2, 'wood2')
                box(bx + u, yb, bz + 1.2, bx + u + V, yb + (1.0 if k % 8 == 0 else 0.0), bz + 1.3, 'wood2')
                box(bx + u, yb + 0.9, bz + 1.2, bx + u + V, yb + 1.0, bz + 1.3, 'wood2')
            else:
                box(bx - 1.3, yb - 0.25, bz + u, bx + 1.3, yb, bz + u + V, 'wood' if k % 3 else 'wood2')
                box(bx - 1.3, yb, bz + u, bx - 1.2, yb + (1.0 if k % 8 == 0 else 0.0), bz + u + V, 'wood2')
                box(bx - 1.3, yb + 0.9, bz + u, bx - 1.2, yb + 1.0, bz + u + V, 'wood2')
                box(bx + 1.2, yb, bz + u, bx + 1.3, yb + (1.0 if k % 8 == 0 else 0.0), bz + u + V, 'wood2')
                box(bx + 1.2, yb + 0.9, bz + u, bx + 1.3, yb + 1.0, bz + u + V, 'wood2')
    # -- THE WAVE POOL: a kidney in the middle, the beach entry from the south
    cxw, czw = 55.0, 54.0
    a = ((X - cxw) / 18.0) ** 2 + ((Z - czw) / 12.0) ** 2
    bite = ((X - (cxw - 2.0)) / 7.0) ** 2 + ((Z - (czw + 13.0)) / 5.5) ** 2
    wave = (a < 1.0) & (bite > 1.0) & ~ndimage.binary_dilation(river, iterations=40)
    depth = np.clip(1.8 * smooth01((Z - (czw - 12.0)) / 11.0), 0.0, 1.8)
    pool(wave, depth, lanes=True)
    # the beach: sand on the shallow end's deck
    beach = ndimage.binary_dilation(wave, iterations=25) & ~wave & (Z < czw - 4.0) & (np.abs(X - cxw) < 17)
    n = rng.random((NX, NZ))
    G[:, DECK - 1, :][beach] = np.where(n[beach] < 0.5, IX['sand'], IX['sand2'])
    # -- THE SLIDE TOWER (east) and the splash pool under the spiral
    tx0, tz0 = 82.0, 58.0
    tower(tx0, tz0)
    # (EAST of the tower: the bridge to its top crosses the east stairs 4 m over them -- north, it met the top flight
    #  at head height)
    splash = ((X - 94.0) ** 2 + (Z - 61.5) ** 2) < 4.8 ** 2
    pool(splash, 1.3)
    place('spiral', 94.0, 61.5, 0.0, repaint=orange)
    box(tx0 + 7.0, TOP + 12.3, 60.8, 90.6, TOP + 12.6, 62.2, 'grate')
    railing(tx0 + 7.0, 60.8, 90.6, 60.8, TOP + 12.6)
    railing(tx0 + 7.0, 62.2, 90.6, 62.2, TOP + 12.6)
    # -- the kids' splash zone (south-east): shallow, the kids' slide, floaties
    kids = ((X - 80.0) / 9.0) ** 2 + ((Z - 30.0) / 7.0) ** 2 < 1.0
    pool(kids, 0.4)
    place('poolslide', 80.0, 32.0, 90.0, y=TOP - 0.4)
    place('floatie', 76.0, 28.0, 30.0, y=TOP - 0.25)
    place('floatie', 52.0, 58.0, 200.0, y=TOP - 0.25)
    place('floatie', 60.0, 50.0, 80.0, y=TOP - 0.25)
    # -- THE CHANGING ROOMS (south-west, walk-in) and the entrance plaza (south)
    building(6.0, 6.0, 22.0, 15.0, 3.6, doors=[('n', 0.25, 1.6), ('n', 0.75, 1.6), ('e', 0.5, 1.6)], lamps=2)
    box(13.8, TOP, 6.3, 14.2, TOP + 2.2, 14.7, 'wallt')                       # the partition
    box(13.8, TOP, 9.6, 14.2, TOP + 2.2, 11.2, 0)                             # (its doorway)
    for k in range(4):                                                        # benches
        box(7.0 + k * 3.5, TOP, 6.6, 9.0 + k * 3.5, TOP + 0.45, 7.2, 'wood')
    place('kiosk', 40.0, 6.0, 180.0)
    for k in range(5):                                                        # the turnstiles
        box(46.0 + k * 2.0, TOP, 9.0, 46.3 + k * 2.0, TOP + 1.0, 10.4, 'metal')
        box(46.0 + k * 2.0, TOP + 0.9, 9.0, 47.2 + k * 2.0, TOP + 1.0, 9.1, 'metal')
    # -- THE SNACK BAR (north) with picnic tables and umbrellas; the pump house in the service yard
    building(54.0, 80.0, 68.0, 88.0, 3.4, wall='stucco', band='band2', doors=[('w', 0.5, 1.6), ('e', 0.5, 1.6)], lamps=2)
    box(56.0, TOP + 1.1, 79.8, 66.0, TOP + 2.6, 80.4, 0)                      # the serving window
    box(56.0, TOP, 80.3, 66.0, TOP + 1.1, 81.2, 'counter')                    # the counter
    for k in range(10):                                                       # the awning
        box(54.0 + k * 1.4, TOP + 2.7, 77.4, 54.0 + (k + 1) * 1.4, TOP + 2.9, 80.0, 'awnA' if k % 2 else 'awnB')
    for (px, pz, yw) in ((50.0, 74.0, 10), (57.0, 72.0, -20), (64.0, 73.0, 35), (71.0, 75.0, 5)):
        place('picnic', px, pz, yw)
        place('umbrella', px + 0.4, pz + 0.3, yw)
    building(44.0, 90.0, 52.0, 96.0, 3.2, wall='stucco', band='band', doors=[('s', 0.5, 1.6)], lamps=1)
    for k in range(5):                                                        # the chemical drums
        x_, z_ = 56.0 + (k % 3) * 1.0, 92.0 + (k // 3) * 1.0
        box(x_, TOP, z_, x_ + 0.7, TOP + 1.0, z_ + 0.7, 'drum')
    # -- round the wave pool: lifeguard towers, loungers, umbrellas
    place('lifeguard', 38.0, 46.0, 90.0)
    place('lifeguard', 76.0, 55.0, -90.0)
    for k in range(7):
        x_ = 40.0 + k * 3.6
        place('chairs', x_, 37.0 + (k % 2) * 0.6, 180.0 + rng.uniform(-8, 8))
        if k % 2 == 0:
            place('umbrella', x_ + 1.6, 38.5, rng.uniform(0, 90))
    for k in range(4):
        place('chairs', 74.0 - k * 0.3, 44.0 + k * 3.4, 90.0 + rng.uniform(-8, 8))
    # -- the cabana on the island, palms everywhere
    place('cabana_c', 21.0, 52.0, 30.0)
    palms = [(17.0, 44.0), (25.0, 60.0), (19.0, 62.0), (24.0, 43.0), (16.0, 55.0)]          # the island
    palms += [(3.0, 30.0), (3.0, 70.0), (97.0, 40.0), (97.0, 90.0), (30.0, 97.0), (70.0, 97.0), (34.0, 3.0), (64.0, 3.0),
              (3.0, 92.0), (97.0, 12.0)]                                                    # along the wall
    palms += [(36.0, 64.0), (74.0, 48.0), (44.0, 30.0), (68.0, 32.0), (36.0, 22.0), (60.0, 20.0), (90.0, 50.0),
              (78.0, 70.0), (46.0, 78.0)]                                                   # the decks
    for px, pz in palms:
        # (a raised planter round each on the deck, 0.6 m, a seat and cover)
        if not island[mi(px), mi(pz)] and (3.5 < px < 96.5 and 3.5 < pz < 96.5):
            box(px - 1.2, TOP, pz - 1.2, px + 1.2, TOP + 0.6, pz + 1.2, 'coping')
            G[mi(px - 1.0):mi(px + 1.0), DECK + 5, mi(pz - 1.0):mi(pz + 1.0)] = IX['grass3']
            place('palm', px, pz, rng.uniform(0, 360), y=TOP + 0.6, tree=True)
        else:
            place('palm', px, pz, rng.uniform(0, 360), tree=True)
    # -- THE WALL round it: 3 m stucco, a teal band, hedges in front of it here and there
    for (x0, z0, x1, z1) in ((0, 0, W_M, 0.4), (0, W_M - 0.4, W_M, W_M), (0, 0, 0.4, W_M), (W_M - 0.4, 0, W_M, W_M)):
        box(x0, TOP, z0, x1, TOP + 3.0, z1, 'stucco')
        box(x0, TOP + 2.4, z0, x1, TOP + 2.7, z1, 'band')
    for (x0, z0, x1, z1) in ((0.4, 20, 1.6, 36), (0.4, 62, 1.6, 82), (98.4, 20, 99.6, 34), (98.4, 64, 99.6, 80),
                             (24, 98.4, 40, 99.6), (60, 98.4, 76, 99.6)):
        box(x0, TOP, z0, x1, TOP + 1.6, z1, 'hedge')
        box(x0, TOP + 1.6, z0, x1, TOP + 1.9, z1, 'hedge2')

    # ---------------------------------------------------------------- the models' colours: one k-means
    P = np.concatenate(MODEL_P)
    C = np.concatenate(MODEL_C).astype(np.float32)
    C = 229.5 * (C / 255.0) ** 1.35                      # (the level's exposure: fps_map7.tone)
    samp = C[rng.choice(len(C), min(300000, len(C)), replace=False)]
    cent = samp[rng.choice(len(samp), KCOL, replace=False)].copy()
    for _ in range(14):
        lab = np.concatenate([((samp[i:i + 50000, None, :] - cent[None]) ** 2).sum(2).argmin(1) for i in range(0, len(samp), 50000)])
        for k in range(KCOL):
            mm = samp[lab == k]
            if len(mm):
                cent[k] = mm.mean(0)
    lab = np.concatenate([((C[i:i + 200000, None, :] - cent[None]) ** 2).sum(2).argmin(1) for i in range(0, len(C), 200000)])
    G[P[:, 0], P[:, 1], P[:, 2]] = (WATER_I + 1 + lab).astype(np.uint8)
    cols = [m7.tone(NAMED[n]) for n in NAMES] + [WATER_RGB] + [tuple(int(round(v)) for v in c) for c in cent]
    print('palette: %d colours (%d named + water + %d k-means)' % (len(cols), len(NAMES), KCOL))
    spawn = (mi(50.0), mi(4.0))
    np.savez_compressed(os.path.join(SRC, 'waterpark_map.npz'), g=G, cols=np.array(cols, np.uint8), spawn=np.array(spawn),
                        ground=np.array(DECK))
    with open(os.path.join(LEVEL, 'fpsmaps.bulbs'), 'w', newline='\n') as f:
        f.write('# fps.bat\'s lamps (tools/fps_map9.py): map x y z -- metres from the map corner, y over its ground\n')
        for (x, y, z) in BULBS:
            f.write('waterpark %.2f %.2f %.2f\n' % (x, y, z))
    with open(os.path.join(LEVEL, 'fpsmaps.trees'), 'w', newline='\n') as f:
        f.write('# fps.bat\'s trees (tools/fps_map9.py): map x z foot_row height crown_radius -- grid voxels from the map corner\n')
        for t_ in TREES_OUT:
            f.write('waterpark %d %d %d %d %d\n' % t_)
    # the plan, top-down
    s = G > 0
    tp = np.where(s.any(1), NY - 1 - np.argmax(s[:, ::-1, :], axis=1), 0)
    flat = np.take_along_axis(G, tp[:, None, :], 1)[:, 0, :]
    pal = np.array([(20, 20, 22)] + cols, np.uint8)
    img = pal[flat] * (0.6 + 0.4 * (tp / float(NY)))[:, :, None]
    Image.fromarray(np.transpose(img.astype(np.uint8), (1, 0, 2))[::-1]).save(os.path.join(SRC, 'waterpark_plan.png'))
    print('wrote waterpark_map.npz, %d lamps, %d palms' % (len(BULBS), len(TREES_OUT)))


if __name__ == '__main__':
    main()
