"""compound_assets.py -- the Sketchfab scans and models of fps.bat's "compound" map, voxelised at 10 cm WITH THEIR
TEXTURES' colours (user 2026-11-14: "generate a high quality first person shooter map. high quality assets. try to find
high quality assets on the internet and voxelize them").

    py -3 tools/compound_assets.py [names...] [--preview]   -> source/levels/compound/cache/<name>.npz (+ _preview.png)

Each asset: source/levels/compound/<name>/<name>.glb (CC-BY 4.0, credits in game/assets/level/CREDITS.txt). ASSETS below
says how big it is in the game (scale), and what of it to keep: `keep` a box in the glb's own metres after the scale
(x, y up, z) -- a scan's patch of ground and the clutter round the thing are cut off; `floor_cut` metres above its lowest
point to drop (the scan's ground sheet). The kept voxels: (N,3) int16 x,y,z from the model's own corner, y up; (N,3)
uint8 sRGB from its base-colour texture times its factor (voxelize_vehicle.samples). Surface only -- fps_map7 fills them.
"""
import os
import sys

import numpy as np
from PIL import Image

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from voxelize_vehicle import Glb, samples  # noqa: E402

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
SRC = os.path.join(ROOT, 'source', 'levels', 'compound')
CACHE = os.path.join(SRC, 'cache')
V = 0.1

# name: scale (glb units -> m), keep box ((x0,x1),(y0,y1),(z0,z1)) in metres relative to the model's lowest corner after
# the scale (None: all), floor_cut (m over its bottom to drop: the scan's ground sheet)
ASSETS = {
    'ruin':      dict(scale=1.0),
    'bunker':    dict(scale=1.0),
    'shed':      dict(scale=1.0),
    'fence1':    dict(scale=1.0),
    'fence2':    dict(scale=1.0),
    'cwall':     dict(scale=1.0),
    'brick':     dict(scale=1.0),
    'container': dict(scale=1.0),
    'sandbag':   dict(scale=1.0),
    'car':       dict(scale=1.0),
    'truck':     dict(scale=1.0),
    'rock':      dict(scale=1.0),
    'stones':    dict(scale=1.0),
    'lumber':    dict(scale=1.0),
    'wshed':     dict(scale=0.01),
}


def voxelize(name, cfg):
    glb = Glb(os.path.join(SRC, name, name + '.glb'))
    tris = [(t * cfg['scale'], mi, uv) for t, mi, uv in glb.triangles()]
    allp = np.concatenate([t.reshape(-1, 3) for t, _, _ in tris])
    lo = allp.min(0)
    idx, col = samples(glb, tris, {}, lo)
    # one colour a voxel: the mean of its samples
    key = (idx[:, 0].astype(np.int64) << 42) | (idx[:, 1].astype(np.int64) << 21) | idx[:, 2].astype(np.int64)
    order = np.argsort(key)
    key, idx, col = key[order], idx[order], col[order]
    first = np.r_[True, key[1:] != key[:-1]]
    gid = np.cumsum(first) - 1
    n = int(gid[-1]) + 1
    acc = np.zeros((n, 3))
    np.add.at(acc, gid, col)
    cnt = np.bincount(gid, minlength=n)[:, None]
    vox = idx[first].astype(np.int32)
    rgb = np.clip(acc / cnt, 0, 255).astype(np.uint8)
    return vox, rgb


def preview(name, vox, rgb):
    """front (looking down -z) and top views side by side, the nearest voxel's colour"""
    mx = vox.max(0) + 1
    out = []
    for ax_u, ax_v, ax_d, flip in ((0, 1, 2, True), (0, 2, 1, False)):
        img = np.full((mx[ax_v], mx[ax_u], 3), 30, np.uint8)
        depth = np.full((mx[ax_v], mx[ax_u]), -1, np.int64)
        d = vox[:, ax_d] if not flip else -vox[:, ax_d]
        o = np.argsort(d)   # far first, near last wins
        u, v = vox[o, ax_u], vox[o, ax_v]
        img[v, u] = rgb[o]
        if flip:
            img = img[::-1]
        out.append(img)
    h = max(i.shape[0] for i in out)
    canvas = np.full((h, sum(i.shape[1] for i in out) + 10, 3), 30, np.uint8)
    x = 0
    for i in out:
        canvas[:i.shape[0], x:x + i.shape[1]] = i
        x += i.shape[1] + 10
    im = Image.fromarray(canvas)
    s = 900.0 / max(im.size)
    if s < 1:
        im = im.resize((int(im.size[0] * s), int(im.size[1] * s)), Image.NEAREST)
    im.save(os.path.join(CACHE, name + '_preview.png'))


if __name__ == '__main__':
    os.makedirs(CACHE, exist_ok=True)
    names = [a for a in sys.argv[1:] if not a.startswith('--')] or list(ASSETS)
    for nm in names:
        vox, rgb = voxelize(nm, ASSETS[nm])
        np.savez_compressed(os.path.join(CACHE, nm + '.npz'), vox=vox.astype(np.int16), rgb=rgb)
        dims = vox.max(0) + 1
        print('%-10s %8d voxels, %d x %d x %d (%.1f x %.1f x %.1f m)' % (nm, len(vox), *dims, *(dims * V)))
        if '--preview' in sys.argv:
            preview(nm, vox, rgb)
