"""bake_parrots_wm.py -- the tropics' four parrots from WildMesh 3D's two rigged,
animated macaws (the purchased "100 MODELS" pack), voxelised at 10 cm.

(user 2026-10-04: "can you replace the parrots with these parrots" -- "put it on
the \\ rotation" -- "then let me know which model number it is")

SOURCES (C:/voxelbit/source/animals/wildmesh100/WildMesh3D/Stylized Animals):
  Parrot_Stylized   a SCARLET MACAW, 13 actions (Idle, Fly, Hover, Land, ...)
  Parrot2_Stylized  a BLUE-AND-YELLOW MACAW, 3 actions (Idle, IdleClean, Land)
  -- one Bip01 skeleton, the same bone lengths, so the blue bird FLIES on the
  scarlet's Fly: spec "pose_from", every bone copying the scarlet's WORLD
  pose (its rest stands upright where the scarlet's is level -- the Fly copied
  as keys, "actions_from", hung its tail straight down in the air).

  scarlet_macaw  Parrot, its own colours
  blue_macaw     Parrot2, its own colours (perched upright, the tail hanging)
  green_macaw    Parrot, recoloured (great green)
  cockatoo       Parrot, recoloured (sulphur-crested); its crest is the model's
                 own head feathers (the BN_Fur bones), painted yellow
  -- the same length for all (the scans' rule, "the same model all the other
  parrots use, then just change the color").

Writes life/<name>/wildmesh/{rotate/00..10, flight/00..08, bird.json} -- the
sets ai/birds.h plays (see tools/bake_parrots.py for what each frame is).

  py tools/bake_parrots_wm.py [scarlet_macaw blue_macaw green_macaw cockatoo]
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
LIFE = ba.LIFE
W = 'wildmesh100/WildMesh3D/Stylized Animals/'
SCARLET = (W + 'Parrot_Stylized/SK_Parrot_Stylized.fbx', 'parrot_wm.spec.json')
BLUE = (W + 'Parrot2_Stylized/SK_Parrot2_Stylized.fbx', 'parrot2_wm.spec.json')
TOUCAN = (W + 'Tukan_Stylized/SK_Tukan_Stylized.fbx', 'toucan_wm.spec.json')
SPECIES = {
    'scarlet_macaw': SCARLET,
    'blue_macaw': BLUE,
    'green_macaw': SCARLET,
    'cockatoo': SCARLET,
    # THE KEEL-BILLED TOUCAN (user 2026-10-04: "also do the toucan. make sure to
    # add the \ keybind to switch"): WildMesh's stylised "Tukan" -- perched on
    # its IdleLook (its "Idle" is a wing-flap), flying its FlyLoop; its own
    # colours (black, the yellow bib, the rainbow keel bill)
    'toucan': TOUCAN,
}
# each species' scale: (the model whose first flight frame is measured, its
# beak-to-tail in metres). The toucan at the grown one's 2x: ~50 cm in life.
SCALE = {'toucan': (TOUCAN, 1.50)}   # (1.0 stood 6 voxels; the user's toucan.vox is 10)
# PERCHED WINGS FOLDED IN (bake_parrots' rule): the toucan's IdleLook holds its
# wings fanned out level -- each wing vertex past `w0` m from the midline keeps
# only `keep` of the rest of its reach
FOLD = {'toucan': (0.07, 0.20)}
# beak to tail tip of the SCARLET in the air, metres -- 2x the real bird, as
# every parrot look before it. The blue bird takes the scarlet's scale: the two
# skeletons are the same to the millimetre (bone length ratio 1.0000).
LENGTH = 1.68
EYE = bp.EYE
CREST = bp.CREST
# the idle's stretch the perched frames are sampled from (Blender frames):
# six poses there and back, so frame 10 is frame 00 again and the cycle closes
IDLE_RANGE = (1.0, 100.0)


def frames(src):
    return ba.export_frames(*src)


def tri_has(F, idx):
    m = np.zeros(F.max() + 1, bool)
    m[idx] = True
    return m[F].any(1)


def recolour(name, d, rest):
    """Each species' colours on the scarlet (or the blue's own)."""
    F = d['tris']
    rgb = d['tri_rgb'].astype(np.float64)
    # THE TEXTURE'S BACKGROUND: the blue bird's seam triangles land on its flat
    # grey (99,99,99) -- grey spots on the head and the tail. Each takes the
    # colour of the nearest triangle that is not it.
    cen0 = rest[F].mean(1)
    bg = (np.ptp(rgb, 1) <= 3) & (np.abs(rgb.mean(1) - 99.0) <= 6)
    if bg.any() and (~bg).any():
        t = bp.cKDTree(cen0[~bg])
        rgb[bg] = rgb[~bg][t.query(cen0[bg])[1]]
    if name in ('scarlet_macaw', 'blue_macaw'):
        return rgb
    if name == 'toucan':
        # THE STYLISED TEXTURE IS MUTED: its yellow bib and rainbow bill came
        # out khaki at 10 cm. Saturation up, the light colours brighter; the
        # black plumage (dark, grey) left as it is.
        import colorsys
        out = rgb.copy()
        for i, (r, g, b) in enumerate(rgb / 255.0):
            h, s_, v = colorsys.rgb_to_hsv(r, g, b)
            if v < 0.25 or s_ < 0.12:
                continue
            out[i] = np.array(colorsys.hsv_to_rgb(h, min(1.0, s_ * 2.2), min(1.0, v * 1.35))) * 255.0
        return out
    cls = bp.classes(rgb)
    cen = rest[F].mean(1)
    nrm = bp.tri_normals(rest, F)
    head = tri_has(F, d['mark_head']) | tri_has(F, d['mark_jaw'])
    tail = tri_has(F, d['mark_tail'])
    crest = tri_has(F, d['mark_crest']) & ~tri_has(F, d['mark_jaw'])
    feet = tri_has(F, d['mark_claws']) | tri_has(F, d['mark_feet'])
    hy0 = rest[d['mark_head'], 1].min()                       # the bill's tip
    hy1 = rest[d['mark_head'], 1].max()
    ty1 = rest[d['mark_tail'], 1].max()
    ty0 = rest[d['mark_tail'], 1].min()
    bill = head & (cls != 'red') & (cen[:, 1] < hy0 + 0.40 * (hy1 - hy0)) & ~crest
    down = nrm[:, 2] < -0.15
    out = rgb.copy()
    for i, c in enumerate(cls):
        if feet[i] and not head[i]:
            out[i] = (92, 92, 98)
            continue
        if name == 'green_macaw':
            # GREAT GREEN: green, a red forehead, the rump pale blue, the tail
            # brownish-red tipped pale blue, the flight feathers blue
            if bill[i]:
                out[i] = (40, 38, 40) if c == 'dark' or cen[i, 2] < rest[d['mark_jaw'], 2].mean() else (196, 190, 176)
            elif c in ('red', 'yellow', 'green'):
                if head[i] and (crest[i] or (nrm[i, 1] < -0.3 and nrm[i, 2] > 0.0)):
                    out[i] = (196, 44, 40)                     # the red forehead
                elif tail[i] and cen[i, 1] > ty0 + 0.7 * (ty1 - ty0):
                    out[i] = (150, 196, 222)                   # the pale blue tips
                elif tail[i]:
                    out[i] = (168, 70, 50)                     # brownish-red
                elif down[i] and not head[i]:
                    out[i] = (116, 166, 52)                    # a yellower green beneath
                else:
                    out[i] = (84, 150, 44)
            elif c == 'blue' and tail[i]:
                out[i] = (130, 186, 220)                        # the pale blue rump
        elif name == 'cockatoo':
            # SULPHUR-CRESTED: white, the underwing and under-tail tinged
            # yellow, the CREST yellow, a dark grey bill
            if crest[i]:
                out[i] = CREST
            elif bill[i]:
                out[i] = (78, 78, 86)
            elif down[i] and not head[i]:
                out[i] = (244, 238, 196)
            else:
                out[i] = (244, 244, 240)
    return out


def voxelise(P, F, Frgb, dims, thin):
    """bake_parrots' coverage voxels, and two things a thin feathered bird needs:
    THIN PARTS KEPT -- every voxel a tail or wing triangle passes through (the
    scarlet's flat tail fell under the coverage bar and broke into dots) -- and
    EACH VOXEL COLOURED FROM THE SIDE IT SHOWS: of the triangles nearest it, the
    one facing out through its open faces (averaging the four nearest mixed a
    wing's blue top with its yellow underside into olive)."""
    cov = ba.coverage(P, F, dims)
    keep = cov >= 0.12
    T = P[F]
    for t in T[thin]:
        e = max(np.linalg.norm(t[1] - t[0]), np.linalg.norm(t[2] - t[0]), np.linalg.norm(t[2] - t[1]))
        m = max(1, int(math.ceil(e / (0.4 * V))))
        for i in range(m + 1):
            for j in range(m + 1 - i):
                q = t[0] + (t[1] - t[0]) * (i / m) + (t[2] - t[0]) * (j / m)
                g = np.floor(q / V).astype(int)
                if all(0 <= g[x] < dims[x] for x in range(3)):
                    keep[g[0], g[1], g[2]] = True
    cen = T.mean(1)
    nrm = bp.tri_normals(P, F)
    tree = bp.cKDTree(cen)
    vox = {}
    dirs = [(1, 0, 0), (-1, 0, 0), (0, 1, 0), (0, -1, 0), (0, 0, 1), (0, 0, -1)]
    for x, y, z in zip(*np.nonzero(keep)):
        q = np.array([(x + 0.5) * V, (y + 0.5) * V, (z + 0.5) * V])
        dd, idx = tree.query(q, k=8)
        o = np.zeros(3)
        for dv in dirs:
            nx, ny, nz = x + dv[0], y + dv[1], z + dv[2]
            if not (0 <= nx < dims[0] and 0 <= ny < dims[1] and 0 <= nz < dims[2]) or not keep[nx, ny, nz]:
                o += dv
        near = dd <= dd[0] + 0.6 * V
        if np.linalg.norm(o) > 0:
            sc = nrm[idx] @ (o / np.linalg.norm(o))
            sc[~near] = -9.0
            vox[(int(x), int(y), int(z))] = Frgb[idx[int(np.argmax(sc))]]
        else:
            vox[(int(x), int(y), int(z))] = Frgb[idx[near]].mean(0)
    return vox


def bake(name):
    d = frames(SPECIES[name])
    refSrc, length = SCALE.get(name, (SCARLET, LENGTH))
    ref = frames(refSrc)
    F = d['tris']
    U = np.unique(F)
    idle, fly = d['clip_idle'], d['clip_fly']
    # -- SCALE: the scarlet's beak-to-tail in its first flight frame ---------
    rf = ref['clip_fly'][0][np.unique(ref['tris'])]
    k = length / (rf[:, 1].max() - rf[:, 1].min())
    Frgb = recolour(name, d, idle[0])
    thin = tri_has(F, d['mark_tail']) | tri_has(F, d['mark_wings'])
    print('%-13s x%.3f, %d tris' % (name, k, len(F)))

    # -- PERCHED: six idle poses there and back, the quarter turn over 00..05 --
    n = len(idle)
    picks = [int(round(i * (n - 1) / 5.0)) for i in range(6)]
    seq = picks + picks[-2::-1]                     # 0..5 then 4..0 -> 11
    claws = d['mark_claws']
    perch = []
    for f, fi in enumerate(seq):
        P = idle[fi].copy()
        if name in FOLD:
            w0, keep = FOLD[name]
            wv = d['mark_wings']
            ax_ = np.abs(P[wv, 0] - P[U, 0].mean())
            P[wv, 0] = P[U, 0].mean() + np.sign(P[wv, 0] - P[U, 0].mean()) * np.where(ax_ > w0, w0 + (ax_ - w0) * keep, ax_)
        grip = np.array([P[claws, 0].mean(), P[claws, 1].mean(), np.percentile(P[claws, 2], 5)])
        u = min(1.0, f / 5.0)
        th = (math.pi / 2) * (u * u * (3 - 2 * u))
        perch.append((bp.yaw(P - grip, th) * k, th, P, grip))
    allP = np.concatenate([q[0][U] for q in perch], 0)
    half = np.max(np.abs(allP[:, :2]), 0).max() + 0.12
    nxy = int(math.ceil(2 * half / V)) | 1
    zmin, zmax = allP[:, 2].min(), allP[:, 2].max()
    nz0 = int(math.ceil(-zmin / V)) + 1
    drop = nz0 * V
    dims = (nxy, nxy, nz0 + int(math.ceil(zmax / V)) + 2)
    off = np.array([nxy * V * 0.5, nxy * V * 0.5, drop])
    sets = {'rotate': [], 'flight': []}
    for Pt, th, P, grip in perch:
        sets['rotate'].append((voxelise(Pt + off, F, Frgb, dims, thin), th, P, grip))

    # -- FLIGHT: 7 beats, the glide, the flare --------------------------------
    nf = len(fly)
    wings = d['mark_wings']
    ax0 = np.abs(fly[0][wings, 0])
    tips = wings[ax0 >= np.percentile(ax0, 85)]     # the outermost wing vertices
    flyL = [fly[f].copy() for f in range(nf)]
    body = lambda P: np.array([P[d['mark_head'], 2].mean(), P[d['mark_tail'], 2].mean()]).mean()
    tipz = np.array([P[tips, 2].mean() - body(P) for P in flyL])
    beat = [int(round(i * nf / 7.0)) % nf for i in range(7)]
    glide = int(np.argmin(np.abs(tipz)))
    flare = int(np.argmax(tipz))
    fpicks = beat + [glide, flare]
    mid = np.abs(idle[0][:, 0]) < 0.15 * np.abs(idle[0][U, 0]).max()
    cent = lambda P: np.array([P[mid, 0].mean(), P[mid, 1].mean(), 0.0])
    flyP = [(flyL[f] - cent(flyL[f])) * k for f in fpicks]
    allF = np.concatenate([P[U] for P in flyP], 0)
    fz0 = allF[:, 2].min()
    fh = np.max(np.abs(allF[:, :2]), 0) + 0.12
    fdims = (int(math.ceil(2 * fh[0] / V)) | 1, int(math.ceil(2 * fh[1] / V)) | 1,
             int(math.ceil((allF[:, 2].max() - fz0) / V)) + 2)
    foff = np.array([fdims[0] * V * 0.5, fdims[1] * V * 0.5, -fz0 + V * 0.5])
    for j, P in enumerate(flyP):
        f = fpicks[j]
        sets['flight'].append((voxelise(P + foff, F, Frgb, fdims, thin), 0.0, flyL[f], cent(flyL[f])))
    print('              perched %s drop %.1f m, flight %s; beat %s glide %d flare %d' %
          (dims, drop, fdims, beat, glide, flare))

    # -- EYES: the eye bones where the model has them, else off the head ------
    head = d['mark_head']
    hw = idle[0][head, 0].max() - idle[0][head, 0].min()
    marks, eyes = {}, {}
    for sname, frs in sets.items():
        o = off if sname == 'rotate' else foff
        for fi, (vox, th, P, grip) in enumerate(frs):
            right = np.array([math.cos(th), math.sin(th)])
            taken, picks_ = set(), []
            for sx, em in ((-1, 'mark_eyeR'), (1, 'mark_eyeL')):
                if len(d[em]):
                    ep = P[d[em]].mean(0)
                    ep = ep + np.array([sx * 0.02, 0.0, 0.0])        # just outside the face
                else:
                    hc = P[head].mean(0)
                    ep = hc + np.array([sx * 0.42 * hw, -0.25 * hw, 0.15 * hw])
                g = bp.yaw(ep[None] - grip, th)[0] * k + o
                side = (int(round(sx * right[0])), int(round(sx * right[1])))
                kk = bp.mark_on_side(vox, g, side, taken)
                if kk is not None:
                    taken.add(kk)
                    picks_.append(kk)
            across = lambda kk: kk[0] * round(right[0]) + kk[1] * round(right[1])
            if len(picks_) == 2 and across(picks_[0]) != across(picks_[1]):
                eyes[(sname, fi)] = picks_
    # EYES IN EVERY FRAME OF A SET OR IN NONE OF IT (eyes that come and go
    # flicker -- see bake_parrots); perched and flying are judged apart
    for sname, frs in sets.items():
        have = [fi for fi in range(len(frs)) if (sname, fi) in eyes]
        if len(have) == len(frs):
            for fi in have:
                for kk in eyes[(sname, fi)]:
                    marks.setdefault((sname, fi), {})[kk] = EYE
        print('              eyes %-6s %s' % (sname, 'every frame' if len(have) == len(frs) else
                                               'none (%d of %d had room)' % (len(have), len(frs))))
    # THE COCKATOO'S CREST: its own head feathers are under a voxel, so the
    # line bake_parrots draws -- up and back from the crown, the tip forward
    if name == 'cockatoo':
        for sname, frs in sets.items():
            o = off if sname == 'rotate' else foff
            dm = dims if sname == 'rotate' else fdims
            for fi, (vox, th, P, grip) in enumerate(frs):
                top = P[head][np.argmax(P[head, 2])]
                bk = 1.0 / k
                pts = [top + np.array([0.0, 0.0, -0.03 * bk]), top + np.array([0.0, 0.02 * bk, 0.04 * bk]),
                       top + np.array([0.0, 0.07 * bk, 0.11 * bk]), top + np.array([0.0, 0.05 * bk, 0.17 * bk])]
                prev = None
                for pt in pts:
                    g = bp.yaw(pt[None] - grip, th)[0] * k + o
                    if prev is not None:
                        for t in np.linspace(0, 1, 6):
                            kk = tuple(int(math.floor(c / V)) for c in prev + (g - prev) * t)
                            if all(0 <= kk[x] < dm[x] for x in range(3)):
                                marks.setdefault((sname, fi), {})[kk] = CREST
                    prev = g

    # -- ONE PALETTE, the sets written ---------------------------------------
    allrgb = [c for frs in sets.values() for (vox, *_r) in frs for c in vox.values()]
    pal = ba.kmeans(np.array(allrgb), 24)
    from scipy.spatial import cKDTree
    ptree = cKDTree(pal)
    mcols = [EYE, CREST]
    pal = np.concatenate([pal, np.array(mcols, np.float64)], 0)
    base = '%s/%s/wildmesh' % (LIFE, name)
    for sname, frs in sets.items():
        sdir = '%s/%s' % (base, sname)
        if os.path.isdir(sdir):
            for fn in os.listdir(sdir):
                if fn.endswith('.vox'):
                    os.remove(os.path.join(sdir, fn))
        for fi, (vox, *_r) in enumerate(frs):
            q = {kk: int(ptree.query(c)[1]) + 1 for kk, c in vox.items()}
            for kk, col in marks.get((sname, fi), {}).items():
                q[kk] = len(pal) - len(mcols) + mcols.index(col) + 1
            ba.write_vox('%s/%02d.vox' % (sdir, fi), dims if sname == 'rotate' else fdims, q, pal)
    json.dump({'drop': round(float(drop), 3), 'length': length,
               'source': '%s (WildMesh 3D, purchased)' % SPECIES[name][0].split('/')[-1]},
              open('%s/bird.json' % base, 'w'), indent=1)
    print('              wrote %s: rotate %d (%d vox), flight %d (%d vox)' % (
        base, len(sets['rotate']), int(np.mean([len(v[0]) for v in sets['rotate']])),
        len(sets['flight']), int(np.mean([len(v[0]) for v in sets['flight']]))))


def main():
    for n in [a for a in sys.argv[1:] if not a.startswith('--')] or list(SPECIES):
        bake(n)


if __name__ == '__main__':
    main()
