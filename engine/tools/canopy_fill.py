"""THE CANOPY THE TOP-FINDER MERGED, FILLED FROM THE LIDAR'S OWN SURFACE (user 2026-10-29, the Maroon Bells: "anyway we
can make the left side look better? the bare spot?" -> "do bullet points 1-3").

At ~6.8 points a square metre (Maroon's CO_SanLuisJuanMiguel_2_2020) lpc2trees finds one top where a close spruce-fir
stand has several: the slope across Maroon Lake measured 45% canopy over 2 m (the window's surface.npz) under detected
crowns covering 12% -- green ground and scattered trees where the photograph shows forest. This lays a tree on every
LOCAL PEAK of the measured canopy surface (tahoe100_lidar's surface.npz: the highest non-ground return over the ground,
1 m, 10 cm units) that stands in canopy no detected crown covers -- its height the surface's there, tallest first, each
new crown marking its own ground covered so the next is its own peak, not the same crown again. Nothing is placed where
the lidar saw no canopy; only on LANDFIRE's forest and woodland types (not on talus, cliffs, alpine or meadow, where a
bump over 2 m is a boulder as likely as a tree), 3..60 m, inside the window's core.

    py -3 tools/canopy_fill.py --place maroon [--km 10]

Per window: trees.vbtrees -> trees.vbtrees.lidar (kept: the top-finder's own; every run starts from it), the filled set
written as trees.vbtrees. tahoe_finish merges the windows as before (delete bake/<prefix><km>.vbtrees first).
"""
import os, shutil, struct, sys

import numpy as np
from scipy.ndimage import maximum_filter
from scipy.spatial import cKDTree

from places import P
import tahoe100_lidar as L

# LANDFIRE EVT (LF2023) forest and woodland on a Rockies map -- treestream.cpp speciesAt's own list: spruce-fir dry-mesic
# and mesic-wet, aspen and aspen-mixed conifer, limber pine, lodgepole, montane mixed conifer, the streamside woodlands
FOREST = (7011, 7050, 7051, 7052, 7055, 7056, 7057, 7061, 9017, 9019, 9021, 9022)
MIN_H, MAX_H = 3.0, 60.0


def crown_r(h):
    """A drawn crown's reach for a tree of h metres (pinegen's spruce and fir: narrow, ~0.15 h), 1..3.5 m."""
    return np.clip(0.15 * h, 1.0, 3.5)


def evt_grid():
    b = open(os.path.join(P['dir'], 'bake', P['prefix'] + '.vbevt'), 'rb').read()
    w, h = struct.unpack('<ii', b[8:16])
    x0, z0, cell = struct.unpack('<3f', b[16:28])
    return np.frombuffer(b[28:28 + 2 * w * h], '<i2').reshape(h, w), x0, z0, cell


def fill(wd, ce, cn, evt):
    src, keep = os.path.join(wd, 'trees.vbtrees'), os.path.join(wd, 'trees.vbtrees.lidar')
    if not os.path.exists(keep):
        shutil.copyfile(src, keep)
    b = open(keep, 'rb').read()
    n = struct.unpack('<i', b[8:12])[0]
    a = np.frombuffer(b[12:12 + 16 * n], np.float32).reshape(n, 4)
    s = np.load(os.path.join(wd, 'surface.npz'))
    chm = s['h'].astype(np.float32) / 10.0
    e0, n1 = float(s['e0']), float(s['n1'])
    H, W = chm.shape
    # the window's forest, from the 30 m species map (world x = E - ce, z = cn - N of the BLOCK's middle)
    g, x0, z0, cell = evt
    cols = ((e0 + np.arange(W) + 0.5 - P['ce'] - x0) / cell).astype(int).clip(0, g.shape[1] - 1)
    rows = ((P['cn'] - (n1 - np.arange(H) - 0.5) - z0) / cell).astype(int).clip(0, g.shape[0] - 1)
    forest = np.isin(g[rows[:, None], cols[None, :]], FOREST)
    canopy = (chm >= 2.0) & (chm <= MAX_H) & forest
    core = np.zeros_like(canopy)
    core[L.PAD:H - L.PAD, L.PAD:W - L.PAD] = True
    # covered: within its nearest detected crown's reach
    covered = np.zeros_like(canopy)
    rr, cc = np.nonzero(canopy)
    if n:
        t = cKDTree(a[:, :2].astype(np.float64))
        d, k = t.query(np.c_[cc + 0.5, rr + 0.5], distance_upper_bound=4.0)
        hit = np.isfinite(d)
        reach = np.zeros(len(d), np.float32)
        reach[hit] = np.maximum(a[k[hit], 3], crown_r(a[k[hit], 2]))
        covered[rr[hit & (d <= reach)], cc[hit & (d <= reach)]] = True
    before = (covered & canopy & core).sum() / max(1, (canopy & core).sum())
    # the peaks: a cell the highest within 2 m, in uncovered canopy, 3..60 m -- tallest first
    peak = (chm == maximum_filter(chm, size=5)) & canopy & ~covered & core & (chm >= MIN_H)
    pr, pc = np.nonzero(peak)
    order = np.argsort(-chm[pr, pc])
    new = []
    for i in order:
        r, c = int(pr[i]), int(pc[i])
        if covered[r, c]:
            continue
        h = float(chm[r, c])
        rad = float(crown_r(h))
        q = int(np.ceil(rad))
        r0, r1, c0, c1 = max(0, r - q), min(H, r + q + 1), max(0, c - q), min(W, c + q + 1)
        yy, xx = np.ogrid[r0 - r:r1 - r, c0 - c:c1 - c]
        covered[r0:r1, c0:c1] |= (yy * yy + xx * xx) <= rad * rad
        new.append((c + 0.5, r + 0.5, h, max(0.8, 0.8 * rad)))
    after = (covered & canopy & core).sum() / max(1, (canopy & core).sum())
    out = np.concatenate([a, np.array(new, np.float32).reshape(-1, 4)]) if new else a
    with open(src + '.part', 'wb') as f:
        f.write(b'VBTREE1\0' + struct.pack('<i', len(out)) + out.astype(np.float32).tobytes())
    os.replace(src + '.part', src)
    print('%s: %d lidar tops + %d canopy peaks; forest canopy covered %.0f%% -> %.0f%%' %
          (os.path.basename(wd), n, len(new), 100 * before, 100 * after), flush=True)


def main():
    evt = evt_grid()
    for i, j, ce, cn in L.windows():
        wd = os.path.join(L.WORK, 'win_%d_%d' % (i, j))
        if os.path.exists(os.path.join(wd, 'surface.npz')) and os.path.exists(os.path.join(wd, 'trees.vbtrees')):
            fill(wd, ce, cn, evt)


if __name__ == '__main__':
    main()
