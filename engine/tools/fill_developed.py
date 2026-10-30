"""THE TOWNS' AND FIELDS' GROUND GROWN BACK TO FOREST, FROM REAL LIDAR (user 2026-10-29, Trinity Lake, a screenshot of
the open valley at the lake's north end: "this space seems to empty. can you fill it in with trees?").

naturalize.py made the developed ground natural (Trinity Center, its airstrip and ranch fields, the marinas, the roads)
-- its cover meadow and bare, its planted trees dropped (tahoe_finish) -- so those valleys stood empty. Here every 60 m
tile on that ground (naturalize.dev_at: LANDFIRE's developed, urban and farm squares), dry and above the drawdown
beach (LAKE_M over the lake's level), with fewer trees than the real forest round it, is TOPPED UP by copying one real
lidar forest tile into it (turned and mirrored at random) -- never a scatter:
  donors   the densest quarter of the wild (naturalize.wild_at), pure-forest (naturalize.FOREST), dry tiles within
           DONOR_DZ m of the target ground's height band
  plants   a copied tree lands only in a gap (no tree within TREE_GAP m), a shrub only where nothing is within SHRUB_GAP
  ground   the donor's cover bytes (its forest floor) over the tile's meadow, bare and dry cells -- never rock or water
Species: the engine's naturalCode already gives a town's square the woods round it.

    py -3 tools/fill_developed.py --place trinity [--km 20] [--publish]
       (backs up the bake's .vbtrees/.vbshrubs/.vbcov as .predev once; writes <bake>_dev.vbtile; --publish swaps it in
        and republishes -- only with no v1.exe running)
"""
import os
import shutil
import struct
import subprocess
import sys
import time

import numpy as np
from scipy.spatial import cKDTree

TOOLS = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, TOOLS)
from places import P, NAME
import naturalize

KM = int(sys.argv[sys.argv.index('--km') + 1]) if '--km' in sys.argv else P['km']
BAKE = os.path.join(P['dir'], 'bake', '%s%d' % (P['prefix'], KM))
W = KM * 1000
OFF = (W - 1) / 2.0        # file sample grid -> world metres
CE, CN = P['ce'], P['cn']
T = 60                     # a tile, m
TREE_GAP, SHRUB_GAP = 2.5, 1.0
DONOR_Q = 0.75
DONOR_DZ = 250.0
LAKE_M = 9.0               # (Trinity's 714 m summer level to its 722 m full pool: the drawdown beach stays bare)
WATER, ROCK = 5, 3
SOFT = (2, 6, 7)           # meadow, bare, dry: the ground a forest floor replaces


def log(m):
    print('[%s] %s' % (time.strftime('%H:%M:%S'), m), flush=True)


def recs(p):
    b = open(p, 'rb').read()
    n = struct.unpack('<i', b[8:12])[0]
    return np.frombuffer(b[12:12 + 16 * n], np.float32).reshape(n, 4).copy()


def write_recs(p, a):
    with open(p + '.part', 'wb') as f:
        f.write(b'VBTREE1\0' + struct.pack('<i', len(a)) + a.astype(np.float32).tobytes())
    os.replace(p + '.part', p)


def turn(block, rot, mir):
    """A T x T grid [v, u] turned as the plants are: u -> T - u if mir, then (u, v) -> (v, T - u) rot times."""
    b = block[:, ::-1] if mir else block
    for _ in range(rot):
        b = b.T[::-1]
    return b


def main():
    for x in ('.vbtrees', '.vbshrubs', '.vbcov'):
        if not os.path.exists(BAKE + x + '.predev'):
            shutil.copyfile(BAKE + x, BAKE + x + '.predev')
    naturalize.set_dem(BAKE + '.vbdem')
    eb = open(naturalize.EVT, 'rb').read()
    ew, eh, ex0, ez0, ec = struct.unpack('<ii3f', eb[8:28])
    ecode = np.frombuffer(eb[28:28 + 2 * ew * eh], np.int16).reshape(eh, ew)

    def code_at(E, N):   # LANDFIRE's own code (UTM E, N; the file's x0, z0 are world metres)
        i = np.clip(((E - CE - ex0) / ec).astype(np.int64), 0, ew - 1)
        j = np.clip(((CN - N - ez0) / ec).astype(np.int64), 0, eh - 1)
        return ecode[j, i]
    dem =np.memmap(BAKE + '.vbdem', np.float32, 'r', 104, (W, W))
    cov = np.memmap(BAKE + '.vbcov', np.uint8, 'r+', 210, (2, W, W))
    lay = {'trees': recs(BAKE + '.vbtrees.predev'), 'shrubs': recs(BAKE + '.vbshrubs.predev')}
    nx = W // T
    # the lake's level: the commonest water height
    wsamp = np.asarray(cov[0, ::50, ::50]) >> 4 == WATER
    lvl = float(np.median(np.asarray(dem[::50, ::50])[wsamp])) if wsamp.any() else -1e9
    log('lake level %.1f m; beaches kept below %.1f m' % (lvl, lvl + LAKE_M))
    # every tile: its counts, height, and state at its centre and corners
    def counts(a):
        ti = np.clip(((a[:, 0] - OFF + W / 2) // T).astype(np.int64), 0, nx - 1)
        tj = np.clip(((a[:, 1] - OFF + W / 2) // T).astype(np.int64), 0, nx - 1)
        H = np.zeros((nx, nx), np.int64)
        np.add.at(H, (tj, ti), 1)
        return H, ti, tj
    CT, tiT, tjT = counts(lay['trees'])
    CS, tiS, tjS = counts(lay['shrubs'])
    gj, gi = np.mgrid[0:nx, 0:nx]
    h = np.asarray(dem[T // 2::T, T // 2::T])[:nx, :nx]
    pts = ((0.5, 0.5), (0.05, 0.05), (0.95, 0.05), (0.05, 0.95), (0.95, 0.95))
    wet = np.zeros((nx, nx), bool)
    dev = np.zeros((nx, nx), np.int32)
    forest = np.ones((nx, nx), bool)
    for fx, fy in pts:
        px, pz = (gi * T + fx * T).astype(np.int64), (gj * T + fy * T).astype(np.int64)
        wet |= (np.asarray(cov[0])[np.minimum(pz, W - 1), np.minimum(px, W - 1)] >> 4) == WATER
        E, N = CE + px - W / 2, CN - (pz - W / 2)
        dev += naturalize.dev_at(E, N)
        forest &= np.isin(code_at(E, N), naturalize.FOREST)
    Ec, Nc = CE + (gi + 0.5) * T - W / 2, CN - ((gj + 0.5) * T - W / 2)
    wild = naturalize.wild_at(Ec, Nc)
    target = (dev >= 2) & ~wet & (h > lvl + LAKE_M)
    donor = forest & wild & ~wet & ~(dev > 0)
    tz = h[target]
    band = donor & (h >= tz.min() - DONOR_DZ) & (h <= tz.max() + DONOR_DZ) if tz.size else donor
    cut = np.quantile(CT[band], DONOR_Q)
    dons = np.argwhere(band & (CT >= cut))
    want_t, want_s = np.median(CT[band & (CT >= cut)]), np.median(CS[band & (CT >= cut)])
    log('%d developed tiles off the beach; %d donor tiles (the densest quarter of the wild forest: %.0f trees, %.0f '
        'shrubs a tile = %.0f crowns a hectare)' % (int(target.sum()), len(dons), want_t, want_s, want_t / (T * T / 1e4)))
    todo = np.argwhere(target & (CT < want_t))
    log('%d of them thinner than that' % len(todo))
    # records by tile, for the copy
    byTile = {}
    for name, ti, tj in (('trees', tiT, tjT), ('shrubs', tiS, tjS)):
        key = tj * nx + ti
        order = np.argsort(key, kind='stable')
        byTile[name] = (order, key[order])
    rng = np.random.default_rng(20261029)
    new = {'trees': [], 'shrubs': []}
    soft = 0
    for (j, i) in todo:
        sj, si = dons[rng.integers(len(dons))]
        rot, mir = int(rng.integers(4)), bool(rng.integers(2))
        for name in ('trees', 'shrubs'):
            order, ks = byTile[name]
            kk = sj * nx + si
            lo, hi = np.searchsorted(ks, kk), np.searchsorted(ks, kk, side='right')
            if hi <= lo:
                continue
            r = lay[name][order[lo:hi]]
            u = r[:, 0].astype(np.float64) - OFF + W / 2 - si * T
            v = r[:, 1].astype(np.float64) - OFF + W / 2 - sj * T
            if mir:
                u = T - u
            for _ in range(rot):
                u, v = v, T - u
            o = r.copy()
            o[:, 0] = (i * T + u - W / 2 + OFF).astype(np.float32)
            o[:, 1] = (j * T + v - W / 2 + OFF).astype(np.float32)
            new[name].append(o)
        # the forest floor under them
        src = turn(np.array(cov[0, sj * T:(sj + 1) * T, si * T:(si + 1) * T]), rot, mir)
        dst = np.array(cov[0, j * T:(j + 1) * T, i * T:(i + 1) * T])
        hh = np.asarray(dem[j * T:(j + 1) * T, i * T:(i + 1) * T])
        m = np.isin(dst >> 4, SOFT) & ((src >> 4) != WATER) & (hh > lvl + LAKE_M)
        dst[m] = src[m]
        cov[0, j * T:(j + 1) * T, i * T:(i + 1) * T] = dst
        soft += int(m.sum())
    cov.flush()
    log('forest floor laid on %.2f km2 of meadow and bare ground' % (soft / 1e6))
    treesKD = cKDTree(lay['trees'][:, :2])
    shrubsKD = cKDTree(lay['shrubs'][:, :2])
    for name in ('trees', 'shrubs'):
        if not new[name]:
            continue
        o = np.concatenate(new[name])
        x = np.clip((o[:, 0] - OFF + W / 2).astype(np.int64), 0, W - 1)
        z = np.clip((o[:, 1] - OFF + W / 2).astype(np.int64), 0, W - 1)
        keep = ((np.asarray(cov[0])[z, x] >> 4) != WATER) & (np.asarray(dem)[z, x] > lvl + LAKE_M)
        keep &= (o[:, 0] >= 0) & (o[:, 0] < W) & (o[:, 1] >= 0) & (o[:, 1] < W)   # (the block's own squares only)
        if name == 'trees':
            d, _ = treesKD.query(o[:, :2], k=1, distance_upper_bound=TREE_GAP)
            keep &= ~np.isfinite(d)
        else:
            d1, _ = treesKD.query(o[:, :2], k=1, distance_upper_bound=SHRUB_GAP)
            d2, _ = shrubsKD.query(o[:, :2], k=1, distance_upper_bound=SHRUB_GAP)
            keep &= ~np.isfinite(d1) & ~np.isfinite(d2)
        lay[name] = np.concatenate([lay[name], o[keep]])
        log('%s: %d copied into the gaps (of %d offered) -> %d' % (name, int(keep.sum()), len(o), len(lay[name])))
    write_recs(BAKE + '.vbtrees', lay['trees'])
    write_recs(BAKE + '.vbshrubs', lay['shrubs'])
    r = subprocess.run([os.path.join(TOOLS, 'vbtiles.exe'), BAKE + '.vbdem', BAKE + '.vbcov', BAKE + '_dev.vbtile'],
                       capture_output=True, text=True)
    log(r.stdout.strip().splitlines()[-1] if r.stdout.strip() else r.stderr)
    if r.returncode:
        return 1
    if '--publish' in sys.argv:
        if 'v1.exe' in subprocess.run(['tasklist', '/FI', 'IMAGENAME eq v1.exe'], capture_output=True, text=True).stdout:
            log('the game is running -- NOT published; rerun with --publish after it closes (or swap %s_dev.vbtile in)' % BAKE)
            return 0
        if os.path.exists(BAKE + '.vbtile'):
            os.replace(BAKE + '.vbtile', BAKE + '.vbtile.predev')
        os.replace(BAKE + '_dev.vbtile', BAKE + '.vbtile')
        r = subprocess.run([sys.executable, os.path.join(TOOLS, 'mapserve.py'), 'publish', '%s%d' % (P['prefix'], KM),
                            '--from', BAKE], capture_output=True, text=True)
        log(r.stdout.strip().splitlines()[-1] if r.stdout.strip() else r.stderr)
    return 0


if __name__ == '__main__':
    sys.exit(main())
