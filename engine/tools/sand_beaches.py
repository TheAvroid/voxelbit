"""THE LAKE'S BEACHES SAND (user 2026-10-29, Trinity Lake: "can you make the beaches sandy beaches. not grass, dirt, or
stone").

A reservoir's beach is its drawdown band: the ground between the water (the lidar's hydro-flattened level, 714.0 m at
Trinity) and the full-pool line (722 m), bare of plants because the lake covers it every spring. Every land cell of it
-- above the level, under level + BAND_M (the top edge wandering +-EDGE_M on a noise so it is no contour line), within
NEAR_M of the lake -- becomes the cover's beach class (9: the engine's smooth Sand, no blade, moss or litter), its
rock too. Then what stood on it goes: trees and shrubs on it dropped, the rock raster's cells on it emptied and the
rocks re-split into boulders and outcrops (rock2boulders, vbpack), the tiles packed.

    py -3 tools/sand_beaches.py --place trinity [--km 20] [--publish]
       (backs up the bake's .vbcov/.vbtrees/.vbshrubs/.vbboulders/.vboutcrops as .presand once; --publish swaps the
        new tiles in and republishes -- only with no v1.exe running)
"""
import os
import shutil
import struct
import subprocess
import sys
import time

import numpy as np
from scipy import ndimage

TOOLS = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, TOOLS)
from places import P
import naturalize

KM = int(sys.argv[sys.argv.index('--km') + 1]) if '--km' in sys.argv else P['km']
BAKE = os.path.join(P['dir'], 'bake', '%s%d' % (P['prefix'], KM))
W = KM * 1000
WATER, BEACH = 5, 9
LAKE_M2 = 500000.0
BAND_M, EDGE_M = 9.0, 0.6
NEAR_M = 1500.0
G = 4                      # the lake's distance, at 4 m
ROWS = 1000


def log(m):
    print('[%s] %s' % (time.strftime('%H:%M:%S'), m), flush=True)


def main():
    for x in ('.vbcov', '.vbtrees', '.vbshrubs', '.vbboulders', '.vboutcrops'):
        if not os.path.exists(BAKE + x + '.presand'):
            shutil.copyfile(BAKE + x, BAKE + x + '.presand')
    dem = np.memmap(BAKE + '.vbdem', np.float32, 'r', 104, (W, W))
    cov = np.memmap(BAKE + '.vbcov', np.uint8, 'r+', 210, (2, W, W))
    # the lake: the big water pieces, at G m
    wg = (np.asarray(cov[0, ::G, ::G]) >> 4) == WATER
    lab, k = ndimage.label(wg)
    sizes = np.bincount(lab.ravel(), minlength=k + 1) * G * G
    big = np.nonzero(sizes >= LAKE_M2)[0]
    big = big[big > 0]
    lake = np.isin(lab, big)
    lvl = float(np.median(np.asarray(dem[::G, ::G])[lake]))
    near = ndimage.distance_transform_edt(~lake) * G <= NEAR_M
    log('the lake: %d pieces, %.1f km2, level %.2f m; beach up to %.1f m (+-%.1f)' % (len(big), lake.sum() * G * G / 1e6,
                                                                                    lvl, lvl + BAND_M, EDGE_M))
    total = 0
    for j0 in range(0, W, ROWS):
        j1 = min(W, j0 + ROWS)
        h = np.asarray(dem[j0:j1])
        c = np.array(cov[0, j0:j1])
        nr = near[j0 // G:(j1 + G - 1) // G].repeat(G, 0)[:j1 - j0].repeat(G, 1)[:, :W]
        if not nr.any():
            continue
        X, Z = np.meshgrid(np.arange(W, dtype=np.float64), np.arange(j0, j1, dtype=np.float64))
        top = lvl + BAND_M + EDGE_M * 2.0 * np.clip(naturalize.fbm(X, Z, 40.0, 97), -0.5, 0.5)
        b = nr & ((c >> 4) != WATER) & (h >= lvl - 0.25) & (h <= top)
        if b.any():
            c[b] = np.uint8(BEACH << 4) | (c[b] & 15)
            cov[0, j0:j1] = c
            total += int(b.sum())
    cov.flush()
    log('beaches: %.2f km2 of sand' % (total / 1e6))
    # what stood on them
    for ext in ('.vbtrees', '.vbshrubs'):
        b = open(BAKE + ext + '.presand', 'rb').read()
        n = struct.unpack('<i', b[8:12])[0]
        a = np.frombuffer(b[12:12 + 16 * n], np.float32).reshape(n, 4)
        x = np.clip(a[:, 0].astype(np.int64), 0, W - 1)
        z = np.clip(a[:, 1].astype(np.int64), 0, W - 1)
        on = (np.asarray(cov[0])[z, x] >> 4) == BEACH
        keep = a[~on]
        with open(BAKE + ext + '.part', 'wb') as f:
            f.write(b'VBTREE1\0' + struct.pack('<i', len(keep)) + keep.tobytes())
        os.replace(BAKE + ext + '.part', BAKE + ext)
        log('%s: %d on the sand dropped, %d kept' % (ext, int(on.sum()), len(keep)))
    rocks(cov)
    r = subprocess.run([os.path.join(TOOLS, 'vbtiles.exe'), BAKE + '.vbdem', BAKE + '.vbcov', BAKE + '_sand.vbtile'],
                       capture_output=True, text=True)
    log(r.stdout.strip().splitlines()[-1] if r.stdout.strip() else r.stderr)
    if r.returncode:
        return 1
    if '--publish' in sys.argv:
        if 'v1.exe' in subprocess.run(['tasklist', '/FI', 'IMAGENAME eq v1.exe'], capture_output=True, text=True).stdout:
            log('the game is running -- NOT published; swap %s_sand.vbtile in and publish after it closes' % BAKE)
            return 0
        os.replace(BAKE + '_sand.vbtile', BAKE + '.vbtile')
        r = subprocess.run([sys.executable, os.path.join(TOOLS, 'mapserve.py'), 'publish', '%s%d' % (P['prefix'], KM),
                            '--from', BAKE], capture_output=True, text=True)
        log(r.stdout.strip().splitlines()[-1] if r.stdout.strip() else r.stderr)
    return 0


def rocks(cov):
    """The rock raster's cells on the sand (or in the water) emptied, then rock2boulders and vbpack as every bake."""
    f = open(BAKE + '.vbrocks', 'rb')
    h = f.read(32)
    assert h[:8] == b'VBROCKS1'
    x0, z0, cell, tc, tx, ty = struct.unpack('<3f3i', h[8:32])
    offs = np.frombuffer(f.read(8 * tx * ty), np.int64)
    out = BAKE + '.vbrocks'
    newOff = np.zeros(tx * ty, np.int64)
    gone = 0
    TM = tc * cell
    c0 = np.asarray(cov[0])
    with open(out + '.part', 'wb') as fo:
        fo.write(h)
        fo.write(b'\0' * (8 * tx * ty))
        for k in np.nonzero(offs)[0]:
            f.seek(int(offs[k]))
            b = f.read(tc * tc * 3)
            hh = np.frombuffer(b[:tc * tc * 2], np.uint16).reshape(tc, tc).copy()
            ee = np.frombuffer(b[tc * tc * 2:], np.uint8).reshape(tc, tc).copy()
            j0, i0 = divmod(int(k), tx)
            zi = np.clip((z0 + j0 * TM + (np.arange(tc) + 0.5) * cell + W / 2).astype(np.int64), 0, W - 1)
            xi = np.clip((x0 + i0 * TM + (np.arange(tc) + 0.5) * cell + W / 2).astype(np.int64), 0, W - 1)
            m = np.isin(c0[np.ix_(zi, xi)] >> 4, (WATER, BEACH)) & (hh > 0)
            if m.any():
                gone += int(m.sum())
                hh[m], ee[m] = 0, 0
            if not hh.any():
                continue
            newOff[k] = fo.tell()
            fo.write(hh.tobytes())
            fo.write(ee.tobytes())
        fo.seek(32)
        fo.write(newOff.tobytes())
    f.close()
    os.replace(out + '.part', out)
    log('rocks: %d rock cells on the sand or in the water emptied' % gone)
    r = subprocess.run([os.path.join(TOOLS, 'rock2boulders.exe'), out, BAKE + '_split'], capture_output=True, text=True)
    log('rock2boulders exit %d' % r.returncode)
    if r.returncode:
        raise SystemExit(r.stderr)
    os.replace(BAKE + '_split.vbboulders', BAKE + '.vbboulders')
    r = subprocess.run([os.path.join(TOOLS, 'vbpack.exe'), BAKE + '_split.vboutcrops', BAKE + '.vboutcrops'],
                       capture_output=True, text=True)
    log('vbpack exit %d' % r.returncode)
    os.remove(BAKE + '_split.vboutcrops')


if __name__ == '__main__':
    sys.exit(main())
