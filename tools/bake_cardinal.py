"""bake_cardinal.py -- the northern cardinal from a rigged, animated yellow
cardinal, recoloured red and voxelised at 10 cm in the songbirds' layout.

(user 2026-10-10: "can you take the yellow cardinal and recolor it red?" ...
"then put the cardinal on the field. make it perch, fly, land, take off, etc."
... "look to v1.6 for bird mechanics")

SOURCE (C:/voxelbit/source/animals/cardinal, CC-BY -- see CREDITS in game/assets/life):
  cardinal.fbx      "Cardenal Amarillo / Yellow cardinal on a wrench" by creativedploy
                    (the zip's "Cardenal amarillo with palirou.fbx"; its branch,
                    "Cube", is left out)
  cardinal_red.png  its texture recoloured (tools/cardinal_recolor.py: the body red,
                    the black crest red, the black bib the mask, the bill coral);
                    the artist's yellow one is in source/animals/cardinal_yellow_texture
                    -- NOT under cardinal/: Blender's FBX import searches the model's
                    subfolders by file name and wore the yellow one
  The two actions, measured off the rig (60 fps):
    Cardenal  21-237 perched, 237-296 take-off, 296-454 the wing beat (59 frames a beat)
    Loica     1-73 flying in and landing (the flare ~44), 73-334 perched

The sets are what ai/birds.h plays (as bake_parrots.py writes them) -- the v1.6
perch / take-off / bounding cruise / landing flare cycle drives them:
  rotate/00..10  PERCHED: Loica's idle, 00..05 a smooth quarter turn on the spot
                 (from facing -y toward +x), 06..10 holding; the grip (the toes)
                 at the box centre across, `drop` metres above its bottom
  flight/00..08  IN THE AIR: 00..06 one wing beat of Cardenal's, 07 the glide (wings
                 nearest level), 08 the flare (Loica's landing, wings highest). Facing -y.
  bird.json      {"drop": m, ...}

  python tools/bake_cardinal.py            -> game/assets/life/cardinal/rig
The user's hand-made cardinal (life/cardinal/rotate, flight) is left where it is.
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
SRC = 'cardinal/cardinal.fbx'
SPEC = 'cardinal.spec.json'
OUT = '%s/cardinal/rig' % ba.LIFE
# beak to tail tip, metres: the user's hand-made songbirds are 6-7 voxels (about
# three times a real one); this cardinal's tail is half its length
LENGTH = 1.0


def voxelise(P, F, Frgb, dims):
    """bake_parrots' coverage voxels, AND every voxel the surface passes
    through, made solid: at 10 cm a songbird's body is a few voxels across and
    coverage alone left a stick of 28 -- the user's own cardinals are chunky"""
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
    idle, fly, land = d['clip_idle'], d['clip_fly'], d['clip_land']
    claws, head, tips, body = d['mark_claws'], d['mark_head'], d['mark_tips'], d['mark_body']
    used = np.unique(F)
    # -- SIZE: beak to tail tip, perched -------------------------------------
    L = idle[0][used, 1].max() - idle[0][used, 1].min()
    k = LENGTH / L
    Frgb = d['tri_rgb'].astype(np.float64)
    rest = idle[0]
    hw = rest[head, 0].max() - rest[head, 0].min()
    print('cardinal length %.2f m (x%.5f), %d tris, head %.3f units wide' % (LENGTH, k, len(F), hw))

    # -- PERCHED: the grip at the origin, turned, scaled ----------------------
    perch = []
    for f in range(11):
        P = idle[f % len(idle)].copy()
        grip = np.array([P[claws, 0].mean(), P[claws, 1].mean(), np.percentile(P[claws, 2], 5)])
        u = min(1.0, f / 5.0)
        th = (math.pi / 2) * (u * u * (3 - 2 * u))
        perch.append((bp.yaw(P - grip, th) * k, th, P, grip))
    allP = np.concatenate([q[0][used] for q in perch], 0)
    half = np.max(np.abs(allP[:, :2]), 0).max() + 0.12
    nxy = int(math.ceil(2 * half / V)) | 1
    zmin, zmax = allP[:, 2].min(), allP[:, 2].max()
    nz0 = int(math.ceil(-zmin / V)) + 1          # voxels below the grip
    drop = nz0 * V
    dims = (nxy, nxy, nz0 + int(math.ceil(zmax / V)) + 2)
    off = np.array([nxy * V * 0.5, nxy * V * 0.5, drop])
    sets = {'rotate': [], 'flight': []}
    for Pt, th, P, grip in perch:
        vox = voxelise(Pt + off, F, Frgb, dims)
        sets['rotate'].append((vox, th, P, grip))

    # -- FLIGHT: 7 beats, the glide, the flare --------------------------------
    # the wingtips' height over the shoulders: nearest level is the glide, and the
    # landing's highest is the flare
    def tipz(P):
        return P[tips, 2].mean() - P[body, 2].mean()
    n = len(fly)
    tz = np.array([tipz(P) for P in fly])
    lz = np.array([tipz(P) for P in land])
    beat = [int(round(i * n / 7.0)) % n for i in range(7)]
    glide = int(np.argmin(np.abs(tz)))
    flare = int(np.argmax(lz))
    print('  wingtips over the shoulders, beat:', ' '.join('%.2f' % t for t in tz))
    print('  ...landing:', ' '.join('%.2f' % t for t in lz))
    picks = [fly[f] for f in beat] + [fly[glide], land[flare]]
    # each pose CENTRED on its body (the artist's flight bobs and the landing
    # travels; the engine moves the bird)
    cen = [np.array([P[body, 0].mean(), P[body, 1].mean(), P[body, 2].mean()]) for P in picks]
    flyP = [(P - c) * k for P, c in zip(picks, cen)]
    allF = np.concatenate([P[used] for P in flyP], 0)
    fz0 = allF[:, 2].min()
    fh = np.max(np.abs(allF[:, :2]), 0) + 0.12
    fdims = (int(math.ceil(2 * fh[0] / V)) | 1, int(math.ceil(2 * fh[1] / V)) | 1,
             int(math.ceil((allF[:, 2].max() - fz0) / V)) + 2)
    foff = np.array([fdims[0] * V * 0.5, fdims[1] * V * 0.5, -fz0 + V * 0.5])
    for P, c, Pm in zip(flyP, cen, picks):
        vox = voxelise(P + foff, F, Frgb, fdims)
        sets['flight'].append((vox, 0.0, Pm, c))
    print('  perched %s drop %.1f m, flight %s; beat %s glide %d flare (landing) %d' %
          (dims, drop, fdims, beat, glide, flare))

    # -- EYES: black, one voxel each side, in every frame or in none -----------
    EYE = bp.EYE
    eyes = {}
    for sname, frames in sets.items():
        for fi, (vox, th, P, grip) in enumerate(frames):
            o = off if sname == 'rotate' else foff
            hc = P[head].mean(0)
            right = np.array([math.cos(th), math.sin(th)])
            taken, got = set(), []
            for sx in (-1, 1):
                ep = hc + np.array([sx * 0.42 * hw, -0.25 * hw, 0.15 * hw])
                g = bp.yaw(ep[None] - grip, th)[0] * k + o
                side = (int(round(sx * right[0])), int(round(sx * right[1])))
                kk = bp.mark_on_side(vox, g, side, taken)
                if kk is not None:
                    taken.add(kk)
                    got.append(kk)
            across = lambda kk: kk[0] * round(right[0]) + kk[1] * round(right[1])
            if len(got) == 2 and across(got[0]) != across(got[1]):
                eyes[(sname, fi)] = got
    nfr = sum(len(f) for f in sets.values())
    use_eyes = len(eyes) == nfr
    print('  eyes: %s' % ('every frame' if use_eyes else 'none (%d of %d frames had room)' % (len(eyes), nfr)))

    # -- ONE PALETTE: 24 of its own + the eye ----------------------------------
    allrgb = [c for frames in sets.values() for (vox, *_r) in frames for c in vox.values()]
    pal = ba.kmeans(np.array(allrgb), 24)
    from scipy.spatial import cKDTree
    ptree = cKDTree(pal)
    pal = np.concatenate([pal, np.array([EYE], np.float64)], 0)
    for sname, frames in sets.items():
        sdir = '%s/%s' % (OUT, sname)
        os.makedirs(sdir, exist_ok=True)
        for fn in os.listdir(sdir):
            if fn.endswith('.vox'):
                os.remove(os.path.join(sdir, fn))
        for fi, (vox, *_r) in enumerate(frames):
            q = {kk: int(ptree.query(c)[1]) + 1 for kk, c in vox.items()}
            if use_eyes:
                for kk in eyes[(sname, fi)]:
                    q[kk] = len(pal)
            ba.write_vox('%s/%02d.vox' % (sdir, fi), dims if sname == 'rotate' else fdims, q, pal)
    json.dump({'drop': round(float(drop), 3), 'length': LENGTH,
               'source': 'source/animals/cardinal/cardinal.fbx ("Cardenal Amarillo" by creativedploy, CC-BY), '
                         'recoloured red by tools/cardinal_recolor.py; baked by tools/bake_cardinal.py',
               'perched': 'Loica 80-330', 'flight': 'Cardenal 316-375 beat, glide %d, Loica landing flare' % glide},
              open('%s/bird.json' % OUT, 'w'), indent=1)
    print('  wrote %s: rotate %d (%d vox), flight %d (%d vox)' % (
        OUT, len(sets['rotate']), int(np.mean([len(v[0]) for v in sets['rotate']])),
        len(sets['flight']), int(np.mean([len(v[0]) for v in sets['flight']]))))


if __name__ == '__main__':
    main()
