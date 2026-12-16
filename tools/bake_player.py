"""bake_player.py -- the player's body: a rigged, animated human voxelised at 10 cm.

(user 2026-10-12: "we need a high quality player model from the internet" ->
"use microsofts rocketbox" -> "voxelize a rigged character model for our game.
make sure that f5 lets us go in 3rd person, then front facing person, then back
to first person")

SOURCE (C:/voxelbit/source/player/rocketbox, gitignored -- MIT, see
game/assets/player/CREDITS.txt):
  Export/Male_Adult_08.fbx   Microsoft Rocketbox "Male_Adult_08" -- light blue
                             shirt and jeans (the 09-28 body was asked for in
                             jeans and a cyan shirt); 1.83 m, the Bip01 skeleton
  Textures/m014_*_color.tga  its colour maps (the FBX names the artist's disk)
  anim/*.fbx                 Rocketbox clips on the same skeleton: idle and the
                             motion-extracted ("xy", in place) walk and run
  player.spec.json           what tools/glb_frames.py samples

  1. glb_frames.py (inside Blender) samples each clip into posed meshes.
  2. this: turned to face -y (the engine's -z), feet on z = 0, every frame of
     every clip on ONE grid with the body's root at its middle -- so the engine
     stands the box's bottom-middle on the player's feet and nothing jumps
     between frames -- and voxelised at 10 cm (coverage + the surface itself,
     then solidify: a forearm is one voxel thick and must not break).
  3. game/assets/player/<clip>/NN.vox + game/assets/player/player.json
     (frames, the clip's length, the ground speed it was animated at).

  py tools/bake_player.py
"""
import json
import math
import os
import subprocess
import sys

import numpy as np
from scipy.spatial import cKDTree

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import bake_animals as ba  # noqa: E402

V = ba.V
# THE SOURCES, by name (py tools/bake_player.py [name]; the first is the default).
# Each bakes into the one folder the engine reads, game/assets/player.
MODELS = {
    # Quaternius' Universal Base Characters (CC0), the free Standard: the Superhero
    # male (the user's pick 2026-10-12 after "still not a fan of the model": "Stylized,
    # Quaternius") -- a bare body in shorts, so the clothes are PAINTED by the spec's
    # "paint" -- in the Universal Animation Library's clips (CC0, the same rig)
    'quaternius': ('C:/voxelbit/source/player/quaternius/Universal Base Characters[Standard]/Base Characters/'
                   'Godot - UE/Superhero_Male_FullBody.gltf', 'C:/voxelbit/source/player/quaternius/player.spec.json'),
    # Microsoft Rocketbox's Male_Adult_08 (MIT), the first try
    'rocketbox': ('C:/voxelbit/source/player/rocketbox/Export/Male_Adult_08.fbx',
                  'C:/voxelbit/source/player/rocketbox/player.spec.json'),
    # ...and the same man at 1 cm, as rigid limbs (main_rig_cm, game/assets/player1cm -- user 2026-10-12)
    'rocketbox1cm': ('C:/voxelbit/source/player/rocketbox/Export/Male_Adult_08.fbx',
                     'C:/voxelbit/source/player/rocketbox/player1cm.spec.json'),
    # ...and at 5 cm (user 2026-10-12: "rebake the man at 5cm") -- the same spec and frames, game/assets/player5cm
    'rocketbox5cm': ('C:/voxelbit/source/player/rocketbox/Export/Male_Adult_08.fbx',
                     'C:/voxelbit/source/player/rocketbox/player1cm.spec.json'),
    # ...and at 5 cm ON THE GRID (user 2026-10-12: "make sure its aligned to the grid") -- main_grid
    'rocketbox5cmgrid': ('C:/voxelbit/source/player/rocketbox/Export/Male_Adult_08.fbx',
                         'C:/voxelbit/source/player/rocketbox/player1cm.spec.json'),
    # KayKit Adventurers' Knight (CC0, Kay Lousberg) at 10 cm ON THE GRID, for redstone.bat ONLY (user 2026-12-13:
    # "find me a new player model that would fit our 10cm voxel resolution and make the animation on the grid like the
    # rest of the life" -> KayKit; "only apply this to redstone.bat. leave earth.bat alone") -- game/assets/playerkaykit
    'kaykit10grid': ('C:/voxelbit/source/player/kaykit/KayKit-Character-Pack-Adventures-1.0-main/addons/'
                     'kaykit_character_pack_adventures/Characters/gltf/Knight.glb',
                     'C:/voxelbit/source/player/kaykit/knight.spec.json'),
    # ...REPLACED the same morning by Kenney's Blocky Characters (CC0), "k" -- the red shirt, beard and jeans (user:
    # "looks terrible. get us a new model. this doesnt resemble a player at all"). Rigid parts keyed by their NODES (no
    # skin): tools/gltf_node_frames.py samples them, not Blender -- game/assets/playerblocky
    'blocky10grid': ('C:/voxelbit/source/player/kenney_blocky/x/Models/GLB format/character-k.glb',
                     'C:/voxelbit/source/player/kenney_blocky/character-k.spec.json'),
    # Rocketbox's Male_Adult_05 (MIT) at 10 cm ON THE GRID, for redstone.bat (user 2026-12-13: "find me a high quality
    # free player model and voxelize it to 10cm") -- game/assets/playerrb05
    'rocketbox05grid': ('C:/voxelbit/source/player/rocketbox05/Export/Male_Adult_05.fbx',
                        'C:/voxelbit/source/player/rocketbox05/male05.spec.json'),
}
# main_grid's voxel and folder, by name
GRID = {'rocketbox5cmgrid': (0.05, 'C:/voxelbit/game/assets/player5cm'),
        'kaykit10grid': (0.10, 'C:/voxelbit/game/assets/playerkaykit'),
        'blocky10grid': (0.10, 'C:/voxelbit/game/assets/playerblocky'),
        'rocketbox05grid': (0.10, 'C:/voxelbit/game/assets/playerrb05')}
NAME = sys.argv[1] if len(sys.argv) > 1 else 'quaternius'
SRCF, SPEC = MODELS[NAME]
# (each spec its own sampled frames: player.spec.json -> player_frames.npz, player1cm.spec.json -> player1cm_frames.npz)
NPZ = os.path.join(os.path.dirname(SPEC), os.path.basename(SPEC).replace('.spec.json', '') + '_frames.npz')
OUT = 'C:/voxelbit/game/assets/player'
HEIGHT = 1.97   # TWENTY VOXELS (user 2026-10-12: "make sure that the person is 20 voxels tall"): the
                # crown in voxel 19 -- at 2.00 it touched a 21st -- and the eye the player's 2.0 m
PALETTE = 32
# the clips that carry him over the ground (main_rig measures their stride); every other clip is in place
TRAVELS = {'walk', 'run', 'sprint', 'crouch_fwd', 'walk_formal', 'swim_fwd', 'push'}


def frames():
    if json.load(open(SPEC)).get('node_anim'):   # (rigid parts keyed by their nodes: no Blender)
        tool = 'C:/voxelbit/tools/gltf_node_frames.py'
        if not os.path.exists(NPZ) or os.path.getmtime(NPZ) < max(os.path.getmtime(SPEC), os.path.getmtime(tool)):
            subprocess.run([sys.executable, '-I', tool, SRCF, NPZ, SPEC], check=True)
        return np.load(NPZ, allow_pickle=False)
    if not os.path.exists(NPZ) or os.path.getmtime(NPZ) < max(os.path.getmtime(SPEC),
                                                             os.path.getmtime(ba.__file__.replace('bake_animals', 'glb_frames'))):
        subprocess.run([ba.BLENDER, '-b', '--factory-startup', '-P', 'C:/voxelbit/tools/glb_frames.py', '--',
                        SRCF, NPZ, SPEC], check=True, capture_output=True)
    return np.load(NPZ, allow_pickle=False)


def paint(d, spec, Frgb):
    """spec "paint": [{"marks": [...], "rgb": [r,g,b]} | {"objects": [...], "rgb": ...}, ...]
    in order, a later one over an earlier: a triangle with two of its three corners
    in the marks (bone weights >= 0.5) or on the objects takes the colour -- times
    the texture's own light and shade there (0.8-1.2 of its region's mean), so a
    shirt keeps the folds the skin under it was drawn with"""
    F = d['tris']
    objs = [str(o) for o in d['objs']]
    lum = Frgb @ np.array([0.299, 0.587, 0.114])
    for p in spec.get('paint', []):
        sel = np.zeros(len(F), bool)
        if p.get('marks'):
            m = np.zeros(F.max() + 1, bool)
            for mk in p['marks']:
                m[d['mark_' + mk]] = True
            sel |= m[F].sum(1) >= 2
        # "grey": every triangle still the texture's own colourless grey or black
        # -- the base body's shorts, whose waistband is weighted half to the hip
        # and half to the spine and so sits in neither mark
        if p.get('grey'):
            mx, mn = Frgb.max(1), Frgb.min(1)
            sel |= (mx - mn) < 0.12 * np.maximum(mx, 1.0)
        for on in p.get('objects', []):
            ids = [i for i, n in enumerate(objs) if n.startswith(on)]
            sel |= np.isin(d['tri_obj'], ids)
        if not sel.any():
            print('PAINT: nothing under', p)
            continue
        shade = np.clip(lum[sel] / max(1.0, lum[sel].mean()), 0.8, 1.2)
        Frgb[sel] = np.clip(np.array(p['rgb'], np.float64)[None, :] * shade[:, None], 0, 255)
        print('PAINT %d tris %s' % (sel.sum(), p.get('name', '')))


def main():
    d = frames()
    spec = json.load(open(SPEC))
    F = d['tris']
    Frgb = d['tri_rgb'].astype(np.float64)
    paint(d, spec, Frgb)
    clips = list(spec['clips'])
    used = np.unique(F)
    rest = d['clip_idle'][0]
    # -- FACING: heels to toes, in the rest pose ----------------------------
    fwd = rest[d['mark_toe']].mean(0) - rest[d['mark_heel']].mean(0)
    yaw = math.atan2(fwd[1], fwd[0])
    # turn so forward is -y -- by whole quarter turns: the toes splay, and
    # heel-to-toe read the avatar 6 degrees off the axis it was built on
    a = round((-math.pi / 2 - yaw) / (math.pi / 2)) * (math.pi / 2)
    ca, sa = math.cos(a), math.sin(a)
    R = np.array([[ca, -sa, 0], [sa, ca, 0], [0, 0, 1]])
    h = rest[used, 2].max() - rest[used, 2].min()
    k = HEIGHT / h
    print('rest height %.3f m -> x%.4f, facing %.0f deg turned %.0f' % (h, k, math.degrees(yaw), math.degrees(a)))
    # every frame of every clip: turned, scaled, the rest pose's root (its
    # mean x,y) at the origin, each clip's lowest point on z = 0
    root = (rest[used] @ R.T * k)[:, :2].mean(0)
    posed = {}
    for c in clips:
        P = d['clip_' + c].astype(np.float64) @ R.T * k
        P[:, :, :2] -= root
        P[:, :, 2] -= P[:, used, 2].min()
        posed[c] = P
    allP = np.concatenate([posed[c][:, used].reshape(-1, 3) for c in clips], 0)
    half = np.abs(allP[:, :2]).max(0) + V
    nx, ny = int(math.ceil(half[0] / V)) * 2 + 1, int(math.ceil(half[1] / V)) * 2 + 1
    nz = int(math.ceil(allP[:, 2].max() / V)) + 1
    dims = (nx, ny, nz)
    off = np.array([nx * V / 2, ny * V / 2, 0.0])
    print('grid %dx%dx%d (%.2f x %.2f x %.2f m)' % (nx, ny, nz, nx * V, ny * V, nz * V))

    # -- VOXELS, then one palette for all of them ---------------------------
    vox = {}
    for c in clips:
        for f, P in enumerate(posed[c]):
            Pm = P + off
            keep = (ba.coverage(Pm, F, dims) >= 0.25) | ba.surface_mask(Pm, F, dims)
            keep = ba.solidify(keep)
            tree = cKDTree(Pm[F].mean(1))
            # each voxel the colour of the NEAREST triangle -- averaging four
            # (as the animals do) mixed skin and shirt into grey-teal at the
            # sleeve and the collar, where a person's colours meet hard
            pts = np.argwhere(keep)
            _, idx = tree.query((pts + 0.5) * V, k=1)
            cols = Frgb[idx]
            vox[(c, f)] = (pts, cols)
            print('  %s %02d: %d voxels' % (c, f, len(pts)))
    allc = np.concatenate([v[1] for v in vox.values()], 0)
    pal = ba.kmeans(allc, PALETTE)
    ptree = cKDTree(pal)
    import shutil
    for c in clips:   # a clip shorter than the last bake's leaves no stale frames behind
        shutil.rmtree('%s/%s' % (OUT, c), ignore_errors=True)
    meta = {'grid': list(dims), 'voxel': V, 'height': HEIGHT, 'source': NAME, 'clips': {}}
    for c in clips:
        n = len(posed[c])
        for f in range(n):
            pts, cols = vox[(c, f)]
            q = ptree.query(cols)[1] + 1
            ba.write_vox('%s/%s/%02d.vox' % (OUT, c, f), dims,
                         {tuple(int(v) for v in p): int(i) for p, i in zip(pts, q)}, pal)
        dur, _ = d['dur_' + c]
        # THE GROUND SPEED THE CYCLE WAS ANIMATED AT: a cycle is two steps,
        # and a step is as long as the feet ever get apart along the way
        # (sampling the planted foot's slide read 0.8 m/s for the walk AND
        # the run -- at 16 and 12 frames a cycle the "planted" foot is half
        # the time the one already lifting)
        P = posed[c]
        fl, fr = d['mark_footL'], d['mark_footR']
        step = max(abs(P[f][fl, 1].mean() - P[f][fr, 1].mean()) for f in range(n))
        speed = 2.0 * step / float(dur) if c != 'idle' else 0.0
        meta['clips'][c] = {'frames': n, 'seconds': round(float(dur), 4), 'speed': round(abs(speed), 3)}
        print('%s: %d frames, %.2f s, ground speed %.2f m/s' % (c, n, dur, abs(speed)))
    json.dump(meta, open(OUT + '/player.json', 'w'), indent=1)
    print('wrote', OUT)


# -- CLEANED UP (user 2026-10-12: "can you clean up the player model a bit: its a bit jagged") ---------------------
# A limb one or two voxels thick came out of the coverage test thicker here and thinner there, so it stepped along
# its length -- and turned off the grid, every step showed. STRAIGHTEN gives each arm and leg piece ONE cross-section,
# the cells at least half its slices have, from end to end (a clean prism, as a Minecraft limb is); MAJORITY takes a
# voxel whose colour its neighbours outvote to theirs (the stray skin squares on the shirt).
LIMBS = ('upperarm', 'lowerarm', 'thigh', 'calf')


def straighten(P, C, shape=None):
    """...and with `shape` (a cross-section's cells about its middle -- the bone above's, see LOWER), wears that
    one instead of its own, centred where its own was. Returns the points, their colours and its shape."""
    ext = P.max(0) - P.min(0) + 1
    ax = int(np.argmax(ext))
    o = [i for i in range(3) if i != ax]
    slices = {}
    for pp in P:
        slices.setdefault(int(pp[ax]), set()).add((int(pp[o[0]]), int(pp[o[1]])))
    cnt = {}
    for s in slices.values():
        for c in s:
            cnt[c] = cnt.get(c, 0) + 1
    sec = [c for c, k in cnt.items() if 2 * k >= len(slices)] or [max(cnt, key=cnt.get)]
    mid = np.mean(np.array(sec, dtype=np.float64), 0)
    # SQUARE (user 2026-10-12: "the limbs need to stay consistent when moving as well"): a 2 x 3 limb turning about its
    # own length showed its narrow side and then its wide one, so it swelled and shrank as he walked -- an upper
    # bone keeps a square block of its narrower side, centred where it was, and the bone below wears the same
    if shape is None:
        s = np.array(sec)
        n = int(min(s[:, 0].max() - s[:, 0].min() + 1, s[:, 1].max() - s[:, 1].min() + 1))
        h = (n - 1) / 2.0
        shape = [(du - h, dv - h) for du in range(n) for dv in range(n)]
    if shape is not None:
        # (half up, not Python's round: that sends 0.5 and 1.5 to 0 and 2 -- a 2-wide square three cells apart)
        sec = sorted({(int(np.floor(mid[0] + du + 0.5)), int(np.floor(mid[1] + dv + 0.5))) for du, dv in shape})
    own = [(u - mid[0], v - mid[1]) for u, v in sec]
    out = []
    for a in range(min(slices), max(slices) + 1):
        for (u, v) in sec:
            q = [0, 0, 0]
            q[ax], q[o[0]], q[o[1]] = a, u, v
            out.append(q)
    out = np.array(out)
    _, i = cKDTree(P).query(out)   # each its nearest own voxel's colour -- a sleeve's edge stays where it was
    return out, C[i], own


# THE LOWER BONE WEARS THE UPPER'S CROSS-SECTION (user 2026-10-12: "make the bottom portion of the leg the same size
# as the top half of the leg. the bottom half is too large. do the arm sections the same way")
LOWER = {'calf_l': 'thigh_l', 'calf_r': 'thigh_r', 'lowerarm_l': 'upperarm_l', 'lowerarm_r': 'upperarm_r'}


def reprism(P, C, ax, lo, hi):
    """The part as its own cross-section, from `lo` to `hi` along `ax` -- its colours its nearest old voxel's."""
    o = [i for i in range(3) if i != ax]
    sec = sorted({(int(pp[o[0]]), int(pp[o[1]])) for pp in P})
    out = []
    for a in range(lo, hi + 1):
        for (u, v) in sec:
            q = [0, 0, 0]
            q[ax], q[o[0]], q[o[1]] = a, u, v
            out.append(q)
    out = np.array(out)
    _, i = cKDTree(P).query(out)
    return out, C[i]


def majority(P, C):
    idx = {tuple(int(v) for v in pp): i for i, pp in enumerate(P)}
    out = C.copy()
    for i, pp in enumerate(P):
        vals = [C[j] for d in np.ndindex(3, 3, 3)
                for j in [idx.get((int(pp[0]) + d[0] - 1, int(pp[1]) + d[1] - 1, int(pp[2]) + d[2] - 1))] if j is not None]
        u, k = np.unique(vals, return_counts=True)
        if k.max() >= 4 and k.max() > vals.count(C[i]):
            out[i] = u[k.argmax()]
    return out


def kabsch(X, Y):
    """the rotation R and translation t that carry X onto Y best (least squares)"""
    cx, cy = X.mean(0), Y.mean(0)
    H = (X - cx).T @ (Y - cy)
    U, _, Vt = np.linalg.svd(H)
    D = np.diag([1.0, 1.0, np.sign(np.linalg.det(Vt.T @ U.T))])
    R = Vt.T @ D @ U.T
    return R, cy - R @ cx


def main_rig():
    """THE RIGID LIMBS (user 2026-10-12: "research how teardown does their player
    models? maybe we should try to rotate the joints and limbs off the grid" ->
    "build it"). Teardown's way: a voxel model per bone, each frame only that
    bone's transform -- the limbs turn freely, never re-voxelised. The body is
    voxelised ONCE, in the bind pose ("rest": arms out, every limb along an
    axis, so a forearm is a clean line of voxels), and cut into the spec's
    parts by skin weight: each voxel to its nearest vertex's strongest part,
    and to any other part that vertex leans on by 0.3 or more -- the overlap
    that keeps an elbow from opening a gap when it bends. Each clip frame is
    then one rigid transform a part, fitted (Kabsch) from the part's own
    vertices at rest to the same vertices posed.

      game/assets/player/parts/NN.vox   a part, in its own box
      game/assets/player/rig.txt        the parts' rest corners, and per clip
                                        frame a 3x4 [R | t] a part (vox metres:
                                        x, y, z up; feet on z = 0; facing -y)"""
    d = frames()
    spec = json.load(open(SPEC))
    F = d['tris']
    Frgb = d['tri_rgb'].astype(np.float64)
    paint(d, spec, Frgb)
    clips = [c for c in spec['clips'] if c != 'rest']
    used = np.unique(F)
    rest = d['clip_rest'][0].astype(np.float64)
    fwd = rest[d['mark_toe']].mean(0) - rest[d['mark_heel']].mean(0)
    yaw = math.atan2(fwd[1], fwd[0])
    a = round((-math.pi / 2 - yaw) / (math.pi / 2)) * (math.pi / 2)
    ca, sa = math.cos(a), math.sin(a)
    R0 = np.array([[ca, -sa, 0], [sa, ca, 0], [0, 0, 1]])
    k = HEIGHT / (rest[used, 2].max() - rest[used, 2].min())
    root = (rest[used] @ R0.T * k)[:, :2].mean(0)

    def place(P, floor):
        P = P.astype(np.float64) @ R0.T * k
        P[..., :2] -= root
        P[..., 2] -= floor(P)
        return P
    restP = place(rest, lambda P: P[used, 2].min())
    posed = {c: place(d['clip_' + c], lambda P: P[:, used, 2].min()) for c in clips}
    # -- THE BODY, ONCE, IN THE BIND POSE ------------------------------------
    g0 = np.floor(restP[used].min(0) / V) * V - V
    dims = tuple(int(v) for v in np.ceil((restP[used].max(0) - g0) / V) + 2)
    Pm = restP - g0
    keep = ba.solidify((ba.coverage(Pm, F, dims) >= 0.25) | ba.surface_mask(Pm, F, dims))
    # LEFT AND RIGHT ALIKE (see straighten): the bind pose is symmetric, so a voxel on either side fills its mirror --
    # the holes one side's coverage left (the hands) close, and the two arms and legs come out the same
    cx = -g0[0] / V - 0.5   # the root's x as a grid index (place() stood the root on x = 0)
    mir = np.round(2.0 * cx - np.arange(dims[0])).astype(int)
    ok = (mir >= 0) & (mir < dims[0])
    sym = keep.copy()
    sym[ok] |= keep[mir[ok]]
    keep = sym
    pts = np.argwhere(keep)
    cen = (pts + 0.5) * V
    _, ti = cKDTree(Pm[F].mean(1)).query(cen, k=1)
    cols = Frgb[ti]
    # -- CUT INTO PARTS by the nearest vertex's skin weights -----------------
    names = [str(n) for n in d['part_names']]
    W = d['part_w'].astype(np.float64)
    W = W / np.maximum(W.sum(1, keepdims=True), 1e-6)
    wv = used[W[used].max(1) > 0]
    _, vi = cKDTree(Pm[wv]).query(cen, k=1)
    Wv = W[wv[vi]]
    prim = Wv.argmax(1)
    pal = ba.kmeans(cols, PALETTE)
    # -- THE CLOTHES' TEXTURE (user 2026-10-12: "can you add more texture to the clothes") -------------------------
    # The painted tee and jeans came out as flat slabs (one colour each, then the majority filter). Each shirt and jeans
    # voxel now wears a grain -- a brightness its position picks, stable, about +-7% -- and the cut of the clothes: the
    # knees worn lighter, the jeans' cuffs, the collar, the shirt's hem and the sleeves' ends a shade darker. Skin,
    # hair and shoes are left as they are. The shades go on the END of the palette (palx), each made once.
    palx = [tuple(float(v) for v in c) for c in pal]
    variants = {}
    GRAIN = (0.90, 0.94, 0.97, 1.0, 1.0, 1.03, 1.06, 1.09)

    def variant(base, f):
        f = round(f / 0.02) * 0.02
        if abs(f - 1.0) < 1e-6:
            return int(base)
        key = (int(base), f)
        if key not in variants:
            c = np.clip(np.array(palx[int(base) - 1]) * f, 0, 255)
            palx.append(tuple(float(v) for v in c))
            assert len(palx) <= 255, 'palette full'
            variants[key] = len(palx)
        return variants[key]

    def cloth(P, Cq, pn):
        rgb = np.asarray(palx)[np.asarray(Cq) - 1]
        shirt = (rgb[:, 1] > rgb[:, 0] + 40) & (rgb[:, 2] > rgb[:, 0] + 40)
        jeans = ~shirt & (rgb[:, 2] > rgb[:, 0] + 35) & (rgb[:, 2] > rgb[:, 1] + 20)
        pid = names.index(pn) + 1
        zlo, zhi = int(P[:, 2].min()), int(P[:, 2].max())
        sleeveEnd = None
        if pn.startswith('upperarm') and shirt.any():
            sg = ARM[pn[-1]]['sgn']
            sleeveEnd = int((sg * P[shirt, 0]).max())
        # ...AND THE ARMS' SKIN A FINER GRAIN (user 2026-10-12: "make sure to also texture the hand too when in first
        # person"): the rods are what the first-person hand is made of (app_load.cpp's bareArmVox)
        skinArm = pn.startswith(('upperarm', 'lowerarm')) & ~shirt & ~jeans & (rgb[:, 0] > rgb[:, 2] + 30)
        out = np.array(Cq).copy()
        for i in range(len(P)):
            if skinArm[i]:
                x, y, z = (int(v) for v in P[i])
                h = ((x * 73856093) ^ (y * 19349663) ^ (z * 83492791) ^ (pid * 2654435761)) & 0xFFFFFFFF
                h = ((h ^ (h >> 13)) * 0x5BD1E995) & 0xFFFFFFFF
                out[i] = variant(Cq[i], (0.95, 0.98, 1.0, 1.02, 1.05)[(h >> 8) % 5])
                continue
            if not (shirt[i] or jeans[i]):
                continue
            x, y, z = (int(v) for v in P[i])
            h = ((x * 73856093) ^ (y * 19349663) ^ (z * 83492791) ^ (pid * 2654435761)) & 0xFFFFFFFF
            h = ((h ^ (h >> 13)) * 0x5BD1E995) & 0xFFFFFFFF
            f = GRAIN[(h >> 8) % len(GRAIN)]
            if jeans[i]:
                if (pn.startswith('calf') and z == zhi) or (pn.startswith('thigh') and z == zlo):
                    f *= 1.10   # the knee, worn
                if pn.startswith('calf') and z == zlo:
                    f *= 0.86   # the cuff
            else:
                if pn.startswith('chest') and z == zhi:
                    f *= 0.86   # the collar
                if pn.startswith('hips') and z == zhi:
                    f *= 0.88   # the hem
                if sleeveEnd is not None and ARM[pn[-1]]['sgn'] * x == sleeveEnd:
                    f *= 0.88   # the sleeve's end
            out[i] = variant(Cq[i], f)
        return out
    q = cKDTree(pal).query(cols)[1] + 1
    import shutil
    for c in ('idle', 'walk', 'run', 'parts'):
        shutil.rmtree('%s/%s' % (OUT, c), ignore_errors=True)
    corners = []
    # THE SKIN'S COLOUR: what the hands are made of (the waist's bare skin is painted over below -- see the hips)
    hands = [i for i, n in enumerate(names) if n.startswith('hand')]
    hsel = np.isin(prim, hands)
    skin = np.unique(q[hsel]) if hsel.any() else np.array([], dtype=q.dtype)   # every skin shade the hands use
    shapes = {}       # each limb's cross-section, for the bone below it (LOWER)
    # THE KNEE HALF WAY DOWN THE LEG THAT SHOWS (user 2026-10-12: "make the bottom portion of the leg the same size as the
    # top. its larger"): between the hips' bottom and the foot's top, so the thigh under the hips and the calf over
    # the foot are as long as each other -- the bind pose's own knee left the calf longer
    def ownZ(name):
        sel_ = prim == names.index(name)
        return pts[sel_][:, 2] if sel_.any() else None
    hipsZ = ownZ('hips')
    kneeOf = {}
    for sd in ('l', 'r'):
        fz = ownZ('foot_' + sd)
        if hipsZ is not None and fz is not None:
            kneeOf[sd] = (int(hipsZ.min()) + int(fz.max())) // 2
    shirtCol = None   # the chest's bottom layer's colour, for the hips' top (the shirt one voxel lower)
    # -- THE REFINEMENTS (user 2026-10-12: "make the arm limbs without the hands. just 2x2 voxel straws connected at
    #    the joints. make the upper part of the body the same width as the lowerpart of the body. the backside is
    #    sticking out past the legs") ---------------------------------------------------------------------------------
    # The LOWER BODY's width is the hips' own; the BACK of the legs is how far back the straightened thighs reach.
    pidx = {n: i for i, n in enumerate(names)}
    hipsP = pts[prim == pidx['hips']]
    lowX = (int(hipsP[:, 0].min()), int(hipsP[:, 0].max()))
    legBack = max(int(straighten(pts[prim == pidx[t]], q[prim == pidx[t]])[0][:, 1].max())
                  for t in ('thigh_l', 'thigh_r'))
    # THE ARMS ARE RODS: each side's shoulder, elbow and wrist from where its bones' skins meet in the bind pose
    # (the vertices weighted to both), as grid indices
    def joint(a, b):
        m = used[(W[used, pidx[a]] >= 0.3) & (W[used, pidx[b]] >= 0.3)]
        return Pm[m].mean(0) / V
    ARM = {}
    for s in ('l', 'r'):
        S, E, Wr = joint('chest', 'upperarm_' + s), joint('upperarm_' + s, 'lowerarm_' + s), joint('lowerarm_' + s, 'hand_' + s)
        sgn = 1 if E[0] > cx else -1   # which way this arm points in the T-pose
        Lu, Ll = max(2, int(round(np.linalg.norm(E - S)))), max(2, int(round(np.linalg.norm(Wr - E))))
        Ll += 1   # ONE VOXEL LONGER (user 2026-10-12: "make the arms on the playermodel one voxel longer"), at the forearm
        # ...ANOTHER, AND SPLIT IN HALF (user 2026-10-12: "make the arms one voxel longer, then split the arms in half"):
        # the arm one voxel longer again, and its two rods the SAME length -- sharing the elbow's voxel, as they do
        T = Lu + Ll + 1
        Lu = (T + 1) // 2
        Ll = T - Lu   # (the forearm's rod is Ll + 1 long: the elbow voxel and Ll more)
        # ...AND ONE VOXEL SHORTER, OFF THE TOP (user 2026-10-12: "make the characters arms one voxel shorter, dont take
        # away from the hand, but the shoulder should then move the arm up"): the upper rod loses its shoulder-end voxel;
        # the forearm and hand stay as they are, and hanging from the same shoulder pivot the whole arm sits a voxel up
        Lu -= 1
        edge = lowX[1] + 2 if sgn > 0 else lowX[0] - 2   # the first column past the chest (a voxel out each side: SIDE)
        cy, cz = int(round(S[1])), int(round(S[2]))      # the rod's middle: a cell boundary, so 2 x 2 sits on it
        ARM[s] = dict(sgn=sgn, Lu=Lu, Ll=Ll, edge=edge, cy=cy, cz=cz, S=S, E=E, Wr=Wr)
        print('ARM %s: rods of %d + %d voxels from column %d' % (s, Lu, Ll, edge))

    def rod(a, x0, n):
        """2 x 2 voxels, n long, from column x0 outward; each its colour from the same fraction of the way along the
        real arm (a sleeve stays a sleeve)"""
        out, col = [], []
        for i in range(n):
            x = x0 + a['sgn'] * i
            for dy in (-1, 0):
                for dz in (-1, 0):
                    out.append((x, a['cy'] + dy, a['cz'] + dz))
        out = np.array(out)
        f = np.abs(out[:, 0] - a['edge']) / float(a['Lu'] + a['Ll'])
        src = a['S'][None, :] + f[:, None] * (a['Wr'] - a['S'])[None, :]
        src[:, 1:] = (out[:, 1:] + 0.5)   # the arm's own height and depth
        _, j = cKDTree(pts[np.isin(prim, [pidx['upperarm_' + a['s']], pidx['lowerarm_' + a['s']]])]).query(src)
        armQ = q[np.isin(prim, [pidx['upperarm_' + a['s']], pidx['lowerarm_' + a['s']]])]
        return out, armQ[j]
    for s in ARM:
        ARM[s]['s'] = s
    # ...AND SKINNIER FRONT TO BACK (user 2026-10-12: "ok make the torso skinnier then what it is" -- "you made the
    # torso skinner in the wrong direction. try from the front and back"): as deep as the legs and no deeper, flush
    # with them front and back; as wide as the hips, as before. (torsoShift: a half-voxel move for a narrower torso,
    # left at 0.)
    torsoW = lowX[1] - lowX[0] + 1
    # FIVE WIDE (user 2026-10-12: "how wide is the torso?" -- six -- "make it 5 wide"): the box a voxel narrower, and
    # moved half a voxel so it stays centred on him (an odd width on an even grid); the arms come in with it
    torsoShift = 0.5 * V
    # THE LEGS A VOXEL SHORTER FROM THE TOP (user 2026-10-12: "can you make the legs 1 voxel shorter from the top?"):
    # the thighs lose their top layer and everything above them -- hips, chest, head, the arms and their pivots --
    # comes down the same voxel, so nothing opens between them (he is a voxel shorter)
    LEG_TRIM = 2   # (2: "again, take one voxel off at the top of the legs" -- the same day)
    SIDE = 1   # the torso's extra voxel each side (see the box)
    TORSO_LESS = 1   # voxels narrower than hips + 2 x SIDE
    legY = np.concatenate([straighten(pts[prim == pidx[t]], q[prim == pidx[t]])[0][:, 1] for t in ('thigh_l', 'thigh_r')])
    legFront = int(legY.min())
    kept = []   # the parts written -- the hands are not
    for p, pn in enumerate(names):
        if pn.startswith('hand'):
            corners.append(np.zeros(3))
            continue
        if pn.startswith(('upperarm', 'lowerarm')):
            a = ARM[pn[-1]]
            if pn.startswith('upperarm'):
                P, Cq = rod(a, a['edge'], a['Lu'])
            else:   # from the upper rod's last column -- one voxel of overlap at the elbow
                P, Cq = rod(a, a['edge'] + a['sgn'] * (a['Lu'] - 1), a['Ll'] + 1)
            lo = P.min(0)
            corners.append(g0 + lo * V - np.array([a['sgn'] * torsoShift, 0.0, LEG_TRIM * V]))   # (in to the skinnier torso; down with the legs)
            pd = tuple(int(v) for v in P.max(0) - lo + 1)
            Cq = cloth(P, Cq, pn)
            ba.write_vox('%s/parts/%02d.vox' % (OUT, len(kept)), pd,
                         {tuple(int(v) for v in (pp - lo)): int(c) for pp, c in zip(P, Cq)}, palx)
            print('PART %-11s %4d voxels (a rod), %dx%dx%d' % (pn, len(P), *pd))
            kept.append(p)
            continue
        # ...THE OVERLAP, TRIMMED (the cleanup, 2026-10-12): the torso keeps only its own voxels -- the chest took the
        # arms' skin from the bind pose and wore it as tan blocks at the waist once the arms came down -- and a limb
        # borrows across its joint only the one layer touching its own, not a slice of the next bone (the knee's step)
        own = prim == p
        sel = own.copy()
        if not pn.startswith(('head', 'chest', 'hips')) and own.any():
            ov = (Wv[:, p] >= 0.3) & ~own
            if ov.any():
                dd, _ = cKDTree(pts[own]).query(pts[ov], k=1, distance_upper_bound=1.01)
                sel[np.flatnonzero(ov)[np.isfinite(dd)]] = True
        if not sel.any():
            print('PART %s: no voxels' % pn)
            corners.append(np.zeros(3))
            continue
        P, Cq = pts[sel], q[sel]
        # THE CHEST AS WIDE AS THE HIPS -- the shoulders were the arms' to begin with, and the rods start past here
        if pn.startswith('chest'):
            k2 = (P[:, 0] >= lowX[0]) & (P[:, 0] <= lowX[1])
            P, Cq = P[k2], Cq[k2]
        # ...AND NO SEAT BEHIND THE LEGS (+y is his back)
        if pn.startswith('hips'):
            k2 = P[:, 1] <= legBack
            P, Cq = P[k2], Cq[k2]
        # THE TORSO ONE EVEN BOX (user 2026-10-12: "can you make the players torso the same width?"): the chest and the
        # hips both the hips' own footprint -- as wide, as deep (no deeper than the legs' back) -- on every layer, solid,
        # each voxel the colour of its nearest old one
        if pn.startswith(('chest', 'hips')) and len(P):
            yLo, yHi = legFront, legBack   # (the legs' own depth)
            zLo, zHi = int(P[:, 2].min()), int(P[:, 2].max())
            # ...ITS TOP A VOXEL LOWER (user 2026-10-12: "bring the top of the torso down by 1 voxel") -- the chest's top
            # layer off; the head sits on the one under it
            if pn.startswith('chest'):
                zHi -= 1
            # ...ONE VOXEL OUT ON EACH SIDE (user 2026-10-12: "bring the torso back out one voxel on each side. not the
            # front and back but the sides") -- SIDE voxels past the hips' own width, the arms out with it
            box = np.array([(x, y, z) for z in range(zLo, zHi + 1) for y in range(yLo, yHi + 1)
                            for x in range(lowX[0] - SIDE, lowX[0] + torsoW + SIDE - TORSO_LESS)])
            _, bi = cKDTree(P).query(box)
            P, Cq = box, Cq[bi]
        # THE HEAD THREE WIDE (user 2026-10-12: "make the head 3 wide"): its columns resampled across, nearest -- the
        # sides kept, a middle column (the face's two middle ones are alike) dropped -- and moved half a voxel per
        # dropped column so it stays centred on him
        headShift = 0.0
        if pn.startswith('head') and len(P):
            x0, w = int(P[:, 0].min()), int(P[:, 0].max() - P[:, 0].min() + 1)
            if w > 3:
                keepCols = {x0 + int(np.floor((i + 0.5) * w / 3.0)): x0 + i for i in range(3)}
                k2 = np.isin(P[:, 0], list(keepCols))
                P, Cq = P[k2].copy(), Cq[k2]
                P[:, 0] = [keepCols[int(x)] for x in P[:, 0]]
                headShift = 0.5 * (w - 3) * V
        # THE SHOE A CLEAN BLOCK (user 2026-10-12: "can you adjust the shoe, theres a voxel sticking up out of place"):
        # its bottom layer only, as a full box over its own width and length -- the voxel on the toe gone, the heel's
        # missing corner filled -- each voxel its nearest old one's colour
        if pn.startswith('foot') and len(P):
            zb = int(P[:, 2].min())
            box = np.array([(x, y, zb) for x in range(int(P[:, 0].min()), int(P[:, 0].max()) + 1)
                            for y in range(int(P[:, 1].min()), int(P[:, 1].max()) + 1)])
            _, bi = cKDTree(P).query(box)
            P, Cq = box, Cq[bi]
        if pn.startswith(LIMBS):
            P, Cq, shapes[pn] = straighten(P, Cq, shapes.get(LOWER.get(pn)))
        if pn.startswith(('thigh', 'calf')) and pn[-1] in kneeOf:
            k = kneeOf[pn[-1]]
            if pn.startswith('thigh'):
                P, Cq = reprism(P, Cq, 2, k, int(P[:, 2].max()) - LEG_TRIM)   # (LEG_TRIM off the top)
            else:
                P, Cq = reprism(P, Cq, 2, int(P[:, 2].min()), k)   # (the knee's layer shared, as the overlap was)
        Cq = majority(P, Cq)
        # ...THE WAIST IS THE JEANS' (the cleanup): the base body wears shorts under the painted clothes, and the bare
        # skin between them showed as two tan blocks at the top of the hips
        # skin by its colour -- warm and light: red over green over blue (the hands' shades, and the waist's 173,128,88)
        rgb = np.asarray(pal, dtype=np.float64)[Cq - 1]
        isSkin = np.isin(Cq, skin) | ((rgb[:, 0] > 120) & (rgb[:, 0] > rgb[:, 1]) & (rgb[:, 1] > rgb[:, 2]) &
                                       (rgb[:, 0] - rgb[:, 2] > 50))
        if pn.startswith('hips') and (~isSkin).any():
            Cq = np.where(isSkin, np.bincount(Cq[~isSkin]).argmax(), Cq)
        # ...AND THE BELLY IS THE SHIRT'S: the chest's lower half (the neck above keeps its skin)
        if pn.startswith('chest') and (~isSkin).any():
            low = P[:, 2] < P[:, 2].min() + 0.5 * (P[:, 2].max() - P[:, 2].min() + 1)
            Cq = np.where(isSkin & low, np.bincount(Cq[~isSkin]).argmax(), Cq)
            shirtCol = int(np.bincount(Cq[P[:, 2] == P[:, 2].min()]).argmax())
        # ...THE SHIRT ONE VOXEL LOWER (user 2026-10-12: "bring the shirt down by 1 voxel"): the hips' top layer wears it
        if pn.startswith('hips') and shirtCol is not None:
            Cq = np.where(P[:, 2] == P[:, 2].max(), shirtCol, Cq)
        lo = P.min(0)
        corners.append(g0 + lo * V + (np.array([torsoShift, 0.0, 0.0]) if pn.startswith(('chest', 'hips')) else 0.0)
                       - (np.array([0.0, 0.0, LEG_TRIM * V]) if pn.startswith(('head', 'chest', 'hips')) else 0.0)
                       + np.array([headShift, 0.0, 0.0]))
        pd = tuple(int(v) for v in P.max(0) - lo + 1)
        Cq = cloth(P, Cq, pn)
        ba.write_vox('%s/parts/%02d.vox' % (OUT, len(kept)), pd,
                     {tuple(int(v) for v in (pp - lo)): int(c) for pp, c in zip(P, Cq)}, palx)
        print('PART %-11s %4d voxels (%d own), %dx%dx%d' % (pn, len(P), (prim == p).sum(), *pd))
        kept.append(p)
    # -- EACH FRAME, ONE RIGID TRANSFORM A PART ------------------------------
    lines = ['# tools/bake_player.py rig -- %s; vox metres (x, y, z up), feet on z=0, facing -y' % NAME,
             'parts %d' % len(kept)]
    for p in kept:
        lines.append('part %s %.4f %.4f %.4f' % (names[p], *corners[p]))
    # THE ARMS HANG FROM THE CHEST, AND THE FOREARM FROM THE ARM: each rod turns as its bone does, but about a pivot
    # ON THE ROD -- the shoulder where the rod meets the chest's edge, carried by the chest; the elbow in the middle of
    # the voxel the two rods share, carried by the upper rod -- so the chain cannot come apart, however the bones move
    for s, a in ARM.items():
        xb = a['edge'] if a['sgn'] > 0 else a['edge'] + 1
        a['Sp'] = g0 + np.array([xb, a['cy'], a['cz']], np.float64) * V - np.array([a['sgn'] * torsoShift, 0.0, LEG_TRIM * V])
        a['Ep'] = a['Sp'] + np.array([a['sgn'] * (a['Lu'] - 0.5) * V, 0.0, 0.0])
    fit = []
    for p in range(len(names)):
        s = used[W[used, p] >= 0.6]
        if len(s) < 4:
            s = used[W[used, p] >= 0.3]
        fit.append(s)
    for c in clips:
        n = len(posed[c])
        dur = float(d['dur_' + c][0])
        P = posed[c]
        fl, fr = d['mark_footL'], d['mark_footR']
        step = max(abs(P[f][fl, 1].mean() - P[f][fr, 1].mean()) for f in range(n))
        # A GROUND SPEED ONLY FOR WHAT TRAVELS (user 2026-10-12: "add all of those animations to the player model"):
        # the engine plays these faster or slower to match the player's own; a dance or a punch has none
        speed = 2.0 * step / dur if c in TRAVELS else 0.0
        # ...and a clip that plays ONCE says so (a jump's take-off, a punch, the death) -- the engine holds its end
        once = spec['clips'][c].get('loop', True) is False
        lines.append('clip %s %d %.4f %.3f%s' % (c, n, dur, speed, ' once' if once else ''))
        err = 0.0
        for f in range(n):
            T = {}
            for p in range(len(names)):
                Rp, tp = kabsch(restP[fit[p]], P[f][fit[p]])
                err = max(err, float(np.abs(restP[fit[p]] @ Rp.T + tp - P[f][fit[p]]).max()))
                T[names[p]] = (Rp, tp)
            for s, a in ARM.items():
                Rc, tc = T['chest']
                Ru, _ = T['upperarm_' + s]
                tu = Rc @ a['Sp'] + tc - Ru @ a['Sp']
                T['upperarm_' + s] = (Ru, tu)
                Rl, _ = T['lowerarm_' + s]
                T['lowerarm_' + s] = (Rl, Ru @ a['Ep'] + tu - Rl @ a['Ep'])
            row = []
            for p in kept:
                Rp, tp = T[names[p]]
                row += list(Rp.reshape(-1)) + list(Rp @ corners[p] + tp)
            lines.append(' '.join('%.5f' % v for v in row))
        print('%s: %d frames, %.2f s, %.2f m/s, worst rigid-fit error %.3f m' % (c, n, dur, speed, err))
    open(OUT + '/rig.txt', 'w').write('\n'.join(lines) + '\n')
    print('wrote %s/rig.txt and %d parts' % (OUT, len(kept)))


# -- THE 1 CM BODY (user 2026-10-12: "can we rebake the player model at 1cm. use microsofts model for this. keep the old
#    one in memory though") ---------------------------------------------------------------------------------------------
# Rocketbox's Male_Adult_08 (MIT) in the same rigid limbs as main_rig -- voxelised ONCE in its bind pose, cut into the
# spec's parts, each clip frame one Kabsch [R | t] a part -- but at 1 cm and as the artist made him: none of the 10 cm
# styling (rods for arms, square limbs, the box torso), the hands kept. Two things change with the size:
#   COLOUR is read from the TEXTURE at each voxel: the closest point on the mesh, its UV, that texel. Rocketbox is low
#     poly (3,907 vertices) -- a triangle is centimetres across, and one colour a triangle would blot the face out.
#   THE CUT follows the skin weights blended at that same point (not the nearest of the sparse vertices), and a part
#     keeps every voxel it is weighted to by kOverlapW or more -- the skinning's own blend zone, the overlap that keeps
#     an elbow from cracking open when it bends.
# Into game/assets/player1cm (the 10 cm body in game/assets/player is left alone -- V2_PLAYER_10CM=1 draws it).
#   py tools/bake_player.py rocketbox1cm      (1 cm, game/assets/player1cm)
#   py tools/bake_player.py rocketbox5cm      (5 cm, game/assets/player5cm -- user 2026-10-12: "rebake the man at 5cm")
VC = 0.05 if NAME == 'rocketbox5cm' else 0.01
CM = int(round(VC * 100))
OUT_CM = 'C:/voxelbit/game/assets/player%dcm' % CM
PALETTE_CM = 128   # (192 left the chest 3 colours short of its own table -- they drew as AIR)
kOverlapW = 0.3


def closest_on_tris(P, A, B, C):
    """the closest point to each P on its triangle ABC (Ericson's), as barycentric weights (N, 3)"""
    ab, ac, ap = B - A, C - A, P - A
    d1, d2 = (ab * ap).sum(1), (ac * ap).sum(1)
    bp = P - B
    d3, d4 = (ab * bp).sum(1), (ac * bp).sum(1)
    cp = P - C
    d5, d6 = (ab * cp).sum(1), (ac * cp).sum(1)
    va, vb, vc = d3 * d6 - d5 * d4, d5 * d2 - d1 * d6, d1 * d4 - d3 * d2
    den = np.where(np.abs(va + vb + vc) < 1e-20, 1e-20, va + vb + vc)
    v, w = vb / den, vc / den
    out = np.stack([1 - v - w, v, w], 1)
    sd = lambda a, b: a / np.where(np.abs(b) < 1e-20, 1e-20, b)
    # the regions, the last one written winning -- in the order Ericson tests them, reversed
    m = (va <= 0) & (d4 - d3 >= 0) & (d5 - d6 >= 0)                                 # edge BC
    t = sd(d4 - d3, (d4 - d3) + (d5 - d6))
    out[m] = np.stack([np.zeros(m.sum()), 1 - t[m], t[m]], 1)
    m = (vb <= 0) & (d2 >= 0) & (d6 <= 0)                                          # edge AC
    t = sd(d2, d2 - d6)
    out[m] = np.stack([1 - t[m], np.zeros(m.sum()), t[m]], 1)
    m = (vc <= 0) & (d1 >= 0) & (d3 <= 0)                                          # edge AB
    t = sd(d1, d1 - d3)
    out[m] = np.stack([1 - t[m], t[m], np.zeros(m.sum())], 1)
    m = (d6 >= 0) & (d5 <= d6)                                                     # corner C
    out[m] = [0, 0, 1]
    m = (d3 >= 0) & (d4 <= d3)                                                     # corner B
    out[m] = [0, 1, 0]
    m = (d1 <= 0) & (d2 <= 0)                                                      # corner A
    out[m] = [1, 0, 0]
    return out


def main_rig_cm():
    d = frames()
    spec = json.load(open(SPEC))
    F = d['tris']
    clips = [c for c in spec['clips'] if c != 'rest']
    used = np.unique(F)
    rest = d['clip_rest'][0].astype(np.float64)
    fwd = rest[d['mark_toe']].mean(0) - rest[d['mark_heel']].mean(0)
    yaw = math.atan2(fwd[1], fwd[0])
    a = round((-math.pi / 2 - yaw) / (math.pi / 2)) * (math.pi / 2)
    ca, sa = math.cos(a), math.sin(a)
    R0 = np.array([[ca, -sa, 0], [sa, ca, 0], [0, 0, 1]])
    k = HEIGHT / (rest[used, 2].max() - rest[used, 2].min())
    root = (rest[used] @ R0.T * k)[:, :2].mean(0)
    print('rest height %.3f m -> x%.4f (%.2f m), facing %.0f deg turned %.0f' %
          (rest[used, 2].max() - rest[used, 2].min(), k, HEIGHT, math.degrees(yaw), math.degrees(a)))

    def place(P, floor):
        P = P.astype(np.float64) @ R0.T * k
        P[..., :2] -= root
        P[..., 2] -= floor(P)
        return P
    restP = place(rest, lambda P: P[used, 2].min())
    posed = {c: place(d['clip_' + c], lambda P: P[:, used, 2].min()) for c in clips}
    # -- THE BODY, ONCE, IN THE BIND POSE, AT 1 CM --------------------------
    # (the helpers read these at call time; at 1 cm one sample a voxel -- 4^3 would be ~100 M points; at 5 cm the grid
    #  is 125 times smaller, so 4^3 a voxel, as the animals, and the coverage is a real fraction)
    ba.V, ba.SUB = VC, (1 if VC < 0.02 else 4)
    g0 = np.floor(restP[used].min(0) / VC) * VC - 2 * VC
    dims = tuple(int(v) for v in np.ceil((restP[used].max(0) - g0) / VC) + 3)
    Pm = restP - g0
    print('grid %dx%dx%d at %d cm' % (*dims, CM))
    keep = ba.solidify((ba.coverage(Pm, F, dims) >= 0.5) | ba.surface_mask(Pm, F, dims))
    pts = np.argwhere(keep)
    cen = (pts + 0.5) * VC
    print('%d voxels' % len(pts))
    # -- EACH VOXEL'S CLOSEST POINT ON THE MESH: its colour and its weights ----
    T = Pm[F]
    _, cand = cKDTree(T.mean(1)).query(cen, k=12)
    best = np.full(len(cen), np.inf)
    bt = np.zeros(len(cen), int)
    bb = np.zeros((len(cen), 3))
    for j in range(cand.shape[1]):
        ti = cand[:, j]
        bar = closest_on_tris(cen, T[ti, 0], T[ti, 1], T[ti, 2])
        q = (bar[:, :, None] * T[ti]).sum(1)
        dd = ((q - cen) ** 2).sum(1)
        b = dd < best
        best[b], bt[b], bb[b] = dd[b], ti[b], bar[b]
    if 'tri_uv' in d.files:
        uv = (bb[:, :, None] * d['tri_uv'][bt]).sum(1)
        img = d['tri_img'][bt]
        cols = d['tri_rgb'][bt].astype(np.float64)   # (a triangle with no image: its own colour)
        for ii in np.unique(img[img >= 0]):
            im = d['img_%d' % ii]
            h, w = im.shape[:2]
            s = img == ii
            # bilinear, so a voxel smaller than a texel's neighbourhood is not one texel's noise
            x, y = (uv[s, 0] % 1.0) * (w - 1), (uv[s, 1] % 1.0) * (h - 1)
            x0, y0 = np.floor(x).astype(int), np.floor(y).astype(int)
            x1, y1 = np.minimum(x0 + 1, w - 1), np.minimum(y0 + 1, h - 1)
            fx, fy = (x - x0)[:, None], (y - y0)[:, None]
            c = (im[y0, x0] * (1 - fx) * (1 - fy) + im[y0, x1] * fx * (1 - fy) + im[y1, x0] * (1 - fx) * fy +
                 im[y1, x1] * fx * fy)
            cols[s] = c
        print('colour from %d texture(s), %d voxels' % (len(np.unique(img[img >= 0])), (img >= 0).sum()))
    else:
        cols = d['tri_rgb'][bt].astype(np.float64)
        print('NO tri_uv in the frames -- one colour a triangle')
    names = [str(n) for n in d['part_names']]
    W = d['part_w'].astype(np.float64)
    W = W / np.maximum(W.sum(1, keepdims=True), 1e-6)
    Wv = (bb[:, :, None] * W[F[bt]]).sum(1)
    prim = Wv.argmax(1)
    # -- ONE PALETTE: k-means on a sample, every voxel to its nearest ----------
    rng = np.random.default_rng(7)
    smp = cols[rng.choice(len(cols), size=min(len(cols), 40000), replace=False)]
    pal = ba.kmeans(smp, PALETTE_CM)
    q = cKDTree(pal).query(cols)[1] + 1
    import shutil
    shutil.rmtree(OUT_CM + '/parts', ignore_errors=True)
    corners, kept = [], []
    for p, pn in enumerate(names):
        sel = (prim == p) | (Wv[:, p] >= kOverlapW)
        if not sel.any():
            print('PART %s: no voxels' % pn)
            corners.append(np.zeros(3))
            continue
        P, Cq = pts[sel], q[sel]
        lo = P.min(0)
        pd = tuple(int(v) for v in P.max(0) - lo + 1)
        assert max(pd) <= 255, (pn, pd)   # (.vox is a byte an axis)
        corners.append(g0 + lo * VC)
        ba.write_vox('%s/parts/%02d.vox' % (OUT_CM, len(kept)), pd,
                     {tuple(int(v) for v in (pp - lo)): int(c) for pp, c in zip(P, Cq)}, pal)
        print('PART %-11s %6d voxels (%d own), %dx%dx%d' % (pn, len(P), (prim == p).sum(), *pd))
        kept.append(p)
    # -- EACH FRAME, ONE RIGID TRANSFORM A PART (as main_rig) ----------------
    lines = ['# tools/bake_player.py rig -- %s at %d cm; vox metres (x, y, z up), feet on z=0, facing -y' % (NAME, CM),
             'voxel %.4f' % VC, 'parts %d' % len(kept)]
    for p in kept:
        lines.append('part %s %.4f %.4f %.4f' % (names[p], *corners[p]))
    fit = []
    for p in range(len(names)):
        s = used[W[used, p] >= 0.6]
        if len(s) < 4:
            s = used[W[used, p] >= 0.3]
        fit.append(s)
    for c in clips:
        n = len(posed[c])
        dur = float(d['dur_' + c][0])
        P = posed[c]
        fl, fr = d['mark_footL'], d['mark_footR']
        step = max(abs(P[f][fl, 1].mean() - P[f][fr, 1].mean()) for f in range(n))
        speed = 2.0 * step / dur if c != 'idle' else 0.0
        lines.append('clip %s %d %.4f %.3f' % (c, n, dur, speed))
        err = 0.0
        for f in range(n):
            row = []
            for p in kept:
                Rp, tp = kabsch(restP[fit[p]], P[f][fit[p]])
                err = max(err, float(np.abs(restP[fit[p]] @ Rp.T + tp - P[f][fit[p]]).max()))
                row += list(Rp.reshape(-1)) + list(Rp @ corners[p] + tp)
            lines.append(' '.join('%.5f' % v for v in row))
        print('%s: %d frames, %.2f s, %.2f m/s, worst rigid-fit error %.3f m' % (c, n, dur, speed, err))
    os.makedirs(OUT_CM, exist_ok=True)
    open(OUT_CM + '/rig.txt', 'w').write('\n'.join(lines) + '\n')
    print('wrote %s/rig.txt and %d parts' % (OUT_CM, len(kept)))


# -- ON THE GRID (user 2026-10-12: "rebake the man at 5cm" -> "make sure its aligned to the grid") -----------------------
# The rigid limbs turn off the grid; this does not. Every clip frame is voxelised AFRESH, on an axis-aligned 5 cm grid,
# at kGridYaws sub-headings (0, 22.5, 45, 67.5 degrees) -- the songbirds' gridLock: the engine turns him only by WHOLE
# quarter turns (16 headings in all) and stands his box's corner on the 5 cm lattice, so every voxel sits on the
# world's grid (the 10 cm grid's points are all on it) at every moment. A frame is shown as it is (no blending between
# frames -- a blend is a turn off the grid).
#   game/assets/player5cm/grid/<clip>/<yaw>_<frame>.vox, game/assets/player5cm/grid.txt
#   py tools/bake_player.py rocketbox5cmgrid
kGridYaws = 4
NEAREST = bool(json.load(open(SPEC)).get('nearest'))
PALETTE_GRID = 64   # (344 models, each its own private table: kept small)


def surface_colours(Pm, F, cen, d):
    """each point's colour: the texture (bilinear) at its closest point on the mesh Pm[F]"""
    T = Pm[F]
    _, cand = cKDTree(T.mean(1)).query(cen, k=min(12, len(F)))
    best = np.full(len(cen), np.inf)
    bt = np.zeros(len(cen), int)
    bb = np.zeros((len(cen), 3))
    for j in range(cand.shape[1]):
        ti = cand[:, j]
        bar = closest_on_tris(cen, T[ti, 0], T[ti, 1], T[ti, 2])
        q = (bar[:, :, None] * T[ti]).sum(1)
        dd = ((q - cen) ** 2).sum(1)
        b = dd < best
        best[b], bt[b], bb[b] = dd[b], ti[b], bar[b]
    cols = d['tri_rgb'][bt].astype(np.float64)
    if 'tri_uv' in d.files:
        uv = (bb[:, :, None] * d['tri_uv'][bt]).sum(1)
        img = d['tri_img'][bt]
        for ii in np.unique(img[img >= 0]):
            im = d['img_%d' % ii]
            h, w = im.shape[:2]
            s = img == ii
            x, y = (uv[s, 0] % 1.0) * (w - 1), (uv[s, 1] % 1.0) * (h - 1)
            if NEAREST:   # a pixel-art skin: its texels, not their blends
                cols[s] = im[np.clip((uv[s, 1] % 1.0 * h).astype(int), 0, h - 1),
                             np.clip((uv[s, 0] % 1.0 * w).astype(int), 0, w - 1)]
                continue
            x0, y0 = np.floor(x).astype(int), np.floor(y).astype(int)
            x1, y1 = np.minimum(x0 + 1, w - 1), np.minimum(y0 + 1, h - 1)
            fx, fy = (x - x0)[:, None], (y - y0)[:, None]
            cols[s] = (im[y0, x0] * (1 - fx) * (1 - fy) + im[y0, x1] * fx * (1 - fy) + im[y1, x0] * (1 - fx) * fy +
                       im[y1, x1] * fx * fy)
    return cols


def main_grid():
    VG, out = GRID[NAME]
    d = frames()
    spec = json.load(open(SPEC))
    F = d['tris']
    clips = [c for c in spec['clips'] if c != 'rest']
    used = np.unique(F)
    rest = d['clip_rest'][0].astype(np.float64)
    fwd = rest[d['mark_toe']].mean(0) - rest[d['mark_heel']].mean(0)
    yaw = math.atan2(fwd[1], fwd[0])
    a = round((-math.pi / 2 - yaw) / (math.pi / 2)) * (math.pi / 2)
    ca, sa = math.cos(a), math.sin(a)
    R0 = np.array([[ca, -sa, 0], [sa, ca, 0], [0, 0, 1]])
    k = HEIGHT / (rest[used, 2].max() - rest[used, 2].min())
    root = (rest[used] @ R0.T * k)[:, :2].mean(0)

    def place(P):
        P = P.astype(np.float64) @ R0.T * k
        P[..., :2] -= root
        P[..., 2] -= P[:, used, 2].min()
        return P
    posed = {c: place(d['clip_' + c]) for c in clips}
    ba.V, ba.SUB = VG, 3
    # THE SUB-HEADING TURN: the engine's own yaw sense (PlayerBody's H: x' = c x + s z, z' = -s x + c z in its x, y up,
    # z -- in the bake's x, y, z up that is x' = c x + s y, y' = -s x + c y)
    def turn(P, th):
        c, s = math.cos(th), math.sin(th)
        M = np.array([[c, s, 0], [-s, c, 0], [0, 0, 1]])
        return P @ M.T
    # one grid a sub-heading, round every frame of every clip, the root in its middle (x, y) and the feet on z = 0
    vox, grids = {}, []
    allc = []
    for yi in range(kGridYaws):
        th = yi * (math.pi / 2) / kGridYaws
        allP = np.concatenate([turn(posed[c][:, used].reshape(-1, 3), th) for c in clips], 0)
        half = np.abs(allP[:, :2]).max(0) + VG
        nx, ny = int(math.ceil(half[0] / VG)) * 2, int(math.ceil(half[1] / VG)) * 2
        nz = int(math.ceil(allP[:, 2].max() / VG)) + 1
        dims = (nx, ny, nz)
        off = np.array([nx * VG / 2, ny * VG / 2, 0.0])
        grids.append(dims)
        for c in clips:
            for f, P in enumerate(posed[c]):
                Pm = turn(P, th) + off
                keep = ba.solidify((ba.coverage(Pm, F, dims) >= 0.5) | ba.surface_mask(Pm, F, dims))
                pts = np.argwhere(keep)
                cols = surface_colours(Pm, F, (pts + 0.5) * VG, d)
                vox[(yi, c, f)] = (pts, cols)
                allc.append(cols)
        print('yaw %d (%.1f deg): grid %dx%dx%d, %s voxels a frame' %
              (yi, math.degrees(th), *dims, '/'.join(str(len(vox[(yi, c, 0)][0])) for c in clips)))
    allc = np.concatenate(allc, 0)
    rng = np.random.default_rng(7)
    pal = ba.kmeans(allc[rng.choice(len(allc), size=min(len(allc), 40000), replace=False)], PALETTE_GRID)
    ptree = cKDTree(pal)
    import shutil
    shutil.rmtree(out + '/grid', ignore_errors=True)
    lines = ['# tools/bake_player.py grid -- %s at %.0f cm, ON THE GRID; feet on z=0 at the box middle, facing -y' %
             (NAME, VG * 100),
             'voxel %.4f' % VG, 'yaws %d' % kGridYaws]
    for yi, dims in enumerate(grids):
        lines.append('yaw %d %d %d %d' % (yi, *dims))
    for c in clips:
        n = len(posed[c])
        dur = float(d['dur_' + c][0])
        P = posed[c]
        fl, fr = d['mark_footL'], d['mark_footR']
        step = max(abs(P[f][fl, 1].mean() - P[f][fr, 1].mean()) for f in range(n))
        speed = 2.0 * step / dur if c != 'idle' else 0.0
        lines.append('clip %s %d %.4f %.3f' % (c, n, dur, speed))
        for yi in range(kGridYaws):
            for f in range(n):
                pts, cols = vox[(yi, c, f)]
                q = ptree.query(cols)[1] + 1
                ba.write_vox('%s/grid/%s/%d_%02d.vox' % (out, c, yi, f), grids[yi],
                             {tuple(int(v) for v in p): int(i) for p, i in zip(pts, q)}, pal)
        print('%s: %d frames x %d yaws, %.2f s, %.2f m/s' % (c, n, kGridYaws, dur, speed))
    open(out + '/grid.txt', 'w').write('\n'.join(lines) + '\n')
    print('wrote %s/grid.txt' % out)


if __name__ == '__main__':
    if NAME in GRID:
        main_grid()
    elif NAME in ('rocketbox1cm', 'rocketbox5cm'):
        main_rig_cm()
    elif 'part_weights' in json.load(open(SPEC)):
        main_rig()
    else:
        main()
