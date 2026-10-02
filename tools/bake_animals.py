"""bake_animals.py -- the deer, the bear and the camel from rigged, animated
models, voxelised at 10 cm.

(user 2026-09-28: "do the recommended pipeline for the procedurally generated
life" -> Sketchfab scans chosen.)

SOURCES (C:/voxelbit/source/animals, CC-BY -- see CREDITS in game/assets/life):
  deer.glb   "Deer Animated Cel Shading 3D Model"  by WildMesh 3D  (55 animations)
  bear.glb   "Realistic Animated Bear 3D Model"    by WildMesh 3D  (81 animations)
  camel.glb  "Camel"                                by eb78         (idle x2, walk)

  1. tools/glb_frames.py (inside Blender) samples each chosen animation into
     posed meshes, with each triangle's colour read from the artist's texture.
  2. this: the animal is turned to face -y, stood on z = 0, scaled so its
     withers stand at the height the game wants (twice the real animal for the
     adult deer, bear and camel -- the user's "2x" -- the cub at 1x), and
     voxelised at 10 cm by COVERAGE (4x4x4 samples, 3-axis ray-parity vote).
     Each voxel takes the colour of the nearest triangles; the colours of the
     whole animal are reduced to a small palette so every frame shares it.
  3. <life>/<name>/<clip>/NN.vox + <life>/<name>/clips.json (frames, fps, the
     ground speed each cycle was animated at, scaled with the size).

  python tools/bake_animals.py [deer_doe deer_buck bear bear_cub camel alligator redfox]
"""
import json
import math
import os
import struct
import subprocess
import sys

import numpy as np
from scipy.spatial import cKDTree

SRC = 'C:/voxelbit/source/animals'
LIFE = 'C:/voxelbit/game/assets/life'
BLENDER = 'C:/Program Files/Blender Foundation/Blender 4.4/blender.exe'
V = 0.1          # THE RULE
SUB = 4

# name -> (source glb, spec, target withers height m, objects dropped, size factor for timing)
ANIMALS = {
    # mule deer, twice size: buck 2.0 m at the withers, the doe 0.9 of him
    # ...THE BUCK UPGRADED (user 2026-10-02: "upgrade the deer (buck) to the
    # buck located in the zip file"): WildMesh's purchased "Deer Animated"
    # (Animated Animals 1.0), 58 actions, the antlers its Chifre mesh. The doe
    # stays on the Sketchfab deer below; the old buck was
    #   'deer_buck': ('deer', 'deer.spec.json', 2.00, [], 2.0),
    'deer_buck': ('wildmesh/Deer 1.0/Deer Animated.fbx', 'deer_wm.spec.json', 2.00, [], 2.0),
    # ...THE DOE UPGRADED (user 2026-10-02: "work on the new doe. make sure to
    # keep the old doe and let me switch between them"): WildMesh's purchased
    # doe -- rigged, NO actions in its FBX (the .blend is from a newer Blender)
    # -- driven by its deer's 58 on the same Rig* skeleton (spec actions_from).
    # The old doe's frames were kept as life/deer_doe_old; it was
    #   'deer_doe':  ('deer', 'deer.spec.json', 1.80, ['Chifre_Chifre_0'], 2.0),
    'deer_doe':  ('wildmesh/Doe 1.0/Doe Animated.fbx', 'doe_wm.spec.json', 1.80, [], 2.0),
    # ELK (user 2026-10-02: "add the elk to the game. the birch forest and the pine
    # forest. and the oak forest"): WildMesh's purchased "Elk Animated", 57
    # actions on the deer's Rig* skeleton -- the deer's clip mapping. A bull:
    # Wikipedia's 1.3-1.5 m at the shoulder, ~1.4x a mule deer's -- 2.6 m here,
    # between the buck (2.0, drawn at 2x) and the moose (2.9) as in life.
    'elk':       ('wildmesh/Elk 1.0/Elk Animated.fbx', 'elk_wm.spec.json', 2.60, [], 1.8),
    # black bear: the adult twice size (1.8 m), the cub the real animal (0.9 m)
    # BY LENGTH (user 2026-09-28: "is the bear the right size? it looks a
    # little small"): the model is short for its height, so sized by its
    # shoulder it came out 2.7 m long where a doubled black bear is 3.3-3.6
    # (head and body 1.5-1.8 m). Now 3.3 m long, the shoulder ~2.3 m; the cub
    # is the real animal, 1.65 m.
    'bear':      ('bear', 'bear.spec.json', ('length', 3.30), [], 2.0),
    'bear_cub':  ('bear', 'bear.spec.json', ('length', 1.65), [], 1.0),
    # dromedary, twice size: the band measured is the HUMP on a camel, so its
    # target is the hump's -- 2.2 m real, 4.3 m doubled (withers ~3.7)
    # ...BACK TO REAL SIZE (user 2026-09-28: "restore the camel to the correct
    # height"): the hump at 2.15 m, the withers ~1.85, ~3.1 m long.
    'camel':     ('camel', 'camel.spec.json', 2.15, [], 1.0),
    # AMERICAN ALLIGATOR (user 2026-09-28: "procedurally generate the alligator
    # too instead of the current one. same methods as everything else"): an
    # adult male, 3.7 m nose to tail -- a LENGTH, the one measure a reptile
    # lying on its belly has. "Alligator Animated" by Muhammad (CC-BY): its one
    # action is an in-place crawl that loops exactly every 20 frames from 20.
    'alligator': ('gator_b', 'gator.spec.json', ('length', 3.70), [], 1.0),
    # MOOSE (user 2026-10-02: "replace our moose with wildmeshes moose and put
    # the toggle on the \ keybind", "make sure the moose comes with all the
    # animations"): WildMesh 3D's "Moose Animated" (bought: Animated Animals
    # 1.0), 58 actions in the FBX. A bull at the grown moose's size: 1.95 m at
    # the hump, at 1.5 -- 2.9 m. Its antlers are the Chifre_ mesh (left out of
    # the withers measure, as the buck's).
    'moose':     ('wildmesh/Moose 1.0/Moose Animated.fbx', 'moose.spec.json', 2.90, [], 1.5),
    # RED FOX (user 2026-10-02: "redo the redfox. find a high quality fox model
    # on sketchfab like you did the deer"). "Animated Red Fox - 3D Animal Model"
    # by AnimalMesh 3D (CC-BY, 65 actions); its fur cards (Object_98) are left
    # out in the spec. BY LENGTH, like the bear: at the grown fox's 0.6 m
    # shoulder the model came out 1.31 m nose to brush where the grown one is
    # ~1.85, and its legs fell under a voxel. 1.8 m is twice a real red fox
    # (Wikipedia: head and body 0.45-0.90 m, tail 0.30-0.50) -- the adults'
    # "2x", as the deer and the bear.
    'redfox':    ('fox', 'fox.spec.json', ('length', 1.80), [], 2.0),
}


# animals whose head is NOT the higher end of the body -- see the orientation
FLIP = {'alligator'}


def export_frames(src, spec):
    npz = '%s/%s_frames.npz' % (SRC, src)
    sp = '%s/%s' % (SRC, spec)
    if not os.path.exists(npz) or os.path.getmtime(npz) < os.path.getmtime(sp):
        subprocess.run([BLENDER, '-b', '--factory-startup', '-P', 'C:/voxelbit/tools/glb_frames.py', '--',
                        '%s/%s' % (SRC, src if src.lower().endswith('.fbx') else src + '.glb'), npz, sp],
                       check=True, capture_output=True)
    return np.load(npz, allow_pickle=False)


# -- coverage voxelisation (as bake_player.py) --------------------------------
def parity_inside(T, P, axis):
    a1, a2 = [k for k in range(3) if k != axis]
    inside = np.zeros(len(P), bool)
    keys = np.round(P[:, [a1, a2]], 5)
    uniq, inv = np.unique(keys, axis=0, return_inverse=True)
    inv = inv.reshape(-1)
    t0, t1, t2 = T[:, 0], T[:, 1], T[:, 2]
    lo = np.minimum(np.minimum(t0, t1), t2)
    hi = np.maximum(np.maximum(t0, t1), t2)
    order = np.argsort(inv)
    starts = np.searchsorted(inv[order], np.arange(len(uniq)))
    ends = np.append(starts[1:], len(order))
    for ci, (u, v) in enumerate(uniq):
        m = (lo[:, a1] <= u) & (hi[:, a1] >= u) & (lo[:, a2] <= v) & (hi[:, a2] >= v)
        if not m.any():
            continue
        A, B, C = t0[m], t1[m], t2[m]
        v0 = B[:, [a1, a2]] - A[:, [a1, a2]]
        v1 = C[:, [a1, a2]] - A[:, [a1, a2]]
        v2 = np.array([u, v]) - A[:, [a1, a2]]
        den = v0[:, 0] * v1[:, 1] - v1[:, 0] * v0[:, 1]
        ok = np.abs(den) > 1e-12
        den = np.where(ok, den, 1.0)
        bb = (v2[:, 0] * v1[:, 1] - v1[:, 0] * v2[:, 1]) / den
        cc = (v0[:, 0] * v2[:, 1] - v2[:, 0] * v0[:, 1]) / den
        aa = 1 - bb - cc
        hit = ok & (aa >= 0) & (bb >= 0) & (cc >= 0)
        if not hit.any():
            continue
        zc = (aa * A[:, axis] + bb * B[:, axis] + cc * C[:, axis])[hit]
        pts = order[starts[ci]:ends[ci]]
        cnt = (zc[None, :] > P[pts, axis][:, None]).sum(1)
        inside[pts] = (cnt % 2) == 1
    return inside


def coverage(Vp, F, dims):
    SX, SY, SZ = dims
    T = Vp[F]
    g = (np.arange(SUB) + 0.5) / SUB
    xs = (np.arange(SX)[:, None] + g[None, :]).reshape(-1) * V
    ys = (np.arange(SY)[:, None] + g[None, :]).reshape(-1) * V
    zs = (np.arange(SZ)[:, None] + g[None, :]).reshape(-1) * V
    P = np.stack(np.meshgrid(xs, ys, zs, indexing='ij'), -1).reshape(-1, 3)
    bmin, bmax = Vp.min(0) - 1e-3, Vp.max(0) + 1e-3
    near = np.all((P >= bmin) & (P <= bmax), 1)
    ins = np.zeros(len(P), bool)
    Q = P[near]
    votes = sum(parity_inside(T, Q, ax).astype(int) for ax in range(3))
    ins[near] = votes >= 2
    return ins.reshape(SX, SUB, SY, SUB, SZ, SUB).sum((1, 3, 5)) / float(SUB ** 3)


def write_vox(path, dims, vox, pal):
    def chunk(cid, content, children=b''):
        return cid + struct.pack('<II', len(content), len(children)) + content + children
    size = chunk(b'SIZE', struct.pack('<III', *dims))
    body = b''.join(struct.pack('<BBBB', x, y, z, c) for (x, y, z), c in sorted(vox.items()))
    xyzi = chunk(b'XYZI', struct.pack('<I', len(vox)) + body)
    rgba = b''
    for i in range(256):
        c = pal[i] if i < len(pal) else (0, 0, 0)
        rgba += struct.pack('<BBBB', int(c[0]), int(c[1]), int(c[2]), 255)
    os.makedirs(os.path.dirname(path), exist_ok=True)
    open(path, 'wb').write(b'VOX ' + struct.pack('<I', 150) + chunk(b'MAIN', b'', size + xyzi + chunk(b'RGBA', rgba)))


def kmeans(X, k, it=20, seed=1):
    rng = np.random.default_rng(seed)
    C = X[rng.choice(len(X), size=min(k, len(X)), replace=False)].astype(np.float64)
    for _ in range(it):
        d = ((X[:, None, :] - C[None, :, :]) ** 2).sum(-1)
        a = d.argmin(1)
        for j in range(len(C)):
            if (a == j).any():
                C[j] = X[a == j].mean(0)
    return C


def paint_alligator(vox):
    """AN AMERICAN ALLIGATOR'S COLOURS, from the shape. The model (Muhammad's
    "Alligator Animated") carries no texture at all -- it is flat grey -- so the
    coat is generated: near-black olive along the back, a lighter olive down
    the flanks, cream along the belly and the underside of the jaw (the lowest
    voxel of every column), faint bands across the tail, and a scaly dither
    over all of it."""
    cols = {}
    for (x, y, z) in vox:
        lo, hi = cols.get((x, y), (z, z))
        cols[(x, y)] = (min(lo, z), max(hi, z))
    ys = [k[1] for k in vox]
    y0, y1 = min(ys), max(ys)
    back = [np.array(c, float) for c in ((30, 34, 26), (38, 42, 31), (46, 49, 36))]
    flank = [np.array(c, float) for c in ((62, 62, 44), (72, 70, 50))]
    belly = [np.array(c, float) for c in ((198, 188, 150), (182, 172, 134))]
    band = np.array((58, 60, 44), float)
    for (x, y, z) in list(vox):
        lo, hi = cols[(x, y)]
        h = (x * 73856093 ^ y * 19349663 ^ z * 83492791) & 0xFF
        if z == lo and hi > lo:
            c = belly[h & 1]
        elif z == lo:
            c = flank[h & 1]
        elif z < hi:
            c = flank[(h >> 1) & 1]
        else:
            c = back[h % 3]
            # the tail: the back half, a lighter band every three voxels
            if y > y0 + (y1 - y0) * 0.55 and (y // 3) % 2 == 0:
                c = band
        vox[(x, y, z)] = c


def paint_spots(Pm, F, Frgb, wh):
    """White spots, a fawn's: two rows either side of the spine from the
    shoulders to the rump and a scatter lower on the flanks -- on the upper body
    only (not the head, the legs, the belly or the tail). `Pm` the rest pose in
    the game's metres (facing -y, feet at z 0), `wh` the withers height."""
    cen = Pm[F].mean(1)
    y0, y1 = cen[:, 1].min(), cen[:, 1].max()
    L = y1 - y0
    xm = np.median(cen[:, 0])
    spots = []
    rng = np.random.default_rng(0xD0E)
    # the rows: along the back, a spot every ~0.16 m, either side of the spine
    for t in np.arange(0.30, 0.74, 0.085):
        for side in (-1, 1):
            for off, zf in ((0.07, 0.97), (0.15, 0.88)):
                j = rng.uniform(-0.02, 0.02, 3)
                spots.append(np.array([xm + side * off, y0 + t * L, wh * zf]) + j)
    # the scatter, lower on the flanks
    for _ in range(14):
        t = rng.uniform(0.32, 0.72)
        side = rng.choice([-1, 1])
        spots.append(np.array([xm + side * rng.uniform(0.17, 0.24), y0 + t * L, wh * rng.uniform(0.66, 0.80)]))
    S = np.array(spots)
    upper = (cen[:, 2] > 0.60 * wh) & (cen[:, 1] > y0 + 0.26 * L) & (cen[:, 1] < y0 + 0.78 * L)
    tree = cKDTree(S)
    dist, _ = tree.query(cen)
    hit = upper & (dist < 0.075)
    Frgb[hit] = (246, 243, 236)
    print('           white spots: %d spots, %d triangles' % (len(S), int(hit.sum())))


def bake(name, only_clip=None, meta_only=False):
    src, spec, withers, drop, size = ANIMALS[name]
    d = export_frames(src, spec)
    specj = json.load(open('%s/%s' % (SRC, spec)))
    tris, trgb, tobj, objs = d['tris'], d['tri_rgb'], d['tri_obj'], [str(o) for o in d['objs']]
    keep = np.array([objs[o] not in drop for o in tobj])
    F = tris[keep]
    Frgb = trgb[keep].astype(np.float64)
    clips = [c for c in specj['clips'] if 'clip_' + c in d]
    # -- ORIENTATION AND SIZE, from the first frame of the idle (or walk) ----
    ref = d['clip_' + ('idle' if 'idle' in clips else 'walk')][0]
    used = np.unique(F)
    # MEASURED WITHOUT THE ANTLERS: they sweep back over the shoulders, and a
    # buck measured with them came out a quarter too small beside his doe
    mF = tris[np.array([not objs[o].startswith('Chifre') for o in tobj])]
    R = ref[np.unique(mF)]
    # the long horizontal axis is the body; the HEAD end is the higher one
    xy = R[:, :2] - R[:, :2].mean(0)
    ev, evec = np.linalg.eigh(np.cov(xy.T))
    ax = evec[:, np.argmax(ev)]
    t = xy @ ax
    lo, hi = np.percentile(t, 12), np.percentile(t, 88)
    headHigh = R[t > hi, 2].mean() > R[t < lo, 2].mean()
    fwd = ax if headHigh else -ax
    # ...EXCEPT THE ALLIGATOR, whose tail rides higher than its flat head: the
    # rule put its tail tip in front and walked it backwards
    if name in FLIP:
        fwd = -fwd
    yaw = math.atan2(fwd[0], fwd[1])   # turn fwd onto +y, then flip to -y

    def orient(P):
        c, s = math.cos(yaw), math.sin(yaw)
        x = P[..., 0] * c - P[..., 1] * s
        y = P[..., 0] * s + P[..., 1] * c
        return np.stack([x, -y, P[..., 2]], -1)   # facing -y
    Ro = orient(R)
    ground = Ro[:, 2].min()
    # WITHERS: the top of the back just behind the shoulders -- the highest
    # body point in the slab 30-42% of the length back from the nose, which
    # clears the raised head and neck in front and (for the camel) the hump
    ys = Ro[:, 1]
    L = ys.max() - ys.min()
    slab = (ys > ys.min() + 0.40 * L) & (ys < ys.min() + 0.55 * L)
    wz = np.percentile(Ro[slab, 2], 98) - ground
    k = (withers[1] / L) if isinstance(withers, tuple) else withers / wz
    print('%-9s withers %.2f model units -> x%.3f; length %.2f m' % (name, wz, k, L * k))
    legZ = 0.45 * wz * k   # the band "legCoverage" applies to: under the belly

    def place(P):
        # IN PLACE: an animation that travels (root motion) is re-centred on
        # its own middle every frame -- the game moves the animal, not the clip
        Q = orient(P)
        Q[..., 2] -= ground
        Q[..., :2] -= Q[..., :2].reshape(-1, 2).mean(0) - Ro[:, :2].mean(0)
        return Q * k
    # -- THE DOE'S WHITE SPOTS (user 2026-10-02: "add white spots to the doe")
    #    Painted on the TRIANGLES, in the rest pose, so they ride the body
    #    through every clip (spots stamped on the voxels would slide about).
    if name == 'deer_doe':
        paint_spots(place(ref), F, Frgb, withers if not isinstance(withers, tuple) else 1.8)
    # -- ONE GRID FOR EVERY CLIP, centred on the idle body ------------------
    allP = np.concatenate([place(fr) for c in clips for fr in d['clip_' + c]], 0)
    cx, cy = place(R)[:, 0].mean(), place(R)[:, 1].mean()
    half = np.max(np.abs(allP[:, :2] - [cx, cy]), 0) + 0.15
    dims = (int(math.ceil(2 * half[0] / V)) | 1, int(math.ceil(2 * half[1] / V)), int(math.ceil(allP[:, 2].max() / V)) + 1)
    off = np.array([dims[0] * V * 0.5 - cx, dims[1] * V * 0.5 - cy, 0.0])
    print('           grid %s' % (dims,))
    # -- THE MANIFEST: timing, ground speed, body --------------------------
    # The clip plays at the artist's timing, slowed by sqrt(size) for a body
    # grown `size` times (dynamic similarity; the spec's "speedup" scales it on
    # top -- the bear's rise onto its hind legs is quickened to game time). The
    # ground speed is measured, not assumed: the median rearward speed of the
    # points of the body touching the ground, in the in-place clip -- which is
    # exactly the speed at which the game must move the animal so the planted
    # feet do not skate.
    man = {}
    for c in clips:
        cs = specj['clips'][c]
        fr = d['clip_' + c]
        n = len(fr)
        secs, first = (float(d['dur_' + c][0]), int(d['dur_' + c][1])) if ('dur_' + c) in d else (n / 16.0, n)
        # (a one-frame clip holds still: any rate will do, not n/0)
        fps = (n / secs if secs > 1e-3 else 1.0) / math.sqrt(size) * float(cs.get('speedup', 1.0))
        loop = 0
        if 'parts' in cs:
            loop = first
        elif not cs.get('loop', True):
            loop = n // 2
        speed = 0.0
        # (a clip SPED UP from another -- the alligator's charge is its crawl
        # at 2.5x -- has no ground speed of its own worth measuring; the row's
        # speed stands)
        if c in ('walk', 'run') and not cs.get('speedup'):
            vs = []
            for f in range(n):
                A = place(fr[f])
                B = place(fr[(f + 1) % n])
                # TOUCHING THE GROUND: within 10 cm of it, in the placed
                # metres. (This was 0.18 m times the scale factor -- over a
                # metre for the alligator, whose whole body then "touched" and
                # measured a ground speed of nothing.)
                g = (A[used, 2] < 0.10) & (B[used, 2] < 0.10)
                if g.any():
                    vs.extend(list(B[used][g, 1] - A[used][g, 1]))
            if vs:
                speed = float(np.median(vs)) * fps
        man[c] = {'frames': int(n), 'fps': round(float(fps), 3), 'loopFrom': int(loop),
                  'speed': round(float(max(0.0, speed)), 3)}
        # RISE / HOLD / DOWN: the hold is one still frame and the way down is
        # the artist's own -- not the rise played backwards, which sank the
        # bear through the rise's crouch before it dropped to all fours
        if ('parts_' + c) in d and len(d['parts_' + c]) == 3:
            pl = [int(v) for v in d['parts_' + c]]
            man[c]['hold'] = pl[0]
            man[c]['down'] = pl[0] + pl[1]
    Pi = place(R)
    man['body'] = {'hx': round(float(np.percentile(np.abs(Pi[:, 0] - Pi[:, 0].mean()), 97)), 3),
                   'hz': round(float((Pi[:, 1].max() - Pi[:, 1].min()) * 0.5), 3),
                   'withers': float(withers[1] if isinstance(withers, tuple) else withers), 'scale': round(float(k), 4)}
    os.makedirs('%s/%s' % (LIFE, name), exist_ok=True)
    json.dump(man, open('%s/%s/clips.json' % (LIFE, name), 'w'), indent=1)
    print('           ' + ', '.join('%s %.1f fps%s' % (c, m['fps'], (' %.2f m/s' % m['speed']) if m['speed'] else '')
                                     for c, m in man.items() if c != 'body'))
    if meta_only:
        return man, dims, k
    # -- VOXELS, THEN ONE PALETTE ------------------------------------------
    per = {}
    allrgb = []
    marks = {}   # clip -> frame -> {voxel: rgb} -- see MARKS
    for c in clips:
        if only_clip and c != only_clip:
            continue
        fr = d['clip_' + c]
        out = []
        for f in range(len(fr)):
            P = place(fr[f]) + off
            cov = coverage(P, F, dims)
            cen = P[F].mean(1)
            tree = cKDTree(cen)
            vox = {}
            # 12%: at 10 cm a leg is about a voxel thick and fills none of them
            # much; a higher bar left the animals standing on hooves alone
            # "legCoverage": a lower bar under the belly only. A fox's leg is
            # ~6 cm through, half a voxel, and at 12% the legs broke into
            # floating dots mid-stride; lowering it everywhere would fatten
            # the whole body by a layer.
            keepm = cov >= 0.12
            if 'legCoverage' in specj:
                zlim = int(round(legZ / V))
                keepm[:, :, :zlim] |= cov[:, :, :zlim] >= float(specj['legCoverage'])
            for x, y, z in zip(*np.nonzero(keepm)):
                q = np.array([(x + 0.5) * V, (y + 0.5) * V, (z + 0.5) * V])
                _, idx = tree.query(q, k=6)
                col = Frgb[idx].mean(0)
                vox[(int(x), int(y), int(z))] = col
            if name == 'alligator':
                paint_alligator(vox)
            # MARKS (spec "markColour", user 2026-10-02: "add black eyes to this
            # recently generated fox"): a feature far under a voxel -- the fox's
            # eye is 2 cm -- never wins the coverage vote or the colour average.
            # Each frame, the voxel holding the mark's centre (or the nearest
            # solid one) takes its colour; two marks in one voxel (eyes on a
            # head two voxels wide) push the second to the nearest free solid
            # voxel on its own side.
            # ON THE SURFACE, ON ITS OWN SIDE: the nearest voxel whose
            # neighbour outward across the head (away from the marks' middle)
            # is empty -- the right eye first landed inside the head and could
            # not be seen from the right.
            taken = set()
            mcs = specj.get('markColour', {})
            mpts = {mk: P[d['mark_' + mk]].mean(0) for mk in mcs
                    if ('mark_' + mk) in d and len(d['mark_' + mk])}
            midx = np.mean([p[0] for p in mpts.values()]) if mpts else 0.0
            keys = np.array(list(vox.keys()), np.float64) if vox else np.zeros((0, 3))
            cen = (keys + 0.5) * V
            for mk, mp in mpts.items():
                sx = 1 if mp[0] >= midx else -1
                dd = ((cen - mp) ** 2).sum(1)
                pick = None
                for j in np.argsort(dd):
                    kk = tuple(int(v) for v in keys[j])
                    if kk in taken:
                        continue
                    if pick is None:
                        pick = kk   # the fallback: nearest free, exposed or not
                    if (kk[0] + sx, kk[1], kk[2]) not in vox:
                        pick = kk
                        break
                if pick is None:
                    continue
                taken.add(pick)
                marks.setdefault(c, {}).setdefault(f, {})[pick] = tuple(mcs[mk])
            allrgb.extend(vox.values())
            out.append(vox)
        per[c] = out
    pal = kmeans(np.array(allrgb), 24)
    ptree = cKDTree(pal)
    # -- A BLACK BEAR (user: "a bear in the pine forest" -- the black bear, and
    #    its research said black). WildMesh's coat is a brown bear's; the
    #    PATTERN is kept -- the palette is ranked by brightness and laid onto a
    #    black bear's ramp, near-black fur to the tan of the muzzle, which is
    #    the lightest thing on the texture as it is on the animal.
    if src == 'bear':
        lum = pal @ np.array([0.299, 0.587, 0.114])
        rank = np.argsort(np.argsort(lum)) / max(1, len(pal) - 1)
        ramp = np.array([(14, 12, 12), (24, 21, 20), (32, 28, 26), (40, 34, 31), (52, 43, 37),
                         (96, 76, 58), (150, 118, 86)], np.float64)
        stops = np.array([0.0, 0.25, 0.5, 0.7, 0.82, 0.92, 1.0])
        pal = np.stack([np.interp(rank, stops, ramp[:, j]) for j in range(3)], 1)
    # each mark colour its OWN palette entry, after the k-means ones -- a 2-voxel
    # feature would be averaged away into the coat by the clustering
    mcols = sorted({col for cm in marks.values() for fm in cm.values() for col in fm.values()})
    if mcols:
        pal = np.concatenate([pal, np.array(mcols, np.float64)], 0)
    # -- THE GROWN FOX'S ORANGE (user 2026-10-02: "make the recently
    #    generated fox orange like the fox before it"). AnimalMesh's texture
    #    comes out a dull tan at 24 colours. Each entry is classed -- dark
    #    stockings, pale fur, the grey-brown between, the coat -- and laid by
    #    brightness rank onto mammalgen's kRedFox colours (coat, back, pale,
    #    dark), so the texture's pattern stays and only the hue is the grown
    #    one's. The tongue (a red entry) and the eye marks are left alone.
    if name == 'redfox':
        lum = pal @ np.array([0.299, 0.587, 0.114])
        mx, mn = pal.max(1), pal.min(1)
        sat = (mx - mn) / np.maximum(mx, 1.0)
        red = (pal[:, 0] > pal[:, 1] * 1.6) & (np.abs(pal[:, 1] - pal[:, 2]) < 12)   # the tongue
        red[len(pal) - len(mcols):] = True   # ...and the marks (the eyes): never recoloured
        def ramp(sel, cols):
            ix = np.nonzero(sel)[0]
            if not len(ix):
                return
            r = np.argsort(np.argsort(lum[ix])) / max(1, len(ix) - 1)
            cols = np.array(cols, np.float64)
            st = np.linspace(0.0, 1.0, len(cols))
            for j, i in enumerate(ix):
                pal[i] = [np.interp(r[j], st, cols[:, q]) for q in range(3)]
        dark = (lum < 55) & ~red
        pale = (sat < 0.2) & (lum >= 140)
        grey = (sat < 0.3) & (lum >= 55) & (lum < 140) & ~red
        coat = ~(dark | pale | grey | red)
        ramp(dark, [(24, 18, 16), (34, 26, 22), (48, 36, 30)])
        ramp(grey, [(70, 50, 38), (120, 70, 40), (200, 190, 178)])
        ramp(pale, [(230, 222, 208), (242, 236, 224), (246, 242, 234)])
        ramp(coat, [(158, 68, 28), (170, 74, 30), (184, 82, 34), (198, 92, 40), (210, 104, 48)])
    meta = {}
    for c, frames in per.items():
        # A CLIP THAT GOT SHORTER LEAVES ITS OLD TAIL BEHIND, and the engine
        # reads NN.vox until one is missing -- the fox's graze went 48 -> 30
        # frames and played 18 stale ones. Clear the clip's frames first.
        cdir = '%s/%s/%s' % (LIFE, name, c)
        if os.path.isdir(cdir):
            for fn in os.listdir(cdir):
                if fn.endswith('.vox'):
                    os.remove(os.path.join(cdir, fn))
        for f, vox in enumerate(frames):
            q = {}
            for kk, col in vox.items():
                q[kk] = int(ptree.query(col)[1]) + 1
            for kk, col in marks.get(c, {}).get(f, {}).items():
                q[kk] = len(pal) - len(mcols) + mcols.index(col) + 1
            write_vox('%s/%s/%s/%02d.vox' % (LIFE, name, c, f), dims, q, pal)
        cs = specj['clips'][c]
        meta[c] = {'frames': len(frames), 'voxels': [len(v) for v in frames]}
    print('           %s' % ', '.join('%s %d (%d vox)' % (c, m['frames'], int(np.mean(m['voxels']))) for c, m in meta.items()))
    return meta, dims, k


def main():
    meta = '--meta' in sys.argv
    names = [a for a in sys.argv[1:] if not a.startswith('--')] or list(ANIMALS)
    for n in names:
        bake(n, meta_only=meta)


if __name__ == '__main__':
    main()
