"""owl_head.py -- a STATIC owl (glb_static.py's npz) given an owl's head turn, for tools/bake_animals.py.

  python tools/owl_head.py IN_static.npz OUT_frames.npz

(user 2026-11-18: "our current owl doesnt animate at all. I want you to clean it up a bit".) The scan stands still, so the
head turns: the vertices over ~70% of its height (the head; a ramp from 62% to 74% so the neck bends rather than shears)
turn about the vertical through the head's middle -- left 70 degrees, back, right 70, back -- on a smoothstep, the way an
owl swings its head and holds. "idle" 32 frames of that; "alert" 16 frames of a quicker half turn and back. Written in
glb_frames.py's layout so bake_animals.py takes it as an exported model.
"""
import math
import sys

import numpy as np

src, out = sys.argv[1], sys.argv[2]


def opt(k, dflt):   # (--lo/--hi: the neck ramp, as fractions of the height; --deg: the turn -- the flamingo, 2026-11-18)
    return float(sys.argv[sys.argv.index(k) + 1]) if k in sys.argv else dflt


LO, HI, DEG = opt('--lo', 0.62), opt('--hi', 0.74), opt('--deg', 70.0)
d = np.load(src, allow_pickle=False)
V = d['verts'].astype(np.float64)
used = np.unique(d['tris'])
z0, z1 = V[used, 2].min(), V[used, 2].max()
h = (V[:, 2] - z0) / max(1e-9, z1 - z0)
w = np.clip((h - LO) / (HI - LO), 0.0, 1.0)
w = w * w * (3.0 - 2.0 * w)                        # 0 under the neck, 1 for the head
head = used[h[used] > HI]
cx, cy = V[head, 0].mean(), V[head, 1].mean()


def turned(angle):
    a = angle * w
    c, s = np.cos(a), np.sin(a)
    x, y = V[:, 0] - cx, V[:, 1] - cy
    P = V.copy()
    P[:, 0] = cx + x * c - y * s
    P[:, 1] = cy + x * s + y * c
    return P.astype(np.float32)


def ease(u):
    return u * u * (3.0 - 2.0 * u)


def clip(n, keys):
    # keys: [(time 0..1, angle degrees)], held between, eased across
    fr = []
    for f in range(n):
        t = f / n
        for (t0, a0), (t1, a1) in zip(keys, keys[1:]):
            if t0 <= t <= t1:
                u = 0.0 if t1 == t0 else (t - t0) / (t1 - t0)
                fr.append(turned(math.radians(a0 + (a1 - a0) * ease(u))))
                break
    return np.array(fr)


res = {k: d[k] for k in ('tris', 'tri_rgb', 'tri_obj', 'objs')}
looks = {
    'idle': (32, 4.0, [(0.0, 0), (0.12, 0), (0.30, DEG), (0.42, DEG), (0.58, 0), (0.66, 0), (0.84, -DEG), (0.94, -DEG), (1.0, 0)]),
    'alert': (16, 1.4, [(0.0, 0), (0.35, DEG * 1.57), (0.6, DEG * 1.57), (1.0, 0)]),
}
for name, (n, secs, keys) in looks.items():
    res['clip_' + name] = clip(n, keys)
    res['dur_' + name] = np.array([secs, n], np.float32)
    res['parts_' + name] = np.array([n], np.int32)
np.savez_compressed(out, **res)
print('owl_head: %d verts, head %d, -> %s' % (len(V), len(head), out))
