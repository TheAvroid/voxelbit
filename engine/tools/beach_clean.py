"""THE BEACHES CLEAN, MAP WIDE (user 2026-10-31, a screenshot of the coast: "can you clean up the sandy beaches map wide:
there should be no grass, dirt, or stone patches anywhere").

island_sand.py thinned the sand out in PATCHES over its last 90 m (the forest floor's islands out on the sand -- a blend
asked for earlier), and tahoe_roads_beaches / tahoe_lake_beach left grass where the shore stood too high over the water;
between the sand's pieces the grass, earth and the photograph's bare rock showed through. Now, at 1 m, round EVERY sand
column (class 9 -- the sea's coast and every lake's beach):
  * the BEACH is everything within REACH m of the sand that is not within TREE_CLEAR m of a forest tree (a tree standing
    on sand -- a palm -- is the beach's own and keeps no ring of forest floor), and every hole it or the water closes
    round;
  * every column of it that is not water becomes sand (class 9, the photograph's colour cleared as island_sand does) --
    grass, earth and bare rock alike; the lidar's boulders and outcrops are their own layers and stay;
  * the shrubs on it go.
The ground's shape, the trees and the rocks are untouched.

    py -3 tools/beach_clean.py --src tahoe80V --dst tahoe80B

Writes <dst>.vbcov/.vbshrubs/.vbtile (vbtiles); every other file a hard link to --src's.
"""
import os, shutil, struct, subprocess, sys, time
import numpy as np
from scipy import ndimage

TOOLS = os.path.dirname(os.path.abspath(__file__))
DEM_DIR = 'C:/voxelbit/engine/assets/dem'


def arg(name, default=None):
    return sys.argv[sys.argv.index(name) + 1] if name in sys.argv else default


SRC = '%s/%s' % (DEM_DIR, arg('--src', 'tahoe80V'))
DST = '%s/%s' % (DEM_DIR, arg('--dst', 'tahoe80B'))
COV_HDR = 210
REACH = float(arg('--reach', 30.0))        # the beach reaches this far from the sand there is
TREE_CLEAR = float(arg('--tree-clear', 3.0))   # ...but not within this of a forest tree
HOLE_MAX = 4000                            # a hole (m2) closed round by beach and water becomes beach
STRIP = 400
PAD = int(REACH + 40)
SAND, WATER = 9, 5
OLD_DATUM = 857.035

W = struct.unpack('<i', open(SRC + '.vbdem', 'rb').read(12)[8:12])[0]
H = W / 2.0
# ...AND NO TREES ON THEM (user 2026-11-02: "take the trees off the beaches"): --trees-off-sand with the island's shape
# (tools/coastshape.py's flags, as island_coast was given) -- every tree standing on sand within TREE_BAND m of the coast
# goes, as the shrubs do (the canyon's and the lakes' own sand keep theirs)
TREES_OFF = '--trees-off-sand' in sys.argv
TREE_BAND = 800.0
if TREES_OFF:
    sys.path.insert(0, TOOLS)
    import coastshape as cs
    cs.from_argv(sys.argv)


def log(m):
    print('[%s] %s' % (time.strftime('%H:%M:%S'), m), flush=True)


def recs(p):
    b = open(p, 'rb').read()
    n = struct.unpack('<i', b[8:12])[0]
    return b[:8], np.frombuffer(b[12:12 + 16 * n], np.float32).reshape(n, 4)


def forest_trees(cov):
    """The trees not standing on sand, as grid cells sorted by row."""
    _, rec = recs(SRC + '.vbtrees')
    i = np.clip(rec[:, 0].astype(np.int64), 0, W - 1)
    j = np.clip(rec[:, 1].astype(np.int64), 0, W - 1)
    order = np.argsort(j, kind='stable')
    i, j = i[order], j[order]
    on_sand = np.zeros(len(i), bool)
    for a in range(0, len(i), 2000000):
        jj, ii = j[a:a + 2000000], i[a:a + 2000000]
        # (rows in order: read each strip of rows once)
        r0, r1 = int(jj[0]), int(jj[-1]) + 1
        block = np.asarray(cov[0, r0:r1]) if r1 - r0 < 3000 else None
        if block is not None:
            on_sand[a:a + 2000000] = (block[jj - r0, ii] >> 4) == SAND
        else:
            on_sand[a:a + 2000000] = (np.asarray(cov[0][jj, ii]) >> 4) == SAND
    log('trees: %d, %d of them on sand (the beach\'s own)' % (len(i), int(on_sand.sum())))
    return i[~on_sand], j[~on_sand]


def main():
    t0 = time.time()
    if '--finish' in sys.argv and os.path.exists(DST + '.vbcov.part'):   # (the cover done, the rest not -- carry on)
        finish(t0)
        return
    shutil.copyfile(SRC + '.vbcov', DST + '.vbcov.part')
    log('cover: copied (%.0f s)' % (time.time() - t0))
    cov = np.memmap(DST + '.vbcov.part', np.uint8, 'r+', COV_HDR, (2, W, W))
    ti, tj = forest_trees(cov)
    made = 0
    for r0 in range(0, W, STRIP):
        r1 = min(W, r0 + STRIP)
        a0, a1 = max(0, r0 - PAD), min(W, r1 + PAD)
        cls = np.asarray(cov[0, a0:a1]) >> 4
        sand = cls == SAND
        if not sand.any():
            continue
        water = cls == WATER
        # near the sand
        near = ndimage.distance_transform_edt(~sand) <= REACH
        # clear of the forest's trees
        lo, hi = np.searchsorted(tj, a0), np.searchsorted(tj, a1)
        tree = np.zeros_like(sand)
        tree[tj[lo:hi] - a0, ti[lo:hi]] = True
        if tree.any():
            near &= ndimage.distance_transform_edt(~tree) > TREE_CLEAR
        beach = near & ~water
        # the holes closed round by beach and water (small ones -- not a whole meadow behind a ring of sand)
        lab, n = ndimage.label(~(beach | water))
        if n:
            size = np.bincount(lab.ravel())
            edge = np.unique(np.concatenate([lab[0], lab[-1], lab[:, 0], lab[:, -1]]))
            hole = size <= HOLE_MAX
            hole[0] = False
            hole[edge] = False
            beach |= hole[lab]
        beach &= ~water
        b = beach[r0 - a0:r1 - a0]
        c = cls[r0 - a0:r1 - a0]
        b &= c != SAND
        if b.any():
            c0 = np.array(cov[0, r0:r1])
            c1 = np.array(cov[1, r0:r1])
            c0[b] = np.uint8(SAND << 4) | (c0[b] & 15)
            c1[b] = 0
            cov[0, r0:r1] = c0
            cov[1, r0:r1] = c1
            made += int(b.sum())
        if r0 % 8000 == 0:
            log('cover: row %d km, %.2f km2 made sand so far' % (r0 // 1000, made / 1e6))
    cov.flush()
    log('cover: %.2f km2 of grass, earth and rock on the beaches made sand' % (made / 1e6))
    del cov
    finish(t0)


def finish(t0):
    # (the memmap and every view of it let go first: Windows will not rename a mapped file)
    os.replace(DST + '.vbcov.part', DST + '.vbcov')
    cov = np.memmap(DST + '.vbcov', np.uint8, 'r', COV_HDR, (2, W, W))
    # the shrubs on sand go
    head, rec = recs(SRC + '.vbshrubs')
    i = np.clip(rec[:, 0].astype(np.int64), 0, W - 1)
    j = np.clip(rec[:, 1].astype(np.int64), 0, W - 1)
    order = np.argsort(j, kind='stable')
    gone = np.zeros(len(rec), bool)
    for a in range(0, len(order), 2000000):
        o = order[a:a + 2000000]
        jj, ii = j[o], i[o]
        r0, r1 = int(jj[0]), int(jj[-1]) + 1
        if r1 - r0 < 3000:
            block = np.asarray(cov[0, r0:r1])
            gone[o] = (block[jj - r0, ii] >> 4) == SAND
        else:
            gone[o] = (np.asarray(cov[0][jj, ii]) >> 4) == SAND
    del cov
    out = rec[~gone]
    with open(DST + '.vbshrubs.part', 'wb') as f:
        f.write(head + struct.pack('<i', len(out)))
        f.write(out.tobytes())
    os.replace(DST + '.vbshrubs.part', DST + '.vbshrubs')
    log('.vbshrubs: %d on sand left out, %d kept' % (int(gone.sum()), len(out)))
    if TREES_OFF:
        cov = np.memmap(DST + '.vbcov', np.uint8, 'r', COV_HDR, (2, W, W))
        head, rec = recs(SRC + '.vbtrees')
        x, z = rec[:, 0].astype(np.float64) - H, rec[:, 1].astype(np.float64) - H
        cand = np.nonzero(cs.coast(x, z) < TREE_BAND)[0]
        i = np.clip(rec[cand, 0].astype(np.int64), 0, W - 1)
        j = np.clip(rec[cand, 1].astype(np.int64), 0, W - 1)
        order = np.argsort(j, kind='stable')
        cand, i, j = cand[order], i[order], j[order]
        gone = np.zeros(len(rec), bool)
        for a in range(0, len(cand), 200000):
            jj, ii = j[a:a + 200000], i[a:a + 200000]
            gone[cand[a:a + 200000]] = (np.asarray(cov[0][jj, ii]) >> 4) == SAND
        del cov
        out = rec[~gone]
        if os.path.exists(DST + '.vbtrees'):
            os.remove(DST + '.vbtrees')
        with open(DST + '.vbtrees.part', 'wb') as f:
            f.write(head + struct.pack('<i', len(out)))
            f.write(out.tobytes())
        os.replace(DST + '.vbtrees.part', DST + '.vbtrees')
        log('.vbtrees: %d on the coast\'s sand left out, %d kept' % (int(gone.sum()), len(out)))
    for ext in ('.vbdem',) + (() if TREES_OFF else ('.vbtrees',)) + ('.vbcavesites', '.vbevt', '.vbplace', '.vbbed', '.vbbed.coarse', '.vbboulders',
                '.vboutcrops'):
        if os.path.exists(SRC + ext):
            if os.path.exists(DST + ext):
                os.remove(DST + ext)
            os.link(SRC + ext, DST + ext)
    log('the rest hard linked to %s' % os.path.basename(SRC))
    t1 = time.time()
    r = subprocess.run([os.path.join(TOOLS, 'vbtiles.exe'), DST + '.vbdem', DST + '.vbcov', DST + '.vbtile',
                        '--align-datum', '%.6f' % OLD_DATUM], capture_output=True, text=True)
    if r.returncode != 0:
        sys.exit('vbtiles failed: ' + (r.stderr or r.stdout))
    log('tiles: %s (%.0f s)' % (r.stdout.strip().splitlines()[-1], time.time() - t1))
    log('done in %.0f min' % ((time.time() - t0) / 60))


if __name__ == '__main__':
    main()
