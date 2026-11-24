"""CARRY A HAND-PAINTED MODEL'S COLOURS ONTO EVERY FRAME (user 2026-11-23: "call the yellow bird wren. I updated the vox
file" -- the user repainted yellow_bird/old.vox into a wren's browns; the game draws rotate/ and flight/, not old.vox).

    py -3 tools/paint_frames.py <src life dir> <dst life dir> <painted .vox> <ref frame> [--force]

<painted> and <ref> hold the same voxels at the same places (ref = a frame as it was before painting, e.g. rotate/00.vox);
every voxel of every frame in <src> is found in <ref> -- the frame is lined up on <ref> by the colours that occur once in
both (eye, beak, cheek...: a least-squares fit, mirroring allowed), then one nearest pairing of all the voxels, by place
first and colour second -- and takes the painted colour of its voxel. A voxel more than <ref> has takes its colour's
main paint (a colour <ref> lacks: the nearest <ref> colour's).
<dst> gets every file of <src>, the frames repainted, <painted> copied as is.
"""
import collections
import os
import shutil
import sys

import numpy as np

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import whiten_animal as W  # noqa: E402

LIFE = W.LIFE


def load(p):
    head, ch = W.read(p)
    pal = W.get(ch, b'RGBA')[1]
    vs = W.voxels(ch)
    col = lambda i: bytes(pal[4 * (i - 1):4 * (i - 1) + 3])
    return head, ch, pal, vs, col


def norm_pos(vs):
    a = np.array([v[:3] for v in vs], float)
    return a - a.min(axis=0)


def fit(A, B):
    """least-squares A -> B: rotation (or mirror) + translation"""
    ca, cb = A.mean(0), B.mean(0)
    U, _, Vt = np.linalg.svd((A - ca).T @ (B - cb))
    R = (U @ Vt).T
    return lambda X: (X - ca) @ R.T + cb


def paint(ref, painted, frame, out):
    _, _, _, rv, rc = ref
    head, ch, pal, fv, fc = load(frame)
    rpos, fpos = norm_pos(rv), norm_pos(fv)
    rcol = [rc(v[3]) for v in rv]
    fcol = [fc(v[3]) for v in fv]
    rn, fn = collections.Counter(rcol), collections.Counter(fcol)
    anchors = [c for c in rn if rn[c] == 1 and fn.get(c) == 1]
    A = np.array([rpos[rcol.index(c)] for c in anchors])
    B = np.array([fpos[fcol.index(c)] for c in anchors])
    T = fit(A, B) if len(anchors) >= 3 else (lambda X: X)
    rt = T(rpos)
    err = float(np.mean(np.linalg.norm(T(A) - B, axis=1))) if len(anchors) >= 3 else -1.0
    # BY PLACE FIRST, COLOUR SECOND: one pairing of all the voxels, a colour mismatch costing kMismatch voxels of
    # distance -- a hand-posed frame sometimes gives the voxel at a spot its neighbour's colour (the user's one white
    # eyebrow voxel sat on such a spot in 7 of 20 frames), and it still takes the paint of the ref voxel at that spot
    from scipy.optimize import linear_sum_assignment
    kMismatch = 1.0
    D = np.linalg.norm(fpos[:, None, :] - rt[None, :, :], axis=2)
    D += kMismatch * np.array([[0.0 if fcol[i] == rcol[j] else 1.0 for j in range(len(rv))] for i in range(len(fv))])
    new = [None] * len(fv)
    for i, j in zip(*linear_sum_assignment(D)):
        new[i] = painted[j]
    for i in range(len(fv)):
        if new[i] is None:   # (a voxel more than the ref: its colour's main paint, or the nearest ref colour's)
            c = fcol[i]
            near = c if c in rn else min(rn, key=lambda k: sum((a - b) ** 2 for a, b in zip(k, c)))
            new[i] = collections.Counter(painted[j] for j in range(len(rv)) if rcol[j] == near).most_common(1)[0][0]
    # palette: each old index keeps its slot for its most common new colour; the rest take free slots
    used = {v[3] for v in fv}
    free = [i for i in range(1, 256) if i not in used]
    byidx = collections.defaultdict(list)
    for i, v in enumerate(fv):
        byidx[v[3]].append(i)
    xyzi = W.get(ch, b'XYZI')[1]
    for idx, members in byidx.items():
        cnt = collections.Counter(new[i] for i in members)
        main = cnt.most_common(1)[0][0]
        pal[4 * (idx - 1):4 * (idx - 1) + 3] = main
        extra = {}
        for i in members:
            if new[i] != main:
                if new[i] not in extra:
                    s = free.pop(0)
                    pal[4 * (s - 1):4 * (s - 1) + 4] = new[i] + bytes([255])
                    extra[new[i]] = s
                xyzi[4 + 4 * i + 3] = extra[new[i]]
    W.write(out, head, ch)
    return len(anchors), err


def main():
    if len(sys.argv) < 5:
        sys.exit(__doc__)
    src, dst = os.path.join(LIFE, sys.argv[1]), os.path.join(LIFE, sys.argv[2])
    pp, rp = os.path.join(src, sys.argv[3]), os.path.join(src, sys.argv[4])
    if os.path.exists(dst) and '--force' not in sys.argv:
        sys.exit('paint_frames: %s is there already (--force: written over)' % dst)
    ref = load(rp)
    pv = load(pp)
    at = {tuple(p): pv[4](v[3]) for p, v in zip(norm_pos(pv[3]).astype(int), pv[3])}
    rk = [tuple(p) for p in norm_pos(ref[3]).astype(int)]
    if set(rk) != set(at):
        sys.exit('paint_frames: %s and %s do not hold the same voxels in the same places' % (pp, rp))
    painted = [at[k] for k in rk]   # (ref's order -- MagicaVoxel may save them in another)
    for root, _, files in os.walk(src):
        od = os.path.join(dst, os.path.relpath(root, src))
        os.makedirs(od, exist_ok=True)
        for f in sorted(files):
            s, d = os.path.join(root, f), os.path.join(od, f)
            if f.lower().endswith('.vox') and os.path.abspath(s) != os.path.abspath(pp):
                na, err = paint(ref, painted, s, d)
                print('  %-22s %2d anchors, fit off %.2f vox' % (os.path.relpath(s, src), na, err))
            else:
                shutil.copy2(s, d)
    print('wrote %s' % dst)


if __name__ == '__main__':
    main()
