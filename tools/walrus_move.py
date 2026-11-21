"""walrus_move.py -- a walrus's GALUMPH added to its frames npz (glb_frames.py's layout) for tools/bake_animals.py.

  py -3 tools/walrus_move.py IN_frames.npz OUT_frames.npz

(user 2026-11-18: "the walrus doesnt move at all. add movement animations".) The scan is unrigged (its idle is owl_head.py's
head turn), so the body's own way of moving on land is made here: a walrus hauls itself along on its fore flippers, the
chest heaving up and forward while the hind end drags and then humps after it -- a wave of LIFT that runs from the chest
to the tail, the body rocking nose-up / nose-down with it, and squashing a little along its length as the hind end catches
up. Taken from the idle's first frame (the rest pose):

    lift(t, ph) = H * (A_wave * env(t) * sin(ph - 2 pi * 0.9 t) + A_rock * (0.5 - t) * sin(ph))     t: 0 head .. 1 tail
    along(t, ph) = L * A_surge * (t - 0.5) * cos(ph)                                                   (the squash)

with the body's long horizontal axis and its head end found as bake_animals.py finds them (the higher end). The lift never
pushes the belly under its rest: below the rest's belly line only the upward part is kept, so it lifts off the ground and
comes back down on it. "walk" 16 frames over 1.2 s; "run" 12 frames over 0.75 s, every amplitude x1.6. The idle and alert
are kept as they were.
"""
import math
import sys

import numpy as np

src, out = sys.argv[1], sys.argv[2]
d = np.load(src, allow_pickle=False)
res = {k: d[k] for k in d.files}
R = d['clip_idle'][0].astype(np.float64)
used = np.unique(d['tris'])
P = R[used]
xy = P[:, :2] - P[:, :2].mean(0)
ev, evec = np.linalg.eigh(np.cov(xy.T))
ax = evec[:, np.argmax(ev)]
t = xy @ ax
lo, hi = np.percentile(t, 12), np.percentile(t, 88)
if P[t > hi, 2].mean() < P[t < lo, 2].mean():   # (the head is the higher end -- bake_animals' own rule)
    ax = -ax
tAll = (R[:, :2] - P[:, :2].mean(0)) @ ax          # along the body, every vertex
tmin, tmax = (P[:, :2] - P[:, :2].mean(0)) @ ax, None
L = float(tmin.max() - tmin.min())
head = float(tmin.max())
u = np.clip((head - tAll) / max(L, 1e-9), 0.0, 1.0)   # 0 the head .. 1 the tail
z0, z1 = float(P[:, 2].min()), float(P[:, 2].max())
H = z1 - z0
hz = (R[:, 2] - z0) / max(H, 1e-9)                  # 0 the ground .. 1 the top
env = 0.55 + 0.45 * np.cos(np.pi * u) ** 2           # (most at the chest and the tail, the middle carried)
dirv = np.array([ax[0], ax[1], 0.0])                # toward the head


def clip(n, amp):
    fr = []
    for f in range(n):
        ph = 2.0 * math.pi * f / n
        lift = H * amp * (0.075 * env * np.sin(ph - 2.0 * math.pi * 0.9 * u) + 0.06 * (0.5 - u) * math.sin(ph))
        # (the belly comes back down to the ground, never through it: under ~a fifth of the height only the lift up)
        low = hz < 0.2
        lift = np.where(low, np.maximum(lift, 0.0) * (hz / 0.2) + lift * (1.0 - hz / 0.2) * (lift > 0), lift)
        along = L * amp * 0.03 * (0.5 - u) * math.cos(ph)
        V = R + lift[:, None] * np.array([0.0, 0.0, 1.0])[None, :] + along[:, None] * dirv[None, :]
        fr.append(V.astype(np.float32))
    return np.array(fr)


for name, n, secs, amp in (('walk', 16, 1.2, 1.0), ('run', 12, 0.75, 1.6)):
    res['clip_' + name] = clip(n, amp)
    res['dur_' + name] = np.array([secs, n], np.float32)
    res['parts_' + name] = np.array([n], np.int32)
np.savez_compressed(out, **res)
print('walrus_move: %d verts, length %.2f, height %.2f units -> walk 16, run 12 -> %s' % (len(R), L, H, out))
