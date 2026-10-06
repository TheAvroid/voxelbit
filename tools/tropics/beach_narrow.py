"""beach_narrow.py -- beach_out2.py's doubling, on the NARROW beaches only.

(user 2026-10-05: "when you made those sandy banks changes, you seemed to apply
that to all the beaches on the tropics. I just wanted it on beaches that had
little beach to begin with ... leave the natural beach alone".)

beach_out2.py grew every beach_out strip by its own width, and beach_out had
laid a strip in front of EVERY shore beach -- so every beach doubled again. This
starts over from the backup taken just before beach_out2
(source/backup-forest-pre-beach-out2-2026-10-05) and grows ONLY where the beach
was narrow to begin with: a strip's width is the natural beach's own width
(beach_out made it so), and the growth is
    full        where that width <= NARROW_FULL m,
    tapering    to nothing at NARROW_NONE m (smoothstep, already smoothed
                along the shore -- so a narrow beach's extension fades out into
                its wide neighbour's, no notch),
    none        past it: the cover and the heights are the backup's, exactly.
The re-slope (old waterline down to the sea) is applied only where it grew.

  py tools/tropics/beach_narrow.py [--dry] [--preview out.png x0 x1 z0 z1]
Backs up the CURRENT files to source/backup-forest-pre-beach-narrow-2026-10-05
first; both are read once at load, so it is safe while the game runs.
"""
import os
import shutil
import sys

import numpy as np
from scipy.ndimage import distance_transform_edt, gaussian_filter, label

COV = 'C:/voxelbit/engine/assets/dem/forest.vbcov'
DEM = 'C:/voxelbit/engine/assets/dem/forest.vbdem'
BASE = 'C:/voxelbit/source/backup-forest-pre-beach-out2-2026-10-05'
PRE_OUT = 'C:/voxelbit/source/backup-forest-pre-beach-out-2026-10-04/forest.vbcov'
PRE_BIG = 'C:/voxelbit/source/backup-forest-pre-bigbeach-2026-10-05/forest.vbcov'
BACKUP_DIR = 'C:/voxelbit/source/backup-forest-pre-beach-narrow-2026-10-05'
COV_HEADER, DEM_HEADER = 210, 104
W, H = 34000, 6000
X0 = 26000
ROCK, WATER = 3, 5
SEA_BODY = 100000
MAX_WIDTH = 60.0
DRY_M = 0.2
NARROW_FULL, NARROW_NONE = 10.0, 18.0


def cover(path):
    return np.array(np.memmap(path, np.uint8, 'r', offset=COV_HEADER, shape=(H, W))[:, X0:])


def main():
    dry = '--dry' in sys.argv
    base = cover(BASE + '/forest.vbcov')
    h = np.array(np.memmap(BASE + '/forest.vbdem', np.float32, 'r', offset=DEM_HEADER, shape=(H, W))[:, X0:])
    pre, big = cover(PRE_OUT), cover(PRE_BIG)
    cls = base >> 4
    sand = (cls == ROCK) & ((base & 15) >= 8)
    strip = ((pre >> 4) == WATER) & sand & ((big >> 4) == ROCK)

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

    dsea = distance_transform_edt(~sea)
    front = strip & (dsea <= 1.5)
    behind = ~water & ~strip
    dback, (by, bx) = distance_transform_edt(~behind, return_indices=True)
    width = np.minimum(dback, MAX_WIDTH)
    wsum = gaussian_filter(np.where(front, width, 0.0).astype(np.float32), 8.0)
    wcnt = gaussian_filter(front.astype(np.float32), 8.0)
    width_s = np.where(front, wsum / np.maximum(wcnt, 1e-6), 0.0)
    w = width_s[front]
    print('beach widths at the front: median %.1f m; <= %.0f m: %.0f%%, >= %.0f m: %.0f%%' % (
        np.median(w), NARROW_FULL, 100.0 * (w <= NARROW_FULL).mean(), NARROW_NONE, 100.0 * (w >= NARROW_NONE).mean()))

    # the taper on the beach's own width
    t = np.clip((NARROW_NONE - width_s) / (NARROW_NONE - NARROW_FULL), 0.0, 1.0)
    keep = np.where(front, t * t * (3.0 - 2.0 * t), 0.0)

    de, (ey, ex) = distance_transform_edt(~front, return_indices=True)
    reach = width_s[ey, ex] * keep[ey, ex]
    grow = sea & (reach > 0.5) & (de <= reach) & (de + 1.0 < dback)
    after, an = label(sea & ~grow)
    asz = np.bincount(after.ravel())
    asz[0] = 0
    pocket = (asz < 1000)[after] & (after > 0)
    grow |= pocket
    print('%d sea cells (%.1f ha) become sand, %d pockets; sea pieces over 1000 m2: %d' % (
        grow.sum(), grow.sum() / 1e4, pocket.sum(), int((asz >= 1000).sum())))

    # the face, only where the beach grew
    face = (strip & (keep[ey, ex] > 0.0)) | grow
    dold = distance_transform_edt(~behind)
    hb = h[by, bx]
    total = np.maximum(dold + distance_transform_edt(~(sea & ~grow)), 1.0)
    tt = np.clip(dold / total, 0.0, 1.0)
    hn = level + DRY_M + np.maximum(hb - level - DRY_M, 0.0) * (1.0 - tt)
    m = face.astype(np.float32)
    hs = gaussian_filter(np.where(face, hn, 0.0).astype(np.float32), 2.0) / np.maximum(gaussian_filter(m, 2.0), 1e-6)
    hn = np.maximum(np.where(face, hs, hn), level + DRY_M)
    # the edge of the re-slope blends into the untouched face over a few metres
    # (the face of a wide beach and of a narrow one meet along the shore)
    wgt = np.clip(gaussian_filter(m, 3.0) * 1.5, 0.0, 1.0)
    hout = np.where(face, h + (hn - h) * np.maximum(wgt, (grow).astype(np.float32)), h)

    if '--preview' in sys.argv:
        k = sys.argv.index('--preview')
        out, x0, x1, z0, z1 = sys.argv[k + 1], *[int(v) for v in sys.argv[k + 2:k + 6]]
        c0, c1, r0, r1 = x0 + 13000 - X0, x1 + 13000 - X0, z0 + 3000, z1 + 3000
        cur = cover(COV)

        def paint(g, s):
            img = np.zeros(g.shape + (3,), np.uint8)
            img[...] = (60, 110, 50)
            img[g >> 4 == WATER] = (40, 90, 150)
            img[((g >> 4) == ROCK) & ((g & 15) >= 8)] = (220, 200, 140)
            img[s] = (250, 120, 60)
            return img
        nb = base.copy()
        nb[grow] = base[ey[grow], ex[grow]]
        a = paint(cur, np.zeros_like(grow))[r0:r1, c0:c1]
        b = paint(nb, grow)[r0:r1, c0:c1]
        import imageio.v3 as iio
        iio.imwrite(out, np.concatenate([a, np.full((a.shape[0], 4, 3), 255, np.uint8), b], 1))
        print('preview', out, '(left: now, right: after -- orange is the growth)')
    if dry:
        return

    os.makedirs(BACKUP_DIR, exist_ok=True)
    for f in (COV, DEM):
        dst = os.path.join(BACKUP_DIR, os.path.basename(f))
        if not os.path.exists(dst):
            shutil.copy2(f, dst)
            print('backup', dst)
    outc = base.copy()
    outc[grow] = base[ey[grow], ex[grow]]
    cw = np.memmap(COV, np.uint8, 'r+', offset=COV_HEADER, shape=(H, W))
    cw[:, X0:] = outc
    cw.flush()
    del cw
    hw_ = np.memmap(DEM, np.float32, 'r+', offset=DEM_HEADER, shape=(H, W))
    hw_[:, X0:] = hout
    hw_.flush()
    del hw_
    for f in (COV, DEM):
        os.utime(f, None)
    print('wrote', COV, DEM)


if __name__ == '__main__':
    main()
