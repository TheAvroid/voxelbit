"""bake_eagle.py -- the bald eagle from a rigged, animated eagle, voxelised at 10 cm in the eagles' frame layout.

(user 2026-11-17: "I want you to find a high quality 3d eagle and voxelize it. our current eagle is becoming stale. the
wings are stiff.")

SOURCE (C:/voxelbit/source/animals/eagle, CC-BY -- see CREDITS in game/assets/life):
  eagle.glb   "animated EAGLE" by Asim3d (https://sketchfab.com/3d-models/animated-eagle-8fb150270adb45aa9653e857f3fa351b),
              made in iClone: one action, motion4, a 126-frame loop (24 fps) of about five wing beats, no glide.

WHAT IT WRITES (game/assets/life/eagle/, read by ai/eagles.h in songgen::eagleFrame's layout -- x across, y nose to
tail with the nose at y 0, z up; every frame in ONE grid with the body at the same voxels, so the body never bobs
as the wings move):
  00..15.vox  one wing beat, frame 00 the GLIDE (the wings spread level, mid-downstroke) -- the beat starts and ends
              on it, as the engine's soar/beat cycle wants (a beat ends on frame 0 and the wings come to rest)
  16..19.vox  THE GLIDE'S FLEX: the beat a hair either side of 00 (-3.5, -1.75, +1.75, +3.5 % of a beat) -- the
              engine sways between them while gliding, so the primaries flex instead of the wings freezing
  eagle.json  {"span_m", "beat_frames", "source"}

  python tools/bake_eagle.py
"""
import json
import math
import os
import sys

import numpy as np

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import bake_animals as ba  # noqa: E402
import bake_parrots as bp  # noqa: E402

V = ba.V
SRC = 'eagle/eagle'
SPEC = 'eagle.spec.json'
OUT = '%s/eagle' % ba.LIFE
SPAN_M = 4.4      # wingtip to wingtip at full spread: twice life, as the grown eagle (ai/eagles.h: "drawn at 10")
FLEX = (-0.035, -0.0175, 0.0175, 0.035)


def voxelise(P, F, Frgb, dims):
    """coverage voxels AND every voxel the surface passes through (bake_cardinal's), made solid -- a wing at 10 cm is
    a sheet one or two voxels thick and coverage alone leaves holes in it"""
    from scipy.spatial import cKDTree
    keep = (ba.coverage(P, F, dims) >= 0.12) | ba.surface_mask(P, F, dims)
    keep = ba.solidify(keep)
    tree = cKDTree(P[F].mean(1))
    vox = {}
    for x, y, z in zip(*np.nonzero(keep)):
        _, idx = tree.query(np.array([(x + 0.5) * V, (y + 0.5) * V, (z + 0.5) * V]), k=4)
        vox[(int(x), int(y), int(z))] = Frgb[idx].mean(0)
    return vox


def main():
    d = ba.export_frames(SRC, SPEC)
    F = d['tris']
    clip = d['clip_all'].astype(np.float64)   # (208, V, 3), Blender Z up
    head, tail, pelvis = d['mark_head'], d['mark_tail'], d['mark_pelvis']
    used = np.unique(F)
    n = clip.shape[0]

    # -- THE FRAME: nose along -y (the engine's y runs nose -> tail), x across, z up ---------------------------------
    rest = clip[0]
    fwd = rest[head].mean(0) - rest[tail].mean(0)
    fwd[2] = 0.0
    fwd /= np.linalg.norm(fwd)
    up = np.array([0.0, 0.0, 1.0])
    across = np.cross(fwd, up)            # the bird's right
    R = np.stack([across, -fwd, up])      # rows: x across, y nose->tail, z up

    def body_c(P):
        return P[pelvis].mean(0)

    # -- THE BEAT: wingtip height over the body, per frame; a beat runs between two moments the tips pass level going
    #    DOWN with the wings spread (mid-downstroke -- the glide pose) ----------------------------------------------
    def tip_dz(P):
        Q = (P[used] - body_c(P)) @ R.T
        L, Rr = Q[np.argmin(Q[:, 0])], Q[np.argmax(Q[:, 0])]
        return 0.5 * (L[2] + Rr[2]), Q[:, 0].max() - Q[:, 0].min()
    dz = np.zeros(n)
    span = np.zeros(n)
    for i in range(n):
        dz[i], span[i] = tip_dz(clip[i])
    cross = [i for i in range(n - 1) if dz[i] > 0.0 >= dz[i + 1]]
    beats = []
    for a, b in zip(cross, cross[1:]):
        if 15 <= b - a <= 45:
            amp = dz[a:b + 1].max() - dz[a:b + 1].min()
            # the glide pose: how spread and how level the wings are at the crossing
            beats.append((amp * min(span[a], span[b]), a, b))
    if not beats:
        raise SystemExit('no clean beat found; crossings %s' % cross)
    beats.sort(reverse=True)
    _, t0, t1 = beats[0]
    # the exact crossing, between the integer frames
    def exact(i):
        return i + dz[i] / (dz[i] - dz[i + 1])
    s0, s1 = exact(t0), exact(t1)
    print('eagle: %d frames, crossings %s; beat %.2f..%.2f (%.1f frames, amp %.1f)' % (n, cross, s0, s1, s1 - s0,
                                                                                 beats[0][0] / min(span[t0], span[t1])))

    def pose(t):
        i = int(math.floor(t)) % n
        j = (i + 1) % n
        u = t - math.floor(t)
        P = clip[i] * (1.0 - u) + clip[j] * u
        return (P - body_c(P)) @ R.T

    ts = [s0 + (s1 - s0) * f / 16.0 for f in range(16)] + [s0 + (s1 - s0) * k for k in FLEX]
    poses = [pose(t) for t in ts]
    # -- SIZE: full spread at the glide pose -> SPAN_M ------------------------------------------------------------
    sp = poses[0][used, 0].max() - poses[0][used, 0].min()
    k = SPAN_M / sp
    poses = [P * k for P in poses]
    allP = np.concatenate([P[used] for P in poses], 0)
    lo, hi = allP.min(0) - V, allP.max(0) + V
    dims = tuple(int(math.ceil((hi[a] - lo[a]) / V)) + 1 for a in range(3))
    print('  scale x%.5f: span %.2f m, length %.2f m; grid %s' % (k, sp * k, (poses[0][used, 1].max() - poses[0][used, 1].min()),
                                                               dims))

    Frgb = d['tri_rgb'].astype(np.float64)
    frames = [voxelise(P - lo, F, Frgb, dims) for P in poses]

    # -- EYES: black, one each side of the head, in every frame (bake_parrots' mark_on_side) -------------------------
    EYE = bp.EYE
    eyes = []
    for P, vox in zip(poses, frames):
        hc = P[head].mean(0) - lo
        hw = P[head, 0].max() - P[head, 0].min()
        got, taken = [], set()
        for sx in (-1, 1):
            ep = hc + np.array([sx * 0.40 * hw, -0.20 * hw, 0.12 * hw])
            kk = bp.mark_on_side(vox, ep, (sx, 0), taken)
            if kk is not None:
                taken.add(kk)
                got.append(kk)
        eyes.append(got)
    use_eyes = all(len(g) == 2 for g in eyes)
    print('  eyes: %s' % ('every frame' if use_eyes else 'none (%d of %d)' % (sum(len(g) == 2 for g in eyes), len(eyes))))

    # -- ONE PALETTE: 24 + the eye --------------------------------------------------------------------------------
    from scipy.spatial import cKDTree
    allrgb = np.array([c for vox in frames for c in vox.values()])
    pal = ba.kmeans(allrgb, 24)
    ptree = cKDTree(pal)
    pal = np.concatenate([pal, np.array([EYE], np.float64)], 0)
    os.makedirs(OUT, exist_ok=True)
    for fn in os.listdir(OUT):
        if fn.endswith('.vox') and fn[:2].isdigit():
            os.remove(os.path.join(OUT, fn))
    for fi, vox in enumerate(frames):
        q = {kk: int(ptree.query(c)[1]) + 1 for kk, c in vox.items()}
        if use_eyes:
            for kk in eyes[fi]:
                q[kk] = len(pal)
        ba.write_vox('%s/%02d.vox' % (OUT, fi), dims, q, pal)
    json.dump({'span_m': SPAN_M, 'beat_frames': 16, 'flex_frames': len(FLEX), 'grid': list(dims),
               'source': 'source/animals/eagle/eagle.glb ("animated EAGLE" by Asim3d, CC-BY); baked by tools/bake_eagle.py',
               'beat': [round(s0, 2), round(s1, 2)]},
              open('%s/eagle.json' % OUT, 'w'), indent=1)
    print('  wrote %s: %d frames, %d voxels a frame' % (OUT, len(frames), int(np.mean([len(v) for v in frames]))))


if __name__ == '__main__':
    main()
