"""fish_swim.py -- a STATIC fish (glb_static.py's npz) made into swim frames for tools/bake_animals.py.

  python tools/fish_swim.py IN_static.npz OUT_frames.npz

(user 2026-11-18: "can you find me a high quality cod and salmon fish and voxelize it" -- the free scans are unrigged,
so the swim is made here.) The body's long axis is found (PCA over the vertices, in the horizontal plane), its HEAD is the
thicker end (the tail narrows to the fin), and every vertex is pushed sideways by a wave that runs head to tail:

    side(t, phase) = A * L * (0.12 + 0.88 t^2) * sin(phase - 2 pi * 0.85 t)      t: 0 at the head, 1 at the tail

-- a carangiform swim: the head nearly still, the tail sweeping. "swim" is 16 frames of a full beat at A 0.07; "idle" 16
frames at A 0.025, the slow fin-scull of a fish holding station. Written in glb_frames.py's layout (tris, tri_rgb, tri_obj,
objs, clip_<name>, dur_<name>, parts_<name>), so bake_animals.py takes it as an exported model.
"""
import sys

import numpy as np

src, out = sys.argv[1], sys.argv[2]
still = '--still' in sys.argv   # (one standing frame, 'idle' -- the owl, 2026-11-18)
# --amp A: the swim's tail sweep over the length (0.07) -- the bass at 0.6 m swung 4 cm, under half a voxel, and did not
# seem to swim at all (user 2026-11-18: "the bass doesnt seem to swim")
AMP = float(sys.argv[sys.argv.index('--amp') + 1]) if '--amp' in sys.argv else 0.07
d = np.load(src, allow_pickle=False)
V = d['verts'].astype(np.float64)
xy = V[:, :2] - V[:, :2].mean(0)
ev, evec = np.linalg.eigh(np.cov(xy.T))
ax = evec[:, np.argmax(ev)]
t = xy @ ax
L = t.max() - t.min()
# the head is the thicker end: compare the cross-section spread in the first and last 15% along the axis
lo, hi = t.min() + 0.15 * L, t.max() - 0.15 * L
spread = lambda m: np.ptp(V[m, 2]) + np.ptp(xy[m] @ np.array([-ax[1], ax[0]]))
if spread(t > hi) > spread(t < lo):
    ax, t = -ax, -t
# --flip: THE WAVE FROM THE OTHER END (user 2026-12-09, the catfish: "the tail is stiff"): bake_animals stood the catfish scan
# with this tool's swinging end at the FRONT, and fish_refine then sculpted the head, whiskers and forked tail onto that
# grid -- so the swim swept the head (4.8 voxels) and left the tail still (1.0). Flipped, the baked fish's own tail sweeps
if '--flip' in sys.argv:
    ax, t = -ax, -t
u = (t - t.min()) / max(L, 1e-9)                  # 0 head .. 1 tail
side = np.array([-ax[1], ax[0], 0.0])             # horizontal, across the body


def clip(amp, n):
    fr = []
    for f in range(n):
        ph = 2.0 * np.pi * f / n
        s = amp * L * (0.12 + 0.88 * u * u) * np.sin(ph - 2.0 * np.pi * 0.85 * u)
        fr.append((V + s[:, None] * side[None, :]).astype(np.float32))
    return np.array(fr)


res = {k: d[k] for k in ('tris', 'tri_rgb', 'tri_obj', 'objs')}
for name, amp, secs in ((('idle', 0.0, 1.0),) if still else (('swim', AMP, 0.9), ('idle', AMP * 0.36, 2.4))):
    res['clip_' + name] = clip(amp, 1 if still else 16)
    res['dur_' + name] = np.array([secs, 1 if still else 16], np.float32)
    res['parts_' + name] = np.array([1 if still else 16], np.int32)
np.savez_compressed(out, **res)
print('fish_swim: %d verts, %d tris, length %.2f units -> %s' % (len(V), len(d['tris']), L, out))
