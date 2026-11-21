"""track_map.py -- FPS.BAT'S RACE TRACK (user 2026-11-10: "actually better yet. create me a track map" -- and the lambo on
it, drivable: player/app_car.cpp).

    py -3 tools/track_map.py   -> game/assets/level/track.vox + .maps + .car + _preview.png

An original circuit, flat, 160 x 112 m at 10 cm: a closed spline 12 m wide (the main straight along the top, a hairpin,
a chicane, a long sweeper), asphalt in three shades, white edge lines, red-and-white kerbs wherever it bends, gravel traps
on the outside of the bends, tyre stacks on the tightest, a concrete barrier 15 m off the middle line with painted panels,
the checkered start line under a light gantry, grid boxes, a pit building and lane inside the main straight, and two
grandstands behind it with a gap where you arrive. <name>.car says where the car stands: on pole, facing the race.
"""
import math
import os
import struct

import numpy as np
from PIL import Image
from scipy import ndimage

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
NAME = 'track'
LEVEL = os.path.join(ROOT, 'game', 'assets', 'level')
V = 0.1
W_M, L_M = 160.0, 112.0
NX, NZ = int(W_M / V), int(L_M / V)
GROUND = 4
NY = GROUND + 72
MAX_AXIS = 256
HALF = 6.0                    # the track's half width
BARRIER = 15.0                # the barrier's distance off the middle line

BASE = {
    'asphalt': (70, 72, 76), 'line': (236, 236, 232), 'kerbred': (206, 34, 30), 'kerbwhite': (240, 240, 236),
    'gravel': (196, 178, 140), 'grass': (92, 150, 62), 'wall': (196, 198, 200), 'panel': (40, 80, 170),
    'black': (24, 24, 26), 'steel': (150, 154, 160), 'light': (255, 40, 30), 'pitwhite': (232, 234, 236),
    'door': (60, 64, 70), 'glass': (120, 170, 210), 'stand': (170, 172, 176), 'seatblue': (40, 90, 190),
    'seatred': (190, 40, 40), 'yellow': (236, 196, 40),
}
SHADES = {'asphalt': (0.92, 1.0, 1.07), 'grass': (0.9, 1.0, 1.1), 'gravel': (0.94, 1.0, 1.05)}
PAL, MAT = [], {}
for n, c in BASE.items():
    MAT[n] = []
    for k in SHADES.get(n, (1.0,)):
        rgb = tuple(int(round(229.5 * (min(255.0, v * k) / 255.0) ** 1.35)) for v in c)
        PAL.append(rgb)
        MAT[n].append(len(PAL))          # (.vox index = entry + 1)


def idx(n, shade=0):
    return MAT[n][min(shade, len(MAT[n]) - 1)]


# ------------------------------------------------------------------------------------------------ THE CIRCUIT
CTRL = [(30, 84), (60, 84), (95, 84), (124, 84), (141, 77), (147, 63), (139, 50), (123, 47), (110, 53), (98, 46),
        (86, 39), (72, 29), (57, 20), (39, 16), (22, 21), (13, 37), (14, 57), (20, 74)]


def catmull(points, n_per):
    P = np.array(points, float)
    out = []
    N = len(P)
    for i in range(N):
        p0, p1, p2, p3 = P[(i - 1) % N], P[i], P[(i + 1) % N], P[(i + 2) % N]
        # centripetal Catmull-Rom (no loops, no cusps)
        def tj(ti, a, b):
            return ti + np.linalg.norm(b - a) ** 0.5
        t0 = 0.0; t1 = tj(t0, p0, p1); t2 = tj(t1, p1, p2); t3 = tj(t2, p2, p3)
        for t in np.linspace(t1, t2, n_per, endpoint=False):
            a1 = (t1 - t) / (t1 - t0) * p0 + (t - t0) / (t1 - t0) * p1
            a2 = (t2 - t) / (t2 - t1) * p1 + (t - t1) / (t2 - t1) * p2
            a3 = (t3 - t) / (t3 - t2) * p2 + (t - t2) / (t3 - t2) * p3
            b1 = (t2 - t) / (t2 - t0) * a1 + (t - t0) / (t2 - t0) * a2
            b2 = (t3 - t) / (t3 - t1) * a2 + (t - t1) / (t3 - t1) * a3
            out.append((t2 - t) / (t2 - t1) * b1 + (t - t1) / (t2 - t1) * b2)
    return np.array(out)


C0 = catmull(CTRL, 400)
seg0 = np.linalg.norm(np.roll(C0, -1, 0) - C0, axis=1)
S0 = np.concatenate([[0.0], np.cumsum(seg0)])
LAP = float(seg0.sum())
# EVENLY BY DISTANCE, every 5 cm (the spline's own samples bunch and spread from one control point to the next, and the
# curvature taken across such a jump spiked at one sample -- a stray gravel strip and a stub of kerb off the chicane)
S = np.arange(0.0, LAP, 0.05)
Cc = np.vstack([C0, C0[:1]])
C = np.stack([np.interp(S, S0, Cc[:, 0]), np.interp(S, S0, Cc[:, 1])], axis=1)
T = np.roll(C, -1, 0) - np.roll(C, 1, 0)
T /= np.linalg.norm(T, axis=1)[:, None]
ang = np.unwrap(np.arctan2(T[:, 1], T[:, 0]))
K = np.gradient(ang) / 0.05                                # curvature (1/m), + = turning left (counter-clockwise)
K[0], K[-1] = K[1], K[-2]
K = ndimage.uniform_filter1d(K, 61, mode='wrap')          # (over 3 m)
# no two parts of the circuit nearer than two barriers apart (except neighbours along it)
near = np.inf
step = 8
for i in range(0, len(C), step):
    d = np.linalg.norm(C - C[i], axis=1)
    arc = np.abs(S - S[i])
    arc = np.minimum(arc, LAP - arc)
    far = arc > 60.0
    if far.any():
        near = min(near, float(d[far].min()))
print('lap %.0f m, nearest approach of two parts %.1f m, tightest bend radius %.1f m' % (LAP, near, 1.0 / np.abs(K).max()))

# ------------------------------------------------------------------------------------------------ THE GROUND, column by column
ix = np.clip((C[:, 0] / V).astype(int), 0, NX - 1)
iz = np.clip((C[:, 1] / V).astype(int), 0, NZ - 1)
seed = np.ones((NX, NZ), bool)
seed[ix, iz] = False
owner = np.full((NX, NZ), -1, np.int32)
owner[ix, iz] = np.arange(len(C))
dist, (nx_, nz_) = ndimage.distance_transform_edt(seed, return_indices=True)
dist *= V
sid = owner[nx_, nz_]                                       # the nearest sample of the middle line
xs = (np.arange(NX)[:, None] + 0.5) * V
zs = (np.arange(NZ)[None, :] + 0.5) * V
side = np.sign(T[sid, 0] * (zs - C[sid, 1]) - T[sid, 1] * (xs - C[sid, 0]))   # + = left of the race direction
k = K[sid]
s = S[sid]
corner = np.abs(k) > 1.0 / 70.0
outside = side * np.sign(k) < 0                             # (the outside of a bend: right of a left turn)
h = (np.arange(NX)[:, None] * 73856093) ^ (np.arange(NZ)[None, :] * 19349663)
noise = ((h ^ (h >> 13)) * 1274126177 >> 9) % 3

top = np.zeros((NX, NZ), np.uint8)
stripes = ((xs + 0 * zs) // 4.0).astype(int) % 2            # mowed stripes across the grass
top[:] = np.where(stripes == 0, idx('grass', 0), idx('grass', 2))
top = np.where((noise == 1) & (stripes == 0), idx('grass', 1), top)
gravel = corner & outside & (dist > HALF + 1.0) & (dist <= HALF + 7.5)
top = np.where(gravel, np.where(noise == 0, idx('gravel', 0), idx('gravel', 1)), top)
on = dist <= HALF
top = np.where(on, np.choose(noise, [idx('asphalt', 0), idx('asphalt', 1), idx('asphalt', 2)]), top)
edge = (dist > HALF - 0.45) & (dist <= HALF - 0.2)
top = np.where(edge, idx('line'), top)
kerb = corner & (dist > HALF - 0.2) & (dist <= HALF + 1.0)
top = np.where(kerb, np.where((s // 1.5).astype(int) % 2 == 0, idx('kerbred'), idx('kerbwhite')), top)

# THE PIT LANE (asphalt in front of the pit building, inside the main straight) and the start line + grid
PIT = (45.0, 105.0)


def rect(a, x0, x1, z0, z1, val):
    a[max(0, int(x0 / V)):min(NX, int(x1 / V)), max(0, int(z0 / V)):min(NZ, int(z1 / V))] = val


rect(top, PIT[0] - 6, PIT[1] + 6, 68.0, 74.0, idx('asphalt', 1))
for xm in np.arange(PIT[0], PIT[1], 6.0):                   # the pit boxes' lines
    rect(top, xm, xm + 0.2, 68.0, 71.0, idx('line'))
START_X = 90.0
for a in range(2):                                          # the checkered line, two rows of 0.5 m squares
    for b in range(int(2 * HALF / 0.5)):
        val = idx('black') if (a + b) % 2 else idx('line')
        rect(top, START_X + a * 0.5, START_X + (a + 1) * 0.5, 84 - HALF + b * 0.5, 84 - HALF + (b + 1) * 0.5, val)
GRID = []
for slot in range(6):                                       # grid boxes behind the line, two by two, staggered
    gx = START_X - 4.0 - slot * 7.0
    gz = 84 - 2.6 if slot % 2 == 0 else 84 + 2.6
    GRID.append((gx, gz))
    rect(top, gx - 0.15, gx + 0.15, gz - 1.4, gz + 1.4, idx('line'))
    rect(top, gx - 2.0, gx + 0.15, gz - 1.4, gz - 1.2, idx('line'))
    rect(top, gx - 2.0, gx + 0.15, gz + 1.2, gz + 1.4, idx('line'))

g = np.zeros((NX, NY, NZ), np.uint8)
g[:, 0:GROUND, :] = top[:, None, :]


def box(x0, x1, z0, z1, y0, y1, val):
    a0, a1 = max(0, int(round(x0 / V))), min(NX, int(round(x1 / V)))
    c0, c1 = max(0, int(round(z0 / V))), min(NZ, int(round(z1 / V)))
    b0, b1 = max(0, GROUND + int(round(y0 / V))), min(NY, GROUND + int(round(y1 / V)))
    if a1 > a0 and c1 > c0 and b1 > b0:
        g[a0:a1, b0:b1, c0:c1] = val


# THE BARRIER: a 1 m concrete wall BARRIER off the middle line, its outer face painted in blue panels with white gaps,
# not across the pit or the gap you walk through from the stands
wall = (dist > BARRIER - 0.25) & (dist <= BARRIER + 0.25)
pitzone = (xs >= PIT[0] - 8) & (xs <= PIT[1] + 8) & (zs >= 58.0) & (zs <= 78.0)
gate = (xs >= 76.0) & (xs <= 84.0) & (zs > 90.0)
wall &= ~pitzone & ~gate
# ...ON THE OUTSIDE OF THE CIRCUIT ONLY: the infield is open grass (a barrier 15 m off the line closed into small rings
# inside the tight bends -- the hairpin's island, a car run into it on the first test drive)
lab, _n = ndimage.label(dist > HALF)
edge_labels = set(np.unique(np.concatenate([lab[0, :], lab[-1, :], lab[:, 0], lab[:, -1]]))) - {0}
outside_circuit = np.isin(lab, list(edge_labels))
wall &= outside_circuit
wall &= (xs > 0.6) & (xs < W_M - 0.6) & (zs > 0.6) & (zs < L_M - 0.6)
wcol = np.where((s // 3.0).astype(int) % 4 == 3, idx('kerbwhite'), idx('panel'))
for y in range(GROUND, GROUND + 10):
    g[:, y, :] = np.where(wall, idx('wall') if y < GROUND + 4 else wcol, g[:, y, :])
# ...and round the map's edge, so nothing walks off it
for (a, b, c, d) in ((0, W_M, 0, 0.4), (0, W_M, L_M - 0.4, L_M), (0, 0.4, 0, L_M), (W_M - 0.4, W_M, 0, L_M)):
    box(a, b, c, d, 0, 1.2, idx('wall'))

# TYRE STACKS on the outside of the tightest bends, at the gravel's far edge
tight = np.nonzero(np.abs(K) > 1.0 / 32.0)[0]
last = -1e9
for i in tight:
    if S[i] - last < 0.9:
        continue
    last = S[i]
    nrm = np.array([-T[i, 1], T[i, 0]]) * (-np.sign(K[i]))   # (toward the outside)
    px, pz = C[i] + nrm * (HALF + 8.2)
    cx, cz = int(px / V), int(pz / V)
    for dx in range(-4, 5):
        for dz in range(-4, 5):
            if dx * dx + dz * dz <= 16 and 0 <= cx + dx < NX and 0 <= cz + dz < NZ:
                for y in range(GROUND, GROUND + 9):
                    g[cx + dx, y, cz + dz] = idx('yellow') if y == GROUND + 6 else idx('black')

# THE PIT BUILDING: 60 m of garages facing the lane, a glass band over them, a flat roof; the pit wall between lane and track
box(PIT[0], PIT[1], 60.0, 68.0, 0, 6.0, idx('pitwhite'))
for xm in np.arange(PIT[0] + 1.0, PIT[1] - 4.0, 6.0):
    box(xm, xm + 4.0, 67.8, 68.0, 0, 3.4, idx('door'))
box(PIT[0], PIT[1], 67.8, 68.0, 4.0, 5.2, idx('glass'))
box(PIT[0] - 0.5, PIT[1] + 0.5, 59.5, 68.6, 6.0, 6.3, idx('steel'))
box(PIT[0], PIT[1], 75.0, 75.4, 0, 1.0, idx('wall'))

# THE START GANTRY over the line: two posts, a beam, five red lights facing the grid
box(START_X - 0.2, START_X + 0.2, 84 - HALF - 1.6, 84 - HALF - 1.2, 0, 6.0, idx('steel'))
box(START_X - 0.2, START_X + 0.2, 84 + HALF + 1.2, 84 + HALF + 1.6, 0, 6.0, idx('steel'))
box(START_X - 0.3, START_X + 0.3, 84 - HALF - 1.6, 84 + HALF + 1.6, 5.2, 6.0, idx('black'))
for j in range(5):
    lz = 84 - 2.4 + j * 1.2
    box(START_X - 0.4, START_X - 0.3, lz - 0.3, lz + 0.3, 5.3, 5.9, idx('light'))

# THE GRANDSTANDS behind the main straight's barrier, a gap between them where you arrive
for (x0, x1) in ((24.0, 72.0), (88.0, 136.0)):
    for r in range(8):
        z0 = 101.0 + r * 1.0
        box(x0, x1, z0, z0 + 1.0, 0, 0.6 * (r + 1), idx('stand'))
        seat = idx('seatblue') if r % 2 == 0 else idx('seatred')
        for xm in np.arange(x0 + 0.3, x1 - 0.3, 0.6):
            box(xm, xm + 0.4, z0 + 0.1, z0 + 0.5, 0.6 * (r + 1), 0.6 * (r + 1) + 0.4, seat)
    box(x0, x1, 109.0, 109.4, 0, 6.0, idx('stand'))   # the back wall

# ------------------------------------------------------------------------------------------------ WRITE
def chunk(cid, content, children=b''):
    return cid + struct.pack('<II', len(content), len(children)) + content + children


def s_dict(dct):
    out = struct.pack('<i', len(dct))
    for kk, vv in dct.items():
        out += struct.pack('<i', len(kk)) + kk + struct.pack('<i', len(vv)) + vv
    return out


def cuts(n):
    kk = int(math.ceil(n / float(MAX_AXIS)))
    e = [int(round(i * n / float(kk))) for i in range(kk + 1)]
    return [(e[i], e[i + 1]) for i in range(kk)]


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
body += chunk(b'nTRN', struct.pack('<i', 0) + s_dict({}) + struct.pack('<iiii', 1, -1, -1, 1) + s_dict({}))
kids = [2 + 2 * i for i in range(len(pieces))]
body += chunk(b'nGRP', struct.pack('<i', 1) + s_dict({}) + struct.pack('<i', len(kids)) +
              b''.join(struct.pack('<i', kk) for kk in kids))
for i, (x0, y0, z0, sx, sy, sz, _v) in enumerate(pieces):
    t = b'%d %d %d' % (x0 + sx // 2, y0 + sy // 2, z0 + sz // 2)
    body += chunk(b'nTRN', struct.pack('<i', 2 + 2 * i) + s_dict({}) +
                  struct.pack('<iiii', 3 + 2 * i, -1, 0, 1) + s_dict({b'_t': t}))
    body += chunk(b'nSHP', struct.pack('<i', 3 + 2 * i) + s_dict({}) + struct.pack('<i', 1) +
                  struct.pack('<i', i) + s_dict({}))
for layer in range(8):
    body += chunk(b'LAYR', struct.pack('<i', layer) + s_dict({b'_name': b'', b'_hidden': b'0'}) + struct.pack('<i', -1))
rgba = b''.join(struct.pack('<BBBB', *(PAL[i] if i < len(PAL) else (0, 0, 0)), 255) for i in range(256))
body += chunk(b'RGBA', rgba)
out = os.path.join(LEVEL, NAME + '.vox')
open(out, 'wb').write(b'VOX ' + struct.pack('<I', 150) + chunk(b'MAIN', b'', body))
print('wrote %s -- %d x %d x %d voxels (%.0f x %.0f x %.1f m), %d pieces, %d colours, %.1f MB'
      % (out, VX, VY, VZ, VX * V, VY * V, VZ * V, len(pieces), len(PAL), os.path.getsize(out) / 1e6))
with open(os.path.join(LEVEL, NAME + '.maps'), 'w', newline='\n') as f:
    f.write("# fps.bat's race track, in grid VOXELS: name x0 z0 x1 z1 -- tools/track_map.py\n")
    f.write('%s 0 0 %d %d\n' % (NAME, NX, NZ))
with open(os.path.join(LEVEL, NAME + '.car'), 'w', newline='\n') as f:
    f.write('# the drivable car (player/app_car.cpp): map x z dirx dirz -- metres from the map corner, facing the race\n')
    gx, gz = GRID[0]
    f.write('%s %.2f %.2f 1 0\n' % (NAME, gx - 2.2, gz))
topv = np.argmax(g[:, ::-1, :] > 0, axis=1)
flat = np.take_along_axis(g[:, ::-1, :], topv[:, None, :], 1)[:, 0, :]
img = np.array(PAL, dtype=np.uint8)[np.maximum(flat, 1) - 1]
shade = (0.6 + 0.4 * (1.0 - topv / float(NY)))[:, :, None]
Image.fromarray(np.transpose((img * shade).astype(np.uint8), (1, 0, 2))[::-1]).save(os.path.join(LEVEL, NAME + '_preview.png'))
print('preview written; the car on pole at (%.1f, %.1f)' % (GRID[0][0] - 2.2, GRID[0][1]))
