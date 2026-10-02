"""bake_parrots.py -- the tropics' four parrots from one rigged, animated macaw,
voxelised at 10 cm and recoloured per species.

(user 2026-10-02: "find the highest quality parrot models on sketchfab and
replace the current models with those. keep the old models in code ... for the
parrot models, just recolor them to the proper parrot model. red macaw, green
macaw, blue macaw, and the cockatoo which needs extra editing for the yellow
head feather.")

SOURCE (C:/voxelbit/source/animals, CC-BY -- see CREDITS in game/assets/life):
  macaw.glb  "Scarlet Macaw" by Mateus Schwaab (Fly01, Iddle, Iddle01)

The bird's sets are what ai/birds.h plays for a perched bird (songgen's):
  rotate/00..10  PERCHED: 00..05 a smooth quarter turn on the spot (from facing
                 -y toward +x), 06..10 holding -- each new cycle the instance
                 adds the next quarter. The macaw's idle plays through all 11.
                 The perch grip (the claws) sits at the centre of the box
                 across, `drop` metres above its bottom (the tail hangs below).
  flight/00..08  IN THE AIR: 00..06 the wing beat, 07 the glide (wings
                 nearest level), 08 the flare (wings highest). Facing -y.
  bird.json      {"drop": m, ...}

  python tools/bake_parrots.py [scarlet_macaw blue_macaw green_macaw cockatoo]
"""
import colorsys
import json
import math
import os
import sys

import numpy as np
from scipy.spatial import cKDTree

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import bake_animals as ba  # noqa: E402

V = ba.V
LIFE = ba.LIFE
SRC = 'macaw'
SPEC = 'macaw.spec.json'

# nose-to-tail length in the game, metres: twice the real bird, as the grown
# macaws are (songgen S 2.0). The cockatoo too (songgen grew it at 1.7): at
# 0.85 m it was 28 voxels, its eyes and bill one black block.
# Wikipedia: scarlet ~84 cm, blue-and-yellow 81-91, great green 85-90,
# sulphur-crested cockatoo 44-55.
SPECIES = {
    'scarlet_macaw': 1.68,
    'blue_macaw': 1.72,
    'green_macaw': 1.75,
    'cockatoo': 1.00,
}

EYE = (14, 12, 12)
CREST = (246, 214, 58)


# -- WHAT EACH TRIANGLE IS, from the scarlet's texture -------------------------
def classes(rgb):
    """red / yellow / green / blue / pale (bare face, upper bill) / dark (lower
    bill) / grey (feet) per triangle, from its texture colour."""
    out = []
    for r, g, b in rgb / 255.0:
        h, s, v = colorsys.rgb_to_hsv(r, g, b)
        h *= 360.0
        if s < 0.25:
            out.append('pale' if v > 0.6 else 'dark' if v < 0.25 else 'grey')
        elif h < 20 or h > 330:
            out.append('red')
        elif h < 70:
            out.append('yellow')
        elif h < 160:
            out.append('green')
        else:
            out.append('blue')
    return np.array(out)


def recolour(name, cls, cen, nrm, rgb):
    """Each species' colours on the scarlet's pattern. `cen`/`nrm` are each
    triangle's centre and normal in the rest pose (model units: z up, the head
    toward -y, the head at y < -180, the tail at y > 130)."""
    out = rgb.astype(np.float64).copy()
    head = cen[:, 1] < -180
    tail = cen[:, 1] > 130
    down = nrm[:, 2] < -0.15                    # facing the ground
    front = nrm[:, 1] < -0.55                    # facing ahead (chest, face)
    under = down | (front & (cen[:, 2] < 150) & ~head)   # belly, chest, under the wings and tail
    for i, c in enumerate(cls):
        if name == 'scarlet_macaw':
            continue   # the model IS a scarlet macaw
        if name == 'blue_macaw':
            # BLUE-AND-YELLOW: aqua blue above, rich yellow below, a lime
            # forehead, the black chin band, the white face, a black bill
            if c in ('red', 'yellow', 'green'):
                if head[i] and front[i] and nrm[i, 2] > 0.0:
                    out[i] = (126, 182, 62)                    # the lime forehead
                elif head[i] and down[i] and cen[i, 1] < -225:
                    out[i] = (30, 30, 34)                      # the black chin band, under the bill
                elif under[i] and not head[i]:
                    out[i] = (246, 188, 34)                    # yellow beneath
                else:
                    out[i] = (34, 142, 210)                    # aqua blue above
            elif c == 'blue':
                out[i] = (28, 96, 176)                          # the flight feathers, deeper
            elif c in ('pale', 'dark') and cen[i, 1] < -245:
                out[i] = (36, 34, 36)                           # the black bill
            elif c == 'pale':
                out[i] = (240, 238, 232)                        # the white face
        elif name == 'green_macaw':
            # GREAT GREEN: green, a red forehead, the rump and upper tail pale
            # blue, the tail brownish-red tipped pale blue, blue flight feathers
            if c in ('red', 'yellow', 'green'):
                if head[i] and front[i] and nrm[i, 2] > 0.0:
                    out[i] = (196, 44, 40)                     # the red forehead
                elif tail[i] and cen[i, 1] > 230:
                    out[i] = (150, 196, 222)                   # the pale blue tips
                elif tail[i]:
                    out[i] = (168, 70, 50)                     # brownish-red
                elif under[i]:
                    out[i] = (110, 160, 50)                    # a yellower green beneath
                else:
                    out[i] = (84, 150, 44)
            elif c == 'blue' and (cen[i, 1] > 60 and abs(cen[i, 0]) < 40):
                out[i] = (130, 186, 220)                        # the pale blue rump
        elif name == 'cockatoo':
            # SULPHUR-CRESTED: white, the underwing and under-tail tinged
            # yellow, a black bill, grey feet, a whitish eye-ring (the crest is
            # added as voxels -- see crest())
            if c == 'grey':
                out[i] = (92, 92, 98)
            elif c == 'dark' or (c == 'pale' and cen[i, 1] < -245):
                out[i] = (78, 78, 86)                           # the bill, dark grey -- black ran into the eyes
            elif under[i] and not head[i]:
                out[i] = (240, 230, 168)                        # tinged yellow
            else:
                out[i] = (244, 244, 240)
    return out


def lab(rgb):
    """sRGB 0..255 -> CIE L*a*b* (D65): nearest colours as the eye judges them.
    In plain RGB the scarlet's navy flight feathers snapped to the user's dark
    grey; in Lab they go to its teal."""
    c = np.asarray(rgb, np.float64) / 255.0
    c = np.where(c <= 0.04045, c / 12.92, ((c + 0.055) / 1.055) ** 2.4)
    M = np.array([[0.4124, 0.3576, 0.1805], [0.2126, 0.7152, 0.0722], [0.0193, 0.1192, 0.9505]])
    xyz = c @ M.T / np.array([0.95047, 1.0, 1.08883])
    f = np.where(xyz > 0.008856, np.cbrt(xyz), 7.787 * xyz + 16.0 / 116.0)
    return np.stack([116.0 * f[..., 1] - 16.0, 500.0 * (f[..., 0] - f[..., 1]), 200.0 * (f[..., 1] - f[..., 2])], -1)


def tri_normals(P, F):
    a, b, c = P[F[:, 0]], P[F[:, 1]], P[F[:, 2]]
    n = np.cross(b - a, c - a)
    return n / np.maximum(np.linalg.norm(n, axis=1, keepdims=True), 1e-9)


def yaw(P, th):
    """Turn about z by th, from facing -y toward +x."""
    c, s = math.cos(th), math.sin(th)
    x = P[..., 0] * c - P[..., 1] * s
    y = P[..., 0] * s + P[..., 1] * c
    return np.stack([x, y, P[..., 2]], -1)


def voxelise(P, F, Frgb, dims, legCov=0.04, legZ=0.0):
    cov = ba.coverage(P, F, dims)
    keep = cov >= 0.12
    # thin parts -- the legs, the wing edges -- a lower bar near the ground,
    # as the fox's legs (see bake_animals "legCoverage")
    zl = int(round(legZ / V))
    if zl > 0:
        keep[:, :, :zl] |= cov[:, :, :zl] >= legCov
    cen = P[F].mean(1)
    tree = cKDTree(cen)
    vox = {}
    for x, y, z in zip(*np.nonzero(keep)):
        q = np.array([(x + 0.5) * V, (y + 0.5) * V, (z + 0.5) * V])
        _, idx = tree.query(q, k=4)
        vox[(int(x), int(y), int(z))] = Frgb[idx].mean(0)
    return vox


def mark_on_side(vox, pt, side, taken):
    """The nearest solid voxel to `pt` whose neighbour on `side` (+1/-1 in x of
    the turned bird -- here passed as a direction) is empty: on the surface."""
    if not vox:
        return None
    keys = np.array(list(vox.keys()), np.float64)
    cen = (keys + 0.5) * V
    dd = ((cen - pt) ** 2).sum(1)
    pick = None
    for j in np.argsort(dd)[:40]:
        kk = tuple(int(v) for v in keys[j])
        if kk in taken:
            continue
        if pick is None:
            pick = kk
        nb = (kk[0] + side[0], kk[1] + side[1], kk[2])
        if nb not in vox:
            pick = kk
            break
    return pick


def bake(name, length=None, base=None, snap=None, only=('rotate', 'flight')):
    """`length` (m), `base` (the output folder) and `snap` (colours the palette
    is limited to -- the user's own parrot's, see tools/import_parrots.py)
    override the defaults; `only` the sets written."""
    length = length or SPECIES[name]
    d = ba.export_frames(SRC, SPEC)
    F = d['tris']
    idle, fly = d['clip_idle'], d['clip_fly']
    claws, head, feet = d['mark_claws'], d['mark_head'], d['mark_feet']
    wings, tips = d['mark_wings'], d['mark_tips']
    # -- SIZE: beak to tail tip, in the first flight frame (body level) -------
    L = fly[0][np.unique(F), 1].max() - fly[0][np.unique(F), 1].min()
    k = length / L
    # -- COLOURS, per triangle, before any voxel ------------------------------
    rest = idle[0]
    cls = classes(d['tri_rgb'].astype(np.float64))
    Frgb = recolour(name, cls, rest[F].mean(1), tri_normals(rest, F), d['tri_rgb'])
    # the head's width (for the eyes), in model units
    hw = rest[head, 0].max() - rest[head, 0].min()
    print('%-13s length %.2f m (x%.5f), %d tris, head %.0f units wide' % (name, length, k, len(F), hw))

    marks_all = []   # every voxel colour for the palette
    out = {}         # set -> [vox dict]
    # -- PERCHED: the grip at the origin, turned, scaled ----------------------
    perch = []
    for f in range(11):
        P = idle[f % len(idle)].copy()
        # THE WINGS FOLDED IN: the artist's idle holds them out from the body
        # (the elbow 60 units off a shoulder 15 off the midline) -- seen from
        # in front, two red columns beside the bird. Each wing vertex is drawn
        # in to the body's side, keeping a quarter of the spread, so they lie
        # along the flanks with the tips over the tail, as a perched parrot's.
        w0 = 26.0
        ax_ = np.abs(P[wings, 0])
        P[wings, 0] = np.sign(P[wings, 0]) * np.where(ax_ > w0, w0 + (ax_ - w0) * 0.25, ax_)
        grip = np.array([P[claws, 0].mean(), P[claws, 1].mean(), np.percentile(P[claws, 2], 5)])
        u = min(1.0, f / 5.0)
        th = (math.pi / 2) * (u * u * (3 - 2 * u))
        perch.append((yaw(P - grip, th) * k, th, P, grip))
    allP = np.concatenate([q[0] for q in perch], 0)
    half = np.max(np.abs(allP[:, :2]), 0).max() + 0.12
    nxy = int(math.ceil(2 * half / V)) | 1
    zmin, zmax = allP[:, 2].min(), allP[:, 2].max()
    nz0 = int(math.ceil(-zmin / V)) + 1          # voxels below the grip
    drop = nz0 * V
    dims = (nxy, nxy, nz0 + int(math.ceil(zmax / V)) + 2)
    off = np.array([nxy * V * 0.5, nxy * V * 0.5, drop])
    sets = {'rotate': [], 'flight': []}
    for Pt, th, P, grip in perch:
        Q = Pt + off
        vox = voxelise(Q, F, Frgb, dims, legZ=drop + 0.15)
        sets['rotate'].append((vox, th, P, grip, None))
    # -- FLIGHT: 7 beats, the glide, the flare --------------------------------
    n = len(fly)
    # the wingtips' height over the shoulders: level is the glide, highest the flare
    # (the shoulders stand ~130 units over the feet bones in every frame)
    tipz = np.array([fly[f][tips, 2].mean() - fly[f][feet, 2].mean() - 130.0 for f in range(n)])
    beat = [int(round(i * n / 7.0)) % n for i in range(7)]
    glide = int(np.argmin(np.abs(tipz)))
    flare = int(np.argmax(tipz))
    print('              tip heights', ' '.join('%.0f' % t for t in tipz))
    picks = beat + [glide, flare]
    body = np.nonzero(np.abs(rest[:, 0]) < 0.15 * np.abs(rest[:, 0]).max())[0]
    flyP = [(fly[f] - np.array([fly[f][body, 0].mean(), fly[f][body, 1].mean(), 0.0])) * k for f in picks]
    allF = np.concatenate(flyP, 0)
    fz0 = allF[:, 2].min()
    fh = np.max(np.abs(allF[:, :2]), 0) + 0.12
    fdims = (int(math.ceil(2 * fh[0] / V)) | 1, int(math.ceil(2 * fh[1] / V)) | 1,
             int(math.ceil((allF[:, 2].max() - fz0) / V)) + 2)
    foff = np.array([fdims[0] * V * 0.5, fdims[1] * V * 0.5, -fz0 + V * 0.5])
    for j, P in enumerate(flyP):
        vox = voxelise(P + foff, F, Frgb, fdims)
        f = picks[j]
        grip = np.array([fly[f][body, 0].mean(), fly[f][body, 1].mean(), 0.0])
        sets['flight'].append((vox, 0.0, fly[f], grip, None))
    print('              perched %s drop %.1f m, flight %s; beat %s glide %d flare %d' %
          (dims, drop, fdims, beat, glide, flare))

    # -- EYES (black, one voxel each side) and THE COCKATOO'S CREST ----------
    def model_to_grid(Pm, grip, th, o):
        return yaw(Pm - grip, th) * k + o
    marks = {}
    eyes = {}
    for sname, frames in sets.items():
        for fi, (vox, th, P, grip, foffx) in enumerate(frames):
            o = off if sname == 'rotate' else foff
            hc = P[head].mean(0)
            right = np.array([math.cos(th), math.sin(th)])   # the bird's +x, turned
            # ONLY A HEAD TWO VOXELS ACROSS HOLDS TWO EYES: on the cockatoo's,
            # one voxel wide, both landed in it and the whole head read black.
            # The two picks must differ across the head (along the bird's x).
            taken = set()
            picks_ = []
            for sx in (-1, 1):
                ep = hc + np.array([sx * 0.42 * hw, -0.25 * hw, 0.15 * hw])
                g = model_to_grid(ep[None], grip, th, o)[0]
                side = (int(round(sx * right[0])), int(round(sx * right[1])))
                kk = mark_on_side(vox, g, side, taken)
                if kk is not None:
                    taken.add(kk)
                    picks_.append(kk)
            across = lambda kk: kk[0] * round(right[0]) + kk[1] * round(right[1])
            if len(picks_) == 2 and across(picks_[0]) != across(picks_[1]):
                eyes[(sname, fi)] = picks_
            if name == 'cockatoo':
                # THE YELLOW CREST: from the crown up and back, its tip curling
                # forward -- a line of voxels in the bird's own frame, laid on
                # top of the head whatever the frame's pose and turn
                # (two voxels of it at 10 cm: real crests are ~12 cm on a 50 cm
                # bird; three voxels dwarfed the head)
                top = P[head][np.argmax(P[head, 2])]
                bk = 1.0 / k   # model units per metre
                # (it starts INSIDE the crown, so it grows out of the head)
                pts = [top + np.array([0.0, 0.0, -0.03 * bk]),
                       top + np.array([0.0, 0.02 * bk, 0.04 * bk]),
                       top + np.array([0.0, 0.07 * bk, 0.11 * bk]),
                       top + np.array([0.0, 0.05 * bk, 0.17 * bk])]
                prev = None
                for p in pts:
                    g = model_to_grid(p[None], grip, th, o)[0]
                    if prev is not None:
                        for t in np.linspace(0, 1, 6):
                            q = prev + (g - prev) * t
                            kk = tuple(int(math.floor(c / V)) for c in q)
                            if all(0 <= kk[a] < (dims if sname == 'rotate' else fdims)[a] for a in range(3)):
                                marks.setdefault((sname, fi), {})[kk] = CREST
                    prev = g
    # EYES IN EVERY FRAME OR IN NONE: eyes that come and go with the pose
    # flicker (the cockatoo's head held two in 1 frame of 20)
    nfr = sum(len(f) for f in sets.values())
    if len(eyes) == nfr:
        for key, pk in eyes.items():
            for kk in pk:
                marks.setdefault(key, {})[kk] = EYE
    print('              eyes: %s' % ('every frame' if len(eyes) == nfr else 'none (%d of %d frames had room)' % (len(eyes), nfr)))
    # -- ONE PALETTE ----------------------------------------------------------
    allrgb = [c for frames in sets.values() for (vox, *_rest) in frames for c in vox.values()]
    # SNAPPED to the given colours (each voxel takes the nearest), or 24 of its own
    pal = np.array(sorted(set(tuple(c) for c in snap)), np.float64) if snap else ba.kmeans(np.array(allrgb), 24)
    ptree = cKDTree(lab(pal) if snap else pal)
    near = (lambda c: int(ptree.query(lab(c))[1])) if snap else (lambda c: int(ptree.query(c)[1]))
    mcols = [EYE] + ([CREST] if name == 'cockatoo' else [])
    pal = np.concatenate([pal, np.array(mcols, np.float64)], 0)
    base = base or '%s/%s' % (LIFE, name)
    for sname, frames in sets.items():
        if sname not in only:
            continue
        sdir = '%s/%s' % (base, sname)
        if os.path.isdir(sdir):
            for fn in os.listdir(sdir):
                if fn.endswith('.vox'):
                    os.remove(os.path.join(sdir, fn))
        for fi, (vox, *_rest) in enumerate(frames):
            q = {kk: near(c) + 1 for kk, c in vox.items()}
            for kk, col in marks.get((sname, fi), {}).items():
                q[kk] = len(pal) - len(mcols) + mcols.index(col) + 1
            ba.write_vox('%s/%02d.vox' % (sdir, fi), dims if sname == 'rotate' else fdims, q, pal)
    if 'rotate' in only:
        json.dump({'drop': round(float(drop), 3), 'length': length, 'source': 'macaw.glb (Mateus Schwaab, CC-BY)'},
                  open('%s/bird.json' % base, 'w'), indent=1)
    print('              wrote %s: rotate %d (%d vox), flight %d (%d vox)' % (
        base, len(sets['rotate']), int(np.mean([len(v[0]) for v in sets['rotate']])),
        len(sets['flight']), int(np.mean([len(v[0]) for v in sets['flight']]))))


def main():
    names = [a for a in sys.argv[1:] if not a.startswith('--')] or list(SPECIES)
    for n in names:
        bake(n)


if __name__ == '__main__':
    main()
