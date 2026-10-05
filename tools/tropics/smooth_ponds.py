"""smooth_ponds.py -- the tropics' inland ponds with smooth, organic shores.

(user 2026-10-04, a shot of Kualoa's ponds: "can you smooth out the edges of the
lakes: they look like square outlines. make them smoothed out and organic.")

Kualoa's ponds are the ranch's aquaculture ponds -- rectangles in the imagery --
and the cover's classification gave them ragged edges on top: straight sides
with spurs, notches and pinholes. The shore sand (topMaterial shoreSandAt) is
drawn from the water's edge, so it was square too. Each inland water body (not
the sea -- the big bodies at its level) is redrawn:

  1. its holes under 200 m2 filled, the mask BLURRED (sigma SIGMA m) -- corners
     round off, spurs and notches go -- and sampled through a smooth DOMAIN
     WARP (+-WARP m, features ~WAVE m across) so the straight sides wander like
     a natural shore; threshold 0.5
  2. it may not grow within GAP m of another body or the sea (two levels must
     never meet), and specks of the result under 30 m2 are dropped
  3. cover: new water takes the body's own water byte, new land the byte of
     the nearest land that was there; DEM: new water is the body's level (its
     median -- the DEM is the surface where the cover says water, heightM cuts
     the bed), new land the nearest land's height, at least LIFT over the level

  py tools/tropics/smooth_ponds.py [--dry]
Backs both files up first and touches them (the cover is cached on its mtime).
NOT WHILE THE GAME RUNS -- it holds both files.
"""
import os
import shutil
import sys

import numpy as np
from scipy.ndimage import (binary_dilation, binary_fill_holes, distance_transform_edt, find_objects,
                           gaussian_filter, label, map_coordinates)

COV = 'C:/voxelbit/engine/assets/dem/forest.vbcov'
DEM = 'C:/voxelbit/engine/assets/dem/forest.vbdem'
BACKUP_DIR = 'C:/voxelbit/source/backup-forest-pre-pondsmooth-2026-10-04'
COV_HEADER, DEM_HEADER = 210, 104
W, H = 34000, 6000
X0 = 26000
WATER = 5
SEA_BODY = 100000   # m2: a body this big at the sea's level is the sea
MIN_BODY = 300      # m2: smaller specks are left as they are
SIGMA = 6.0         # m: the blur that rounds the corners
WARP, WAVE = 5.0, 14.0   # m: how far the shore wanders, and how broad its bends
GAP = 4             # m: no growth this close to another body or the sea
LIFT = 0.25         # m: new land stands at least this far over the water
PAD = 30


def main():
    dry = '--dry' in sys.argv
    blk = np.array(np.memmap(COV, np.uint8, 'r', offset=COV_HEADER, shape=(H, W))[:, X0:])
    h = np.array(np.memmap(DEM, np.float32, 'r', offset=DEM_HEADER, shape=(H, W))[:, X0:])
    cls = blk >> 4
    water = cls == WATER
    lab, n = label(water)
    sizes = np.bincount(lab.ravel())
    top = int(np.argmax(sizes[1:])) + 1
    sea_level = float(np.median(h[lab == top]))
    boxes = find_objects(lab)
    sea = np.zeros_like(water)
    bodies = []
    for b in range(1, n + 1):
        if sizes[b] >= SEA_BODY and abs(float(np.median(h[boxes[b - 1]][lab[boxes[b - 1]] == b])) - sea_level) < 0.1:
            sea |= lab == b
        elif sizes[b] >= MIN_BODY:
            bodies.append(b)
    print('sea level %.2f; %d inland bodies of %d m2 or more' % (sea_level, len(bodies), MIN_BODY))

    rng = np.random.default_rng(20261004)
    out_cov, out_h = blk.copy(), h.copy()
    land = ~water
    _, (ly, lx) = distance_transform_edt(~land, return_indices=True)   # the nearest land cell, for new land
    grown = shrunk = 0
    for b in bodies:
        sl = boxes[b - 1]
        y0, y1 = max(0, sl[0].start - PAD), min(H, sl[0].stop + PAD)
        x0, x1 = max(0, sl[1].start - PAD), min(W - X0, sl[1].stop + PAD)
        L = lab[y0:y1, x0:x1]
        m = L == b
        level = float(np.median(h[y0:y1, x0:x1][m]))
        byte = np.bincount(blk[y0:y1, x0:x1][m]).argmax()
        # 1. holes filled (the small ones), blurred, warped
        holes = binary_fill_holes(m) & ~m
        hl, hn = label(holes)
        hs = np.bincount(hl.ravel())
        mf = m | ((hs < 200)[hl] & (hl > 0))
        f = gaussian_filter(mf.astype(np.float32), SIGMA)
        wy = gaussian_filter(rng.standard_normal(f.shape).astype(np.float32), WAVE)
        wx = gaussian_filter(rng.standard_normal(f.shape).astype(np.float32), WAVE)
        k = WARP / max(1e-6, float(np.abs(np.concatenate([wy.ravel(), wx.ravel()])).std()) * 2.0)
        gy, gx = np.mgrid[0:f.shape[0], 0:f.shape[1]].astype(np.float32)
        fw = map_coordinates(f, [gy + wy * k, gx + wx * k], order=1, mode='nearest')
        new = fw > 0.5
        # 2. never toward another body or the sea; no specks
        others = ((L > 0) & (L != b)) | sea[y0:y1, x0:x1]
        new &= ~binary_dilation(others, iterations=GAP)
        nl, nn = label(new)
        ns = np.bincount(nl.ravel())
        new = (ns >= 30)[nl] & (nl > 0)
        # 3. write
        add = new & ~m
        rem = m & ~new
        grown += int(add.sum())
        shrunk += int(rem.sum())
        sc, sh = out_cov[y0:y1, x0:x1], out_h[y0:y1, x0:x1]
        sc[add] = byte
        sh[add] = level
        ry, rx = np.nonzero(rem)
        if len(ry):
            gy_, gx_ = ry + y0, rx + x0
            sc[ry, rx] = blk[ly[gy_, gx_], lx[gy_, gx_]]
            sh[ry, rx] = np.maximum(h[ly[gy_, gx_], lx[gy_, gx_]], level + LIFT)
    print('water gained %d m2, lost %d m2 (net %+d)' % (grown, shrunk, grown - shrunk))
    if '--preview' in sys.argv:   # --preview out.png x0 x1 z0 z1 (world m): before | after
        from PIL import Image
        i = sys.argv.index('--preview')
        png = sys.argv[i + 1]
        wx0, wx1, wz0, wz1 = (int(v) for v in sys.argv[i + 2:i + 6])
        ys, xs = slice(wz0 + 3000, wz1 + 3000), slice(wx0 + 13000 - X0, wx1 + 13000 - X0)
        tiles = []
        for c in (blk[ys, xs], out_cov[ys, xs]):
            img = np.zeros(c.shape + (3,), np.uint8)
            img[:] = (90, 150, 70)
            img[(c >> 4) == 1] = (40, 100, 40)
            img[(c >> 4) == WATER] = (40, 120, 200)
            tiles.append(img)
        Image.fromarray(np.concatenate([tiles[0], np.zeros((tiles[0].shape[0], 8, 3), np.uint8), tiles[1]], 1)).save(png)
    if dry:
        return
    os.makedirs(BACKUP_DIR, exist_ok=True)
    for fpath in (COV, DEM):
        dst = os.path.join(BACKUP_DIR, os.path.basename(fpath))
        if not os.path.exists(dst):
            shutil.copy2(fpath, dst)
            print('backup', dst)
    cw = np.memmap(COV, np.uint8, 'r+', offset=COV_HEADER, shape=(H, W))
    cw[:, X0:] = out_cov
    cw.flush()
    del cw
    dw = np.memmap(DEM, np.float32, 'r+', offset=DEM_HEADER, shape=(H, W))
    dw[:, X0:] = out_h
    dw.flush()
    del dw
    for fpath in (COV, DEM):
        os.utime(fpath, None)
    print('wrote', COV, DEM)


if __name__ == '__main__':
    main()
