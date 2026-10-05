"""beach_out.py -- the tropics' beaches twice as wide, OUT INTO THE SEA.

(user 2026-10-04, after widen_beach.py turned the grass behind each beach to
sand: "I dont want it inwards, I want it outwards".)

1. UNDO widen_beach.py: every cover cell that differs from its backup (all of
   them grass/forest turned to sand, tropics only) gets its old byte back.
2. THE NEW STRIP: in front of every shore beach, the sea out to the beach's own
   width (so the beach doubles) becomes sand -- the byte of its nearest
   waterline beach cell. Only where the nearest land IS that beach (not off the
   end of it in front of basalt or grass), only in the sea itself (the big
   bodies at the sea's level, not the fishponds), and the width is smoothed
   along the shore so the new waterline is not a saw.
3. ITS HEIGHT: the DEM there was the sea's flat surface. It now falls from the
   old waterline's height to 0.2 m over the sea at the new one -- a beach face,
   dry all the way, and heightM carves the bed below the new shore itself.

  py tools/tropics/beach_out.py [--dry] [--factor 2.0]
Backs up both files first, and touches them afterwards (the cover is cached on
its mtime). NOT WHILE THE GAME RUNS -- it holds both files.
"""
import os
import shutil
import sys

import numpy as np
from scipy.ndimage import distance_transform_edt, gaussian_filter, label

COV = 'C:/voxelbit/engine/assets/dem/forest.vbcov'
DEM = 'C:/voxelbit/engine/assets/dem/forest.vbdem'
INLAND_BACKUP = 'C:/voxelbit/source/backup-forest-pre-beach-2026-10-04/forest.vbcov'
BACKUP_DIR = 'C:/voxelbit/source/backup-forest-pre-beach-out-2026-10-04'
COV_HEADER, DEM_HEADER = 210, 104
W, H = 34000, 6000
X0 = 26000
ROCK, WATER = 3, 5
SHORE_M = 60        # a beach is sand this close to the sea...
MIN_PATCH = 200     # ...in a patch at least this many cells (m2)
SEA_BODY = 100000   # a water body this big (m2) is the sea; smaller ones are ponds
MAX_WIDTH = 60.0    # no strip wider than this (m)
DRY_M = 0.2         # the new waterline stands this far over the sea


def main():
    dry = '--dry' in sys.argv
    factor = float(sys.argv[sys.argv.index('--factor') + 1]) if '--factor' in sys.argv else 2.0

    # -- 1. UNDO THE INLAND SAND ---------------------------------------------
    cur = np.array(np.memmap(COV, np.uint8, 'r', offset=COV_HEADER, shape=(H, W))[:, X0:])
    old = np.array(np.memmap(INLAND_BACKUP, np.uint8, 'r', offset=COV_HEADER, shape=(H, W))[:, X0:])
    undo = cur != old
    assert ((cur[undo] >> 4) == ROCK).all() and np.isin(old[undo] >> 4, (1, 2)).all(), 'not widen_beach.py\'s cells'
    print('undo: %d inland sand cells back to grass/forest' % undo.sum())
    blk = old.copy()
    cls, idx = blk >> 4, blk & 15

    h = np.array(np.memmap(DEM, np.float32, 'r', offset=DEM_HEADER, shape=(H, W))[:, X0:])

    # -- 2. THE SEA, THE BEACHES, THE WATERLINE --------------------------------
    water = cls == WATER
    lab, n = label(water)
    sizes = np.bincount(lab.ravel())
    big = sizes >= SEA_BODY
    big[0] = False
    # ...and only the bodies at the OPEN SEA's surface: the 0.4 km2 one 0.8 m up
    # is a fishpond (Moli'i), and its banks stay as they are
    top = int(np.argmax(np.where(big, sizes, 0)))
    level = float(np.median(h[lab == top]))
    for b in np.nonzero(big)[0]:
        if abs(float(np.median(h[lab == b])) - level) > 0.1:
            big[b] = False
    sea = big[lab]
    for b in np.nonzero(big)[0]:
        print('  sea body %d: %.1f km2, surface %.2f' % (b, sizes[b] / 1e6, float(np.median(h[lab == b]))))
    dsea = distance_transform_edt(~sea)
    beach = (cls == ROCK) & (idx >= 8)
    bl, bn = label(beach & (dsea <= SHORE_M))
    bs = np.bincount(bl.ravel())
    keep = bs >= MIN_PATCH
    keep[0] = False
    beach = keep[bl]
    edge = beach & (dsea <= 1.5)
    other = ~water & ~beach                               # any land that is not beach
    # a waterline cell's beach is as wide as its distance to the nearest
    # not-beach land behind it
    width = np.minimum(distance_transform_edt(~other), MAX_WIDTH)
    # ...smoothed ALONG the shore (normalised over the waterline cells only)
    wsum = gaussian_filter(np.where(edge, width, 0.0).astype(np.float32), 8.0)
    wcnt = gaussian_filter(edge.astype(np.float32), 8.0)
    width_s = np.where(edge, wsum / np.maximum(wcnt, 1e-6), 0.0)
    print('shore beaches: %d cells at the waterline, width median %.1f m, 90th %.1f m' % (
        edge.sum(), np.median(width_s[edge]), np.percentile(width_s[edge], 90)))

    # -- THE STRIP -------------------------------------------------------------
    de, (ey, ex) = distance_transform_edt(~edge, return_indices=True)
    dother = distance_transform_edt(~other)
    reach = (factor - 1.0) * width_s[ey, ex]
    grow = sea & (de <= reach) & (de + 1.0 < dother)
    # A CHANNEL MUST NOT CLOSE: no sea body may split into two big ones
    after, an = label(sea & ~grow)
    asz = np.bincount(after.ravel())
    asz[0] = 0
    print('sea bodies before %d, after %d (over 1000 m2: %d)' % (int(big.sum()), an, int((asz >= 1000).sum())))
    # the scraps of sea the strip shuts in (under 1000 m2) are sand too, not puddles
    pocket = (asz < 1000)[after] & (after > 0)
    grow |= pocket
    print('  %d cells of shut-in pockets filled' % pocket.sum())
    print('%d sea cells (%.1f ha) become beach -> shore beach %.1f -> %.1f ha' % (
        grow.sum(), grow.sum() / 1e4, beach.sum() / 1e4, (beach.sum() + grow.sum()) / 1e4))

    # -- 3. THE HEIGHT: a face from the old waterline down to DRY_M over the sea
    hw = h                                               # a sea cell's DEM IS its surface
    he = h[ey, ex]
    t = np.clip(de / np.maximum(reach, 1.0), 0.0, 1.0)
    hn = hw + DRY_M + np.maximum(he - hw - DRY_M, 0.0) * (1.0 - t)
    # smooth across the nearest-cell wedges (inside the strip only)
    m = grow.astype(np.float32)
    hs = gaussian_filter(np.where(grow, hn, 0.0).astype(np.float32), 1.5) / np.maximum(gaussian_filter(m, 1.5), 1e-6)
    hn = np.maximum(np.where(grow, hs, hn), hw + DRY_M)
    rise = (hn - hw)[grow]
    print('new sand over the sea: median %.2f m, 95th %.2f m' % (np.median(rise), np.percentile(rise, 95)))
    if dry:
        return

    os.makedirs(BACKUP_DIR, exist_ok=True)
    for f in (COV, DEM):
        dst = os.path.join(BACKUP_DIR, os.path.basename(f))
        if not os.path.exists(dst):
            shutil.copy2(f, dst)
            print('backup', dst)
    out = blk.copy()
    out[grow] = blk[ey[grow], ex[grow]]
    cw = np.memmap(COV, np.uint8, 'r+', offset=COV_HEADER, shape=(H, W))
    cw[:, X0:] = out
    cw.flush()
    del cw
    hw_ = np.memmap(DEM, np.float32, 'r+', offset=DEM_HEADER, shape=(H, W))
    sub = np.array(hw_[:, X0:])
    sub[grow] = hn[grow]
    hw_[:, X0:] = sub
    hw_.flush()
    del hw_
    for f in (COV, DEM):
        os.utime(f, None)
    print('wrote', COV, DEM)


if __name__ == '__main__':
    main()
