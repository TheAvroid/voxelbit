"""Composite the desert-BAND creatures' ANIMATIONS into flat per-frame .vox files.

Input:  game/assets/life/<name>.vox              (authored, scene-graph animation)
Output: game/assets/life/<name>/00.vox, 01.vox…  (one file per frame, flat, one model each)

WHY THIS EXISTS: only ant.vox and fly.vox are "one model per animation frame". The other five
animate by KEYFRAMING TRANSFORMS across several objects - cobra is 19 separate body segments
each with 11-12 translation keyframes, scorpion is 6 parts, desert_mouse 5, spider 2, and gecko
splits body from tongue. Reading the models in file order (what tools/voxelize_desert.py does)
therefore yields body PARTS sitting at the origin, not frames: cobra's "frames" come out as
two-voxel blobs. game/assets/life/desert7.json is built on that mistake and must not be used.

So the scene graph is walked once per frame here, offline, and each frame is flattened into a
single model. That leaves the runtime with numbered per-frame files, which is the shape every
existing animated creature already uses (the fish/flight loaders in assets/held-items.js walk
`<dir>/00.vox`, `01.vox`, … until one is missing), so the engine needs no new parsing at all.

MagicaVoxel scene graph, as used here:
  nTRN  transform: one child, plus a frame list; each frame may carry `_t` "x y z" and `_r`
  nGRP  group: many children
  nSHP  shape: a frame list, each carrying `_mi` (model index)
Keyframes are SPARSE and HOLD: a node with frames at _f 0,1,2,4 has no 3, and frame 3 keeps
frame 2's pose. Both node types are resolved with the same "latest keyframe at or before f" rule.

A model's voxels are 0..size-1 and its nTRN translation places the model's CENTRE, so the world
position of a voxel is  translation + voxel - floor(size / 2).

Stdlib only; run with the plain `python` on PATH.
"""
import json, math, os, struct, sys
from collections import OrderedDict

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
LIFE = os.path.join(ROOT, 'game', 'assets', 'life')
# APPEND-ONLY. The load order here IS the slot-band order at runtime (species index = position in
# DESERTS, and main/tick-life.js distributes the desert head-count Bresenham-style down that index), so
# re-ordering this list silently re-assigns every band. bee + grass_snake join at the END for that reason,
# even though neither lives in the desert - they ride the desert BAND's machinery, not its biome.
NAMES = ['ant', 'cobra', 'desert_mouse', 'fly', 'gecko', 'scorpion', 'spider', 'bee', 'grass_snake']
# ── AND THE SPECIES THAT ARE NOT IN THE DESERT BAND AT ALL (user 2026-08-18) ── the BETTA is a fish: it does
# not ride the desert band's slots, it has no entry in DESERTS, and it must NOT be appended to NAMES above,
# because that list's position IS the slot band and adding to it re-assigns nothing but still writes the
# species into desert_frames.json where the desert loader would then look for it.
# What it DOES need from this tool is the only thing this tool has: the scene-graph walk. betta.vox is five
# body PARTS on keyframed transforms — 1x1x6, 1x1x4, 1x1x2, 3x2x2 at 4/4/2/6 voxels — so reading its models in
# file order (what tools/split_vox_frames.py does, and what the fish loader would get from flat frames) yields
# body parts sitting at the origin, exactly the failure this file's header describes for the cobra.
# So it is baked here and excluded from the manifest: same walk, same flattening, output in the same
# <name>/00.vox shape the fish loader in assets/held-items.js already reads.
# ── AND THE PENGUIN (user 2026-09-26: the arctic biome, "a place where penguins naturally live") ── fourteen
# body PARTS on keyframed transforms, the betta's shape exactly, so it takes the betta's route: baked, flat,
# kept out of the desert manifest. It walks the arctic band through Bunnies, not the desert's slots.
EXTRA = ['betta', 'penguin', 'penguin_baby', 'cod', 'alligator']
# ...AND THE SWAMP'S ALLIGATOR (user 2026-09-28: "load in the alligator located C:\voxelbit\game\assets\life
# make sure it only plays 10 total frames"). A scene of parts on keyframed transforms, the betta's shape: baked,
# flat, out of the desert manifest; it walks the swamp through Bunnies' marcher table. Capped at 10 below.
# ...AND WHERE A NAME'S ART COMES FROM WHEN IT IS NOT <name>.vox. The baby is the small figure in the
# same penguin scene, cut out by its own window below. The cod is source/wip/life/fish/cod.vox copied
# into life/ -- eight body parts on keyframes, the betta's shape again.
SOURCE = {'penguin_baby': 'penguin'}
# ── PER-SPECIES FRAME WINDOW ── the gecko's scene runs to 67 frames only because its TONGUE keyframes sit at
# _f 54-66; the body itself has 8. Baking all 67 spent 67 item-table entries on an animation that is a long
# hold plus one flick. Capped at 7 (user 2026-08-15), which is the body loop, and 60 item slots come back.
# A value may be an int (frames 0..n-1, the gecko's original meaning, unchanged) or a (start, count) PAIR,
# because the same "long hold plus one flick" shape does not always put the loop at frame 0. The grass snake
# is the case that needed it: 121 authored frames, of which 0-13 are a wide LEAD-IN swing, 14-25 are the
# steady slither and repeat exactly (pose[14] == pose[26], and every consecutive delta inside the window is
# the same 20 voxels, so it loops seamlessly), and 47-63 are one tongue flick. Baking 0..11 would have
# spliced half the lead-in to half the loop and read as a hitch twice a second; (14, 12) is the loop itself,
# matches the cobra's 12 frames exactly, and drops the flick on the gecko's precedent. Widen to (14, 50) if
# the tongue is ever wanted back - it costs 38 more item-table entries.
# grass_snake WAS (14, 12) — a window into a 121-frame source whose first 14 frames were a lead-in. The
# user re-authored the .vox down to exactly the 12 loop frames on 2026-08-17, so the window is now not
# only unnecessary but WRONG: 14..25 reads past the end of a 12-model file. A plain cap of 12 takes the
# file as authored, and re-trimming the art again cannot silently resurrect the old offset.
FRAME_CAP = {'gecko': 7, 'grass_snake': 12, 'alligator': 10}
# ── ONE ANIMAL OUT OF A SCENE ── penguin.vox is a little diorama: two adults (115 voxels, 7x10x11) and two small
# 40-voxel figures, laid out 81 voxels wide along x. A creature slot draws ONE animal, so the frames are cut down
# to the first adult -- x 10..40 of the composed scene, which holds it at every frame with the neighbours well
# outside -- before the shared grid is sized. Without this the engine would walk a whole row of penguins about
# as one body with a 8 m hitbox.
FRAME_CROP_X = {'penguin': (10, 40), 'penguin_baby': (0, 9)}
# ── ONE SIDE'S LIMBS REBUILT FROM THE OTHER'S (user 2026-09-28: "the right side legs are not loading in
# correctly ... like the legs are backwards") ── alligator.vox mirrors its right legs from its left ones with
# _r = 20 (a flip in X) -- but the right FRONT leg is the HIND leg's model and the right HIND the front's,
# each 2-3 voxels off the left one's station, so the right front knee bends like a hind knee. With the
# rotation applied correctly that is exactly what shows. So for a species listed here the authored limbs
# in `drop` are left out, and the `src` limbs are composed a second time `phase` frames on and MIRRORED
# across the body's own midline (the x-centre of everything that is not a limb): a true pair, half a cycle
# apart, so the diagonals step together the way a walking reptile's do.
MIRROR_LIMBS = {'alligator': {'drop': (42, 46), 'src': (34, 38), 'phase': 5}}


def read_dict(d, o):
    """MagicaVoxel DICT: int32 n, then n pairs of (int32 len, bytes)."""
    n = struct.unpack_from('<i', d, o)[0]
    o += 4
    out = {}
    for _ in range(n):
        kl = struct.unpack_from('<i', d, o)[0]; o += 4
        k = d[o:o + kl].decode('utf-8', 'replace'); o += kl
        vl = struct.unpack_from('<i', d, o)[0]; o += 4
        v = d[o:o + vl].decode('utf-8', 'replace'); o += vl
        out[k] = v
    return out, o


def parse(path):
    d = open(path, 'rb').read()
    models, pal, nodes = [], None, {}
    sizes = []

    def walk(o, end):
        nonlocal pal
        while o < end - 12:
            cid = d[o:o + 4]
            csz, ksz = struct.unpack_from('<II', d, o + 4)
            b = o + 12
            if cid == b'SIZE':
                sizes.append(struct.unpack_from('<III', d, b))
            elif cid == b'XYZI':
                n = struct.unpack_from('<I', d, b)[0]
                models.append([tuple(d[b + 4 + i * 4: b + 8 + i * 4]) for i in range(n)])
            elif cid == b'RGBA':
                pal = [tuple(d[b + i * 4: b + i * 4 + 3]) for i in range(256)]
            elif cid == b'nTRN':
                nid = struct.unpack_from('<i', d, b)[0]; p = b + 4
                _, p = read_dict(d, p)
                child, _res, _lay, nfr = struct.unpack_from('<iiii', d, p); p += 16
                frames = []
                for _ in range(nfr):
                    fd, p = read_dict(d, p)
                    frames.append(fd)
                nodes[nid] = ('TRN', child, frames)
            elif cid == b'nGRP':
                nid = struct.unpack_from('<i', d, b)[0]; p = b + 4
                _, p = read_dict(d, p)
                nch = struct.unpack_from('<i', d, p)[0]; p += 4
                kids = list(struct.unpack_from('<' + 'i' * nch, d, p)) if nch else []
                nodes[nid] = ('GRP', kids, None)
            elif cid == b'nSHP':
                nid = struct.unpack_from('<i', d, b)[0]; p = b + 4
                _, p = read_dict(d, p)
                nmo = struct.unpack_from('<i', d, p)[0]; p += 4
                mods = []
                for _ in range(nmo):
                    mi = struct.unpack_from('<i', d, p)[0]; p += 4
                    md, p = read_dict(d, p)
                    md['_mi'] = mi
                    mods.append(md)
                nodes[nid] = ('SHP', None, mods)
            if ksz:
                walk(b + csz, b + csz + ksz)
            o = b + csz + ksz

    walk(8, len(d))
    return sizes, models, pal, nodes


def at_frame(frames, f):
    """The latest keyframe at or before f. Sparse keyframes HOLD the previous pose."""
    best = None
    for fr in frames:
        ff = int(fr.get('_f', 0))
        if ff <= f and (best is None or ff >= int(best.get('_f', 0))):
            best = fr
    return best if best is not None else (frames[0] if frames else {})


def n_frames(nodes):
    hi = 0
    for kind, _c, fr in nodes.values():
        if fr:
            for x in fr:
                hi = max(hi, int(x.get('_f', 0)))
    return hi + 1


def rot_matrix(r):
    """MagicaVoxel's packed _r byte -> a 3x3 integer matrix (rows are output axes).

    bits 0-1: which column row 0's one non-zero sits in; bits 2-3: row 1's; row 2 takes the column left
    over; bits 4, 5, 6: that row's sign is NEGATIVE. A single negative sign is a MIRROR (determinant -1),
    which is how an authored right-hand limb is made from the left-hand one.
    """
    r = int(r)
    i0, i1 = r & 3, (r >> 2) & 3
    i2 = 3 - i0 - i1
    if i0 == i1 or not 0 <= i2 <= 2:   # malformed: treat as identity
        return ((1, 0, 0), (0, 1, 0), (0, 0, 1))
    m = [[0, 0, 0], [0, 0, 0], [0, 0, 0]]
    m[0][i0] = -1 if r & 16 else 1
    m[1][i1] = -1 if r & 32 else 1
    m[2][i2] = -1 if r & 64 else 1
    return tuple(tuple(row) for row in m)


def mat_mul(a, b):
    return tuple(tuple(sum(a[i][k] * b[k][j] for k in range(3)) for j in range(3)) for i in range(3))


def mat_vec(a, v):
    return tuple(a[i][0] * v[0] + a[i][1] * v[1] + a[i][2] * v[2] for i in range(3))


IDENT = ((1, 0, 0), (0, 1, 0), (0, 0, 1))


def compose(sizes, models, nodes, f, skip=(), only=None):
    """-> [(x, y, z, colour_index)] in world space for animation frame f.

    ROTATIONS ARE APPLIED (2026-09-28). They used to be ignored with a warning -- harmless while every baked
    creature was translation-only, and wrong the moment one was not: the alligator's RIGHT legs are its left
    legs MIRRORED through _r, and baked without it they stood on the right side facing the wrong way ("the
    right side legs are not loading in correctly ... the legs are backwards"). Transforms compose down the
    graph (R = R_parent * R_node, t = R_parent * t_node + t_parent) and a model's voxel is taken about the
    model's PIVOT voxel, v - floor(size / 2), MagicaVoxel's own rule -- for R = identity exactly the old one.
    """
    out = []
    warned = []

    def rec(nid, R, t, inside):
        if nid in skip:
            return
        inside = inside or (only is not None and nid in only)
        kind, child, frames = nodes[nid]
        if kind == 'TRN':
            fr = at_frame(frames, f)
            Rn = rot_matrix(fr['_r']) if fr.get('_r') not in (None, '') else IDENT
            tn = (0, 0, 0)
            tt = fr.get('_t')
            if tt:
                tn = tuple(int(v) for v in tt.split())
            dt = mat_vec(R, tn)
            rec(child, mat_mul(R, Rn), (t[0] + dt[0], t[1] + dt[1], t[2] + dt[2]), inside)
        elif kind == 'GRP':
            for k in child:
                rec(k, R, t, inside)
        else:
            if only is not None and not inside:
                return
            md = at_frame(frames, f)
            mi = int(md.get('_mi', 0))
            if mi >= len(models):
                return
            sx, sy, sz = sizes[mi]
            for (vx, vy, vz, ci) in models[mi]:
                if ci < 1:
                    continue
                # MAGICAVOXEL'S PIVOT IS THE INTEGER VOXEL floor(size / 2), not the true middle: with a
                # mirror in R the two differ by one voxel on an even axis, and the float middle left the
                # alligator's right front leg floating a voxel off its shoulder.
                local = (vx - sx // 2, vy - sy // 2, vz - sz // 2)
                w = mat_vec(R, local)
                out.append((w[0] + t[0], w[1] + t[1], w[2] + t[2], ci))

    rec(0, IDENT, (0, 0, 0), False)
    return out, warned


def write_vox(path, sx, sy, sz, vox, pal):
    def chunk(cid, content, children=b''):
        return cid + struct.pack('<II', len(content), len(children)) + content + children
    size = chunk(b'SIZE', struct.pack('<III', sx, sy, sz))
    body = b''.join(struct.pack('<BBBB', x, y, z, ci) for (x, y, z, ci) in vox)
    xyzi = chunk(b'XYZI', struct.pack('<I', len(vox)) + body)
    rgba = b''
    for i in range(256):
        c = pal[i] if pal and i < len(pal) else (0, 0, 0)
        rgba += struct.pack('<BBBB', c[0], c[1], c[2], 255)
    open(path, 'wb').write(b'VOX ' + struct.pack('<I', 150)
                           + chunk(b'MAIN', b'', size + xyzi + chunk(b'RGBA', rgba)))


def main():
    # ── THE FRAME MANIFEST ── written beside the frames so the RUNTIME knows how many exist. Without it the
    # loader prefetched a blind 20 per species and ate 82 wasted 404 round-trips every boot (58 frames really
    # exist across the seven). It is emitted HERE, by the tool that writes the frames, so the two cannot drift.
    manifest = {}
    # NAMES ON THE COMMAND LINE BAKE ONLY THOSE, and leave desert_frames.json alone -- a partial run
    # writing a partial manifest would drop every species it skipped. `python tools/bake_desert_life.py
    # penguin` is how the arctic's one creature was baked without re-writing anybody else's frames.
    only = set(sys.argv[1:])
    print('%-14s %7s %8s %10s %s' % ('creature', 'frames', 'voxels', 'grid', 'note'))
    for name in NAMES + EXTRA:
        if only and name not in only:
            continue
        src = os.path.join(LIFE, SOURCE.get(name, name) + '.vox')
        if not os.path.exists(src):
            print('%-14s MISSING' % name); continue
        sizes, models, pal, nodes = parse(src)
        nf = n_frames(nodes)
        win = FRAME_CAP.get(name, nf)
        f0, nf = (win[0], min(win[1], max(0, nf - win[0]))) if isinstance(win, tuple) else (0, min(win, nf))
        comp, warn = [], []
        mir = MIRROR_LIMBS.get(name)
        for f in range(f0, f0 + nf):
            if mir:
                drop = tuple(mir['drop']) + tuple(mir['src'])
                body, w = compose(sizes, models, nodes, f, skip=drop)
                left, _ = compose(sizes, models, nodes, f, skip=mir['drop'], only=mir['src'])
                g = f0 + (f - f0 + mir['phase']) % nf
                other, _ = compose(sizes, models, nodes, g, skip=mir['drop'], only=mir['src'])
                # the body's midline: its x extent, so the pair is symmetric about the spine
                lo = min(p[0] for p in body); hi = max(p[0] for p in body)
                v = body + left + [(lo + hi - x, y, z, ci) for (x, y, z, ci) in other]
            else:
                v, w = compose(sizes, models, nodes, f)
            comp.append(v); warn += w
        if name in FRAME_CROP_X:
            # Relative to the scene's own left edge over ALL frames, so every frame is cut on the same line.
            left = min(p[0] for fr in comp for p in fr)
            lo, hi = FRAME_CROP_X[name]
            comp = [[p for p in fr if lo <= p[0] - left <= hi] for fr in comp]
        # ONE grid for every frame, sized to the union — a per-frame bbox would make the creature
        # jump around its own origin as the animation played.
        allv = [p for fr in comp for p in fr]
        if not allv:
            print('%-14s no voxels' % name); continue
        mnx = min(p[0] for p in allv); mny = min(p[1] for p in allv); mnz = min(p[2] for p in allv)
        mxx = max(p[0] for p in allv); mxy = max(p[1] for p in allv); mxz = max(p[2] for p in allv)
        sx, sy, sz = mxx - mnx + 1, mxy - mny + 1, mxz - mnz + 1
        outdir = os.path.join(LIFE, name)
        os.makedirs(outdir, exist_ok=True)
        for old in os.listdir(outdir):                 # a shorter animation must not leave stale frames behind
            if old.endswith('.vox') and old[:-4].isdigit():
                os.remove(os.path.join(outdir, old))
        counts = []
        for f, v in enumerate(comp):
            vv = sorted({(x - mnx, y - mny, z - mnz): ci for (x, y, z, ci) in v}.items())
            flat = [(k[0], k[1], k[2], ci) for k, ci in vv]
            counts.append(len(flat))
            write_vox(os.path.join(outdir, '%02d.vox' % f), sx, sy, sz, flat, pal)
        note = ('right limbs mirrored from the left' if mir else '')
        print('%-14s %7d %8s %10s %s' % (name, nf, '%d-%d' % (min(counts), max(counts)),
                                         '%dx%dx%d' % (sx, sy, sz), note))
        if name not in EXTRA:
            manifest[name] = nf                        # EXTRA species are not desert-band life, so they stay out of desert_frames.json — that file is read by the desert loader to size ITS bands
    if only:
        print('partial bake -- desert_frames.json left as it was')
        return
    json.dump(manifest, open(os.path.join(LIFE, 'desert_frames.json'), 'w'))
    print('wrote desert_frames.json:', manifest)


if __name__ == '__main__':
    main()
