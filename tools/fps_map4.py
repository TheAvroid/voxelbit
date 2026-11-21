"""fps_map4.py -- FPS.BAT'S MAP: a FLAT WHITE PLATFORM with boxes on it -- the bot fight's arena (user 2026-11-09: "on
fps.bat give me a flat white voxel platform. put some boxes in the scene. spawn a bot into the scene with an ar. let it
shoot the player. the player can die. also let the player shoot the bot. once the bot dies it respawns").

    py -3 tools/fps_map4.py      -> game/assets/level/fps4.vox + fps4.maps + fps4_preview.png

64 x 64 m of white voxels, 0.4 m thick, a knee-high rim round it (nothing walks off the edge), and boxes of a few sizes
laid out the same from both ends (turned through the middle): crates you crouch behind, waist-high blocks, and taller
pillars that break the long sight lines. You arrive at the +z end (World::levelSpawn), the bot at the -z end
(ForestApp::botFightStart -- your spawn turned through the middle).
"""
import math
import os
import struct

import numpy as np
from PIL import Image

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
NAME = 'fps4'
OUT = os.path.join(ROOT, 'game', 'assets', 'level', NAME + '.vox')
MAPSFILE = os.path.join(ROOT, 'game', 'assets', 'level', NAME + '.maps')
V = 0.1
W_M = L_M = 64.0
GROUND = 4
NX, NZ = int(W_M / V), int(L_M / V)
NY = GROUND + 40                                  # 4.0 m over the floor: the tallest pillar
MAX_AXIS = 256

# the level's colours go through the engine's exposure (~2x): a curve keeps white from burning out (fps_map2's tone)
BASE = {'floor': (238, 238, 236), 'rim': (214, 214, 212), 'box': (226, 226, 222), 'box2': (196, 198, 200), 'edge': (170, 172, 176),
        # THE BOXES' OWN COLOURS (user 2026-11-09: "make the boxes on the platforms different colors. one box blue, one box
        # red, etc") -- dealt round in this order, box after box
        'red': (214, 52, 44), 'blue': (44, 96, 214), 'yellow': (236, 196, 40), 'green': (120, 190, 70),
        'orange': (236, 120, 36), 'purple': (140, 70, 196), 'cyan': (40, 170, 196), 'pink': (226, 96, 156)}
COLOURS = ['red', 'blue', 'yellow', 'green', 'orange', 'purple', 'cyan', 'pink']
NAMES = list(BASE)
SHADE = (0.96, 1.0, 1.04)


def tone(c, k):
    c = [int(round(229.5 * (min(255.0, v * k) / 255.0) ** 1.35)) for v in c]
    if c[1] > c[0] + 20 and c[1] > c[2] + 20:   # (a green the engine would turn into its GRASS -- World::loadLevel)
        c[0] = c[1] - 20
    return tuple(c)


PAL = [tone(BASE[n], k) for n in NAMES for k in SHADE]
MID = {n: i for i, n in enumerate(NAMES)}
g = np.zeros((NX, NY, NZ), dtype=np.uint8)


def vx(m):
    return int(round(m / V))


def box(xa, xb, za, zb, ya, yb, mat):
    x0, x1 = max(0, vx(min(xa, xb))), min(NX, vx(max(xa, xb)))
    z0, z1 = max(0, vx(min(za, zb))), min(NZ, vx(max(za, zb)))
    y0, y1 = max(0, GROUND + vx(ya)), min(NY, GROUND + vx(yb))
    if x1 <= x0 or z1 <= z0 or y1 <= y0:
        return
    xs = np.arange(x0, x1)[:, None, None]
    ys = np.arange(y0, y1)[None, :, None]
    zs = np.arange(z0, z1)[None, None, :]
    h = (xs * 73856093) ^ (ys * 19349663) ^ (zs * 83492791)
    sh = (((h ^ (h >> 13)) * 1274126177) >> 9) % 3
    g[x0:x1, y0:y1, z0:z1] = (1 + MID[mat] * 3 + sh).astype(np.uint8)


DEALT = [0]


def block(cx, cz, w, d, h, mat='box'):
    """A box centred at (cx, cz), w across x, d along z, h tall -- each one the next colour round COLOURS."""
    mat = COLOURS[DEALT[0] % len(COLOURS)]
    DEALT[0] += 1
    box(cx - w / 2, cx + w / 2, cz - d / 2, cz + d / 2, 0, h, mat)


# THE FLOOR, and the rim round it
g[:, 0:GROUND, :] = (1 + MID['floor'] * 3 + 1)
for (a, b, c, d) in ((0, W_M, 0, 0.4), (0, W_M, L_M - 0.4, L_M), (0, 0.4, 0, L_M), (W_M - 0.4, W_M, 0, L_M)):
    box(a, b, c, d, 0, 0.9, 'rim')

# THE BOXES: one half drawn, the other the same turned through the middle (32, 32) -- both ends fight on the same ground
HALF = [
    # (x, z, across, along, tall, colour)
    (32.0, 12.0, 4.0, 1.0, 1.1, 'box'),      # cover in front of each spawn
    (20.0, 10.0, 1.2, 1.2, 1.2, 'box2'), (44.0, 10.0, 1.2, 1.2, 1.2, 'box2'),
    (10.0, 18.0, 2.4, 2.4, 2.4, 'box'), (54.0, 18.0, 2.4, 2.4, 2.4, 'box'),
    (24.0, 21.0, 1.2, 3.6, 1.2, 'box2'), (40.0, 21.0, 1.2, 3.6, 1.2, 'box2'),
    (32.0, 24.0, 2.0, 2.0, 3.6, 'box'),      # a pillar down the middle line
    (16.0, 27.0, 3.0, 1.2, 1.2, 'box'), (48.0, 27.0, 3.0, 1.2, 1.2, 'box'),
    (5.0, 28.0, 1.2, 1.2, 1.2, 'box2'), (59.0, 28.0, 1.2, 1.2, 1.2, 'box2'),
    (6.2, 28.0, 1.2, 1.2, 2.4, 'box'), (57.8, 28.0, 1.2, 1.2, 2.4, 'box'),
]
for (x, z, w, d, h, m) in HALF:
    block(x, z, w, d, h, m)
    block(W_M - x, L_M - z, w, d, h, m)
# THE MIDDLE: a cross of waist-high blocks round a tall one
block(32.0, 32.0, 2.4, 2.4, 3.6, 'box')
block(26.0, 32.0, 3.6, 1.2, 1.2, 'box2'); block(38.0, 32.0, 3.6, 1.2, 1.2, 'box2')
block(20.0, 34.5, 1.2, 1.2, 1.2, 'box'); block(44.0, 29.5, 1.2, 1.2, 1.2, 'box')
block(12.0, 33.0, 2.4, 1.2, 2.4, 'box'); block(52.0, 31.0, 2.4, 1.2, 2.4, 'box')

# A RAMP UP TO A DECK, one a side (user 2026-11-09: "add a ramp to the map that the player can go up"): a 2.4 m deck at the
# edge, reached by a ramp of 10 cm x 25 cm steps -- the walk takes those without a jump -- 3 m wide; the other side the
# same turned through the middle
def ramp_deck(x0, x1, ramp_z0, sign):
    """The ramp across x0..x1 rising from ramp_z0 toward sign (+1: +z); the deck past its top."""
    for i in range(24):
        za, zb = ramp_z0 + sign * i * 0.25, ramp_z0 + sign * (i + 1) * 0.25
        box(x0, x1, za, zb, 0, (i + 1) * 0.1, 'box2')
    z_top = ramp_z0 + sign * 6.0
    box(0.4 if x0 < 32 else W_M - 5.0, 5.0 if x0 < 32 else W_M - 0.4, z_top, z_top + sign * 6.0, 0, 2.4, 'box')
    box(0.4 if x0 < 32 else W_M - 5.0, 5.0 if x0 < 32 else W_M - 0.4, z_top, z_top + sign * 6.0, 2.3, 2.4, 'edge')


ramp_deck(0.6, 3.6, 40.0, +1)
ramp_deck(W_M - 3.6, W_M - 0.6, L_M - 40.0, -1)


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
print('wrote %s -- %d x %d x %d voxels (%.0f x %.0f x %.1f m), %d pieces, %.1f MB'
      % (OUT, VX, VY, VZ, VX * V, VY * V, VZ * V, len(pieces), os.path.getsize(OUT) / 1e6))
with open(MAPSFILE, 'w', newline='\n') as f:
    f.write("# fps.bat's map, in grid VOXELS: name x0 z0 x1 z1 -- written by tools/fps_map4.py (do not hand-edit)\n")
    f.write('%s 0 0 %d %d\n' % (NAME, NX, NZ))
top = np.argmax(g[:, ::-1, :] > 0, axis=1)
flat = np.take_along_axis(g[:, ::-1, :], top[:, None, :], 1)[:, 0, :]
img = np.array(PAL, dtype=np.uint8)[np.maximum(flat, 1) - 1]
shade = (0.6 + 0.4 * (1.0 - top / float(NY)))[:, :, None]
Image.fromarray(np.transpose((img * shade).astype(np.uint8), (1, 0, 2))[::-1]).save(os.path.splitext(OUT)[0] + '_preview.png')
print('preview written')
