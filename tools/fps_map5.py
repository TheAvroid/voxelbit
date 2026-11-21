"""fps_map5.py -- FPS.BAT'S MAP: THE PINE CLEARING -- natural procedural ground with run.bat's own pines on it, 64 x 64 m
(user 2026-11-09: "i WANT you to put run.bats pine trees on the field instead of the color blocks. also make the terrain
natural looking procedurally generated. same size as the c urrent map").

    py -3 tools/fps_map5.py      -> game/assets/level/fps5.vox + fps5.maps + fps5_preview.png

THE GROUND: rolling hills (value-noise fBm, four octaves, 32 m down to 4 m), made point-symmetric through the middle so
both ends fight on the same ground; the two spawn ends eased level; a berm rising round the edge with a rubble wall on
it (nothing walks off). Its top: GRASS -- pure green on purpose: World::loadLevel turns it into the wood's own grass
material and dressLevel grows its blades on it, as run.bat's -- pine-needle duff under the trees, dirt on the steep
and along a worn path, boulders.

THE TREES: run.bat's own pines (C:/voxelbit/library/trees -- pinegen's models, exported by engine/tools/export_trees),
one standing where each of fps4's coloured boxes stood (the designed cover spots, mirrored -- not a scatter), seated
0.3 m into the slope at the lowest ground under the trunk, their boughs below kClearM taken off so you walk under them.
Their colours folded into the level's table (it holds ~107): the needles' greens kept OFF the grass rule (a crown
would sprout blades) by lifting their blue to within 24 of their green.
"""
import glob
import math
import os
import struct

import numpy as np
from PIL import Image

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
NAME = 'fps5'
OUT = os.path.join(ROOT, 'game', 'assets', 'level', NAME + '.vox')
MAPSFILE = os.path.join(ROOT, 'game', 'assets', 'level', NAME + '.maps')
TREES = os.path.join(ROOT, 'library', 'trees')
V = 0.1
W_M = L_M = 64.0
NX, NZ = int(W_M / V), int(L_M / V)
BASE = 16                       # the level ground's row where the noise is 0 (1.6 m of ground under it for the dips)
NY = BASE + 32 + 196            # the berm's top + the tallest tree
MAX_AXIS = 256
KCLEAR = 2.4                    # no needles under this over a tree's foot (you walk under them)
rng = np.random.default_rng(20261109)

# ----------------------------------------------------------------------------------------------------- THE PALETTE
TERRAIN = {   # (the level's own colours, all OFF the grass rule -- in a level the wood's grass material draws WHITE
              #  (seen 11-09: a field of white blades) -- so the grass is ours: olive-green ground + voxel tufts)
    'grass': (92, 114, 56), 'grass2': (82, 104, 50), 'grass3': (104, 124, 62), 'blade': (96, 120, 54), 'blade2': (112, 132, 64),
    'duff': (104, 78, 50), 'duff2': (122, 92, 58), 'duff3': (86, 64, 42),
    'dirt': (120, 96, 70), 'dirt2': (100, 80, 60), 'soil': (82, 66, 50), 'deep': (96, 92, 86),
    'rock': (128, 126, 120), 'rock2': (108, 106, 102), 'rock3': (146, 142, 134),
}


def offgrass(c):
    """A colour the engine would make its grass (g > r + 24 and g > b + 24) pulled off it: the blue lifted."""
    r, g, b = c
    if g > r + 24 and g > b + 24:
        b = g - 20
    return (r, g, b)


# ----------------------------------------------------------------------------------------------- THE TREES' MODELS
def read_vox(p):
    b = open(p, 'rb').read()
    i, size, xyzi, pal = 20, None, None, None
    while i < len(b):
        cid = b[i:i + 4]
        n, m = struct.unpack('<ii', b[i + 4:i + 12])
        body = b[i + 12:i + 12 + n]
        if cid == b'SIZE' and size is None:
            size = struct.unpack('<iii', body[:12])
        elif cid == b'XYZI' and xyzi is None:
            k = struct.unpack('<i', body[:4])[0]
            xyzi = np.frombuffer(body[4:4 + 4 * k], np.uint8).reshape(k, 4)
        elif cid == b'RGBA':
            pal = np.frombuffer(body[:1024], np.uint8).reshape(256, 4)[:, :3].astype(np.int32)
        i += 12 + n
    return size, xyzi, pal


PICK = [   # (deck file, as library/trees/index.csv) medium Sierra conifers, 9-19 m
    '004_western-white-pine_11m', '008_red-fir_13m', '009_lodgepole-pine_09m', '020_lodgepole-pine_16m',
    '022_lodgepole-pine_16m', '026_lodgepole-pine_19m', '077_white-fir_18m', '090_ponderosa-pine_16m',
]
models = []
for stem in PICK:
    p = glob.glob(os.path.join(TREES, '*', stem + '.vox'))[0]
    size, xyzi, pal = read_vox(p)
    rgb = pal[np.maximum(xyzi[:, 3].astype(np.int32) - 1, 0)]          # (a .vox index i is palette entry i-1)
    xs, ys, zs = xyzi[:, 0].astype(np.int32), xyzi[:, 1].astype(np.int32), xyzi[:, 2].astype(np.int32)
    # the trunk's middle: the bottom 0.5 m's voxels
    low = zs < 5
    cx, cy = (xs[low].mean(), ys[low].mean()) if low.any() else (size[0] / 2, size[1] / 2)
    # the boughs under KCLEAR off (any voxel more than 0.35 m from the trunk's middle); the trunk itself stays
    keep = ~((zs < int(KCLEAR / V)) & (np.hypot(xs - cx, ys - cy) > 3.5))
    models.append(dict(name=stem, x=xs[keep] - int(round(cx)), y=ys[keep] - int(round(cy)), z=zs[keep],
                       rgb=rgb[keep], sz=size[2]))
    print('tree %-30s %6d voxels, %.1f m' % (stem, int(keep.sum()), size[2] * V))

# fold the trees' colours into the table: k-means over every voxel's colour (weighted by use), then off the grass rule
allrgb = np.concatenate([m['rgb'] for m in models]).astype(np.float32)
K = 84
cent = allrgb[rng.choice(len(allrgb), K, replace=False)]
for _ in range(12):
    d = ((allrgb[:, None, :] - cent[None, :, :]) ** 2).sum(2)
    lab = d.argmin(1)
    for k in range(K):
        sel = allrgb[lab == k]
        if len(sel):
            cent[k] = sel.mean(0)
TREECOL = [offgrass(tuple(int(round(v)) for v in c)) for c in cent]
NAMES = list(TERRAIN) + ['t%02d' % k for k in range(K)]
def tone(c):   # (the level's exposure: the ground's colours pulled down -- fps_map2's curve; the trees' are the wood's own)
    return tuple(int(round(229.5 * (v / 255.0) ** 1.35)) for v in c)


PAL = [tone(TERRAIN[n]) for n in TERRAIN] + TREECOL
assert len(PAL) <= 255
IDX = {n: i + 1 for i, n in enumerate(NAMES)}     # (the .vox's index: entry + 1)
for m in models:   # each voxel's nearest table colour
    c = m['rgb'].astype(np.float32)
    m['ix'] = (len(TERRAIN) + 1 + ((c[:, None, :] - cent[None, :, :]) ** 2).sum(2).argmin(1)).astype(np.uint8)

# ------------------------------------------------------------------------------------------------- THE GROUND
def value_noise(period_m, seed):
    """Smooth noise on the map's grid: random values every period_m, cosine-blended between."""
    r = np.random.default_rng(seed)
    n = int(W_M / period_m) + 2
    grid = r.uniform(-1.0, 1.0, (n, n))
    u = np.arange(NX) * V / period_m
    i0 = np.floor(u).astype(int)
    t = u - i0
    t = (1 - np.cos(t * math.pi)) * 0.5
    a = grid[i0][:, i0] * (1 - t)[None, :] + grid[i0][:, i0 + 1] * t[None, :]
    b = grid[i0 + 1][:, i0] * (1 - t)[None, :] + grid[i0 + 1][:, i0 + 1] * t[None, :]
    return a * (1 - t)[:, None] + b * t[:, None]       # [z, x]


h = (1.6 * value_noise(32.0, 1) + 0.8 * value_noise(16.0, 2) + 0.35 * value_noise(8.0, 3) + 0.12 * value_noise(4.0, 4))
h = 0.5 * (h + h[::-1, ::-1])                          # point-symmetric: both ends the same ground
zz, xx = np.meshgrid(np.arange(NZ) * V + 0.05, np.arange(NX) * V + 0.05, indexing='ij')
def smooth(e0, e1, v):
    t = np.clip((v - e0) / (e1 - e0), 0, 1)
    return t * t * (3 - 2 * t)
spawnFlat = np.maximum(smooth(16.0, 9.0, zz), smooth(48.0, 55.0, zz))      # 1 at the two ends
h = h * (1 - spawnFlat) + 0.0 * spawnFlat
edge = np.minimum(np.minimum(xx, W_M - xx), np.minimum(zz, L_M - zz))
h = h + 2.6 * np.clip(1.0 - edge / 6.0, 0, 1) ** 2                         # the berm
h = np.clip(h, -1.2, 3.0)
H = np.round(h / V).astype(np.int32)                                        # [z, x] rows over BASE
top = BASE + H                                                              # the ground's top row (solid below it)

g = np.zeros((NX, NY, NZ), dtype=np.uint8)
hz = lambda a, b, c: ((a * 73856093) ^ (b * 19349663) ^ (c * 83492791)) & 0xffff
# the soil column: deep grey stone, then soil, then the top voxel's material
cols_x, cols_z = np.meshgrid(np.arange(NX), np.arange(NZ), indexing='ij')   # [x, z]
topxz = top.T                                                                # [x, z]
yy = np.arange(NY)[None, :, None]
below = yy < topxz[:, None, :]
g[below] = IDX['deep']
soil = below & (yy >= (topxz - 4)[:, None, :])
g[soil] = IDX['soil']

# the surface's material
slope = np.hypot(*np.gradient(h, V))                                         # [z, x]
duffN = value_noise(3.0, 11) * 0.5 + value_noise(1.5, 12) * 0.3
gpick = hz(np.arange(NZ)[:, None] // 3, 5, np.arange(NX)[None, :] // 3) % 3
surf = np.array([IDX['grass'], IDX['grass2'], IDX['grass3']], np.uint8)[gpick]
isGrass = np.ones((NZ, NX), bool)
surf[slope > 0.55] = IDX['dirt']
isGrass[slope > 0.55] = False
# a worn path down the middle third, wandering
pathX = 32.0 + 6.0 * np.sin(zz / 11.0) + 2.0 * np.sin(zz / 3.7)
onPath = (np.abs(xx - pathX) < 0.9 + 0.3 * value_noise(2.0, 13)) & (edge > 4)
surf[onPath] = IDX['dirt2']
isGrass[onPath] = False

# -------------------------------------------------------------------------------------------------- THE TREE SPOTS
HALF = [(32.0, 12.0), (20.0, 10.0), (44.0, 10.0), (10.0, 18.0), (54.0, 18.0), (24.0, 21.0), (40.0, 21.0), (32.0, 24.0),
        (16.0, 27.0), (48.0, 27.0), (5.5, 28.0)]
MID = [(26.0, 32.0), (38.0, 32.0), (20.0, 34.5), (44.0, 29.5), (12.0, 33.0), (52.0, 31.0)]
spots = []
for k, (x, z) in enumerate(HALF):
    spots.append((x, z, k % len(models)))
    spots.append((W_M - x, L_M - z, k % len(models)))
for k, (x, z) in enumerate(MID):
    spots.append((x, z, (k * 3 + 1) % len(models)))
# needle duff under every tree (its drip line), the grass round it
for (x, z, _m) in spots:
    r = np.hypot(xx - x, zz - z)
    m = (r < 3.2 + 0.8 * duffN) & isGrass
    isGrass[m] = False
    pick = (hz(np.arange(NZ)[:, None], 7, np.arange(NX)[None, :]) % 3)
    surf[m] = np.array([IDX['duff'], IDX['duff2'], IDX['duff3']], np.uint8)[pick][m]
g[cols_x, topxz - 1, cols_z] = surf.T
# GRASS TUFTS on the grass: a column in eight, 1-2 voxels tall, two greens (the clearing's own blades)
tuft = isGrass & ((hz(np.arange(NZ)[:, None], 9, np.arange(NX)[None, :]) % 8) == 0)
tall = 1 + (hz(np.arange(NZ)[:, None], 10, np.arange(NX)[None, :]) % 2)   # (1-2 voxels: a level's voxels are all solid -- taller ones made the walk a staircase)
for j in range(3):
    m = (tuft & (tall > j)).T
    colr = np.where((hz(np.arange(NZ)[:, None], 11, np.arange(NX)[None, :]) % 2).T == 0, IDX['blade'], IDX['blade2']).astype(np.uint8)
    yv = np.clip(topxz + j, 0, NY - 1)
    g[cols_x[m], yv[m], cols_z[m]] = colr[m]

# BOULDERS: a few, mirrored, off the trees
for (bx, bz, br) in ((28.0, 17.0, 0.9), (13.0, 23.0, 1.2), (51.0, 22.5, 0.8), (36.5, 28.0, 0.7), (7.0, 41.0, 1.0)):
    for (x, z) in ((bx, bz), (W_M - bx, L_M - bz)):
        i0, i1 = int((x - br - 0.2) / V), int((x + br + 0.2) / V) + 1
        k0, k1 = int((z - br - 0.2) / V), int((z + br + 0.2) / V) + 1
        gy = int(top[int(z / V), int(x / V)])
        for i in range(max(0, i0), min(NX, i1)):
            for k in range(max(0, k0), min(NZ, k1)):
                dx, dz = (i + 0.5) * V - x, (k + 0.5) * V - z
                for j in range(gy - 3, gy + int(br * 1.3 / V)):
                    dy = (j - gy + 0.5) * V
                    n = (hz(i // 2, j // 2, k // 2) % 9) * 0.03
                    if (dx / br) ** 2 + (dz / br) ** 2 + (dy / (br * 0.8)) ** 2 <= 1.0 - n:
                        g[i, j, k] = IDX[('rock', 'rock2', 'rock3')[hz(i, j, k) % 3]]

# THE RUBBLE WALL round the berm's top
for i in range(NX):
    for k in range(NZ):
        e = min(i, k, NX - 1 - i, NZ - 1 - k)
        if e < 6:
            t = int(top[k, i])
            hgt = 10 + (hz(i // 4, 0, k // 4) % 4)
            g[i, t:min(NY, t + hgt), k] = IDX[('rock', 'rock2', 'rock3')[hz(i // 3, 1, k // 3) % 3]]

# ------------------------------------------------------------------------------------------------- THE TREES, STANDING
for (x, z, mi) in spots:
    m = models[mi]
    ci, ck = int(x / V), int(z / V)
    foot = int(top[max(0, ck - 3):ck + 4, max(0, ci - 3):ci + 4].min()) - 3     # seated 0.3 m into the lowest ground
    gx, gz, gy = m['x'] + ci, m['y'] + ck, m['z'] + foot
    ok = (gx >= 0) & (gx < NX) & (gz >= 0) & (gz < NZ) & (gy >= 0) & (gy < NY)
    g[gx[ok], gy[ok], gz[ok]] = m['ix'][ok]
    print('tree at (%.1f, %.1f) %s' % (x, z, m['name']))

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
            if len(nz[0]):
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
print('wrote %s -- %d x %d x %d voxels (%.0f x %.0f x %.1f m), %d pieces, %.1f MB, %d colours'
      % (OUT, VX, VY, VZ, VX * V, VY * V, VZ * V, len(pieces), os.path.getsize(OUT) / 1e6, len(np.unique(g)) - 1))
with open(MAPSFILE, 'w', newline='\n') as f:
    f.write("# fps.bat's map, in grid VOXELS: name x0 z0 x1 z1 -- written by tools/fps_map5.py (do not hand-edit)\n")
    f.write('%s 0 0 %d %d\n' % (NAME, NX, NZ))
topv = np.argmax(g[:, ::-1, :] > 0, axis=1)
flat = np.take_along_axis(g[:, ::-1, :], topv[:, None, :], 1)[:, 0, :]
img = np.array([(0, 0, 0)] + PAL, dtype=np.float32)[flat]
img *= (0.55 + 0.45 * (1.0 - topv / float(NY)))[:, :, None]
Image.fromarray(np.transpose(np.clip(img, 0, 255).astype(np.uint8), (1, 0, 2))[::-1]).save(os.path.splitext(OUT)[0] + '_preview.png')
print('preview written')
