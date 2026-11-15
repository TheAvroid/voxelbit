"""THE WOOD FILLED IN (user 2026-11-14, the Smokies 50 km: "I want you to fill in the smokies with much more trees. fill in
all the bare areas").

The lidar found far fewer crowns on the North Carolina side than the Tennessee side (two surveys: a 25 m forest cell
holds 3 trees in the south's median, 8 in the north's, and 16% of the south's hold none) -- green ground where the wood
is. Every 25 m cell LANDFIRE calls FOREST (EVT_PHYS Hardwood, Conifer, Conifer-Hardwood, Riparian) is brought up to the
north's median (--target), its new crowns copied from a full forest cell near it (their heights and reach; moved over and
jittered -- the species is the engine's, by where they stand). Never where the ground is mostly road or water, nor on
a cliff (steeper than --max-slope), nor on pasture, crops, towns or meadow (not forest in EVT).

    py -3 tools/forest_fill.py --place smokies --km 50 [--target 8] [--dry]

The old trees are kept as bake/<prefix><km>.vbtrees.before-forestfill (a second run starts from it); a map of what was
filled is written beside it (.forestfill.png).
"""
import argparse, csv, os, shutil, struct

import numpy as np
from scipy import ndimage

import places

C = 25.0
FOREST_PHYS = ('Hardwood', 'Conifer', 'Conifer-Hardwood', 'Riparian')
EVT_CSV = 'C:/voxelbit/source/landfire/LF2024_EVT.csv'


def read_trees(p):
    with open(p, 'rb') as f:
        assert f.read(8) == b'VBTREE1\0', p
        n = struct.unpack('<i', f.read(4))[0]
        return np.fromfile(f, np.float32, count=4 * n).reshape(n, 4)


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument('--place', required=True)
    ap.add_argument('--km', type=int, required=True)
    ap.add_argument('--target', type=int, default=8)
    ap.add_argument('--max-slope', type=float, default=1.2)
    ap.add_argument('--dry', action='store_true')
    a = ap.parse_args()
    P = places.P
    bake = os.path.join(P['dir'], 'bake', '%s%d' % (P['prefix'], a.km))
    W = a.km * 1000
    G = int(W / C)
    src = bake + '.vbtrees.before-forestfill'
    if not os.path.exists(src):
        shutil.copyfile(bake + '.vbtrees', src)
    trees = read_trees(src)
    gi = np.clip((trees[:, 0] / C).astype(int), 0, G - 1)
    gj = np.clip((trees[:, 1] / C).astype(int), 0, G - 1)
    H = np.bincount(gj * G + gi, minlength=G * G).reshape(G, G)

    # FOREST, by LANDFIRE (the .vbevt: 30 m, its corner in the map's CENTRED frame; rows along +z)
    h = open(bake + '.vbevt', 'rb').read(28)
    ew, eh = struct.unpack('<ii', h[8:16])
    ex0, ez0, ecell = struct.unpack('<3f', h[16:28])
    E = np.asarray(np.memmap(bake + '.vbevt', np.int16, 'r', 28, (eh, ew)))
    cx = (np.arange(G) + 0.5) * C
    col = np.clip(((cx - W / 2 - ex0) / ecell).astype(int), 0, ew - 1)
    row = np.clip(((cx - W / 2 - ez0) / ecell).astype(int), 0, eh - 1)
    ev = E[row[:, None], col[None, :]]
    phys = {int(r['VALUE']): r['EVT_PHYS'] for r in csv.DictReader(open(EVT_CSV, encoding='latin-1'))}
    codes = [c for c in np.unique(ev) if phys.get(int(c), '') in FOREST_PHYS]
    forest = np.isin(ev, codes)

    # NOT ON ROADS OR WATER (the cover: class 12 paved, 5 water -- read every 5 m)
    cov = np.memmap(bake + '.vbcov', np.uint8, 'r', 210, (2, W, W))
    step, k = 5, int(C / 5)
    wet = np.zeros((G, G), np.float32)
    paved = np.zeros((G, G), np.float32)
    for j in range(G):
        rows = cov[0][int(j * C):int((j + 1) * C):step, ::step] >> 4
        r3 = rows.reshape(rows.shape[0], G, k)
        wet[j] = (r3 == 5).mean(axis=(0, 2))
        paved[j] = (r3 == 12).mean(axis=(0, 2))
    # NOR ON A CLIFF (the DEM every 25 m: float32 metres after a 104-byte header)
    dem = np.memmap(bake + '.vbdem', np.float32, 'r', 104, (W, W))
    hs = np.asarray(dem[int(C / 2)::int(C), int(C / 2)::int(C)])[:G, :G].astype(np.float32)
    gy, gx = np.gradient(hs, C)
    slope = np.hypot(gx, gy)
    print("forest_fill: the DEM here %.0f..%.0f m, slope p50 %.2f p95 %.2f" % (hs.min(), hs.max(), np.median(slope), np.percentile(slope, 95)), flush=True)

    fill = forest & (wet < 0.2) & (paved < 0.1) & (slope <= a.max_slope) & (H < a.target)
    donor = forest & (H >= a.target)
    cells = np.argwhere(fill)
    want_total = int((a.target - H[fill]).sum())
    print('forest_fill: %.1f%% of the map forest; %d cells under %d crowns (%.1f km2), %d crowns to add'
          % (100 * forest.mean(), len(cells), a.target, len(cells) * C * C / 1e6, want_total), flush=True)

    order = np.argsort(gj * G + gi, kind='stable')
    key = (gj * G + gi)[order]
    starts = np.searchsorted(key, np.arange(G * G))
    ends = np.searchsorted(key, np.arange(G * G), side='right')
    # the nearest donor to each cell, by a distance transform (indices of the nearest True)
    _, (nj, ni) = ndimage.distance_transform_edt(~donor, return_indices=True)
    rng = np.random.default_rng(1114)
    out = []
    added = 0
    for (j, i) in cells:
        need = a.target - int(H[j, i])
        # a donor: the nearest full cell, or one a few cells round it (so a big gap is not one cell copied over and over)
        dj, di = int(nj[j, i]), int(ni[j, i])
        for _ in range(4):
            tj, ti = dj + int(rng.integers(-3, 4)), di + int(rng.integers(-3, 4))
            if 0 <= tj < G and 0 <= ti < G and donor[tj, ti]:
                dj, di = tj, ti
                break
        c = dj * G + di
        if ends[c] - starts[c] <= 0:
            continue
        t = trees[order[starts[c]:ends[c]]]
        pick = t[rng.integers(0, len(t), need)].copy()
        pick[:, 0] = (i + rng.uniform(0.05, 0.95, need)) * C
        pick[:, 1] = (j + rng.uniform(0.05, 0.95, need)) * C
        pick[:, 2] *= rng.uniform(0.85, 1.1, need).astype(np.float32)   # (a little taller or shorter than its source)
        out.append(pick)
        added += need
    add = np.concatenate(out) if out else np.zeros((0, 4), np.float32)
    print('forest_fill: %d crowns added to %d' % (len(add), len(trees)), flush=True)
    try:
        from PIL import Image
        im = np.zeros((G, G, 3), np.uint8)
        im[..., 1] = np.clip(H * 12, 0, 200).astype(np.uint8)
        im[fill] = (255, 60, 40)
        Image.fromarray(im).resize((1000, 1000), Image.NEAREST).save(bake + '.forestfill.png')
    except Exception as e:
        print('forest_fill: no map (%s)' % e)
    if a.dry:
        return
    allt = np.concatenate([trees, add.astype(np.float32)])
    with open(bake + '.vbtrees.part', 'wb') as f:
        f.write(b'VBTREE1\0' + struct.pack('<i', len(allt)) + allt.astype(np.float32).tobytes())
    os.replace(bake + '.vbtrees.part', bake + '.vbtrees')
    print('forest_fill: -> %s.vbtrees (%d crowns; the old kept as .vbtrees.before-forestfill)' % (bake, len(allt)), flush=True)


if __name__ == '__main__':
    main()
