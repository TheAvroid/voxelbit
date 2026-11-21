"""WATER ONLY WHERE WATER CAN LIE (user 2026-11-17: "the water/rivers are still glitching... adding flat pngs above the map"
+ "theres holes in the road").

    py -3 tools/water_fix.py --place smokies --km 50 [--dry-run]
    py -3 tools/water_fix.py --place smokies --km 50 --undo

The cover's water class (5) is the photograph's: besides the lakes and rivers it is every shadow, dark roof and wet
patch of asphalt -- and the engine gives each patch of it a level and a bed. On a slope that is a flat sheet hanging
over the hillside (ClipGround's level rule, worse at the coarse clip levels); on a road it is a pit. Three rules:

  1. a water cell on ground steeper than kSteep (the DEM's own slope over 3 m) is not water -- a lake's and a river's
     surface is flat in the DEM; what lies on a hillside or a canyon wall is a shadow;
  2. a small body (< kLakeM2) whose ground is not level (its DEM spans more than kPondRangeM) is not a pond;
  3. a small body touching a road (class 12, 2 m) is the road's wet shine.
What is left of a body after rule 1, under kSpeckM2, goes too. Each removed cell takes the cover of the nearest ground
that is not water. Undo: <bake>.waterfix-undo.npz; the .vbtile rebuilt. Refuses while v1.exe runs.
"""
import os, subprocess, sys
import numpy as np

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from places import P, NAME

KM = int(sys.argv[sys.argv.index('--km') + 1]) if '--km' in sys.argv else P['km']
W = KM * 1000
BAKE = P['dir'] + '/bake/%s%d' % (P['prefix'], KM)
TOOLS = os.path.dirname(os.path.abspath(__file__))
UNDO = BAKE + '.waterfix-undo.npz'
TILE, PAD = 2000, 200
kSteep = 0.25          # rise over run: ~14 degrees
kLakeM2 = 4000
kPondRangeM = 0.8
# A PLACE WITH NO RIVERS (places.py flat_water -- Bryce, 2026-11-20): every body, big or small, must lie level -- the lidar's
# DEM is hydro-flattened, so a real pond's ground is flat; Bryce's 21 ha "lakes" tilting 10 m were shaded meadow and sage
# in the photograph (and the shore sand ringed them). Off where a river runs: a long river falls along its length
kFlatStdM = 0.15   # (a real pond's 1 m DEM is flat to a few cm; Bryce's fakes ran 0.3-4 m)
FLAT_WATER = bool(P.get('flat_water'))
kSpeckM2 = 60


def log(s):
    print(s, flush=True)


def game_running():
    """The map's .vbtile in use -- a game streaming THIS map (another map's game, a shader warm-up, a test: not). Windows
    will not rename a file another process has open, so a rename there and back is the test (user 2026-11-20: "so I cant
    open ui.bat while you keep working?" -- any v1.exe used to stop every pass)"""
    t = BAKE + '.vbtile'
    if not os.path.exists(t):
        return False
    try:
        os.rename(t, t + '.chk')
        os.rename(t + '.chk', t)
        return False
    except PermissionError:
        return True


def retile():
    r = subprocess.run([os.path.join(TOOLS, 'vbtiles.exe'), BAKE + '.vbdem', BAKE + '.vbcov', BAKE + '.vbtile.part'],
                       capture_output=True, text=True)
    log('vbtiles exit %d %s' % (r.returncode, (r.stdout.strip().splitlines() or [''])[-1]))
    if r.returncode:
        sys.exit(r.stderr[-2000:])
    os.replace(BAKE + '.vbtile.part', BAKE + '.vbtile')


def main():
    from scipy import ndimage
    dry = '--dry-run' in sys.argv
    if '--undo' in sys.argv:
        if game_running():
            sys.exit('water_fix: the game is running -- close it first.')
        with np.load(UNDO) as u:
            cells, old = u['cells'], u['old']
        cov = np.memmap(BAKE + '.vbcov', np.uint8, 'r+', 210, (2, W, W))
        cov[0].reshape(-1)[cells] = old
        cov.flush()
        del cov
        os.remove(UNDO)
        log('water_fix: undone (%d cells)' % len(cells))
        retile()
        return
    if not dry and game_running():
        sys.exit('water_fix: the game is running -- it streams this map from the .vbtile this rewrites. Close it first.')
    if not dry and os.path.exists(UNDO):
        sys.exit('water_fix: already applied -- --undo first')
    cov = np.memmap(BAKE + '.vbcov', np.uint8, 'r' if dry else 'r+', 210, (2, W, W))
    dem = np.memmap(BAKE + '.vbdem', np.float32, 'r', 104, (W, W))
    cells, olds = [], []
    n1 = n2 = n3 = n4 = n5 = 0
    for j0 in range(0, W, TILE):
        for i0 in range(0, W, TILE):
            a0, b0 = max(0, j0 - PAD), max(0, i0 - PAD)
            a1, b1 = min(W, j0 + TILE + PAD), min(W, i0 + TILE + PAD)
            c = np.asarray(cov[0, a0:a1, b0:b1])
            cls = c >> 4
            water = cls == 5
            if not water.any():
                continue
            h = np.asarray(dem[a0:a1, b0:b1], np.float32)
            # the slope over 3 m (a lidar DEM's own 1 m noise is not a slope)
            hs = ndimage.uniform_filter(h, 3)
            gz, gx = np.gradient(hs)
            steep = np.hypot(gx, gz) > kSteep
            kill = water & steep                                     # rule 1
            r1 = int(kill.sum())
            lab, nl = ndimage.label(water)
            idx = np.arange(1, nl + 1)
            sizes = ndimage.sum(water, lab, idx)
            # (a body cut by the pad's edge is bigger than it looks here: left to rule 1 alone)
            edge = np.zeros(nl + 1, bool)
            for s in (lab[0], lab[-1], lab[:, 0], lab[:, -1]):
                edge[np.unique(s)] = True
            small = (sizes < kLakeM2) & ~edge[1:]
            if small.any():
                rng = ndimage.maximum(h, lab, idx) - ndimage.minimum(h, lab, idx)
                road = ndimage.binary_dilation(cls == 12, iterations=2)
                onroad = ndimage.maximum(road, lab, idx) > 0
                bad2 = small & (rng > kPondRangeM)
                bad3 = small & onroad & ~bad2
                lut = np.zeros(nl + 1, bool)
                lut[1:] = bad2 | bad3
                k23 = lut[lab] & water
                n2 += int((np.isin(lab, idx[bad2]) & water)[j0 - a0:j0 - a0 + TILE, i0 - b0:i0 - b0 + TILE].sum()) if bad2.any() else 0
                n3 += int((np.isin(lab, idx[bad3]) & water)[j0 - a0:j0 - a0 + TILE, i0 - b0:i0 - b0 + TILE].sum()) if bad3.any() else 0
                kill |= k23
            # rule 4 (flat_water places): a body of any size whose ground is not level -- judged where it fits whole (a pad side
            # that is the MAP's edge does not cut it)
            if FLAT_WATER:
                cut = np.zeros(nl + 1, bool)
                for s_, inner in ((lab[0], a0 > 0), (lab[-1], a1 < W), (lab[:, 0], b0 > 0), (lab[:, -1], b1 < W)):
                    if inner:
                        cut[np.unique(s_)] = True
                big = ~cut[1:]   # (every size: the small ones' 0.8 m range let 0.5 m-deviation fakes through)
                if big.any():
                    sd = np.asarray(ndimage.standard_deviation(h, lab, idx))
                    bad4 = big & (sd > kFlatStdM)
                    if bad4.any():
                        lut4 = np.zeros(nl + 1, bool)
                        lut4[1:] = bad4
                        k4 = lut4[lab] & water & ~kill
                        n5 += int(k4[j0 - a0:j0 - a0 + TILE, i0 - b0:i0 - b0 + TILE].sum())
                        kill |= k4
            # what is left in specks -- of a body after rule 1, or a speck all along (the engine draws a puddle under its
            # kPuddleM2 as a DRY PIT: the holes in the roads)
            if True:
                rest = water & ~kill
                lab2, nl2 = ndimage.label(rest)
                if nl2:
                    idx2 = np.arange(1, nl2 + 1)
                    sz2 = ndimage.sum(rest, lab2, idx2)
                    edge2 = np.zeros(nl2 + 1, bool)
                    for s in (lab2[0], lab2[-1], lab2[:, 0], lab2[:, -1]):
                        edge2[np.unique(s)] = True
                    lut2 = np.zeros(nl2 + 1, bool)
                    lut2[1:] = (sz2 < kSpeckM2) & ~edge2[1:]
                    sp = lut2[lab2] & rest
                    n4 += int(sp[j0 - a0:j0 - a0 + TILE, i0 - b0:i0 - b0 + TILE].sum())
                    kill |= sp
            core = np.zeros(c.shape, bool)
            core[j0 - a0:j0 - a0 + min(TILE, W - j0), i0 - b0:i0 - b0 + min(TILE, W - i0)] = True
            n1 += int((water & steep & core).sum())
            kill &= core
            if not kill.any():
                continue
            # each takes the nearest ground that is not water
            _, (ni, nj) = ndimage.distance_transform_edt(water, return_indices=True)
            jj, ii = np.nonzero(kill)
            src = c[ni[jj, ii], nj[jj, ii]]
            ok = (src >> 4) != 5
            jj, ii, src = jj[ok], ii[ok], src[ok]
            cells.append((jj.astype(np.int64) + a0) * W + (ii.astype(np.int64) + b0))
            olds.append(c[jj, ii])
            if not dry:
                c2 = c.copy()
                c2[jj, ii] = src
                cov[0, a0:a1, b0:b1] = c2
        log('  row %d/%d: %d cells so far' % (j0 // TILE + 1, (W + TILE - 1) // TILE, sum(len(x) for x in cells)))
    tot = sum(len(x) for x in cells)
    log('water_fix %s %d km: %d cells (%.2f km2) no longer water -- on a slope %d, uneven small bodies %d, on roads %d, leftover '
        'specks %d, not level (flat_water) %d' % (NAME, KM, tot, tot / 1e6, n1, n2, n3, n4, n5))
    if dry or not cells:
        return
    np.savez(UNDO, cells=np.concatenate(cells), old=np.concatenate(olds))
    cov.flush()
    del cov
    retile()


if __name__ == '__main__':
    main()
