"""smooth_beach.py -- the outward beaches (beach_out.py) blended into the old ones.

(user 2026-10-04, a shot at 18457 27 -930 of a terraced sand wall running down
the middle of a beach: "the added beach didnt get added properly. smooth it
out.")

WHY THERE WAS A WALL. The old beaches end in their own face to the sea: a berm
about 3.3 m over the sea along the old waterline, and right in front of it a
trench about 1 m over the sea where the lidar met the water. beach_out.py built
the new strip as a slope DOWN FROM THAT TRENCH to 0.2 m over the sea -- so the
berm's seaward face, a 2-3 m drop in a metre or two, was left standing in the
middle of the widened beach, with a dip behind the new sand.

THE FIX re-solves the surface across the whole new strip plus a band of the old
beach behind it (BAND_M) as one smooth sheet: the heights are pinned only at
the edges -- the existing ground where the band ends inland, 0.2 m over the sea
at the waterline -- and filled in between by Laplace's equation, which has no
ridges and no trenches by construction (every cell is the average of its
neighbours). Only sand that touches the strip is touched; grass, basalt and the
beach's dunes further back keep their heights.

  py tools/tropics/smooth_beach.py --dry [--preview out.png x0 x1 z0 z1]
  py tools/tropics/smooth_beach.py          (writes; backs up first)
Coordinates for --preview are WORLD x/z. Safe while the game runs: it reads the
.vbdem once at load and closes it. In a live.bat session, /reloadterrain then
shows the change without a restart. Touches the files afterwards (the cover is
cached on its mtime).
"""
import os
import shutil
import sys

import numpy as np
from scipy.ndimage import distance_transform_edt, label
from scipy.sparse import coo_matrix
from scipy.sparse.linalg import spsolve

COV = 'C:/voxelbit/engine/assets/dem/forest.vbcov'
DEM = 'C:/voxelbit/engine/assets/dem/forest.vbdem'
PRE_OUT = 'C:/voxelbit/source/backup-forest-pre-beach-out-2026-10-04'   # before the strip existed
BACKUP_DIR = 'C:/voxelbit/source/backup-forest-pre-beach-smooth-2026-10-04'
COV_HEADER, DEM_HEADER = 210, 104
W, H = 34000, 6000
X0 = 26000                  # the tropics block's first column (world x 13000)
GRID_X0 = -13000            # world x of column 0 (origin 4000 - W/2)
GRID_Z0 = -3000             # world z of row 0 (-H/2)
ROCK, WATER = 3, 5
BAND_M = 30                 # how far back into the old beach the sheet reaches
DRY_M = 0.2                 # the waterline stands this far over the sea


def solve_component(cells, R_index, h, fixed):
    """Laplace on one connected region: 4 h_i - sum(h_j in region) = sum(fixed neighbours)."""
    n = len(cells[0])
    rows, cols, vals = [], [], []
    rhs = np.zeros(n)
    ys, xs = cells
    for k, (dy, dx) in enumerate(((-1, 0), (1, 0), (0, -1), (0, 1))):
        ny, nx = ys + dy, xs + dx
        inside = (ny >= 0) & (ny < h.shape[0]) & (nx >= 0) & (nx < h.shape[1])
        ny, nx = np.clip(ny, 0, h.shape[0] - 1), np.clip(nx, 0, h.shape[1] - 1)
        j = R_index[ny, nx]
        in_region = inside & (j >= 0)
        rows.append(np.nonzero(in_region)[0]); cols.append(j[in_region]); vals.append(np.full(in_region.sum(), -1.0))
        rhs += np.where(inside & ~in_region, fixed[ny, nx], 0.0)
        # a neighbour off the grid is no constraint: drop it from the diagonal instead
        if k == 0:
            diag = inside.astype(float)
        else:
            diag += inside.astype(float)
    rows.append(np.arange(n)); cols.append(np.arange(n)); vals.append(diag)
    A = coo_matrix((np.concatenate(vals), (np.concatenate(rows), np.concatenate(cols))), shape=(n, n)).tocsr()
    return spsolve(A, rhs)


def main():
    dry = '--dry' in sys.argv
    cur_c = np.array(np.memmap(COV, np.uint8, 'r', offset=COV_HEADER, shape=(H, W))[:, X0:])
    old_c = np.array(np.memmap(os.path.join(PRE_OUT, 'forest.vbcov'), np.uint8, 'r', offset=COV_HEADER, shape=(H, W))[:, X0:])
    h = np.array(np.memmap(DEM, np.float32, 'r', offset=DEM_HEADER, shape=(H, W))[:, X0:]).astype(np.float64)
    cls, idx = cur_c >> 4, cur_c & 15

    strip = ((old_c >> 4) == WATER) & (cls != WATER)          # beach_out's new sand
    water = cls == WATER
    sand = (cls == ROCK) & (idx >= 8)
    band = sand & ~strip & (distance_transform_edt(~strip) <= BAND_M)
    R = strip | band
    print('new strip %d cells, old-beach band %d cells (%d m) -> %d to re-solve' % (strip.sum(), band.sum(), BAND_M, R.sum()))

    # the fixed edges: water is held DRY_M under the new surface, all else at its own height
    fixed = np.where(water, h + DRY_M, h)
    out = h.copy()
    lab, n = label(R)
    R_index = np.full(R.shape, -1, np.int64)
    for comp in range(1, n + 1):
        sl = np.nonzero(lab == comp)
        if len(sl[0]) == 0:
            continue
        R_index[sl] = np.arange(len(sl[0]))
        out[sl] = solve_component(sl, R_index, h, fixed)
        R_index[sl] = -1
    print('%d regions solved' % n)

    # how bad the worst step was, and is: the largest rise between 1 m neighbours inside the region
    def worst_step(a):
        dy = np.abs(np.diff(a, axis=0))[(R[1:] | R[:-1])]
        dx = np.abs(np.diff(a, axis=1))[(R[:, 1:] | R[:, :-1])]
        both = np.concatenate([dy, dx])
        return both.max(), np.percentile(both, 99.9)
    b0, b1 = worst_step(h), worst_step(out)
    print('steepest 1 m step in the region: before %.2f m (99.9%% %.2f), after %.2f m (99.9%% %.2f)' % (b0[0], b0[1], b1[0], b1[1]))
    lo = (out - (fixed))[R & (distance_transform_edt(~water) <= 1.5)]
    print('cells at the waterline: %.2f .. %.2f m over the sea+%.1f' % (lo.min(), lo.max(), DRY_M))

    if '--preview' in sys.argv:
        k = sys.argv.index('--preview')
        path = sys.argv[k + 1]
        x0, x1, z0, z1 = (float(v) for v in sys.argv[k + 2:k + 6])
        c0, c1 = int(x0 - GRID_X0) - X0, int(x1 - GRID_X0) - X0
        r0, r1 = int(z0 - GRID_Z0), int(z1 - GRID_Z0)
        from PIL import Image
        def shade(a):
            a = a[r0:r1, c0:c1]
            gy, gx = np.gradient(a)
            s = np.clip(0.55 + 1.6 * (-gx * 0.6 - gy * 0.8), 0, 1)
            w = water[r0:r1, c0:c1]
            rgb = np.stack([s * 0.95, s * 0.82, s * 0.6], -1)
            rgb[w] = (0.15, 0.45, 0.55)
            rgb[R[r0:r1, c0:c1] & ~w] *= (1.0, 1.0, 1.08)
            return (np.clip(rgb, 0, 1) * 255).astype(np.uint8)
        img = np.concatenate([shade(h), np.full((r1 - r0, 6, 3), 255, np.uint8), shade(out)], 1)
        Image.fromarray(img).resize((img.shape[1] * 3, img.shape[0] * 3), Image.NEAREST).save(path)
        print('preview (before | after):', path)

    if dry:
        return
    os.makedirs(BACKUP_DIR, exist_ok=True)
    for f in (COV, DEM):
        dst = os.path.join(BACKUP_DIR, os.path.basename(f))
        if not os.path.exists(dst):
            shutil.copy2(f, dst)
            print('backup', dst)
    hw = np.memmap(DEM, np.float32, 'r+', offset=DEM_HEADER, shape=(H, W))
    sub = np.array(hw[:, X0:])
    sub[R] = out[R].astype(np.float32)
    hw[:, X0:] = sub
    hw.flush()
    del hw
    for f in (COV, DEM):
        os.utime(f, None)
    print('wrote', DEM)


if __name__ == '__main__':
    main()
