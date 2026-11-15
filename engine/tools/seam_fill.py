"""THE BARE LINES THROUGH THE WOOD, FILLED (user 2026-11-14, the Smokies 50 km: "the smokies has these bare lines that run
through it ... fill that in with trees across the smokies").

Long, thin, straight strips with (almost) no crowns where the wood on both sides is full: the lidar windows' 1 km tiles'
seams (rectangles of empty rows 50-75 m wide -- the crown finder dropped the trees along each tile's edge) and the cleared
corridors. Found on the trees as they were BEFORE the roads took theirs (bake/<prefix><km>.vbtrees.before-roads), so a
road is never a "gap"; lakes and rivers (cover class 5) are never filled either. Each gap cell (25 m) gets the local
wood's own count of crowns, copied from a wooded cell beside it (their heights and reach, moved over, jittered).

    py -3 tools/seam_fill.py --place smokies --km 50 [--dry]

Writes bake/<prefix><km>.vbtrees (the old one kept as .vbtrees.before-seams; a second run starts from that) and
recordings-free: a map of what it filled beside the log (bake/<prefix><km>.seams.png).
"""
import argparse, os, shutil, struct

import numpy as np
from scipy import ndimage

from places import P as _P   # (the places table)
import places

C = 25.0          # the grid, m
WIN = 9           # the wood round a cell: 9 x 9 cells (225 m)
GAP = 0.25        # a cell with under this share of the wood round it is bare
MIN_WOOD = 3.0    # ...when the wood round it averages at least this many crowns a cell
MIN_LEN = 10      # a strip at least this many cells long (250 m)
MAX_WIDE = 4.0    # ...and no wider on average than this many cells (100 m)


def read_trees(p):
    with open(p, 'rb') as f:
        assert f.read(8) == b'VBTREE1\0', p
        n = struct.unpack('<i', f.read(4))[0]
        return np.fromfile(f, np.float32, count=4 * n).reshape(n, 4)


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument('--place', required=True)
    ap.add_argument('--km', type=int, required=True)
    ap.add_argument('--dry', action='store_true')
    a = ap.parse_args()
    P = places.PLACES[a.place] if hasattr(places, 'PLACES') else _P
    bake = os.path.join(P['dir'], 'bake', '%s%d' % (P['prefix'], a.km))
    W = a.km * 1000
    src = bake + '.vbtrees.before-seams'
    if not os.path.exists(src):
        shutil.copyfile(bake + '.vbtrees', src)
    final = read_trees(src)
    before = read_trees(bake + '.vbtrees.before-roads') if os.path.exists(bake + '.vbtrees.before-roads') else final
    G = int(W / C)

    def grid(t):
        i = np.clip((t[:, 0] / C).astype(int), 0, G - 1)
        j = np.clip((t[:, 1] / C).astype(int), 0, G - 1)
        return np.bincount(j * G + i, minlength=G * G).reshape(G, G).astype(np.float32), i, j

    Hb, _, _ = grid(before)
    Hf, fi, fj = grid(final)
    loc = ndimage.uniform_filter(Hb, size=WIN)
    gap = (Hb <= GAP * loc) & (loc >= MIN_WOOD)
    # water (cover class 5): a cell more than a fifth lake or river is never filled
    cov = np.memmap(bake + '.vbcov', np.uint8, 'r', 210, (2, W, W))
    step = 5
    wet = np.zeros((G, G), np.float32)
    k = int(C / step)
    for j in range(G):
        rows = cov[0][int(j * C):int((j + 1) * C):step, ::step] >> 4
        wet[j] = (rows == 5).reshape(rows.shape[0], G, k).mean(axis=(0, 2))
    gap &= wet < 0.2
    gap &= ~(Hb > Hf + 0.5)   # (a road took trees here: not ours to put back)
    # A CORRIDOR, NOT A FIELD'S EDGE: a gap cell is kept when, along one of 8 headings, the gap runs on (6 of the 10 cells
    # within 5 either way) and ACROSS it the wood stands on BOTH sides (3 and 4 cells out each way at least half the wood
    # round them) -- a field or a town's edge has its wood on one side only
    wood = Hb >= 0.5 * loc
    def shift(m, dj, di):
        o = np.zeros_like(m)
        sj0, sj1 = max(0, dj), G + min(0, dj)
        si0, si1 = max(0, di), G + min(0, di)
        o[sj0 - dj:sj1 - dj, si0 - di:si1 - di] = m[sj0:sj1, si0:si1]
        return o   # o[j, i] = m[j + dj, i + di]
    corr = np.zeros_like(gap)
    for (dj, di) in ((0, 1), (1, 0), (1, 1), (1, -1)):
        along = sum(shift(gap, s * dj, s * di).astype(np.int8) for s in (-5, -4, -3, -2, -1, 1, 2, 3, 4, 5))
        pj, pi = di, -dj   # across
        side_a = shift(wood, 3 * pj, 3 * pi) | shift(wood, 4 * pj, 4 * pi)
        side_b = shift(wood, -3 * pj, -3 * pi) | shift(wood, -4 * pj, -4 * pi)
        corr |= gap & (along >= 6) & side_a & side_b
    lab, n = ndimage.label(corr, structure=np.ones((3, 3)))
    sizes = ndimage.sum(corr, lab, index=np.arange(1, n + 1))
    keep = np.isin(lab, np.nonzero(sizes >= MIN_LEN)[0] + 1)
    strips = int((sizes >= MIN_LEN).sum())
    cells = np.argwhere(keep)
    print('seam_fill: %d strips, %d cells of 25 m (%.1f km2) bare in a full wood' % (strips, len(cells), len(cells) * C * C / 1e6))
    # the donors: each wooded (non-gap) cell's trees, by cell
    order = np.argsort(fj * G + fi, kind='stable')
    key = (fj * G + fi)[order]
    starts = np.searchsorted(key, np.arange(G * G))
    ends = np.searchsorted(key, np.arange(G * G), side='right')
    rng = np.random.default_rng(1114)
    out = []
    for (j, i) in cells:
        want = int(round(loc[j, i]))
        if want <= 0:
            continue
        got = 0
        for _ in range(12):   # a wooded cell within the window, not a gap
            dj, di = rng.integers(-(WIN // 2), WIN // 2 + 1, 2)
            sj, si = j + dj, i + di
            if not (0 <= sj < G and 0 <= si < G) or keep[sj, si] or gap[sj, si]:
                continue
            c = sj * G + si
            if ends[c] - starts[c] < max(1, want // 2):
                continue
            t = final[order[starts[c]:ends[c]]].copy()
            t = t[:want]
            t[:, 0] += (i - si) * C + rng.uniform(-1.5, 1.5, len(t))
            t[:, 1] += (j - sj) * C + rng.uniform(-1.5, 1.5, len(t))
            out.append(t)
            got = len(t)
            break
    add = np.concatenate(out) if out else np.zeros((0, 4), np.float32)
    print('seam_fill: %d crowns added (%d before)' % (len(add), len(final)))
    try:
        from PIL import Image
        im = np.zeros((G, G, 3), np.uint8)
        im[..., 1] = np.clip(Hb * 6, 0, 200).astype(np.uint8)
        im[keep] = (255, 40, 40)
        Image.fromarray(im).resize((1000, 1000), Image.NEAREST).save(bake + '.seams.png')
    except Exception as e:
        print('seam_fill: no map (%s)' % e)
    if a.dry:
        return
    allt = np.concatenate([final, add.astype(np.float32)])
    with open(bake + '.vbtrees.part', 'wb') as f:
        f.write(b'VBTREE1\0' + struct.pack('<i', len(allt)) + allt.astype(np.float32).tobytes())
    os.replace(bake + '.vbtrees.part', bake + '.vbtrees')
    print('seam_fill: -> %s.vbtrees (%d crowns; the old kept as .vbtrees.before-seams)' % (bake, len(allt)))


if __name__ == '__main__':
    main()
