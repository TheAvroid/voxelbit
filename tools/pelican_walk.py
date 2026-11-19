"""pelican_walk.py -- a STANDING bird (glb_static.py's npz, no skeleton) given a waddle, for tools/bake_animals.py.

  py -3 tools/pelican_walk.py IN_static.npz OUT_frames.npz [--legs 0.30] [--long x|y]

(user 2026-11-19: "find me a new high quality pelican and put it in the asset editor" -- wasis007's standing great white
pelican, CC BY, one pose and no rig.) Made here from that pose, in the raw model's axes (z up):
  * THE LEGS: every vertex under --legs of the height, left or right of the body's middle line; each swings from its hip
    along the body (more the lower it is -- the foot most), the two half a stride apart, a foot lifting as it swings
    forward and planted as it goes back;
  * THE BODY rocks from side to side over the foot it stands on (the waddle) and rises a little twice a stride;
  * THE HEAD AND NECK (the high front) bob forward with each step, a pigeon's way;
  "walk" 16 frames over 1.1 s, "run" 12 over 0.6 s (every swing x1.5), "idle" 24 over 3.0 s -- breathing and a slow look
  round (the head turned about the neck). The head end is the higher end (bake_animals.py's own rule).
Written in glb_frames.py's layout (tris, tri_rgb, tri_obj, objs, clip_<name>, dur_<name>, parts_<name>).
"""
import math
import sys

import numpy as np


def opt(k, dflt, cast=float):
    return cast(sys.argv[sys.argv.index(k) + 1]) if k in sys.argv else dflt


src, out = sys.argv[1], sys.argv[2]
LEGS = opt('--legs', 0.30)
d = np.load(src, allow_pickle=False)
V = d['verts'].astype(np.float64)
used = np.unique(d['tris'])
P = V[used]
LONG = {'x': 0, 'y': 1}[opt('--long', 'x' if np.ptp(P[:, 0]) >= np.ptp(P[:, 1]) else 'y', str)]
SIDE = 1 - LONG
z0, z1 = float(P[:, 2].min()), float(P[:, 2].max())
H = z1 - z0
hz = (V[:, 2] - z0) / H                                   # 0 the feet .. 1 the crown
mid = np.median(P[:, LONG])
top = P[:, 2] > z0 + 0.8 * H
fwd = 1.0 if np.median(P[top, LONG]) > mid else -1.0     # (the head is the higher end)
along = (V[:, LONG] - mid) * fwd                         # + toward the head
L = float(np.ptp(P[:, LONG]))
sideMid = np.median(P[P[:, 2] < z0 + LEGS * H, SIDE]) if (P[:, 2] < z0 + LEGS * H).any() else np.median(P[:, SIDE])
side = V[:, SIDE] - sideMid                              # + one leg, - the other


def smooth(e0, e1, x):
    t = np.clip((x - e0) / (e1 - e0), 0.0, 1.0)
    return t * t * (3.0 - 2.0 * t)


legW = 1.0 - smooth(LEGS * 0.75, LEGS * 1.05, hz)         # 1 the legs .. 0 the body (a soft hip)
footW = np.clip((LEGS - hz) / LEGS, 0.0, 1.0)             # 0 the hip .. 1 the foot
headW = smooth(0.55, 0.80, hz) * smooth(0.0, 0.25 * L, along)   # the neck and the head, the high front
hipZ = z0 + LEGS * H


def pose(phi, amp, look=0.0, breathe=0.0):
    Q = V.copy()
    # THE LEGS: the one whose side is + leads by half a stride
    for sgn, ph in ((1.0, phi), (-1.0, phi + math.pi)):
        m = (np.sign(side) == sgn) & (legW > 0.0)
        swing = 0.10 * L * amp * math.sin(ph)                     # (the foot's way along the body)
        lift = 0.07 * H * amp * max(0.0, math.cos(ph))            # (up while it swings forward)
        Q[m, LONG] += fwd * swing * footW[m] * legW[m]
        Q[m, 2] += lift * footW[m] ** 0.5 * legW[m]
    # THE WADDLE: the body rolls over the standing foot, about the long axis at the hip; and rises twice a stride
    roll = math.radians(7.0) * amp * math.sin(phi)
    w = 1.0 - legW * footW                                        # (the feet stay where they are)
    yy, zz = Q[:, SIDE] - sideMid, Q[:, 2] - hipZ
    c, s = np.cos(roll * w), np.sin(roll * w)
    Q[:, SIDE] = sideMid + yy * c - zz * s
    Q[:, 2] = hipZ + yy * s + zz * c
    Q[:, 2] += 0.025 * H * amp * (0.5 - 0.5 * math.cos(2.0 * phi)) * (1.0 - legW)
    # THE HEAD BOBS FORWARD with each step
    Q[:, LONG] += fwd * 0.05 * L * amp * math.sin(2.0 * phi) * headW
    # THE IDLE: a look round (the head turned about a vertical axis at the neck's foot) and breathing
    if look != 0.0:
        nz = headW > 0.0
        pivL = mid + fwd * 0.15 * L
        dl, ds = Q[nz, LONG] - pivL, Q[nz, SIDE] - sideMid
        a = look * headW[nz]
        Q[nz, LONG] = pivL + dl * np.cos(a) - ds * np.sin(a)
        Q[nz, SIDE] = sideMid + dl * np.sin(a) + ds * np.cos(a)
    if breathe != 0.0:
        body = (1.0 - legW) * (1.0 - headW)
        Q[:, SIDE] = sideMid + (Q[:, SIDE] - sideMid) * (1.0 + breathe * body)
        Q[:, 2] += breathe * 0.5 * H * body * (hz - LEGS)
    return Q.astype(np.float32)


res = {k: d[k] for k in ('tris', 'tri_rgb', 'tri_obj', 'objs')}
for name, n, secs, amp in (('walk', 16, 1.1, 1.0), ('run', 12, 0.6, 1.5)):
    res['clip_' + name] = np.array([pose(2.0 * math.pi * f / n, amp) for f in range(n)])
    res['dur_' + name] = np.array([secs, n], np.float32)
    res['parts_' + name] = np.array([n], np.int32)
n = 24
res['clip_idle'] = np.array([pose(0.0, 0.0, look=math.radians(22.0) * math.sin(2.0 * math.pi * f / n),
                                  breathe=0.025 * math.sin(4.0 * math.pi * f / n)) for f in range(n)])
res['dur_idle'] = np.array([3.0, n], np.float32)
res['parts_idle'] = np.array([n], np.int32)
np.savez_compressed(out, **res)
print('pelican_walk: %d verts, length %.3f (axis %d, head %+d), height %.3f, legs %d verts -> walk 16, run 12, idle 24 -> %s' % (
    len(V), L, LONG, int(fwd), H, int((legW > 0.5).sum()), out))
