"""widen_beach.py -- the tropics' sandy beaches twice as wide.

(user 2026-10-04: "can you add more of a beach to the tropics. the beach is too
short. double the size of the sandy tropical beach.")

THE BEACH is the cover's Rock class on ramp entries 8/9 (VoxelTerrain::
tropicsBeach -- 0..2 is the shore's basalt). Each stretch of it reaches some
distance up from the sea; here every grass or forest cell within TWICE that
reach of the sea, beside a beach, turns to sand -- the byte of its nearest beach
cell, so the two sand entries keep their mix. Basalt, water and steep ground
(slope over MAX_SLOPE) are left alone; nothing outside the tropics block (file
x >= 26000, world x >= 13000) is touched.

  py tools/tropics/widen_beach.py [--dry] [--factor 2.0]
Touches forest.vbcov afterwards (the processed cover is cached on it).
"""
import os
import shutil
import sys

import numpy as np
from scipy.ndimage import distance_transform_edt

COV = 'C:/voxelbit/engine/assets/dem/forest.vbcov'
DEM = 'C:/voxelbit/engine/assets/dem/forest.vbdem'
BACKUP = 'C:/voxelbit/source/backup-forest-pre-beach-2026-10-04/forest.vbcov'
COV_HEADER, DEM_HEADER = 210, 104
W, H = 34000, 6000
X0 = 26000
ROCK, WATER = 3, 5
MAX_SLOPE = 0.45    # rise over run, metres per metre
SHORE_M = 60        # a beach is sand this close to the sea
MIN_PATCH = 200     # ...in a patch at least this many cells (m2)


def main():
    dry = '--dry' in sys.argv
    factor = float(sys.argv[sys.argv.index('--factor') + 1]) if '--factor' in sys.argv else 2.0
    cov = np.memmap(COV, np.uint8, 'r', offset=COV_HEADER, shape=(H, W))
    blk = np.array(cov[:, X0:])
    cls, idx = blk >> 4, blk & 15
    beach = (cls == ROCK) & (idx >= 8)
    sea = cls == WATER
    print('tropics block: %d beach cells (%.1f ha), %d water' % (beach.sum(), beach.sum() / 1e4, sea.sum()))
    dsea = distance_transform_edt(~sea)
    # ONLY THE SHORE'S BEACHES: sand within SHORE_M of the sea, in patches of at
    # least MIN_PATCH cells -- the cover's inland sand specks each grew a disc of
    # sand as wide as they were far from the water (the first dry run: x4.4)
    from scipy.ndimage import label
    lab, n = label(beach & (dsea <= SHORE_M))
    sizes = np.bincount(lab.ravel())
    keep = sizes >= MIN_PATCH
    keep[0] = False
    beach = keep[lab]
    print('shore beaches: %d patches, %d cells (%.1f ha)' % (int(keep.sum()), beach.sum(), beach.sum() / 1e4))
    # THE NEAREST BEACH CELL (its byte, and how far up from the sea it lies --
    # for a cell just inland of a beach that is the beach's own width)
    dbeach, (iy, ix) = distance_transform_edt(~beach, return_indices=True)
    reach = dsea[iy, ix]
    dem = np.memmap(DEM, np.float32, 'r', offset=DEM_HEADER, shape=(H, W))
    h = np.array(dem[:, X0:], np.float32)
    gy, gx = np.gradient(h)
    slope = np.hypot(gx, gy)
    land = (cls == 1) | (cls == 2) | (cls == 0)          # forest, meadow, unknown
    # inland of a beach by no more than its width again, and no further from the
    # sea than (factor) times it
    # ...and only INLAND of it (further from the sea than its nearest beach
    # cell): not sideways off a beach's ends along the shore
    grow = (land & (dbeach <= (factor - 1.0) * reach) & (dsea <= factor * reach) & (dsea > reach)
            & (slope <= MAX_SLOPE) & ~beach)
    print('reach of the beaches: median %.1f m, 90th %.1f m' % (np.median(dsea[beach]), np.percentile(dsea[beach], 90)))
    print('%d cells (%.1f ha) turn to sand -> %.1f ha of beach (x%.2f)' % (
        grow.sum(), grow.sum() / 1e4, (beach.sum() + grow.sum()) / 1e4, (beach.sum() + grow.sum()) / max(1, beach.sum())))
    if dry or not grow.any():
        return
    if not os.path.exists(BACKUP):
        os.makedirs(os.path.dirname(BACKUP), exist_ok=True)
        del cov
        shutil.copy2(COV, BACKUP)
        print('backup', BACKUP)
    out = blk.copy()
    out[grow] = blk[iy[grow], ix[grow]]
    cw = np.memmap(COV, np.uint8, 'r+', offset=COV_HEADER, shape=(H, W))
    cw[:, X0:] = out
    cw.flush()
    del cw
    os.utime(COV, None)
    print('wrote', COV)


if __name__ == '__main__':
    main()
