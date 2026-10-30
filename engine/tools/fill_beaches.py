"""THE BEACHES DRY (user 2026-10-29, Trinity Lake, a screenshot of the exposed flats freckled with shallow water: "can
you fill the beaches in here").

The lake is the lidar's: hydro-flattened at its 2019 summer level (714.0 m at Trinity), every lake posting that one
height. The puddles on its beaches are the PHOTOGRAPH's -- NAIP's wet sand and drift channels, classed water by
naip2cov, standing 1-6 m ABOVE the lake on ground the lidar measured dry (heights varying 0.5-2 m inside each one:
no flattened water body is). So: every water patch that is not the lake (the lake = the water at its level in pieces
of LAKE_M2 or more), lying within NEAR_M of the lake and no more than ABOVE_M over it, becomes the ground round it
(each cell takes its nearest land cell's cover byte, class and shade), its shore distance 0. Water away from the
lake -- the mountain tarns, a creek -- is left as it is.

    py -3 tools/fill_beaches.py --place trinity [--km 20] [--out bake/tri20_fill]   (rewrites the bake's .vbcov in
    place, keeping .vbcov.prebeach; writes <out>.vbtile when --out is given -- the served .vbtile is never touched)
"""
import os
import shutil
import subprocess
import sys
import time

import numpy as np
from scipy import ndimage

from places import P

KM = int(sys.argv[sys.argv.index('--km') + 1]) if '--km' in sys.argv else P['km']
BAKE = os.path.join(P['dir'], 'bake', '%s%d' % (P['prefix'], KM))
OUT = sys.argv[sys.argv.index('--out') + 1] if '--out' in sys.argv else None
TOOLS = os.path.dirname(os.path.abspath(__file__))
WATER = 5
LAKE_M2 = 500000.0
NEAR_M = 1500.0
ABOVE_M = 20.0
t0 = time.time()


def log(m):
    print('[%4.0f s] %s' % (time.time() - t0, m), flush=True)


def main():
    W = int(np.fromfile(BAKE + '.vbdem', np.int32, 1, offset=8)[0])
    dem = np.memmap(BAKE + '.vbdem', np.float32, 'r', 104, (W, W))
    if not os.path.exists(BAKE + '.vbcov.prebeach'):
        shutil.copyfile(BAKE + '.vbcov', BAKE + '.vbcov.prebeach')
    cov = np.memmap(BAKE + '.vbcov', np.uint8, 'r+', 210, (2, W, W))
    wat = (np.asarray(cov[0]) >> 4) == WATER
    lab, k = ndimage.label(wat)
    log('water %.2f km2 in %d pieces' % (wat.sum() / 1e6, k))
    sizes = np.bincount(lab.ravel(), minlength=k + 1)
    objs = ndimage.find_objects(lab)
    lake_ids = [i for i in range(1, k + 1) if sizes[i] >= LAKE_M2]
    lvl = float(np.median(np.concatenate([np.asarray(dem[objs[i - 1]])[lab[objs[i - 1]] == i][::97] for i in lake_ids])))
    lake = np.isin(lab, lake_ids)
    log('the lake: %d pieces, %.2f km2, level %.2f m' % (len(lake_ids), lake.sum() / 1e6, lvl))
    # distance to the lake, at 10 m (enough for a 1.5 km test)
    G = 10
    near = ndimage.distance_transform_edt(~lake[::G, ::G]) * G <= NEAR_M
    del lake
    filled = 0
    pieces = 0
    pad = 4
    for i in range(1, k + 1):
        if sizes[i] >= LAKE_M2:
            continue
        sl = objs[i - 1]
        if sl is None:
            continue
        (y0, y1), (x0, x1) = (sl[0].start, sl[0].stop), (sl[1].start, sl[1].stop)
        cy, cx = (y0 + y1) // 2 // G, (x0 + x1) // 2 // G
        if not near[min(cy, near.shape[0] - 1), min(cx, near.shape[1] - 1)]:
            continue
        m = lab[y0:y1, x0:x1] == i
        hh = np.asarray(dem[y0:y1, x0:x1])[m]
        med = float(np.median(hh))
        if med - lvl < -0.25 or med - lvl > ABOVE_M:
            continue
        # each cell its nearest land cell's cover byte
        Y0, Y1, X0, X1 = max(0, y0 - pad), min(W, y1 + pad), max(0, x0 - pad), min(W, x1 + pad)
        c0 = np.array(cov[0, Y0:Y1, X0:X1])
        landm = (c0 >> 4) != WATER
        if not landm.any():
            continue
        _, (iy, ix) = ndimage.distance_transform_edt(~landm, return_indices=True)
        mm = np.zeros_like(landm)
        mm[y0 - Y0:y1 - Y0, x0 - X0:x1 - X0] = m
        c0[mm] = c0[iy[mm], ix[mm]]
        cov[0, Y0:Y1, X0:X1] = c0
        sh = np.array(cov[1, Y0:Y1, X0:X1])
        sh[mm] = 0
        cov[1, Y0:Y1, X0:X1] = sh
        filled += int(m.sum())
        pieces += 1
    cov.flush()
    log('filled %d pieces, %.3f km2 of beach (within %.0f m of the lake, up to %.0f m over it)' % (pieces, filled / 1e6, NEAR_M, ABOVE_M))
    if OUT:
        r = subprocess.run([os.path.join(TOOLS, 'vbtiles.exe'), BAKE + '.vbdem', BAKE + '.vbcov', OUT + '.vbtile'],
                           capture_output=True, text=True)
        log(r.stdout.strip().splitlines()[-1] if r.stdout.strip() else r.stderr)
        if r.returncode:
            return 1
    return 0


if __name__ == '__main__':
    sys.exit(main())
