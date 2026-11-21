"""bird_flap.py -- a STATIC bird with its wings out (glb_static.py's npz) given a wing beat, for tools/bake_animals.py.

  python tools/bird_flap.py IN_static.npz OUT_frames.npz [--span y] [--s0 0.10] [--s1 0.20] [--down 70]

(user 2026-11-18: "find a high quality pelican and replace our current pelican" -- the best free one, s8819296's Great
White Pelican, ships as one gliding pose with no skeleton in its glb.) The wingspan runs along --span (x or y, the raw
model's axes, z up); a vertex further out than --s0 from the body's middle line is wing, wholly so past --s1 (a
smoothstep between, so the shoulder bends rather than shears). Each wing turns about the body's long axis through its
shoulder (the wing root's middle height, at +-s0) by up to --down degrees, tips DOWN from the modelled pose and back:
"flight" 16 frames of a full beat (1-cos, 0.8 s), "idle" 24 frames of a slow glide wobble (an eighth of it). Written in
glb_frames.py's layout (tris, tri_rgb, tri_obj, objs, clip_<name>, dur_<name>, parts_<name>).
"""
import math
import sys

import numpy as np


def opt(k, dflt, cast=float):
    return cast(sys.argv[sys.argv.index(k) + 1]) if k in sys.argv else dflt


src, out = sys.argv[1], sys.argv[2]
SPAN = {'x': 0, 'y': 1}[opt('--span', 'y', str)]
S0, S1, DOWN = opt('--s0', 0.10), opt('--s1', 0.20), math.radians(opt('--down', 70.0))
d = np.load(src, allow_pickle=False)
V = d['verts'].astype(np.float64)
used = np.unique(d['tris'])
LONG = 1 - SPAN                                   # the body's axis, the other horizontal one
mid = np.median(V[used, SPAN])
r = V[:, SPAN] - mid                              # out along the span, signed
w = np.clip((np.abs(r) - S0) / max(1e-6, S1 - S0), 0.0, 1.0)
w = w * w * (3.0 - 2.0 * w)
root = used[(np.abs(r[used]) > S0) & (np.abs(r[used]) < S1)]
zp = float(np.median(V[root, 2])) if len(root) else float(np.median(V[used, 2]))


def beat(phi):
    P = V.copy()
    for sgn in (1.0, -1.0):
        m = (np.sign(r) == sgn) & (w > 0)
        a = -sgn * phi * w[m]                         # (tips down on both sides)
        yy = r[m] - sgn * S0
        zz = V[m, 2] - zp
        c, s = np.cos(a), np.sin(a)
        P[m, SPAN] = mid + sgn * S0 + yy * c - zz * s
        P[m, 2] = zp + yy * s + zz * c
    return P.astype(np.float32)


res = {k: d[k] for k in ('tris', 'tri_rgb', 'tri_obj', 'objs')}
for name, n, secs, amp in (('flight', 16, 0.8, DOWN), ('idle', 24, 2.4, DOWN * 0.12)):
    res['clip_' + name] = np.array([beat(amp * 0.5 * (1.0 - math.cos(2.0 * math.pi * f / n))) for f in range(n)])
    res['dur_' + name] = np.array([secs, n], np.float32)
    res['parts_' + name] = np.array([n], np.int32)
np.savez_compressed(out, **res)
print('bird_flap: %d verts, wing %d, shoulder z %.3f, span axis %d -> %s' % (len(V), int((w > 0).sum()), zp, SPAN, out))
