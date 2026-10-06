"""beach_big.py -- a NEW, wide sand beach built OUT INTO THE WATER at one spot.

(user 2026-10-05: "I want you to create much larger beaches as the coords:
13202 53 481" -- the tropics' strait shore, where the forested hill fell straight
into the water with no beach at all.)

OUTWARD, never inward (user 2026-10-04: "I dont want it inwards, I want it
outwards"): only WATER cells become sand. Along `--half` metres of shore either
side of the spot, the water out to a width that wanders between --min and --max
metres (smooth noise along the shore, tapered to nothing over the last 30% of
each end) becomes beach: dry sand (cover Rock, ramp 8), wet sand (ramp 9) in its
last --wet metres before the new waterline. Its height rises from DRY_M over the
water at the new waterline to --rise at the hill's foot, so it is dry all the
way; the engine carves the bed below the new shore itself (heightM).

  py tools/tropics/beach_big.py X Z [--half 300] [--min 60] [--max 90]
                                    [--rise 1.2] [--wet 8] [--dry] [--preview out.png]

Backs up both files first and touches them afterwards (the cover is cached on
its mtime). The game reads both at load and closes them, so it may run -- but
the new beach shows after a restart (the cover is processed once at load).
"""
import os
import shutil
import subprocess
import sys

import numpy as np
from scipy.ndimage import distance_transform_edt, label

COV = 'C:/voxelbit/engine/assets/dem/forest.vbcov'
DEM = 'C:/voxelbit/engine/assets/dem/forest.vbdem'
BACKUP_DIR = 'C:/voxelbit/source/backup-forest-pre-bigbeach-2026-10-05'
COV_HEADER, DEM_HEADER = 210, 104
W, H = 34000, 6000
OX, OZ = 13000, 3000          # grid col = world x + OX, row = world z + OZ
ROCK, WATER = 3, 5
DRY_M = 0.2


def arg(name, default):
    return float(sys.argv[sys.argv.index(name) + 1]) if name in sys.argv else default


def main():
    x, z = float(sys.argv[1]), float(sys.argv[2])
    half, wmin, wmax = arg('--half', 300.0), arg('--min', 60.0), arg('--max', 90.0)
    rise, wet = arg('--rise', 1.2), arg('--wet', 8.0)
    dry = '--dry' in sys.argv
    pad = int(half + wmax + 120)
    ci, cj = int(x + OX), int(z + OZ)
    i0, j0 = max(0, ci - pad), max(0, cj - pad)
    i1, j1 = min(W, ci + pad), min(H, cj + pad)
    cov_all = np.memmap(COV, np.uint8, 'r', offset=COV_HEADER, shape=(H, W))
    dem_all = np.memmap(DEM, np.float32, 'r', offset=DEM_HEADER, shape=(H, W))
    cov = np.array(cov_all[j0:j1, i0:i1])
    dem = np.array(dem_all[j0:j1, i0:i1])
    cls = cov >> 4
    water = cls == WATER
    # THE BODY THE SPOT'S SHORE FACES: the biggest water region in the window
    lab, n = label(water)
    if n == 0:
        sys.exit('no water near %.0f %.0f' % (x, z))
    sizes = np.bincount(lab.ravel())
    sizes[0] = 0
    body = lab == int(np.argmax(sizes))
    sea = float(np.median(dem[body]))
    # distance INTO the water from the nearest land, and that land cell
    d_in, (nj, ni) = distance_transform_edt(body, return_indices=True)   # (row, col)
    # ALONG THE SHORE: the nearest land cell's offset from the spot, projected on
    # the shore's own direction near the spot (the land cells within 40 m of it)
    # (the WATERLINE cells -- land touching the body -- not all the land near the
    # spot: a half-disc of land has no long axis along the shore, and the first
    # run ran the beach the whole window)
    land = ~water
    edge = land & (np.roll(body, 1, 0) | np.roll(body, -1, 0) | np.roll(body, 1, 1) | np.roll(body, -1, 1))
    jj, ii = np.nonzero(edge)
    near = ((jj - (cj - j0)) ** 2 + (ii - (ci - i0)) ** 2) < 120 ** 2
    shore_pts = np.stack([ii[near], jj[near]], 1).astype(np.float64)
    if len(shore_pts) < 10:
        sys.exit('the spot is not on a shore')
    shore_pts -= shore_pts.mean(0)
    ev, evec = np.linalg.eigh(np.cov(shore_pts.T))
    along_dir = evec[:, np.argmax(ev)]
    s = (ni - (ci - i0)) * along_dir[0] + (nj - (cj - j0)) * along_dir[1]   # metres along the shore
    # the width: smooth noise between wmin and wmax, tapered at both ends
    rng = np.random.default_rng(int(x * 7 + z * 13) & 0xFFFF)
    ph = rng.uniform(0, 2 * np.pi, 3)
    u = 0.5 + 0.5 * (0.6 * np.sin(s / 97.0 + ph[0]) + 0.3 * np.sin(s / 41.0 + ph[1]) + 0.1 * np.sin(s / 17.0 + ph[2]))
    width = wmin + (wmax - wmin) * np.clip(u, 0.0, 1.0)
    t_end = np.clip((half - np.abs(s)) / (0.45 * half), 0.0, 1.0)
    width = width * (t_end * t_end * (3.0 - 2.0 * t_end))
    # ONLY THIS SHORE: water whose nearest land is the land mass at the spot, not
    # the far bank of the strait (the first preview built a beach on Tahoe's side)
    land_lab, _ = label(~water)
    jy, ix = np.nonzero(edge)
    k = int(np.argmin((jy - (cj - j0)) ** 2 + (ix - (ci - i0)) ** 2))
    mine = land_lab == land_lab[jy[k], ix[k]]
    beach = body & (d_in <= width) & (np.abs(s) <= half) & mine[nj, ni]
    # NO CHANNEL CLOSED: the water left over must stay one body
    rest = body & ~beach
    lab2, n2 = label(rest)
    if n2 > 1:
        sz2 = np.bincount(lab2.ravel())
        sz2[0] = 0
        keep = lab2 == int(np.argmax(sz2))
        pockets = rest & ~keep
        beach |= pockets   # a shut-in pocket would be a puddle -- fill it
    # THE SAND: dry, then wet in the last `wet` metres to the new waterline
    tfrac = np.where(beach, d_in / np.maximum(width, 1e-3), 0.0)
    wet_band = beach & ((width - d_in) <= wet)
    new_cov = cov.copy()
    new_cov[beach & ~wet_band] = (ROCK << 4) | 8
    new_cov[wet_band] = (ROCK << 4) | 9
    # THE HEIGHT: DRY_M over the water at the waterline, `rise` at the hill's foot
    new_dem = dem.copy()
    new_dem[beach] = (sea + DRY_M + (rise - DRY_M) * (1.0 - np.clip(tfrac[beach], 0.0, 1.0)) ** 1.5).astype(np.float32)
    print('beach at %.0f %.0f: %d m2 of new sand (%d wet), the water at %.2f (file units), shore %.0f m long' % (
        x, z, int(beach.sum()), int(wet_band.sum()), sea, 2 * half))
    if '--preview' in sys.argv:
        out = sys.argv[sys.argv.index('--preview') + 1]
        c = new_cov >> 4
        img = np.zeros(c.shape + (3,), np.uint8)
        img[c == 1] = (40, 90, 40)
        img[c == 2] = (120, 170, 80)
        img[(c == 3) & ((new_cov & 15) < 8)] = (70, 70, 70)
        img[(c == 3) & ((new_cov & 15) == 8)] = (235, 215, 150)
        img[(c == 3) & ((new_cov & 15) == 9)] = (190, 170, 110)
        img[c == WATER] = (40, 90, 170)
        img[(cj - j0) - 3:(cj - j0) + 4, (ci - i0) - 3:(ci - i0) + 4] = (255, 0, 0)
        ppm = out + '.ppm'
        open(ppm, 'wb').write(b'P6 %d %d 255\n' % (img.shape[1], img.shape[0]) + img.tobytes())
        subprocess.run(['ffmpeg', '-loglevel', 'error', '-y', '-i', ppm, '-vf', 'scale=640:-1:flags=neighbor', out],
                       check=True)
        os.remove(ppm)
    if dry:
        return
    os.makedirs(BACKUP_DIR, exist_ok=True)
    for f in (COV, DEM):
        dst = os.path.join(BACKUP_DIR, os.path.basename(f))
        if not os.path.exists(dst):
            shutil.copy2(f, dst)
    cw = np.memmap(COV, np.uint8, 'r+', offset=COV_HEADER, shape=(H, W))
    dw = np.memmap(DEM, np.float32, 'r+', offset=DEM_HEADER, shape=(H, W))
    cw[j0:j1, i0:i1] = new_cov
    dw[j0:j1, i0:i1] = new_dem
    cw.flush()
    dw.flush()
    del cw, dw
    for f in (COV, DEM):   # memmap writes do not move the mtime -- the cover cache keys on it
        os.utime(f, None)
    print('written; backups in %s' % BACKUP_DIR)


if __name__ == '__main__':
    main()
