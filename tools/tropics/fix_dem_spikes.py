"""fix_dem_spikes.py -- single DEM cells standing tens of metres over all their
neighbours, in the tropics block, put back to their neighbourhood.

(user 2026-10-04 at 13844 985: "there are spikes. investigate and fix" -- a row
of pale needles 40-70 m tall along a dirt scar.)

CAUSE: forest.vbdem, the Kualoa block. Along the diagonal 12 m step at 13837-
13846, 891-909 (where two of the block's elevation sources meet) single 1 m
cells stand 35-69 m over the ground beside them; the height field's bilinear
reading draws each one as a needle two metres wide. Not the trees, the rocks,
the far ring or the water -- each was ruled out by an A/B render.

RULE: a cell more than SPIKE_M over the 3x3 grey OPENING (the ground with
anything too thin to hold a 3 x 3 block taken off) is a spike or a thin wall --
no real ground is that narrow and that tall -- and takes the opened height.
Repeated until none is left (a two-cell spike loses its top cell first).
World x = file x - 13000 (forest.vbjoin: span 34000, origin 4000); z = file z
- 3000.

  py tools/tropics/fix_dem_spikes.py [--dry]
Re-run after any re-join that rewrites forest.vbdem.
"""
import os
import shutil
import sys

import numpy as np
from scipy.ndimage import grey_opening

PATH = 'C:/voxelbit/engine/assets/dem/forest.vbdem'
BACKUP = 'C:/voxelbit/source/backup-forest-pre-spikefix2-2026-10-04/forest.vbdem'   # (the first pass's: ...-pre-spikefix-...)
HEADER = 104                 # world/dem.h DemField::Header
W, H = 34000, 6000
X0 = 26000                   # the tropics block's first file column (world x 13000)
SPIKE_M = 12.0


def main():
    dry = '--dry' in sys.argv
    g = np.memmap(PATH, np.float32, 'r' if dry else 'r+', offset=HEADER, shape=(H, W))
    blk = np.array(g[:, X0 - 2:], np.float32)   # two columns of the neighbour block for the edge
    total = 0
    # 3 x 3 first, then 5 x 5 for the 3-4-cell walls it leaves (7 x 7 begins
    # to take real knolls -- 16949 1367 and the like -- so it stops at 5)
    for it, (size, lim) in enumerate([(3, SPIKE_M), (3, SPIKE_M), (5, 15.0), (5, 15.0)]):
        # ...THE SECOND PASS (user 2026-10-04 at 14819 2341, "there are spikes
        # again"): the first asked "over the HIGHEST of its eight neighbours",
        # and a spike two cells wide shelters each of its own cells behind the
        # other -- 2-cell needles and 1-2-cell-thick walls up to 221 m stood on.
        # Now: over the 3x3 grey OPENING, which erases anything too thin to hold
        # a 3 x 3 block. Real ground that thin and SPIKE_M tall does not exist.
        nmax = grey_opening(blk, size=(size, size), mode='nearest')
        spike = blk - nmax > lim
        spike[:, :2] = False
        n = int(spike.sum())
        if not n:
            continue
        if it == 0:
            ys, xs = np.nonzero(spike)
            d = (blk - nmax)[ys, xs]
            o = np.argsort(-d)[:12]
            for k in o:
                print('  world %d %d: %.0f m over its opening' % (xs[k] + X0 - 2 - 13000, ys[k] - 3000, d[k]))
        blk[spike] = nmax[spike]
        total += n
        print('pass %d: %d spike cells' % (it + 1, n))
    print('%d cells put back' % total)
    if dry or not total:
        return
    if not os.path.exists(BACKUP):
        os.makedirs(os.path.dirname(BACKUP), exist_ok=True)
        del g
        shutil.copy2(PATH, BACKUP)
        print('backup', BACKUP)
        g = np.memmap(PATH, np.float32, 'r+', offset=HEADER, shape=(H, W))
    g[:, X0:] = blk[:, 2:]
    g.flush()
    print('wrote', PATH)


if __name__ == '__main__':
    main()
