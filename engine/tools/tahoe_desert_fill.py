"""THE DESERT WHERE ORGAN PIPE'S SURVEY WAS NEVER FLOWN (user 2026-10-26: "go ahead and do this" -- the 70 km map's far
east, ~89 km2 with no lidar under it, so no plant): every 100 m cell of a GAP km (desert_coverage.py: more than half
east of the crest, under MIN_KM plants) that holds no tree or shrub and is mostly land (no water, beach or rock) takes
the trees and shrubs of a DONOR 100 m cell -- a random one from the well-flown desert within DONOR_KM of it (its km
over MIN_KM, the cell itself between the desert's 25th and 90th percentile of plants) -- turned a random quarter turn and
mirrored or not, so no pattern repeats. A copy landing on water, beach or rock is dropped. The species are the engine's
(desertAt), as for every desert plant. In place: the tag's .vbtrees and .vbshrubs rewritten.

    py -3 tools/tahoe_desert_fill.py --tag e [--km 70] [--write]
"""
import struct, sys
import numpy as np

KM = int(sys.argv[sys.argv.index('--km') + 1]) if '--km' in sys.argv else 70
TAG = sys.argv[sys.argv.index('--tag') + 1]
BAKE = 'C:/voxelbit/source/places/tahoe100/bake/tahoe%d%s' % (KM, TAG)
W = KM * 1000
C = 100
MIN_KM = 300
DONOR_KM = 8
write = '--write' in sys.argv


def recs(p):
    b = open(p, 'rb').read()
    n = struct.unpack('<i', b[8:12])[0]
    return b[:8], np.frombuffer(b[12:12 + 16 * n], np.float32).reshape(n, 4).copy(), b[12 + 16 * n:]


def main():
    rng = np.random.default_rng(70)
    line = np.load(BAKE + '.crest.npy')
    nk, nc = KM, W // C
    lay = {ext: recs(BAKE + ext) for ext in ('.vbtrees', '.vbshrubs')}
    cnt_k = np.zeros((nk, nk)); cnt_c = np.zeros((nc, nc))
    for _, a, _ in lay.values():
        cnt_k += np.histogram2d(a[:, 1], a[:, 0], bins=[nk, nk], range=[[0, W], [0, W]])[0]
        cnt_c += np.histogram2d(a[:, 1], a[:, 0], bins=[nc, nc], range=[[0, W], [0, W]])[0]
    # east of the crest, per 100 m cell (its middle) and per km
    cols = np.arange(nc) * C + C // 2
    east_c = cols[None, :] > line[cols][:, None]
    kcols = np.arange(nk) * 1000
    east_k = np.clip((kcols[None, :] + 1000 - line[kcols + 500][:, None]) / 1000.0, 0, 1) > 0.5
    gap_k = east_k & (cnt_k < MIN_KM)
    # the cover per cell: share of water (5), rock (3, 4), beach (9) -- sampled on a 10 m lattice
    cov = np.memmap(BAKE + '.vbcov', np.uint8, 'r', 210, (2, W, W))
    gap_cells = np.argwhere(np.repeat(np.repeat(gap_k, 10, 0), 10, 1) & east_c & (cnt_c == 0))
    print('gap km: %d; empty 100 m cells in them east of the crest: %d' % (int(gap_k.sum()), len(gap_cells)), flush=True)
    good = np.zeros(len(gap_cells), bool)
    for q, (j, i) in enumerate(gap_cells):
        s = np.asarray(cov[0, j * C + 5:(j + 1) * C:10, i * C + 5:(i + 1) * C:10]) >> 4
        good[q] = np.isin(s, (3, 4, 5, 9)).mean() < 0.5
    gap_cells = gap_cells[good]
    # the donors: well-flown desert cells
    ok_k = np.repeat(np.repeat(east_k & (cnt_k >= MIN_KM), 10, 0), 10, 1) & east_c
    vals = cnt_c[ok_k]
    lo, hi = np.percentile(vals, [25, 90])
    donors = np.argwhere(ok_k & (cnt_c >= lo) & (cnt_c <= hi))
    print('fill %d land cells (%.0f km2) from %d donor cells (%d..%d plants a cell)' % (
        len(gap_cells), len(gap_cells) * C * C / 1e6, len(donors), lo, hi), flush=True)
    # each record's cell, for the donors' records
    by = {}
    for ext, (_, a, _) in lay.items():
        cj = (a[:, 1] // C).astype(np.int64); ci = (a[:, 0] // C).astype(np.int64)
        key = cj * nc + ci
        o = np.argsort(key, kind='stable')
        ks = key[o]
        by[ext] = (a, o, ks)
    add = {ext: [] for ext in lay}
    for j, i in gap_cells:
        near = donors[(np.abs(donors[:, 0] - j) <= DONOR_KM * 10) & (np.abs(donors[:, 1] - i) <= DONOR_KM * 10)]
        if not len(near):
            continue
        dj, di = near[rng.integers(len(near))]
        turn, flip = int(rng.integers(4)), bool(rng.integers(2))
        for ext, (a, o, ks) in by.items():
            k = dj * nc + di
            s = o[np.searchsorted(ks, k):np.searchsorted(ks, k, 'right')]
            if not len(s):
                continue
            r = a[s].copy()
            u = r[:, 0] - di * C - C / 2; v = r[:, 1] - dj * C - C / 2
            if flip:
                u = -u
            for _ in range(turn):
                u, v = -v, u
            r[:, 0] = i * C + C / 2 + u; r[:, 1] = j * C + C / 2 + v
            add[ext].append(r)
    for ext in lay:
        hdr, a, tail = lay[ext]
        new = np.concatenate(add[ext]) if add[ext] else np.zeros((0, 4), np.float32)
        new[:, 0] = np.clip(new[:, 0], 0, W - 1); new[:, 1] = np.clip(new[:, 1], 0, W - 1)
        o = np.argsort(new[:, 1].astype(np.int64) * W + new[:, 0].astype(np.int64))
        new = new[o]
        cls = np.asarray(cov[0][new[:, 1].astype(np.int64), new[:, 0].astype(np.int64)]) >> 4
        new = new[~np.isin(cls, (3, 4, 5, 9))]
        print('%s: %d copied in (to %d)' % (ext, len(new), len(a) + len(new)), flush=True)
        if write:
            out = np.concatenate([a, new.astype(np.float32)])
            with open(BAKE + ext + '.part', 'wb') as f:
                f.write(hdr + struct.pack('<i', len(out))), f.write(out.tobytes()), f.write(tail)
            import os
            os.replace(BAKE + ext + '.part', BAKE + ext)
    print('written' if write else 'dry run (--write to write)')


if __name__ == '__main__':
    main()
