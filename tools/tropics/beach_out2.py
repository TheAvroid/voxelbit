"""beach_out2.py -- the sand beach_out.py laid INTO THE SEA, twice as far out.

(user 2026-10-05, a shot of the tropics coast: "double the length of the beaches
that you carved out with water. the natural beaches look fine.")

beach_out.py (2026-10-04) turned the sea in front of each shore beach into sand,
out to the beach's own width. This finds that strip again -- sea in the
pre-beach-out backup, sand now, and NOT the big beach at 13202 481 (sand in the
pre-bigbeach backup is required, so beach_big.py's cells are left alone) -- and
grows it outward by its own width once more, by the same rules:
  * only into the open sea (the big bodies at the sea's level), never a fishpond;
  * the width smoothed along the shore (sigma 8 m) so the new waterline is not a saw;
  * no channel may close; shut-in scraps of sea under 1000 m2 are filled.
THE HEIGHT: the whole strip, old and new, is re-sloped as one beach face -- from
the old waterline's height (the natural beach's foot, as smooth_beach.py left it)
down to DRY_M over the sea at the new waterline.

  py tools/tropics/beach_out2.py [--dry] [--preview out.png x0 x1 z0 z1]
(preview coords are WORLD metres: file col = x + 13000, row = z + 3000.)
Backs up both files first and touches them (the cover is cached on its mtime).
Both files are read once at load, so writing while the game runs is safe; the
change shows on the next launch.
"""
import os
import shutil
import sys

import numpy as np
from scipy.ndimage import distance_transform_edt, gaussian_filter, label

COV = 'C:/voxelbit/engine/assets/dem/forest.vbcov'
DEM = 'C:/voxelbit/engine/assets/dem/forest.vbdem'
PRE_OUT = 'C:/voxelbit/source/backup-forest-pre-beach-out-2026-10-04/forest.vbcov'
PRE_BIG = 'C:/voxelbit/source/backup-forest-pre-bigbeach-2026-10-05/forest.vbcov'
BACKUP_DIR = 'C:/voxelbit/source/backup-forest-pre-beach-out2-2026-10-05'
COV_HEADER, DEM_HEADER = 210, 104
W, H = 34000, 6000
X0 = 26000
ROCK, WATER = 3, 5
SEA_BODY = 100000
MAX_WIDTH = 60.0
DRY_M = 0.2


def cover(path):
    return np.array(np.memmap(path, np.uint8, 'r', offset=COV_HEADER, shape=(H, W))[:, X0:])


def main():
    dry = '--dry' in sys.argv
    cur, pre, big = cover(COV), cover(PRE_OUT), cover(PRE_BIG)
    h = np.array(np.memmap(DEM, np.float32, 'r', offset=DEM_HEADER, shape=(H, W))[:, X0:])
    cls = cur >> 4
    sand = (cls == ROCK) & ((cur & 15) >= 8)
    # beach_out's strip: sea before it, sand now, and sand before the big beach too
    strip = ((pre >> 4) == WATER) & sand & ((big >> 4) == ROCK)
    print('beach_out strip: %d cells (%.1f ha)' % (strip.sum(), strip.sum() / 1e4))

    water = cls == WATER
    lab, n = label(water)
    sizes = np.bincount(lab.ravel())
    bigb = sizes >= SEA_BODY
    bigb[0] = False
    top = int(np.argmax(np.where(bigb, sizes, 0)))
    level = float(np.median(h[lab == top]))
    for b in np.nonzero(bigb)[0]:
        if abs(float(np.median(h[lab == b])) - level) > 0.1:
            bigb[b] = False
    sea = bigb[lab]
    print('sea level %.2f, %d sea bodies' % (level, int(bigb.sum())))

    # the strip's front (its waterline now) and its back (the old waterline)
    dsea = distance_transform_edt(~sea)
    front = strip & (dsea <= 1.5)
    behind = ~water & ~strip                     # the natural land behind the strip
    dback, (by, bx) = distance_transform_edt(~behind, return_indices=True)
    width = np.minimum(dback, MAX_WIDTH)
    wsum = gaussian_filter(np.where(front, width, 0.0).astype(np.float32), 8.0)
    wcnt = gaussian_filter(front.astype(np.float32), 8.0)
    width_s = np.where(front, wsum / np.maximum(wcnt, 1e-6), 0.0)
    print('strip front: %d cells, width median %.1f m, 90th %.1f m' % (
        front.sum(), np.median(width_s[front]), np.percentile(width_s[front], 90)))

    de, (ey, ex) = distance_transform_edt(~front, return_indices=True)
    reach = width_s[ey, ex]
    grow = sea & (de <= reach) & (de + 1.0 < distance_transform_edt(~(~water & ~strip & ~front)))
    after, an = label(sea & ~grow)
    asz = np.bincount(after.ravel())
    asz[0] = 0
    pocket = (asz < 1000)[after] & (after > 0)
    grow |= pocket
    print('%d sea cells (%.1f ha) become sand, %d of them shut-in pockets; sea pieces over 1000 m2: %d' % (
        grow.sum(), grow.sum() / 1e4, pocket.sum(), int((asz >= 1000).sum())))

    # -- THE FACE: old strip + new, one slope from the old waterline to the sea
    face = strip | grow
    dold = distance_transform_edt(~behind)                     # metres out from the old waterline
    hb = h[by, bx]                                             # the old waterline's height
    total = np.maximum(dold + distance_transform_edt(~(sea & ~grow)), 1.0)
    t = np.clip(dold / total, 0.0, 1.0)
    hn = level + DRY_M + np.maximum(hb - level - DRY_M, 0.0) * (1.0 - t)
    m = face.astype(np.float32)
    hs = gaussian_filter(np.where(face, hn, 0.0).astype(np.float32), 2.0) / np.maximum(gaussian_filter(m, 2.0), 1e-6)
    hn = np.maximum(np.where(face, hs, hn), level + DRY_M)
    rise = (hn - level)[face]
    print('face over the sea: median %.2f m, 95th %.2f m' % (np.median(rise), np.percentile(rise, 95)))

    if '--preview' in sys.argv:
        k = sys.argv.index('--preview')
        out, x0, x1, z0, z1 = sys.argv[k + 1], *[int(v) for v in sys.argv[k + 2:k + 6]]
        # world x -13000 is the file's column 0; this array starts at X0
        c0, c1, r0, r1 = x0 + 13000 - X0, x1 + 13000 - X0, z0 + 3000, z1 + 3000
        def paint(g, s):
            img = np.zeros(g.shape + (3,), np.uint8)
            img[...] = (60, 110, 50)
            img[g >> 4 == WATER] = (40, 90, 150)
            img[((g >> 4) == ROCK) & ((g & 15) >= 8)] = (220, 200, 140)
            img[s] = (250, 120, 60)
            return img
        a = paint(cur, strip)[r0:r1, c0:c1]
        nb = cur.copy()
        nb[grow] = cur[ey[grow], ex[grow]]
        b = paint(nb, grow)[r0:r1, c0:c1]
        import imageio.v3 as iio
        iio.imwrite(out, np.concatenate([a, np.full((a.shape[0], 4, 3), 255, np.uint8), b], 1))
        print('preview', out)
    if dry:
        return

    os.makedirs(BACKUP_DIR, exist_ok=True)
    for f in (COV, DEM):
        dst = os.path.join(BACKUP_DIR, os.path.basename(f))
        if not os.path.exists(dst):
            shutil.copy2(f, dst)
            print('backup', dst)
    outc = cur.copy()
    outc[grow] = cur[ey[grow], ex[grow]]                      # the byte of its nearest front sand
    cw = np.memmap(COV, np.uint8, 'r+', offset=COV_HEADER, shape=(H, W))
    cw[:, X0:] = outc
    cw.flush()
    del cw
    hw_ = np.memmap(DEM, np.float32, 'r+', offset=DEM_HEADER, shape=(H, W))
    sub = np.array(hw_[:, X0:])
    sub[face] = hn[face]
    hw_[:, X0:] = sub
    hw_.flush()
    del hw_
    for f in (COV, DEM):
        os.utime(f, None)
    print('wrote', COV, DEM)


if __name__ == '__main__':
    main()
