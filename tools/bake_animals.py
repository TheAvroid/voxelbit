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
    # ...UPGRADED (user 2026-10-04: "do the same for the bear", "make sure to use
    # \ to swap"): WildMesh 3D's realistic "Black Bear" (the 100 MODELS pack,
    # 136 actions) -- a true black bear, not the brown bear painted black. The
    # old pair re-bake to *_old, the backslash's model 2 (Bunnies::altLookDirOf).
    'bear':      ('wildmesh100/WildMesh3D/Realistic Animals/BlackBear/SK_BlackBear.fbx', 'blackbear_wm.spec.json', ('length', 3.30), [], 2.0),
    'bear_cub':  ('wildmesh100/WildMesh3D/Realistic Animals/BlackBear/SK_BlackBear.fbx', 'blackbear_wm.spec.json', ('length', 1.65), [], 1.0),
    # (bear_old / bear_cub_old, the brown bear painted black, were discarded
    #  2026-10-05: "bake in all of the newer animal models and discard the old ones")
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
    # ...UPGRADED (user 2026-10-04: "swap out the alligator model for the new one,
    # make sure to use \ to swap"): WildMesh 3D's realistic "American Alligator"
    # (54 actions, its own texture -- no painted coat). Muhammad's re-bakes to
    # alligator_old, the backslash's model 2.
    'alligator': ('wildmesh100/WildMesh3D/Realistic Animals/AmericanAligator/SK_AmericanAligator.fbx', 'alligator_wm.spec.json', ('length', 3.70), [], 1.0),
    # (alligator_old, Muhammad's, discarded 2026-10-05 -- see bear_old)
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
    # WildMesh's realistic fox (Fox_1) is the red fox now (user 2026-10-04: "can you use
    # wildmesh's realisitic fox"); the Sketchfab one baked before it is redfox_old
    'redfox':    ('wildmesh100/WildMesh3D/Realistic Animals/Fox_1/SK_Fox 1.fbx', 'redfox_wm.spec.json', ('length', 1.80), [], 2.0),
    # (redfox_old, the Sketchfab fox, discarded 2026-10-05 -- see bear_old)
    # THE JAGUAR AND THE BLACK PANTHER (user 2026-10-04: "go ahead and implement
    # the leopard", "replace the jaguar and panther"): WildMesh 3D's realistic
    # "Leopard" (purchased, the 100 MODELS pack; 29 actions) -- the one big
    # spotted cat in it. At the grown jaguar's size: 0.70 m at the shoulder,
    # drawn at 2 (Wikipedia: 0.57-0.81 m). The panther is the same bake laid
    # onto a near-black ramp, its rosettes left faintly in it as a black
    # jaguar's are.
    'jaguar':    ('wildmesh100/WildMesh3D/Realistic Animals/Leopard/SK_Leopard.fbx', 'leopard_wm.spec.json', 1.40, [], 2.0),
    'panther':   ('wildmesh100/WildMesh3D/Realistic Animals/Leopard/SK_Leopard.fbx', 'leopard_wm.spec.json', 1.40, [], 2.0),
    # THE TROPICS' WILD BOAR (user 2026-10-04: "upgrade the wild boar"): WildMesh
    # 3D's realistic "Wild Boar" (the 100 MODELS pack; 84 takes -- their names
    # lost on import, so the spec's actions are the take NUMBERS, see the spec).
    # At the grown boar's size: 0.80 m at the hump (Wikipedia 0.75-0.80), at 2.
    'wildboar':  ('wildmesh100/WildMesh3D/Realistic Animals/WildBoar/SK_WildBoar.fbx', 'wildboar_wm.spec.json', 1.60, [], 2.0),
    # THE TROPICS' GREEN IGUANA (user 2026-10-05: "replace the current iguana with
    # satishasc iguana. put it on the \", "make it green with a tan belly like the
    # croc"): satishasc's "Iguana" (Sketchfab, Free Standard), re-exported from its
    # .blend with every action (the FBX will not import in Blender 4.4) as
    # iguana/iguana_actions.glb. Its only real cycles are "Walk cycle.001" (32
    # frames) and "Fast Walk" (loops every 16); the grown iguana's other clips stand
    # in for the rest. At the grown one's size: 1.36 m drawn at 2.5x, 3.4 m long.
    # The tongue is inside the mouth. Painted with the alligator's coat.
    'iguana':    ('iguana/iguana_actions', 'iguana_ss.spec.json', ('length', 3.40), ['Tongue', 'Icosphere', 'Icosphere.001'], 2.5),
    # THE TROPICS' DOLPHIN (user 2026-10-05, "find me a free high quality dolphin
    # model" -> "its on the desktop"): nolanfa's "Dolphin - animated - marine
    # mammals series" (Sketchfab, CC-BY), a common dolphin with 12 actions. Only
    # its SWIM is baked, as a fish strip (LakeLife's dolphin_, species 21) -- at
    # the grown spinner's size, 3.3 m nose to flukes (1.7x life). Its "Plane" is
    # the splash sheet (Plane_0), and an Icosphere 2 m across is a helper.
    'dolphin':   ('dolphin/dolphin', 'dolphin.spec.json', ('length', 3.30), ['Plane_0', 'Icosphere'], 1.7),
    # THE TROPICS' SHARK (user 2026-10-05, "find me a high quality free shark" ->
    # "the shark file is on the desktop"): LasquetiSpice's "Animated Swimming
    # Great White Shark Loop" (Sketchfab, CC-BY), its 2 s "swimming" loop as a
    # fish strip (LakeLife's shark_, species 19), 3.6 m -- a little longer than
    # the dolphin, as a great white is.
    'shark':     ('shark/shark', 'shark.spec.json', ('length', 3.60), ['Icosphere'], 1.8),
    # THE TROPICS' SEA TURTLE (user 2026-10-05, "find me a high quality free sea
    # turtle" -> "look to the desktop for the turtle"): Eloi's "Sea Turtle"
    # (Sketchfab, CC-BY) -- an FBX, its one action's first 120 frames the swim
    # loop (the page says so), its 4K base colour from turtle/textures (the FBX
    # points at the artist's own disk). At the grown green turtle's 2.1 m.
    'turtle':    ('turtle/source/PBR_turtle.fbx', 'turtle.spec.json', ('length', 2.10), [], 1.6),
    # THE TROPICS' RAY (user 2026-10-05: "check the stingray on the desktop and
    # use that one"): DigitalLife3D's "Model 84B - Manta Ray Swimming" (Sketchfab,
    # CC BY-NC -- NON-COMMERCIAL ONLY, see CREDITS.txt) in the stingray's place
    # (LakeLife's stingray_, species 22). Its one 577-frame swim repeats every 115
    # frames; 237-352 is the cleanest loop (measured). 1.8 m nose to tail, ~3 m
    # across the wings.
    'ray':       ('ray/source/manta-ray_animation_08.fbx', 'ray.spec.json', ('length', 2.60), [], 1.7),
    # THE BOUNDARY WATERS' WOLF (user 2026-10-04: "do the wolf"): WildMesh 3D's
    # realistic "Wolf_1" -- the grey timber wolf of the pack's two (the other is a
    # tan, coyote-coloured one); its fur cards' texture is not shipped. At the
    # grown wolf's size: 0.82 m at the withers, drawn at 2.
    'wolf':      ('wildmesh100/WildMesh3D/Realistic Animals/Wolf_1/SK_Wolf 1.fbx', 'wolf_wm.spec.json', 1.64, [], 2.0),
    # THE TROPICS' CHICKENS (user 2026-10-04: "add the chicken to the tropics.
    # using the wildmesh chicken. spawn 1-4 chickens together"): WildMesh 3D's
    # realistic "Chicken" (11 actions) -- Hawaii's feral moa. 1.0 m beak to
    # tail, twice life as the game's small animals are drawn.
    # THE BIRCH'S WHITE-TAILED BUCK (user 2026-10-04: "replace the birch deer with
    # wild mesh deer"): WildMesh 3D's realistic "Deer" (100 MODELS, 113 actions) --
    # a grey-brown buck with a white throat and belly, the whitetail's winter coat;
    # its second, smaller antler set left out. The grown one's size: 2.0 m at the
    # withers (drawn at 2, as the pine's mule deer). The DOE is the pine's own
    # WildMesh doe strip (deer_doe) -- the pack's Doe is that same mesh.
    'whitetail_buck': ('wildmesh100/WildMesh3D/Realistic Animals/Deer/SK_Deer.fbx', 'whitetail_wm.spec.json', 2.00, [], 2.0),
    # THE RACCOON (user 2026-10-04: "add the raccoon from wildmesh into the pine
    # and birch and oak forest"): WildMesh 3D's realistic "Racoon" (30 actions; no
    # plain walk -- its trot is the amble), 1.6 m nose to ringed tail, twice life
    # as the woods' small animals are drawn; its fur cards left out.
    'raccoon':   ('wildmesh100/WildMesh3D/Realistic Animals/Racoon/SK_Racoon.fbx', 'raccoon_wm.spec.json', ('length', 1.60), [], 2.0),
    # THE COW (user 2026-10-04: "use wildmesh's cow model and put it in the tropics. put
    # them in groups of 2-4") -- Kualoa is a working cattle ranch
    'cow':       ('wildmesh100/WildMesh3D/Realistic Animals/Cow/SK_Cow.fbx', 'cow_wm.spec.json', 2.50, [], 2.0),
    # THE HORSE (user 2026-10-19: "go ahead and voxelize me the horse. make sure to give me a /tp horse command"):
    # WildMesh 3D's realistic "Horse" (54 actions: walk, trot, canter, gallop, idles and fidgets), its two saddles
    # left out -- the Virginia Range's wild horses, over the hill from Tahoe. 2.8 m at the withers, between the elk
    # (2.6) and the moose (2.9), as the big game is drawn. No grazing clip in the pack: graze is its head-down fidget.
    'horse':     ('wildmesh100/WildMesh3D/Realistic Animals/Horse/SK_Horse.fbx', 'horse_wm.spec.json', 2.80, [], 2.0),
    'chicken':   ('wildmesh100/WildMesh3D/Realistic Animals/Chicken/SK_Chicken.fbx', 'chicken_wm.spec.json', ('length', 1.00), [], 2.0),
    # ...AND ONE ROOSTER TO EACH FLOCK (user 2026-10-04: "add the rooster from
    # wildmesh as well. always put one rooster with the chickens. not more then
    # 1"): WildMesh 3D's realistic "Rooster", in his own colours, a shade bigger.
    'rooster':   ('wildmesh100/WildMesh3D/Realistic Animals/Rooster/SK_Rooster.fbx', 'rooster_wm.spec.json', ('length', 1.10), [], 2.0),
}


# animals whose head is NOT the higher end of the body -- see the orientation
FLIP = {'gator_b'}   # by SOURCE: Muhammad's gator (the WildMesh one's head is the higher end)
FLIP.add('shark/shark')   # the great white's tail fin stands higher than its snout (2026-10-05)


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


def surface_mask(Vp, F, dims):
    """every voxel the mesh's surface passes through -- each triangle sampled on
    a barycentric grid finer than half a voxel"""
    m = np.zeros(dims, bool)
    T = Vp[F]
    L = np.max(np.linalg.norm(T - np.roll(T, 1, axis=1), axis=2), axis=1)
    ks = np.clip(np.ceil(L / (0.4 * V)).astype(int), 1, 60)
    for k in np.unique(ks):
        tri = T[ks == k]
        i, j = np.meshgrid(np.arange(k + 1), np.arange(k + 1), indexing='ij')
        ok = (i + j) <= k
        a, b = (i[ok] / k)[None, :, None], (j[ok] / k)[None, :, None]
        pts = tri[:, 0:1] * (1 - a - b) + tri[:, 1:2] * a + tri[:, 2:3] * b
        q = np.floor(pts.reshape(-1, 3) / V).astype(int)
        q = q[np.all((q >= 0) & (q < np.array(dims)), 1)]
        m[q[:, 0], q[:, 1], q[:, 2]] = True
    return m


def solidify(m):
    """spec "solidify" (user 2026-10-04: "clean up the cow. the tail is messed up
    along with the underside of the cows head"): a frame's voxel mask made one
    solid animal. A thin fold of mesh -- the cow's dewlap and throat -- fills a
    few voxels a little and came out a holey lattice with loose dots; the tail's
    upper half is thinner than the keep bar, so its switch floated free behind
    the rump. 1) a CLOSING with the 6-neighbour cross fills the pinholes and
    one-voxel gaps without fattening the body; 2) every loose piece of 4+
    voxels is BRIDGED to the body by a voxel line between their nearest points
    -- the tail hangs from the rump again; 3) specks of 3 or fewer go."""
    from scipy.ndimage import binary_closing, binary_fill_holes, generate_binary_structure
    from scipy.ndimage import label as ndlabel
    cross = generate_binary_structure(3, 1)
    p = np.pad(m, 2)
    p = binary_closing(p, structure=cross)[2:-2, 2:-2, 2:-2] | m
    p = binary_fill_holes(p)
    lab, n = ndlabel(p, structure=np.ones((3, 3, 3)))
    if n <= 1:
        return p
    sz = np.bincount(lab.ravel())
    sz[0] = 0
    main = int(sz.argmax())
    body = np.argwhere(lab == main)
    tree = cKDTree(body)
    for k in range(1, n + 1):
        if k == main:
            continue
        pts = np.argwhere(lab == k)
        if len(pts) <= 3:
            p[tuple(pts.T)] = False
            continue
        d, j = tree.query(pts)
        a, b = pts[int(np.argmin(d))], body[j[int(np.argmin(d))]]
        steps = int(np.abs(b - a).max())
        for t in range(1, steps):
            q = np.rint(a + (b - a) * (t / steps)).astype(int)
            p[q[0], q[1], q[2]] = True
    return p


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


def _chash(ix, iy, iz, salt):
    """0..1 per integer cell, a cheap integer hash (numpy, vectorised)."""
    h = (ix.astype(np.int64) * 73856093) ^ (iy.astype(np.int64) * 19349663) ^ (iz.astype(np.int64) * 83492791) ^ salt
    h = (h ^ (h >> 13)) * 1274126177
    h = h ^ (h >> 16)
    return (h & 0xFFFF).astype(np.float64) / 65535.0


def cat_mark(L, cell, rosette, salt):
    """mammalgen.h catMark, vectorised: a 3-D cellular field fixed to the body,
    0 coat, 1 ring, 2 inside, 3 spot. `L` in the animal's own metres."""
    q = L / cell
    i0 = np.floor(q).astype(np.int64)
    best = np.full(len(L), 1e9)
    fh = np.zeros(len(L))
    off = np.zeros_like(L)
    for dz in (-1, 0, 1):
        for dy in (-1, 0, 1):
            for dx in (-1, 0, 1):
                c = i0 + np.array([dx, dy, dz])
                fp = c + 0.15 + 0.7 * np.stack([_chash(c[:, 0], c[:, 1], c[:, 2], salt),
                                                _chash(c[:, 0], c[:, 1], c[:, 2], salt ^ 0x9E37),
                                                _chash(c[:, 0], c[:, 1], c[:, 2], salt ^ 0x7F4A)], 1)
                r = q - fp
                dd = np.linalg.norm(r, axis=1)
                w = dd < best
                best[w], off[w] = dd[w], r[w]
                fh[w] = _chash(c[w, 0], c[w, 1], c[w, 2], salt ^ 0x51ED)
    if not rosette:
        return np.where(best < 0.26 + 0.12 * fh, 3, 0)
    inner = 0.19 + 0.05 * fh
    out = np.zeros(len(L), np.int64)
    ring = (best >= inner) & (best < inner + 0.18)
    ang = np.arctan2(off[:, 2] + 0.5 * off[:, 0], off[:, 1])
    out[ring] = np.where(np.sin(3.0 * ang[ring] + 6.2831853 * fh[ring]) > 0.70, 2, 1)
    out[best < inner] = 2
    out[(best < 0.11) & (fh < 0.6)] = 3
    return out


# the grown cats' colours (mammalgen.h): coat x3, rosette black, rosette middle,
# pale belly x2, white
CAT_COLOURS = {
    'jaguar': dict(coat=[(206, 154, 74), (192, 140, 64), (216, 166, 86)], spot=(30, 24, 20), inside=(160, 108, 50),
                   pale=[(236, 224, 198), (224, 210, 182)], white=(242, 236, 222)),
    'panther': dict(coat=[(36, 32, 31), (28, 25, 25), (44, 39, 37)], spot=(12, 11, 11), inside=(48, 38, 33),
                    pale=[(42, 38, 36), (36, 33, 31)], white=(50, 45, 43)),
}


def _hex(h):
    return tuple(int(h[i:i + 2], 16) for i in (1, 3, 5))


# THE ALLIGATOR'S COLOURS (user 2026-10-04: "recolor the alligator to be a more
# green color #aec1ac -- use that hex code to create a nice color pallete", "make
# the belly of the alligator a tan peach color. #c5b898"). Each ramp runs from
# deep shade to highlight on the given colour's own hue.
GATOR_BACK = [_hex(h) for h in ('#28322a', '#3c4a3b', '#55654f', '#6f8169', '#8ea38b', '#aec1ac', '#c4d3c2')]
GATOR_BELLY = [_hex(h) for h in ('#8f8466', '#a99c7c', '#c5b898', '#d6cbb0')]
# THE IGUANA'S BACK, a lighter, livelier green than the gator's (user 2026-10-05:
# "make the iguana a lighter green on top"); the belly stays the gator's tan.
IGUANA_BACK = [_hex(h) for h in ('#41592f', '#55733b', '#6b8e47', '#82a656', '#9bbd68', '#b3d27f', '#c8e099')]
# ...AND ITS BELLY A WARM TAN (user 2026-10-05: "now make the belly a tan") -- the
# gator's is a grey sand, which read as no colour at all under the green
IGUANA_BELLY = [_hex(h) for h in ('#9a7a4c', '#b39160', '#c8a874', '#d9bd8a', '#e6cfa2')]


# THE CHICKEN'S COLOURS (user 2026-10-04: "make them white. with red on their
# head as you would expect with orange/yellow beak and feet/legs")
HEN_WHITE = [_hex(h) for h in ('#cfccc4', '#e2dfd8', '#efede8', '#f8f7f3', '#fdfdfb')]
HEN_RED = [_hex(h) for h in ('#a8161a', '#c8202a', '#de3a34')]
HEN_YELLOW = [_hex(h) for h in ('#d98a28', '#eba43a', '#f4bd4e')]


def _ramp(Frgb, sel, cols, lum):
    ix = np.nonzero(sel)[0]
    if not len(ix):
        return
    r = np.argsort(np.argsort(lum[ix])) / max(1, len(ix) - 1)
    cols = np.array(cols, np.float64)
    st = np.linspace(0.0, 1.0, len(cols))
    Frgb[ix] = np.stack([np.interp(r, st, cols[:, q]) for q in range(3)], 1)


def paint_chicken(Pm, F, Frgb, d, white_body=True):
    """WildMesh's brown hen as a white one, on the rest-pose TRIANGLES: the comb
    (its Queue-de-cheval bone) and whatever on the head the texture already has
    red (the wattles) red; the front of the head that is not red -- the beak --
    and the scaly shanks and feet (HorseLink, Foot, the toes) orange-yellow; the
    rest white, the texture's own shading kept as soft greys by rank."""
    def has(key):
        if ('mark_' + key) not in d or not len(d['mark_' + key]):
            return np.zeros(len(F), bool)
        m = np.zeros(max(F.max(), d['mark_' + key].max()) + 1, bool)
        m[d['mark_' + key]] = True
        return m[F].any(1)
    head, comb, legs = has('head'), has('comb'), has('legs')
    rgb = Frgb.copy()
    lum = rgb @ np.array([0.299, 0.587, 0.114])
    mx, mn = rgb.max(1), rgb.min(1)
    sat = (mx - mn) / np.maximum(mx, 1.0)
    reddish = (rgb[:, 0] > rgb[:, 1] * 1.35) & (rgb[:, 0] > rgb[:, 2] * 1.35) & (sat > 0.35)
    cy = Pm[F][:, :, 1].mean(1)            # the bird faces -y
    cz = Pm[F][:, :, 2].mean(1)
    hy, hz = cy[head], cz[head]
    front = head & (cy < hy.min() + 0.35 * (hy.max() - hy.min())) if head.any() else head
    low = head & (cz < hz.min() + 0.35 * (hz.max() - hz.min())) if head.any() else head
    top = head & (cz > hz.min() + 0.62 * (hz.max() - hz.min())) if head.any() else head
    # THE COMB ON TOP AND THE WATTLES HANGING UNDER, nothing else red: the
    # texture's whole face is reddish, and taken as red it hid the beak (the
    # first bake was a red head on a white bird). (The "Queue-de-cheval" bone is
    # NOT the comb -- red on it alone left the crown white.)
    red = ((top | low) & reddish & ~front) | (low & reddish) | comb   # (the rooster's comb has its own bones)
    beak = front & ~red & ~low
    yellow = beak | (legs & ~head)
    white = ~(red | yellow)
    if white_body:   # (the rooster keeps his own plumage)
        _ramp(Frgb, white, HEN_WHITE, lum)
    _ramp(Frgb, red, HEN_RED, lum)
    _ramp(Frgb, yellow, HEN_YELLOW, lum)
    print('           chicken coat: %d tris -- red %d, beak %d, legs %d, white %d' % (
        len(F), int(red.sum()), int(beak.sum()), int((legs & ~head).sum()), int(white.sum())))


def paint_dolphin(Pm, F, Frgb):
    """THE DOLPHIN IN A DOLPHIN'S COLOURS (user 2026-10-05: "they have brown in
    them. make them the traditional dolphin colors of a light blue with a white
    belly. make everything blended nicely"). nolanfa's texture is a common
    dolphin's -- a dark cape over a tan hourglass -- so the coat is laid fresh on
    the TRIANGLES in the rest pose (it rides the body through the swim): blue over
    the back, fins and flukes, a paler blue down the flanks, white under, blended
    by where each triangle sits in its own slice of the body (centre line and
    half-height measured along it, so the line follows the beak, the melon and
    the tail stock rather than one level). The texture's brightness is kept as a
    light shade (+-8%, ranked so the old cape cannot show), and the eyes stay dark."""
    T = Pm[F]
    c = T.mean(1)
    lum = Frgb @ np.array([0.299, 0.587, 0.114])
    y = c[:, 1]
    y0, y1 = y.min(), y.max()
    nb = 40
    bi = np.clip(((y - y0) / max(1e-9, y1 - y0) * nb).astype(int), 0, nb - 1)
    zc, hh, ok = np.zeros(nb), np.ones(nb), np.zeros(nb, bool)
    for b in range(nb):
        m = bi == b
        if m.sum() < 3:
            continue
        zs = T[m][:, :, 2].reshape(-1)
        lo, hi = np.percentile(zs, 5), np.percentile(zs, 95)
        zc[b], hh[b], ok[b] = 0.5 * (lo + hi), max(1e-3, 0.5 * (hi - lo)), True
    xs = np.arange(nb)   # empty slices take their neighbours' line
    zc, hh = np.interp(xs, xs[ok], zc[ok]), np.interp(xs, xs[ok], hh[ok])
    v = np.clip((c[:, 2] - zc[bi]) / hh[bi], -1.5, 1.5)          # -1 belly .. +1 back
    # ...A BOTTLENOSE'S GREYS (same day, with a photograph: "can you actually
    # make the dolphin colors like this") -- a slate cape along the spine, a
    # softer grey down the flanks, a pale grey-white belly; the blend as before
    top = np.array(_hex('#4a545c'), float)        # the cape along the spine and fin
    back = np.array(_hex('#636e77'), float)       # slate grey
    flank = np.array(_hex('#929ca3'), float)      # the softer grey down the side
    belly = np.array(_hex('#dcdfe0'), float)      # pale grey-white

    def sm(a, b, t):
        t = np.clip((t - a) / (b - a), 0.0, 1.0)
        return (t * t * (3.0 - 2.0 * t))[:, None]
    col = belly + (flank - belly) * sm(-0.55, -0.05, v)
    col = col + (back - col) * sm(-0.05, 0.45, v)
    col = col + (top - col) * sm(0.55, 1.0, v)
    r = np.argsort(np.argsort(lum)) / max(1, len(lum) - 1)
    col *= (0.92 + 0.16 * r)[:, None]
    # the eyes: the darkest triangles on the face keep a near-black
    eye = (lum < np.percentile(lum, 2)) & ((y - y0) < 0.25 * (y1 - y0))
    col[eye] = _hex('#16181c')
    Frgb[:] = np.clip(col, 0, 255)
    print('           dolphin coat: %d tris, eyes %d' % (len(F), int(eye.sum())))


def paint_gator(Pm, F, Frgb, back=None, belly_cols=None, belly_nz=-0.35):
    """WildMesh's American alligator in the user's colours, laid on the
    TRIANGLES in the rest pose (so it rides the body through every clip): the
    underside -- belly, throat, the tail's underside, faces turned to the
    ground -- on the tan ramp, the rest on the green one. Where a triangle falls
    on its ramp is the texture's own brightness, ranked, so the scutes, the
    spots and the shading keep their pattern in the new colours."""
    T = Pm[F]
    n = np.cross(T[:, 1] - T[:, 0], T[:, 2] - T[:, 0])
    n /= np.maximum(np.linalg.norm(n, axis=1, keepdims=True), 1e-9)
    cz = T[:, :, 2].mean(1)
    zmin, zmax = cz.min(), cz.max()
    # place() MIRRORS (it turns the model to face -y by negating y), which turns
    # every triangle's winding and so its normal: the first bake painted the
    # BACK tan. Whichever way the normals point, "down" is the side lower down.
    if cz[n[:, 2] < -0.5].mean() > cz[n[:, 2] > 0.5].mean():
        n = -n
    # the TRUE underside only: a gator is so flat that "a side face in its lowest
    # fifth" took its whole flank, seen from above, as belly (first bake)
    # (belly_nz: how far round the flank the belly reaches -- the iguana's is
    # higher, so its tan shows from the side)
    belly = (n[:, 2] < belly_nz) | ((n[:, 2] < 0.0) & (cz < zmin + 0.08 * (zmax - zmin)))
    lum = Frgb @ np.array([0.299, 0.587, 0.114])

    def ramp(sel, cols):
        ix = np.nonzero(sel)[0]
        if not len(ix):
            return
        r = np.argsort(np.argsort(lum[ix])) / max(1, len(ix) - 1)
        cols = np.array(cols, np.float64)
        st = np.linspace(0.0, 1.0, len(cols))
        Frgb[ix] = np.stack([np.interp(r, st, cols[:, q]) for q in range(3)], 1)
    ramp(~belly, back if back is not None else GATOR_BACK)
    ramp(belly, belly_cols if belly_cols is not None else GATOR_BELLY)
    print('           alligator coat: %d tris, belly %d' % (len(F), int(belly.sum())))


def paint_cat(name, Pm, F, Frgb, d, size):
    """THE JAGUAR'S COAT on the leopard (user 2026-10-04): the texture's
    rosettes are a quarter of a voxel and average to mud at 10 cm, so the coat
    is the grown jaguar's -- mammalgen's catMark field at its cell sizes -- laid
    on the TRIANGLES in the rest pose, so it rides the body through every clip.
    The texture still decides where the cat is pale (the belly, chest, inner
    legs, chin) and how dark its coat runs. Regions from the rig's bones: the
    head's solid spots, the tail's spots to a black tip, the legs' spots, the
    back's elongated ones, rosettes on the flanks, blotches on the belly."""
    col = CAT_COLOURS[name]
    L = Pm[F].mean(1) / size                       # the cat's own metres
    rgb = Frgb.copy()
    lum = rgb @ np.array([0.299, 0.587, 0.114])
    mx, mn = rgb.max(1), rgb.min(1)
    sat = (mx - mn) / np.maximum(mx, 1.0)
    pale = (lum >= 150) & (sat < 0.30)

    def has(key):
        if ('mark_' + key) not in d or not len(d['mark_' + key]):
            return np.zeros(len(F), bool)
        m = np.zeros(max(F.max(), d['mark_' + key].max()) + 1, bool)
        m[d['mark_' + key]] = True
        return m[F].any(1)
    head, tail, tip, legs = has('head'), has('tail'), has('tailtip'), has('legs')
    # coat tone from the texture's own shading, by rank (darker over the back)
    r = np.argsort(np.argsort(lum)) / max(1, len(lum) - 1)
    tone = np.where(r < 0.33, 1, np.where(r < 0.75, 0, 2))
    out = np.array([col['coat'][t] for t in tone], np.float64)
    out[pale] = [col['pale'][0] if v > 0.5 else col['pale'][1] for v in r[pale]]
    spot = np.array(col['spot'], np.float64)
    zmax = L[:, 2].max()
    body = ~(head | tail | legs)
    # flanks: rosettes (cell 0.30), the middle a deeper tawny
    mk = cat_mark(L, 0.30, True, 0x7A62)
    fl = body & ~pale
    out[fl & ((mk == 1) | (mk == 3))] = spot
    out[fl & (mk == 2)] = col['inside']
    # along the spine: spots drawn out along it, often into a stripe
    spine = body & (L[:, 2] > 0.86 * zmax) & (np.abs(L[:, 0] - np.median(L[:, 0])) < 0.06)
    m2 = cat_mark(L * np.array([1.0, 0.45, 1.0]), 0.14, False, 0x7A61)
    out[spine & (m2 == 3)] = spot
    # the belly: blotches
    out[body & pale & (cat_mark(L, 0.12, False, 0x7A63) == 3)] = spot
    # the head: small solid spots, the chin white
    out[head & ~pale & (cat_mark(L, 0.075, False, 0x7A64) == 3)] = spot
    out[head & pale] = col['white']
    # the legs and the tail: solid spots; the tail's end black
    out[legs & ~pale & (cat_mark(L, 0.11, False, 0x7A65) == 3)] = spot
    out[tail & (cat_mark(L, 0.11, False, 0x7A67) == 3)] = spot
    out[tip] = spot
    Frgb[:] = out
    print('           %s coat: %d tris, rosette %d, pale %d, head %d, tail %d, legs %d' % (
        name, len(F), int((fl & (mk > 0)).sum()), int(pale.sum()), int(head.sum()), int(tail.sum()), int(legs.sum())))


# BAKE_PREVIEW=clip:frame:out.png -- ONE frame voxelised and drawn, side and front, to a PNG (hair-card voxels -- most
# of their nearest triangles "surface_materials" or M_Hair -- in magenta), and nothing written to the game's assets: a
# bake checked before its 40 minutes are spent (user 2026-10-20: "before you rebake the horse you need to confirm
# with a png that the artifact is gone")
PREVIEW = None
if os.environ.get('BAKE_PREVIEW'):
    _pc, _pf, _pp = os.environ['BAKE_PREVIEW'].split(':', 2)
    PREVIEW = (_pc, int(_pf), _pp)


def preview_png(vox, dims, F, P, tm, mats, tree):
    from PIL import Image
    hair = [mats.index(m) for m in mats if 'Hair' in m]
    S = 8
    SX, SY, SZ = dims
    side = Image.new('RGB', (SY * S, SZ * S), (40, 44, 52))
    front = Image.new('RGB', (SX * S, SZ * S), (40, 44, 52))
    best_s, best_f = {}, {}
    for (x, y, z), col in vox.items():
        if (y, z) not in best_s or x < best_s[(y, z)][0]:
            best_s[(y, z)] = (x, col, (x, y, z))
        if (x, z) not in best_f or y < best_f[(x, z)][0]:
            best_f[(x, z)] = (y, col, (x, y, z))
    def tint(k, col):
        q = np.array([(k[0] + 0.5) * V, (k[1] + 0.5) * V, (k[2] + 0.5) * V])
        _, idx = tree.query(q, k=6)
        if hair and np.isin(tm[idx], hair).sum() >= 4:
            return (255, 0, 255)
        return tuple(int(v) for v in col)
    from PIL import ImageDraw
    ds, df = ImageDraw.Draw(side), ImageDraw.Draw(front)
    for (y, z), (_, col, k) in best_s.items():
        ds.rectangle([y * S, (SZ - 1 - z) * S, y * S + S - 2, (SZ - 1 - z) * S + S - 2], fill=tint(k, col))
    for (x, z), (_, col, k) in best_f.items():
        df.rectangle([x * S, (SZ - 1 - z) * S, x * S + S - 2, (SZ - 1 - z) * S + S - 2], fill=tint(k, col))
    out = Image.new('RGB', (side.width + front.width + S * 2, SZ * S), (20, 20, 24))
    out.paste(side, (0, 0))
    out.paste(front, (side.width + S * 2, 0))
    out.save(PREVIEW[2])
    print('PREVIEW', PREVIEW[0], PREVIEW[1], len(vox), 'voxels ->', PREVIEW[2])


def bake(name, only_clip=None, meta_only=False):
    src, spec, withers, drop, size = ANIMALS[name]
    d = export_frames(src, spec)
    specj = json.load(open('%s/%s' % (SRC, spec)))
    tris, trgb, tobj, objs = d['tris'], d['tri_rgb'], d['tri_obj'], [str(o) for o in d['objs']]
    keep = np.array([objs[o] not in drop for o in tobj])
    F = tris[keep]
    Frgb = trgb[keep].astype(np.float64)
    # "material_tint": {material: [r, g, b]} -- each multiplies its triangles' texture colour, as the pack's own
    # materials do: WildMesh's realistic horse ships GREY masks (body 156, hair a flat 180) meant to be tinted, so
    # untinted every horse came out grey (user 2026-10-20: "bake the horses with the correct color"). Needs tri_mat
    # (glb_frames.py, 2026-10-20).
    mats = [str(m) for m in d['mats']] if 'mats' in d else []
    tm = d['tri_mat'][keep] if 'tri_mat' in d else np.zeros(len(F), np.int32)
    # "surface_materials": [material, ...] -- OPEN SHEETS (hair cards) kept out of the inside vote and drawn as the
    # voxels their surface passes through instead (user 2026-10-20: "the square artifact is still hanging off the
    # neck" -- the inside vote counts crossings, and a ray through one open card flips inside and out, so the horse's
    # mane cards filled a solid block beyond them whatever the alpha cut kept)
    sheet = np.isin(tm, [mats.index(m) for m in specj.get('surface_materials', []) if m in mats])
    if specj.get('material_tint') and 'tri_mat' in d:
        for mname, tint in specj['material_tint'].items():
            if mname in mats:
                sel = tm == mats.index(mname)
                Frgb[sel] = np.clip(Frgb[sel] * np.array(tint, np.float64), 0, 255)
                print('           tint %s x(%.2f %.2f %.2f) on %d triangles' % ((mname,) + tuple(tint) + (int(sel.sum()),)))
    clips = [c for c in specj['clips'] if 'clip_' + c in d]
    # -- ORIENTATION AND SIZE, from the first frame of the idle (or walk) ----
    ref = d['clip_' + ('idle' if 'idle' in clips else 'walk')][0]
    used = np.unique(F)
    # MEASURED WITHOUT THE ANTLERS: they sweep back over the shoulders, and a
    # buck measured with them came out a quarter too small beside his doe
    mF = tris[np.array([not (objs[o].startswith('Chifre') or 'Antler' in objs[o]) and objs[o] not in drop for o in tobj])]   # (+ WildMesh's Deer_Antler, 2026-10-04)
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
    if src in FLIP:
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
    # -- THE JAGUAR'S AND THE PANTHER'S COATS (see paint_cat) ---------------
    if name in CAT_COLOURS:
        paint_cat(name, place(ref), F, Frgb, d, size)
    # -- THE ALLIGATOR'S GREEN AND ITS TAN BELLY (see paint_gator) -----------
    if name == 'alligator' and src != 'gator_b':
        paint_gator(place(ref), F, Frgb)
    # ...AND THE IGUANA IN THE SAME COAT, its body only (the eyes keep theirs)
    if name == 'iguana':
        body = np.array([objs[o] == 'Retopo_Iguana' for o in tobj[keep]])
        sub = Frgb[body].copy()
        paint_gator(place(ref), F[body], sub, back=IGUANA_BACK, belly_cols=IGUANA_BELLY, belly_nz=-0.15)
        Frgb[body] = sub
    # -- THE DOLPHIN: light blue, white belly (see paint_dolphin) ----------
    if name == 'dolphin':
        paint_dolphin(place(ref), F, Frgb)
    # -- THE CHICKEN'S WHITE HEN (see paint_chicken) ----------------------
    if name == 'chicken':
        paint_chicken(place(ref), F, Frgb, d)
    # ...AND THE ROOSTER'S comb, wattles, beak and legs, on his own plumage
    if name == 'rooster':
        paint_chicken(place(ref), F, Frgb, d, white_body=False)
    # -- EYES FOUND ON THE HEAD, for a rig with no eye bones (the chicken) ----
    # spec "eyesFromHead": [back, up] -- the eye stands `back` of the head's
    # length behind its front (the beak's tip) and `up` of its height up; each
    # eye is the few head vertices nearest that point on the head's own side,
    # in the rest pose, so it rides the head through every clip.
    eyeMarks = {}
    if specj.get('eyesFromHead') and ('mark_head' in d) and len(d['mark_head']):
        back, up = specj['eyesFromHead']
        Pr = place(ref)
        hv = d['mark_head']
        H = Pr[hv]
        y = H[:, 1].min() + back * (H[:, 1].max() - H[:, 1].min())
        z = H[:, 2].min() + up * (H[:, 2].max() - H[:, 2].min())
        for mk, xs in (('eyeL', H[:, 0].max()), ('eyeR', H[:, 0].min())):
            dd = ((H - np.array([xs, y, z])) ** 2).sum(1)
            eyeMarks[mk] = hv[np.argsort(dd)[:3]]
        print('           eyes from the head at %.0f%% back, %.0f%% up' % (back * 100, up * 100))
    markIdx = lambda mk: eyeMarks[mk] if mk in eyeMarks else d['mark_' + mk]
    hasMark = lambda mk: mk in eyeMarks or (('mark_' + mk) in d and len(d['mark_' + mk]) > 0)
    # -- ONE GRID FOR EVERY CLIP, centred on the idle body ------------------
    allP = np.concatenate([place(fr) for c in clips for fr in d['clip_' + c]], 0)
    cx, cy = place(R)[:, 0].mean(), place(R)[:, 1].mean()
    # ...THE BOX'S MIDDLE for the shark: its head is dense with teeth, eye and lip
    # vertices, so the mean sat a metre forward and the grid carried 2 m of empty
    # rows past the snout (and the strip was drawn off its own centre)
    if name == 'shark':
        Rp = place(R)
        cx, cy = 0.5 * (Rp[:, 0].min() + Rp[:, 0].max()), 0.5 * (Rp[:, 1].min() + Rp[:, 1].max())
    half = np.max(np.abs(allP[:, :2] - [cx, cy]), 0) + 0.15
    dims = (int(math.ceil(2 * half[0] / V)) | 1, int(math.ceil(2 * half[1] / V)), int(math.ceil(allP[:, 2].max() / V)) + 1)
    off = np.array([dims[0] * V * 0.5 - cx, dims[1] * V * 0.5 - cy, 0.0])
    print('           grid %s' % (dims,))
    # WHERE THE EYES ARE, in the grid's voxels, for code that places things at
    # them (the cub's tears -- Bunnies::cubCryTick): up from the feet, back from
    # the grid's front (the nose end, y = 0), out from the middle
    if all(('mark_' + e) in d and len(d['mark_' + e]) for e in ('eyeL', 'eyeR')):
        P0 = place(d['clip_' + clips[0]][0]) + off
        for e in ('eyeL', 'eyeR'):
            q = P0[d['mark_' + e]].mean(0) / V
            print('           %s at %.1f up, %.1f back from the front, %+.1f across (grid %s)' % (
                e, q[2], q[1], q[0] - dims[0] * 0.5, dims))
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
    if not PREVIEW:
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
            if PREVIEW and (c != PREVIEW[0] or f != PREVIEW[1]):
                continue
            P = place(fr[f]) + off
            cov = coverage(P, F[~sheet] if sheet.any() else F, dims)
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
            # "surface": every voxel the SKIN passes through, everywhere -- for an
            # animal thinner than half a voxel (2026-10-05, the manta: its wings
            # are a few centimetres through, the inside vote kept the body's
            # middle and nothing of the wings)
            if specj.get('surface'):
                keepm |= surface_mask(P, F, dims)
            if specj.get('solidify'):
                # ...and where the mesh is OPEN -- the cow's head and throat, its
                # tail -- the inside vote fails however much mesh there is: the
                # SURFACE is drawn in too, in the front quarter and the last tenth
                # only (everywhere would fatten the body by a layer)
                surf = surface_mask(P, F, dims)
                y0, y1 = P[:, 1].min(), P[:, 1].max()
                yc = (np.arange(dims[1]) + 0.5) * V
                region = (yc < y0 + 0.25 * (y1 - y0)) | (yc > y1 - 0.10 * (y1 - y0))
                keepm |= surf & region[None, :, None]
                # the DEWLAP hangs under the neck as a picket of strips one or two
                # voxels apart: closed in its own plane (across y and z, not x),
                # in the front quarter only, it is one hanging flap
                from scipy.ndimage import binary_closing as _bc
                front = np.zeros_like(keepm)
                front[:, yc < y0 + 0.25 * (y1 - y0), :] = True
                pad = np.pad(keepm & front, 3)
                keepm |= _bc(pad, structure=np.ones((1, 5, 5), bool))[3:-3, 3:-3, 3:-3] & front
                keepm = solidify(keepm)
            if sheet.any():
                keepm |= surface_mask(P, F[sheet], dims)
            for x, y, z in zip(*np.nonzero(keepm)):
                q = np.array([(x + 0.5) * V, (y + 0.5) * V, (z + 0.5) * V])
                _, idx = tree.query(q, k=6)
                col = Frgb[idx].mean(0)
                vox[(int(x), int(y), int(z))] = col
            if PREVIEW:
                preview_png(vox, dims, F, P, tm, mats, tree)
                return None
            if src == 'gator_b':   # the untextured model's painted coat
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
            # (user 2026-10-04: "remove the black eyes" -- the specs carry no eye
            # colour any more; only the panther keeps its own yellow-green eyes)
            if name == 'panther':
                mcs = {'eyeL': (180, 176, 56), 'eyeR': (180, 176, 56)}
            mpts = {mk: P[markIdx(mk)].mean(0) for mk in mcs if hasMark(mk)}
            midx = np.mean([p[0] for p in mpts.values()]) if mpts else 0.0
            # -- spec "eyesRow": THE TWO EYES ON ONE ROW OF THE HEAD (user
            #    2026-10-04: "keep the eyes stead on the chicken. the black voxel
            #    goes ontop of the head sometimes"). On a head two voxels wide the
            #    nearest-exposed search below wandered: side by side one frame,
            #    STACKED the next (one on the crown), on the head's top row in
            #    124 of 129 frames. Here the eyes' midpoint picks the head's row
            #    (y, z); the eyes are that row's two OUTER ends, level, one a
            #    side -- and a row with nothing over it (the top of the head)
            #    gives way to the row under it.
            if specj.get('eyesRow') and 'eyeL' in mpts and 'eyeR' in mpts:
                m = 0.5 * (mpts['eyeL'] + mpts['eyeR'])
                ky, kz = int(m[1] // V), int(m[2] // V)
                kx = int(m[0] // V)

                def run(yy, zz):
                    xs = sorted(k[0] for k in vox if k[1] == yy and k[2] == zz)
                    if not xs:
                        return []
                    # the contiguous stretch nearest the head's middle, not a wing
                    segs, cur = [], [xs[0]]
                    for x in xs[1:]:
                        if x == cur[-1] + 1:
                            cur.append(x)
                        else:
                            segs.append(cur)
                            cur = [x]
                    segs.append(cur)
                    return min(segs, key=lambda sg: min(abs(x - kx) for x in sg))
                pickrow = None
                # the first row whose BOTH ends have head over them (an end past a
                # narrower top shows black from above); else the first row at all.
                # The eyes are always the row's two ends -- a middle voxel of a
                # 3-wide head is inside it and seen from nowhere (the WildMesh fox)
                for yy, zz in ((ky, kz), (ky, kz - 1), (ky - 1, kz), (ky + 1, kz), (ky - 1, kz - 1),
                               (ky + 1, kz - 1), (ky, kz - 2), (ky, kz + 1)):
                    xs = run(yy, zz)
                    if not xs:
                        continue
                    if pickrow is None:
                        pickrow = (yy, zz, xs)
                    if (xs[0], yy, zz + 1) in vox and (xs[-1], yy, zz + 1) in vox:
                        pickrow = (yy, zz, xs)
                        break
                if pickrow:
                    yy, zz, xs = pickrow
                    marks.setdefault(c, {}).setdefault(f, {})[(xs[-1], yy, zz)] = tuple(mcs['eyeL'])
                    marks[c][f][(xs[0], yy, zz)] = tuple(mcs['eyeR'])
                    taken.update({(xs[-1], yy, zz), (xs[0], yy, zz)})
                    mpts.pop('eyeL')
                    mpts.pop('eyeR')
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
    if name in ('redfox', 'redfox_old'):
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
