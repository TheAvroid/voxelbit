"""A DESERT'S FALSE WATER, MADE GROUND (user 2026-11-23, the Sonoran Superstitions: the bake's lidar tree step kept 0 of
~260,000 tops a window -- 41,239 of them dropped "on water" -- and the cover called 3.4% of the 10 km water: the NAIP
classifier's NDWI reads the bajada's dark desert pavement, varnished rock and cliff shadow as water, 98% of it on slopes of
0.02-0.15, where no water lies. Drawn, it would be lake sheets over the hillsides).

Kept as WATER: flat (slope < kFlat) connected bodies of kMinM2 or more -- a real pond or tank (the largest on sup10:
72,500 m2, the south edge's golf ponds). Everything else the cover calls water takes the whole cover byte (class and
shade) of the NEAREST real ground cell. Applied to the place's bake cover and to every lidar window's ground.vbcov (the
tree step reads its own copy).

    py -3 desert_water.py --place superstition [--dry]
    py -3 desert_water.py --place superstition --undo
Undo: <bake>.desertwater-undo.npz (+ one per window). Refuses while a game has the map open.
"""
import os
import subprocess
import sys
import time

import numpy as np
from scipy import ndimage

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from places import P  # noqa: E402

KM = int(sys.argv[sys.argv.index('--km') + 1]) if '--km' in sys.argv else P['km']
BAKE = P['dir'] + '/bake/%s%d' % (P['prefix'], KM)
TREES = P['dir'] + '/trees'
kFlat = 0.02      # a real water body's surface: flat
kMinM2 = 5000.0   # ...and this big at least
kWater = 5


def log(s):
    print(time.strftime('[%H:%M:%S] ') + s, flush=True)


def game_running():
    r = subprocess.run(['powershell', '-NoProfile', '-Command',
                        "Get-CimInstance Win32_Process -Filter \"Name='v1.exe'\" | ForEach-Object { $_.CommandLine }"],
                       capture_output=True, text=True)
    name = os.path.basename(BAKE).lower()
    return any(name in ln.lower() for ln in r.stdout.splitlines())


def fix(cov_path, dem_path, cov_hdr, dem_hdr, dry, undo_path):
    sz = os.path.getsize(cov_path)
    n = int(round(((sz - cov_hdr) / 2) ** 0.5))
    cov = np.memmap(cov_path, np.uint8, 'r' if dry else 'r+', cov_hdr, (2, n, n))
    c8 = np.asarray(cov[0])
    water = (c8 >> 4) == kWater
    if not water.any():
        log('%s: no water' % os.path.basename(cov_path))
        return
    dem = np.memmap(dem_path, np.float32, 'r', dem_hdr, (n, n))
    h = np.asarray(dem).astype(np.float32)
    gy, gx = np.gradient(h)
    flat = water & (np.hypot(gx, gy) < kFlat)
    lab, nl = ndimage.label(flat)
    area = ndimage.sum(flat, lab, np.arange(1, nl + 1))
    keepL = np.zeros(nl + 1, bool)
    keepL[1:] = area >= kMinM2
    keepFlat = keepL[lab]
    # a kept body's own slope fringe (its shore cells, a metre or two) stays water with it
    keep = water & ndimage.binary_dilation(keepFlat, iterations=3)
    false_ = water & ~keep
    log('%s: %d x %d, water %.2f%% -> kept %.2f%% (%d bodies >= %.0f m2 flat), made ground %.2f%%' %
        (os.path.basename(cov_path), n, n, 100 * water.mean(), 100 * keep.mean(), int(keepL.sum()), kMinM2,
         100 * false_.mean()))
    if dry or not false_.any():
        return
    # the nearest real ground's byte (not water, not a false-water cell)
    _, (iy, ix) = ndimage.distance_transform_edt(water, return_distances=True, return_indices=True)
    idx = np.nonzero(false_)
    new = c8[iy[idx], ix[idx]]
    np.savez(undo_path, n=n, cells=(idx[0].astype(np.int64) * n + idx[1]), old=c8[idx])
    flat8 = cov[0].reshape(-1)
    flat8[idx[0].astype(np.int64) * n + idx[1]] = new
    cov.flush()
    del cov


def main():
    dry = '--dry' in sys.argv
    if not dry and game_running():
        sys.exit('desert_water: the game has this map open -- close it first.')
    jobs = [(BAKE + '.vbcov', BAKE + '.vbdem', BAKE + '.desertwater-undo.npz')]
    if os.path.isdir(TREES):
        for w in sorted(os.listdir(TREES)):
            g = os.path.join(TREES, w)
            if os.path.exists(os.path.join(g, 'ground.vbcov')) and os.path.exists(os.path.join(g, 'ground.vbdem')):
                jobs.append((os.path.join(g, 'ground.vbcov'), os.path.join(g, 'ground.vbdem'),
                             os.path.join(g, 'ground.desertwater-undo.npz')))
    for cov, dem, undo in jobs:
        if not dry and os.path.exists(undo):
            log('%s: already done -- --undo first' % cov)
            continue
        fix(cov, dem, 210, 104, dry, undo)
    log('done%s' % (' (dry)' if dry else ''))


def undo():
    if game_running():
        sys.exit('desert_water: the game has this map open -- close it first.')
    pairs = [(BAKE + '.vbcov', BAKE + '.desertwater-undo.npz')]
    if os.path.isdir(TREES):
        for w in sorted(os.listdir(TREES)):
            g = os.path.join(TREES, w)
            pairs.append((os.path.join(g, 'ground.vbcov'), os.path.join(g, 'ground.desertwater-undo.npz')))
    for cov_path, u in pairs:
        if not os.path.exists(u):
            continue
        with np.load(u) as z:
            n, cells, old = int(z['n']), z['cells'], z['old']
        cov = np.memmap(cov_path, np.uint8, 'r+', 210, (2, n, n))
        cov[0].reshape(-1)[cells] = old
        cov.flush()
        del cov
        os.rename(u, u + time.strftime('.used-%H%M%S'))
        log('%s: undone (%d cells)' % (cov_path, len(cells)))


if __name__ == '__main__':
    if '--undo' in sys.argv:
        undo()
    else:
        main()
