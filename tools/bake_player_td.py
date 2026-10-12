"""bake_player_td.py -- the player's body from a TEARDOWN character (user 2026-10-12: "find the player model in the
teardown files. then import it into the game").

LOCAL ONLY. Teardown's art is Tuxedo Labs' (proprietary): the source is copied from the user's own Steam install
(steamapps/common/Teardown/data/vox/player/player_<name>.vox, with its prefab/player/player_<name>.xml) into
source/player/teardown (gitignored); the bake lands in game/assets/playertd (gitignored, and tools/package.py leaves
it out of the installer).

THE CHARACTER IS ITS .VOX's OWN SCENE. One MagicaVoxel file, an object per bone (pelvis, stomach, chest, neck, head,
hood, shoulder/arm_upper/arm_lower/hand, leg_upper/leg_lower/foot/toes, radio), each placed and turned (_t, _r) in the
scene so the file IS the man in a T-pose, at Teardown's 5 cm voxel (scale 0.5) -- in the bake's own axes already: z
up, the toes towards -y, his left on +x. Each object is in the file four times on four layers ($LOCKED, $REF, ...);
the visible one is used.

RIGGED AS THE TEARDOWN BODY WAS (bake_player.py main_rig): fifteen rigid parts, each clip frame one [R | t] a part.
Teardown's own clips (data/animation/*.bin) are its own binary format, so the clips are Rocketbox's (the Biped bones,
source/player/rocketbox/player1cm_frames.npz): each part turns as its Rocketbox bone turns -- the arms first lined up
with Rocketbox's (he is in a T-pose, Rocketbox in an A-pose: each limb's bind direction turned onto Rocketbox's rest
one) -- about its JOINT, where it meets its parent in the file, and is carried there by the parent. The hips go where
Rocketbox's hips go (scaled to his legs); each frame's lowest voxel on z = 0.

  py tools/bake_player_td.py [character]      (default sven_lagom)
"""
import math
import os
import struct
import sys

import numpy as np
from scipy.spatial import cKDTree

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import bake_animals as ba  # noqa: E402

SRC = 'C:/voxelbit/source/player/teardown'
RB = 'C:/voxelbit/source/player/rocketbox/player1cm_frames.npz'
OUT = 'C:/voxelbit/game/assets/playertd'
CHAR = sys.argv[1] if len(sys.argv) > 1 and not sys.argv[1].startswith('-') else 'sven_lagom'
V = 0.05   # Teardown's scale 0.5

# OUR PARTS, from his objects (the hood hangs off the chest, the toes off the foot; the radio is left out), each with
# the Rocketbox part it moves as and the part it hangs from
PARTS = [
    # name          objects                                   rocketbox     parent
    ('hips',       ['pelvis', 'stomach'],                     'hips',       None),
    ('chest',      ['chest', 'shoulder_l', 'shoulder_r'],     'chest',      'hips'),   # (no hood: Steve)
    ('head',       ['neck', 'head'],                          'head',       'chest'),
    ('upperarm_l', ['arm_upper_l'],                           'upperarm_l', 'chest'),
    ('lowerarm_l', ['arm_lower_l'],                           'lowerarm_l', 'upperarm_l'),
    ('hand_l',     ['hand_l'],                                'hand_l',     'lowerarm_l'),
    ('upperarm_r', ['arm_upper_r'],                           'upperarm_r', 'chest'),
    ('lowerarm_r', ['arm_lower_r'],                           'lowerarm_r', 'upperarm_r'),
    ('hand_r',     ['hand_r'],                                'hand_r',     'lowerarm_r'),
    ('thigh_l',    ['leg_upper_l'],                           'thigh_l',    'hips'),
    ('calf_l',     ['leg_lower_l'],                           'calf_l',     'thigh_l'),
    ('foot_l',     ['foot_l', 'toes_l'],                      'foot_l',     'calf_l'),
    ('thigh_r',    ['leg_upper_r'],                           'thigh_r',    'hips'),
    ('calf_r',     ['leg_lower_r'],                           'calf_r',     'thigh_r'),
    ('foot_r',     ['foot_r', 'toes_r'],                      'foot_r',     'calf_r'),
]
# the limbs whose bind direction is lined up with Rocketbox's rest one: (part, the part its far end meets)
ALIGN = {'upperarm_l': 'lowerarm_l', 'lowerarm_l': 'hand_l', 'upperarm_r': 'lowerarm_r', 'lowerarm_r': 'hand_r',
         'thigh_l': 'calf_l', 'calf_l': 'foot_l', 'thigh_r': 'calf_r', 'calf_r': 'foot_r'}
# ...and Rocketbox's joints for the same, as pairs of its parts whose skins meet there
RB_JOINT = {'upperarm_l': ('chest', 'upperarm_l', 'lowerarm_l'), 'lowerarm_l': ('upperarm_l', 'lowerarm_l', 'hand_l'),
            'upperarm_r': ('chest', 'upperarm_r', 'lowerarm_r'), 'lowerarm_r': ('upperarm_r', 'lowerarm_r', 'hand_r'),
            'thigh_l': ('hips', 'thigh_l', 'calf_l'), 'calf_l': ('thigh_l', 'calf_l', 'foot_l'),
            'thigh_r': ('hips', 'thigh_r', 'calf_r'), 'calf_r': ('thigh_r', 'calf_r', 'foot_r')}


# -- MAGICAVOXEL, WITH ITS SCENE ----------------------------------------------------------------------------------------
def rot_of(byte):
    """MagicaVoxel's packed rotation: bits 0-1 the first row's non-zero column, 2-3 the second's, 4-6 the signs"""
    r = int(byte)
    c0, c1 = r & 3, (r >> 2) & 3
    c2 = 3 - c0 - c1
    R = np.zeros((3, 3))
    R[0, c0] = -1 if r & 16 else 1
    R[1, c1] = -1 if r & 32 else 1
    R[2, c2] = -1 if r & 64 else 1
    return R


def read_scene(path):
    """{object name: (cells (N,3) int in the scene, palette index (N,))} -- the visible copy of each"""
    b = open(path, 'rb').read()
    assert b[:4] == b'VOX ', path
    p = 20
    models, nodes, layers = [], {}, {}
    size, pal = None, None

    def rd(q):
        n = struct.unpack_from('<i', b, q)[0]
        q += 4
        d = {}
        for _ in range(n):
            kl = struct.unpack_from('<i', b, q)[0]
            k = b[q + 4:q + 4 + kl].decode('latin-1')
            q += 4 + kl
            vl = struct.unpack_from('<i', b, q)[0]
            d[k] = b[q + 4:q + 4 + vl].decode('latin-1')
            q += 4 + vl
        return d, q
    while p < len(b):
        cid = b[p:p + 4]
        n, m = struct.unpack_from('<II', b, p + 4)
        c = p + 12
        if cid == b'SIZE':
            size = struct.unpack_from('<III', b, c)
        elif cid == b'XYZI':
            k = struct.unpack_from('<I', b, c)[0]
            models.append((size, np.frombuffer(b, np.uint8, k * 4, c + 4).reshape(-1, 4).copy()))
        elif cid == b'RGBA':
            pal = np.frombuffer(b, np.uint8, 1024, c).reshape(256, 4)[:, :3].copy()
        elif cid == b'nTRN':
            nid = struct.unpack_from('<i', b, c)[0]
            att, q = rd(c + 4)
            child, _, layer, nf = struct.unpack_from('<iiii', b, q)
            fr, q = rd(q + 16)
            nodes[nid] = ('T', att, child, layer, fr)
        elif cid == b'nSHP':
            nid = struct.unpack_from('<i', b, c)[0]
            att, q = rd(c + 4)
            nodes[nid] = ('S', att, struct.unpack_from('<i', b, q + 4)[0])
        elif cid == b'LAYR':
            lid = struct.unpack_from('<i', b, c)[0]
            att, _ = rd(c + 4)
            layers[lid] = att
        p = c + n + m
    # WHICH COPY: the one on the layer named "default" -- his own colours (hidden in the editor; the visible $TINT copy
    # is Teardown's tint mask, $LOCKED and $REF its others); with no such layer, the first
    pref = [lid for lid, la in layers.items() if la.get('_name') == 'default']
    out = {}
    for nid, nd in sorted(nodes.items(), key=lambda kv: (kv[1][0] != 'T' or kv[1][3] not in pref, kv[0])):
        if nd[0] != 'T' or '_name' not in nd[1]:
            continue
        _, att, child, layer, fr = nd
        if child not in nodes or nodes[child][0] != 'S' or att['_name'] in out:
            continue
        (sx, sy, sz), v = models[nodes[child][2]]
        R = rot_of(fr['_r']) if '_r' in fr else np.eye(3)
        t = np.array([int(x) for x in fr.get('_t', '0 0 0').split()])
        # a model turns about its middle (MagicaVoxel's: the size halved, rounded down), its cells staying cells
        half = np.array([sx // 2, sy // 2, sz // 2])
        cells = np.rint((v[:, :3].astype(float) + 0.5 - half) @ R.T - 0.5).astype(int) + t
        out[att['_name']] = (cells, v[:, 3].astype(int))
    return out, pal


def interface(a, b):
    """where two parts meet: the middle of the faces between their cells (metres)"""
    ta = cKDTree(a)
    d, j = ta.query(b, distance_upper_bound=1.01)
    ok = np.isfinite(d)
    if not ok.any():   # not touching: the nearest pair's middle
        d, j = ta.query(b)
        i = int(np.argmin(d))
        return (a[j[i]] + b[i] + 1.0) * 0.5 * V
    return ((a[j[ok]] + b[ok]) * 0.5 + 0.5).mean(0) * V


def kabsch(X, Y):
    cx, cy = X.mean(0), Y.mean(0)
    U, _, Vt = np.linalg.svd((X - cx).T @ (Y - cy))
    D = np.diag([1.0, 1.0, np.sign(np.linalg.det(Vt.T @ U.T))])
    R = Vt.T @ D @ U.T
    return R, cy - R @ cx


def turn_onto(a, b):
    """the least rotation carrying direction a onto direction b"""
    a, b = a / np.linalg.norm(a), b / np.linalg.norm(b)
    v, c = np.cross(a, b), float(np.dot(a, b))
    if c < -0.9999:
        ax = np.cross(a, [1, 0, 0]) if abs(a[0]) < 0.9 else np.cross(a, [0, 1, 0])
        ax /= np.linalg.norm(ax)
        return 2 * np.outer(ax, ax) - np.eye(3)
    K = np.array([[0, -v[2], v[1]], [v[2], 0, -v[0]], [-v[1], v[0], 0]])
    return np.eye(3) + K + K @ K / (1 + c)


def main():
    objs, pal = read_scene('%s/player_%s.vox' % (SRC, CHAR))
    print('objects: %s' % ', '.join('%s %d' % (k, len(v[0])) for k, v in sorted(objs.items())))
    # -- OUR PARTS, IN THE BIND POSE (cells; z up, -y forward) --------------------------------------------------------
    cells, cidx = {}, {}
    for name, ob, _, _ in PARTS:
        have = [o for o in ob if o in objs]
        missing = [o for o in ob if o not in objs]
        if missing:
            print('  %s: no %s in the file' % (name, ', '.join(missing)))
        cells[name] = np.concatenate([objs[o][0] for o in have])
        cidx[name] = np.concatenate([objs[o][1] for o in have])
    allc = np.concatenate(list(cells.values()))
    floor = allc[:, 2].min()
    mid = allc[:, :2].mean(0)
    for name in cells:   # stood on z = 0, his middle on x = y = 0 (as the other bakes)
        cells[name] = cells[name] - np.array([int(round(mid[0])), int(round(mid[1])), floor])
    allc = np.concatenate(list(cells.values()))
    height = (allc[:, 2].max() + 1) * V
    print('%d voxels, %.2f m tall, %d parts' % (len(allc), height, len(cells)))
    # -- HIS JOINTS: where each part meets its parent ---------------------------------------------------------------
    pivot = {}
    for name, _, _, par in PARTS:
        pivot[name] = interface(cells[par], cells[name]) if par else (cells[name].mean(0) + 0.5) * V
    # each limb's bind direction: its joint to the next one along
    tdDir = {p: pivot[c] - pivot[p] for p, c in ALIGN.items()}
    # -- ROCKETBOX'S CLIPS ------------------------------------------------------------------------------------------
    d = np.load(RB, allow_pickle=False)
    F = d['tris']
    used = np.unique(F)
    rnames = [str(n) for n in d['part_names']]
    ri = {n: i for i, n in enumerate(rnames)}
    W = d['part_w'].astype(np.float64)
    W = W / np.maximum(W.sum(1, keepdims=True), 1e-6)
    rest = d['clip_rest'][0].astype(np.float64)
    fwd = rest[d['mark_toe']].mean(0) - rest[d['mark_heel']].mean(0)
    yaw = math.atan2(fwd[1], fwd[0])
    a = round((-math.pi / 2 - yaw) / (math.pi / 2)) * (math.pi / 2)
    R0 = np.array([[math.cos(a), -math.sin(a), 0], [math.sin(a), math.cos(a), 0], [0, 0, 1]])

    def place(P):
        return P.astype(np.float64) @ R0.T
    restP = place(rest)
    rbH = restP[used, 2].max() - restP[used, 2].min()
    fit = {}
    for n in rnames:
        s = used[W[used, ri[n]] >= 0.6]
        fit[n] = s if len(s) >= 4 else used[W[used, ri[n]] >= 0.3]

    def rb_joint(a_, b_):
        m = used[(W[used, ri[a_]] >= 0.3) & (W[used, ri[b_]] >= 0.3)]
        return restP[m].mean(0)
    rbDir = {}
    for p, (pa, me, ch) in RB_JOINT.items():
        rbDir[p] = rb_joint(me, ch) - rb_joint(pa, me)
    # LEFT IS LEFT: Rocketbox's own L parts must be on our +x side, as his are
    sideRB = np.sign(restP[fit['upperarm_l'], 0].mean() - restP[fit['upperarm_r'], 0].mean())
    sideTD = np.sign(cells['upperarm_l'][:, 0].mean() - cells['upperarm_r'][:, 0].mean())
    print('left side: rocketbox %+d, teardown %+d' % (sideRB, sideTD))
    swapLR = sideRB != sideTD
    align = {name: np.eye(3) for name, _, _, _ in PARTS}
    for p in ALIGN:
        src = p if not swapLR else (p[:-1] + ('r' if p[-1] == 'l' else 'l'))
        rd_ = rbDir[src].copy()
        if swapLR:
            rd_[0] = -rd_[0]
        align[p] = turn_onto(tdDir[p], rd_)
        print('  %-10s T-pose %s -> rest %s (%.0f deg)' % (p, np.round(tdDir[p] / np.linalg.norm(tdDir[p]), 2),
                                                          np.round(rd_ / np.linalg.norm(rd_), 2),
                                                          math.degrees(math.acos(np.clip(np.trace(align[p]) * 0.5 - 0.5, -1, 1)))))
    # the hands follow their forearm's alignment (their own direction is a short stub); the feet need none
    for s in ('l', 'r'):
        align['hand_' + s] = align['lowerarm_' + s]
    legTD = pivot['hips'][2]
    hipsRB0 = restP[fit['hips']].mean(0)
    legRB = hipsRB0[2] - restP[used, 2].min()
    k = legTD / legRB   # Rocketbox's hips travel, to his legs
    # -- HIS COLOURS: STEVE (user 2026-10-12: "recolor the model to have a cyan shirt and blue pants like the other
    #    model", "make the eyes black", "make the hair brown", "get rid of the tool thing on the models leg" ->
    #    "basically just reskin the model to look like steve from minecraft") -- Minecraft's Steve's own colours, each
    #    voxel keeping its light and shade (0.85-1.15 of its class's mean): the cyan tee, tan skin, the blue-purple
    #    trousers (the belt, the pouch on his thigh and its light painted over), grey shoes, dark brown hair, and the
    #    eyes black as asked (Steve's are white and purple). The hood is left out (PARTS) and the watch is skin.
    STEVE = {'shirt': (0, 170, 170), 'skin': (182, 137, 108), 'pants': (70, 58, 165), 'shoes': (107, 107, 107),
             'hair': (47, 32, 13), 'eyes': (18, 18, 20)}
    rgbOf = {o: pal[objs[o][1] - 1].astype(np.float64) for o in objs}
    LUM = np.array([0.299, 0.587, 0.114])

    def warm(c):
        return (c[:, 0] > 110) & (c[:, 0] > c[:, 1]) & (c[:, 1] > c[:, 2]) & (c[:, 0] - c[:, 2] > 30)
    cls = {o: np.full(len(rgbOf[o]), '', dtype=object) for o in objs}
    for o in objs:
        c = rgbOf[o]
        if o in ('chest', 'stomach', 'shoulder_l', 'shoulder_r', 'hood'):
            cls[o][:] = 'shirt'
        elif o.startswith('arm_upper'):
            cls[o][:] = np.where(warm(c), 'skin', 'shirt')   # the sleeve, then his arm
        elif o.startswith(('arm_lower', 'hand', 'neck')):
            cls[o][:] = 'skin'
        elif o.startswith(('pelvis', 'leg_')):
            cls[o][:] = 'pants'
        elif o.startswith(('foot', 'toes')):
            cls[o][:] = 'shoes'
        elif o == 'head':
            lum = c @ LUM
            blue = (c[:, 2] > c[:, 0] + 20) & (c[:, 2] >= c[:, 1])
            cls[o][:] = np.where(blue, 'eyes', np.where(lum < 80, 'hair', 'skin'))
    count = {}
    for k_, rgb in STEVE.items():
        sel = {o: cls[o] == k_ for o in objs}
        lum = np.concatenate([rgbOf[o][s] @ LUM for o, s in sel.items()])
        if not len(lum):
            continue
        mean = max(1.0, float(lum.mean()))
        for o, s in sel.items():
            if s.any():
                # (the shirt nearly flat: the old tee's logo and pale sleeve band showed through -- Steve's is plain)
                lo_, hi_ = (0.96, 1.04) if k_ == 'shirt' else (0.85, 1.15)
                sh = np.clip((rgbOf[o][s] @ LUM) / mean, lo_, hi_) if k_ != 'eyes' else np.ones(int(s.sum()))
                rgbOf[o][s] = np.clip(np.array(rgb, np.float64)[None, :] * sh[:, None], 0, 255)
        count[k_] = len(lum)
    print('steve: ' + ', '.join('%d %s' % (v, k_) for k_, v in count.items()))
    crgb = {name: np.concatenate([rgbOf[o] for o in ob if o in objs]) for name, ob, _, _ in PARTS}
    uniq = np.unique(np.rint(np.concatenate(list(crgb.values()))).astype(int), axis=0)
    assert len(uniq) <= 255, len(uniq)
    palette = [tuple(int(x) for x in c) for c in uniq]
    pindex = {c: i + 1 for i, c in enumerate(palette)}
    # -- THE PARTS' FILES ---------------------------------------------------------------------------------------------
    import shutil
    shutil.rmtree(OUT + '/parts', ignore_errors=True)
    os.makedirs(OUT + '/parts', exist_ok=True)
    corner = {}
    for i, (name, _, _, _) in enumerate(PARTS):
        c = cells[name]
        lo = c.min(0)
        corner[name] = lo * V
        dims = tuple(int(v) for v in c.max(0) - lo + 1)
        vox = {tuple(int(x) for x in (cc - lo)): pindex[tuple(int(x) for x in np.rint(rc))]
               for cc, rc in zip(c, crgb[name])}
        ba.write_vox('%s/parts/%02d.vox' % (OUT, i), dims, vox, palette)
    # -- EACH FRAME: Rocketbox's turn of each bone, about his joints, down the chain ---------------------------------
    # (user 2026-10-12: "the player model is jittery when walking and running. smooth it out. its also leaning a bit.
    #  prevent leaning ... the legs are bit wobbly"):
    #   UPRIGHT -- the hips, chest and head keep only their turn about the vertical (the walk's swing of the hips and
    #     shoulders), never Rocketbox's pitch and roll: no lean, and none from the bind poses' different spines
    #   LIMBS BY THEIR BONES -- an arm or leg swings from its rest direction onto Rocketbox's joint-to-joint direction
    #     this frame, not by a fit to its skin (which bulges and slides as it bends: the wobble); the hands ride
    #     their forearm
    #   SMOOTHED -- every part's turn, the hips' travel and the ground under him filtered round each looping clip
    #     (1 4 6 4 1, twice), where the per-frame fits and the per-frame "lowest voxel on the ground" jittered
    lines = ['# tools/bake_player_td.py -- Teardown %s, Rocketbox clips; vox metres (x, y, z up), feet on z=0, facing -y'
             % CHAR, 'voxel %.4f' % V, 'parts %d' % len(PARTS)]
    for name, _, _, _ in PARTS:
        lines.append('part %s %.4f %.4f %.4f' % (name, *corner[name]))
    rbOf = {name: rb for name, _, rb, _ in PARTS}
    if swapLR:
        rbOf = {n: (r[:-1] + ('r' if r[-1] == 'l' else 'l')) if r[-2:] in ('_l', '_r') else r for n, r in rbOf.items()}
    Rfix = np.diag([-1.0, 1.0, 1.0]) if swapLR else np.eye(3)   # a Rocketbox turn seen in the mirror
    jsets = {}
    for p, (pa, me, ch) in RB_JOINT.items():
        q = rbOf[p]
        pa_, ch_ = (rbOf.get(pa, pa), rbOf.get(ch, ch))
        jsets[p] = (used[(W[used, ri[pa_]] >= 0.3) & (W[used, ri[q]] >= 0.3)],
                    used[(W[used, ri[q]] >= 0.3) & (W[used, ri[ch_]] >= 0.3)])
    UPRIGHT = ('hips', 'chest', 'head')
    KER = np.array([1.0, 4.0, 6.0, 4.0, 1.0]) / 16.0

    def smooth_cyc(X, passes=2):
        """a looping clip's per-frame values filtered round the loop"""
        for _ in range(passes):
            X = sum(w * np.roll(X, s, axis=0) for w, s in zip(KER, (-2, -1, 0, 1, 2)))
        return X

    def quat(R):
        w = math.sqrt(max(0.0, 1.0 + R[0, 0] + R[1, 1] + R[2, 2])) / 2.0
        x = math.copysign(math.sqrt(max(0.0, 1.0 + R[0, 0] - R[1, 1] - R[2, 2])) / 2.0, R[2, 1] - R[1, 2])
        y = math.copysign(math.sqrt(max(0.0, 1.0 - R[0, 0] + R[1, 1] - R[2, 2])) / 2.0, R[0, 2] - R[2, 0])
        z = math.copysign(math.sqrt(max(0.0, 1.0 - R[0, 0] - R[1, 1] + R[2, 2])) / 2.0, R[1, 0] - R[0, 1])
        return np.array([w, x, y, z])

    def mat(q):
        w, x, y, z = q / np.linalg.norm(q)
        return np.array([[1 - 2 * (y * y + z * z), 2 * (x * y - w * z), 2 * (x * z + w * y)],
                         [2 * (x * y + w * z), 1 - 2 * (x * x + z * z), 2 * (y * z - w * x)],
                         [2 * (x * z - w * y), 2 * (y * z + w * x), 1 - 2 * (x * x + y * y)]])
    for c in ('idle', 'walk', 'run'):
        P = place(d['clip_' + c])
        n = len(P)
        dur = float(d['dur_' + c][0])
        fl, fr_ = d['mark_footL'], d['mark_footR']
        step = max(abs(P[f][fl, 1].mean() - P[f][fr_, 1].mean()) for f in range(n)) * k
        speed = 2.0 * step / dur if c != 'idle' else 0.0
        lines.append('clip %s %d %.4f %.3f' % (c, n, dur, speed))
        Q = {name: np.zeros((n, 4)) for name, _, _, _ in PARTS}
        disp = np.zeros((n, 3))
        for f in range(n):
            for name, _, _, par in PARTS:
                if name.startswith('hand'):
                    continue   # (its forearm's, below)
                if name in ALIGN:
                    j0, j1 = jsets[name]
                    dNow = Rfix @ (P[f][j1].mean(0) - P[f][j0].mean(0))
                    dRest = Rfix @ (restP[j1].mean(0) - restP[j0].mean(0))
                    if name.startswith(('thigh', 'calf')):
                        # STRAIGHT LEGS (user 2026-10-12: "the legs seem to be bowed outwards. straighten the legs
                        # up"): Rocketbox's legs splay out to the side; his swing only fore and aft, from straight down
                        dNow[0] = 0.0
                        R = turn_onto(tdDir[name], dNow)
                    else:
                        R = turn_onto(dRest, dNow) @ align[name]
                else:
                    Rs, _ = kabsch(restP[fit[rbOf[name]]], P[f][fit[rbOf[name]]])
                    Rs = Rfix @ Rs @ Rfix
                    if name in UPRIGHT:
                        fw = Rs @ np.array([0.0, -1.0, 0.0])
                        th = math.atan2(fw[0], -fw[1])
                        R = np.array([[math.cos(th), -math.sin(th), 0], [math.sin(th), math.cos(th), 0], [0, 0, 1]])
                    else:
                        R = Rs @ align[name]
                Q[name][f] = quat(R)
            for s in ('l', 'r'):
                Q['hand_' + s][f] = Q['lowerarm_' + s][f]
            Rr, tr = kabsch(restP[fit['hips']], P[f][fit['hips']])
            disp[f] = Rfix @ ((Rr @ hipsRB0 + tr) - hipsRB0) * k
        for name in Q:   # one hemisphere, frame to frame, then filtered
            for f in range(1, n):
                if np.dot(Q[name][f], Q[name][f - 1]) < 0:
                    Q[name][f] = -Q[name][f]
            if np.dot(Q[name][0], Q[name][n - 1]) < 0 and n > 2:
                pass   # (a loop whose ends disagree in sign is rare; the filter's wrap would blend through zero)
            Q[name] = smooth_cyc(Q[name])
        disp = smooth_cyc(disp)
        Rws, poss, zmins = [], [], np.zeros(n)
        for f in range(n):
            Rw = {name: mat(Q[name][f]) for name in Q}
            pos = {}
            for name, _, _, par in PARTS:
                pos[name] = (pivot[name] + disp[f]) if par is None else Rw[par] @ (pivot[name] - pivot[par]) + pos[par]
            zmins[f] = min((Rw[nm] @ (cells[nm] * V + 0.5 * V - pivot[nm]).T).T[:, 2].min() + pos[nm][2]
                           for nm, _, _, _ in PARTS)
            Rws.append(Rw)
            poss.append(pos)
        zs = smooth_cyc(zmins)
        for f in range(n):
            row = []
            for name, _, _, _ in PARTS:
                t = Rws[f][name] @ (corner[name] - pivot[name]) + poss[f][name] - np.array([0, 0, zs[f] - 0.5 * V])
                row += list(Rws[f][name].reshape(-1)) + list(t)
            lines.append(' '.join('%.5f' % v for v in row))
        print('%s: %d frames, %.2f s, %.2f m/s; ground bob %.1f cm (raw %.1f)' %
              (c, n, dur, speed, 100 * (zs.max() - zs.min()), 100 * (zmins.max() - zmins.min())))
    open(OUT + '/rig.txt', 'w').write('\n'.join(lines) + '\n')
    open(OUT + '/SOURCE.txt', 'w').write('Teardown (Tuxedo Labs) player_%s -- PROPRIETARY, copied from a local Steam '
                                         'install. Local use only: not in the repo, not in the installer.\n' % CHAR)
    print('wrote %s (rig.txt + %d parts)' % (OUT, len(PARTS)))


if __name__ == '__main__':
    main()
