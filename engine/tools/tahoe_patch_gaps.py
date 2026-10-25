"""TAHOE40'S EMPTY PATCHES FILLED BY THE 100 m, NOT THE KILOMETRE (user 2026-10-24: "theres lidar data missing at
-2513 -3007. investigate this and fix" -- world (13871, 13377), above Kingsbury Grade).

    python tools/tahoe_patch_gaps.py --km 60 --tag i

tahoe_finish.patch40 laid the re-baked windows' records (tahoe_redo_empty.PATCH40) only on tahoe40's EMPTY KILOMETRES
(fewer than 50 trees and shrubs on a km over half land). A km half flown kept its empty half: the Kingsbury Grade km had
5,032 records, all in its west half, and the 2,686 trees the window found round the reported spot never went in. Here
the same windows' trees and shrubs go into every 100 m cell of tahoe40's square that has NO tree or shrub in the block
now and is land (no water, beach or rock in most of it) -- written over the tag's own .vbtrees / .vbshrubs.
"""
import os, struct, sys, time
import numpy as np

TOOLS = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, TOOLS)
from places import P
import tahoe100_lidar as L
import tahoe_redo_empty as R

KM = int(sys.argv[sys.argv.index('--km') + 1]) if '--km' in sys.argv else 60
TAG = sys.argv[sys.argv.index('--tag') + 1]
BAKE = P['dir'] + '/bake/%s%d%s' % (P['prefix'], KM, TAG)
W = KM * 1000
C = 100   # the cell, m


def log(m):
    print('[%s] %s' % (time.strftime('%H:%M'), m), flush=True)


def recs(p):
    b = open(p, 'rb').read()
    k = struct.unpack('<i', b[8:12])[0]
    return np.frombuffer(b[12:12 + 16 * k], np.float32).reshape(k, 4).copy()


def main():
    lay = {'trees': recs(BAKE + '.vbtrees'), 'shrubs': recs(BAKE + '.vbshrubs')}
    n = W // C
    H = np.zeros((n, n), np.int64)
    for a in lay.values():
        np.add.at(H, (np.clip((a[:, 1] // C).astype(int), 0, n - 1), np.clip((a[:, 0] // C).astype(int), 0, n - 1)), 1)
    cov = np.memmap(BAKE + '.vbcov', np.uint8, 'r', 210, (2, W, W))
    land = np.zeros((n, n), np.float32)
    for j in range(n):   # the share of each cell that is land a plant may stand on (not water, beach, rock)
        c = (np.asarray(cov[0, j * C:(j + 1) * C:10, ::10]) >> 4).reshape(C // 10, n, C // 10)
        land[j] = (~np.isin(c, (3, 5, 9))).mean(axis=(0, 2))
    # tahoe40's square in this block's cells
    o = (L.T40_E0 - L.E0) // C, (L.N1 - L.T40_N1) // C
    inner = np.zeros((n, n), bool)
    inner[int(o[1]):int(o[1]) + 40000 // C, int(o[0]):int(o[0]) + 40000 // C] = True
    empty = inner & (H == 0) & (land > 0.5)
    log('tahoe40\'s square: %d empty 100 m cells of land (%.1f km2)' % (int(empty.sum()), empty.sum() * C * C / 1e6))
    for fname, name in (('trees.vbtrees', 'trees'), ('shrubs.vbtrees', 'shrubs')):
        add = []
        for i, j, ce, cn in L.windows():
            win = 'win_%d_%d' % (i, j)
            p = os.path.join(L.WORK, win, fname)
            if win not in R.PATCH40 or not os.path.exists(p):
                continue
            a = recs(p)
            a[:, 0] += (ce - L.PAD) - L.E0
            a[:, 1] += L.N1 - (cn + L.PAD)
            core = (a[:, 0] >= ce - L.E0) & (a[:, 0] < ce - L.E0 + L.CORE) & (a[:, 1] >= L.N1 - cn) & (a[:, 1] < L.N1 - cn + L.CORE)
            a = a[core]
            ci = np.clip((a[:, 0] // C).astype(int), 0, n - 1)
            cj = np.clip((a[:, 1] // C).astype(int), 0, n - 1)
            add.append(a[empty[cj, ci]])
        got = np.concatenate(add) if add else np.zeros((0, 4), np.float32)
        # (a record on water, beach or rock at its own metre stays out)
        if len(got):
            x = np.clip(got[:, 0].astype(np.int64), 0, W - 1)
            z = np.clip(got[:, 1].astype(np.int64), 0, W - 1)
            ok = ~np.isin(np.asarray(cov[0][z, x]) >> 4, (3, 5, 9))
            got = got[ok]
        lay[name] = np.concatenate([lay[name], got])
        with open(BAKE + '.' + ('vbtrees' if name == 'trees' else 'vbshrubs') + '.part', 'wb') as f:
            f.write(b'VBTREE1\0' + struct.pack('<i', len(lay[name])) + lay[name].astype(np.float32).tobytes())
        os.replace(BAKE + '.' + ('vbtrees' if name == 'trees' else 'vbshrubs') + '.part',
                   BAKE + '.' + ('vbtrees' if name == 'trees' else 'vbshrubs'))
        log('%s: %d laid into the empty cells' % (name, len(got)))
    log('done: gaps patched in %s' % BAKE)


if __name__ == '__main__':
    main()
