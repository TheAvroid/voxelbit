"""THE ISLAND'S SAND TO THE TREE LINE (user 2026-10-31, a screenshot of the coast: "fill in the grass and dirt with sand to
the tree line on the very outsides of the map").

tools/island_coast.py lays a BEACH_M sand bank but keeps the trees BEACH_M x 1.6 in from the water, so a strip of grass and
bare earth ran between the sand and the wood. This makes it sand: round the whole coast (in polar strips -- the coast's
angle round the middle, 2 m apart, and the metres in from the water, 2 m apart) the TREE LINE is the first place in from
the water with a tree within +-15 m along the coast; it is smoothed along the coast (a median over 50 m, so one tree does
not cut a notch) and capped at CAP m (+- a wander, so a treeless coast's sand does not end on a circle). Every land column
between the water and it becomes the beach's class (9, its photograph's colour kept, no shore distance) -- but bare rock
(class 3) and water stay -- and the shrubs on it go. Trees, rocks and the ground's shape are untouched.

    py -3 tools/island_sand.py --src tahoe80I --dst tahoe80J [--pre tahoe80E] [--radius 39500 --noise 300]

Writes <dst>.vbcov/.vbshrubs/.vbtile (vbtiles); every other file a hard link to --src's.
"""
import os, shutil, struct, subprocess, sys, time
import numpy as np
from scipy import ndimage

TOOLS = os.path.dirname(os.path.abspath(__file__))
DEM_DIR = 'C:/voxelbit/engine/assets/dem'


def arg(name, default=None):
    return sys.argv[sys.argv.index(name) + 1] if name in sys.argv else default


SRC = '%s/%s' % (DEM_DIR, arg('--src', 'tahoe80I'))
DST = '%s/%s' % (DEM_DIR, arg('--dst', 'tahoe80J'))
sys.path.insert(0, TOOLS)
import coastshape as cs   # (the coast's shape -- island_coast's)
cs.from_argv(sys.argv)
R0, NOISE = cs.R0, cs.NOISE
ROCK_KEEP = float(arg('--rock-keep', 1.0))   # the beach's rocks kept (user 2026-10-31: "decrease the rocks in half" -> 0.5)
COV_HDR = 210
STEP = 2.0             # the polar grid, m (along the coast and in from it)
REACH = 800.0          # how far in the tree line is looked for
CAP = float(arg('--cap', 450.0))   # the sand's furthest in, where no tree comes (+- 80 m; 225 since 2026-11-01's half beach)
SIDE = 15.0            # a tree within this along the coast counts
SMOOTH = 50.0          # the line's median, along the coast
STRIP = 250
OLD_DATUM = 857.035


def log(m):
    print('[%s] %s' % (time.strftime('%H:%M:%S'), m), flush=True)


def coast(wx, wz):
    """tools/coastshape.py's: metres in from the coast, negative at sea."""
    return cs.coast(wx, wz)


W = struct.unpack('<i', open(SRC + '.vbdem', 'rb').read(12)[8:12])[0]
H = W / 2.0
NA = int(round(2 * np.pi * R0 / STEP))
ND = int(REACH / STEP)


def angle_index(wx, wz):
    return (np.floor((np.arctan2(wz, wx) + np.pi) / (2 * np.pi) * NA).astype(np.int64)) % NA


def tree_line():
    b = open(SRC + '.vbtrees', 'rb').read()
    n = struct.unpack('<i', b[8:12])[0]
    rec = np.frombuffer(b[12:12 + 16 * n], np.float32).reshape(n, 4)
    count = np.zeros((NA, ND), np.float32)
    for a in range(0, n, 5000000):
        x = rec[a:a + 5000000, 0].astype(np.float64) - H
        z = rec[a:a + 5000000, 1].astype(np.float64) - H
        d = coast(x, z)
        m = (d >= 0) & (d < REACH)
        np.add.at(count, (angle_index(x[m], z[m]), (d[m] / STEP).astype(np.int64)), 1.0)
    # a tree within SIDE m along the coast (wrapping round)
    near = ndimage.maximum_filter1d(count, size=int(2 * SIDE / STEP) + 1, axis=0, mode='wrap') > 0
    first = np.where(near.any(axis=1), near.argmax(axis=1), ND).astype(np.float32) * STEP
    line = ndimage.median_filter(first, size=int(SMOOTH / STEP) + 1, mode='wrap')
    th = (np.arange(NA) + 0.5) / NA * 2 * np.pi - np.pi
    cap = CAP + 80.0 * np.sin(th * 37.0 + 1.1) * np.cos(th * 13.0 + 0.4)
    line = np.minimum(line, cap).astype(np.float32)
    log('tree line: %d steps round the coast; in from the water p10 %.0f / p50 %.0f / p90 %.0f m (%.0f%% capped)' %
        (NA, *np.percentile(line, [10, 50, 90]), 100.0 * (line >= cap - 0.5).mean()))
    return line


BLEND_IN, BLEND_OUT = 65.0, 25.0


def patchy(x, z):
    """0..1 in organic patches of 3..40 m (incommensurate waves -- no grid, no stripes)."""
    n = 0.5 + 0.22 * np.sin(x / 17.3 + 0.4) * np.cos(z / 13.9 + 1.7) + 0.14 * np.sin((x + 0.7 * z) / 6.1 + 2.3) \
        + 0.1 * np.cos((0.6 * x - z) / 3.7 + 0.9) + 0.08 * np.sin(x / 41.0 + z / 37.0)
    return np.clip(n, 0.0, 1.0)


# ON EVERY CORE (user 2026-11-02: "3 hours? how can we speed this up?"): blocks of BLOCK rows to WORKERS processes, each
# with its own map of the file (was one core: 51 of this step's 55 minutes)
WORKERS = int(arg('--workers', 10))   # (20 when the game is closed: --workers 20)
# ...BELOW THE GAME (user 2026-11-02: "my computer is suffering right now"): this process and its workers at below-normal
# priority, so a running game keeps the CPU it asks for
if sys.platform == 'win32':
    import ctypes
    ctypes.windll.kernel32.SetPriorityClass(ctypes.windll.kernel32.GetCurrentProcess(), 0x4000)
BLOCK = 1000
STRIP_W = 100


def cover_rows(job):
    q0, q1, line = job
    cov = np.memmap(DST + '.vbcov.part', np.uint8, 'r+', COV_HDR, (2, W, W))
    wx = (np.arange(W) - H + 0.5)[None, :]
    made = 0
    for r0 in range(q0, q1, STRIP_W):
        r1 = min(q1, r0 + STRIP_W)
        wz = (np.arange(r0, r1) - H + 0.5)[:, None]
        X = np.broadcast_to(wx, (r1 - r0, W))
        Z = np.broadcast_to(wz, (r1 - r0, W))
        d = coast(X, Z)
        band = (d >= 0) & (d < REACH)
        if not band.any():
            continue
        rr, cc = np.nonzero(band)
        xs, zs, ds = X[rr, cc], Z[rr, cc], d[rr, cc]
        # A BLEND, NOT A LINE (user 2026-10-31: "make the transition from the sand to the regular terrain much more
        # smoothed out. blend it out much better"): from BLEND_IN m short of the tree line to BLEND_OUT m past it the sand
        # thins out in patches (patchy() under a smoothstep) -- sand fingers in among the first trees, the forest floor's
        # islands out on the sand
        t = np.clip((line[angle_index(xs, zs)] + BLEND_OUT - ds) / (BLEND_IN + BLEND_OUT), 0.0, 1.0)
        sand = patchy(xs, zs) < t * t * (3 - 2 * t)
        rr, cc = rr[sand], cc[sand]
        c0 = np.array(cov[0, r0:r1])
        c1 = np.array(cov[1, r0:r1])
        cls = c0[rr, cc] >> 4
        # (the rock ground too -- user 2026-10-31: "clean up these grass patches on the beaches": the photograph's bare
        #  rock read as moss and earth there; the lidar's rocks themselves stand on the sand -- rocks())
        ok = ~np.isin(cls, (5, 9))
        rr, cc = rr[ok], cc[ok]
        c0[rr, cc] = (9 << 4) | (c0[rr, cc] & 15)
        c1[rr, cc] = 0
        cov[0, r0:r1] = c0
        cov[1, r0:r1] = c1
        made += len(rr)
    cov.flush()
    del cov
    return made


def cover(line):
    t0 = time.time()
    shutil.copyfile(SRC + '.vbcov', DST + '.vbcov.part')
    log('cover: copied (%.0f s)' % (time.time() - t0))
    import multiprocessing as mp
    jobs = [(q0, min(W, q0 + BLOCK), line) for q0 in range(0, W, BLOCK)]
    made = 0
    with mp.Pool(WORKERS) as pool:
        for k, n in enumerate(pool.imap_unordered(cover_rows, jobs)):
            made += n
            if (k + 1) % 10 == 0:
                log('cover: %d of %d row blocks' % (k + 1, len(jobs)))
    os.replace(DST + '.vbcov.part', DST + '.vbcov')
    log('cover: %.1f km2 of grass and earth made sand (%.0f min)' % (made / 1e6, (time.time() - t0) / 60))


def shrubs(line):
    b = open(SRC + '.vbshrubs', 'rb').read()
    n = struct.unpack('<i', b[8:12])[0]
    rec = np.frombuffer(b[12:12 + 16 * n], np.float32).reshape(n, 4)
    x = rec[:, 0].astype(np.float64) - H
    z = rec[:, 1].astype(np.float64) - H
    d = coast(x, z)
    gone = (d >= 0) & (d < REACH)
    idx = np.nonzero(gone)[0]
    gone[idx] = d[idx] < line[angle_index(x[idx], z[idx])]
    out = rec[~gone]
    with open(DST + '.vbshrubs.part', 'wb') as f:
        f.write(b[:8] + struct.pack('<i', len(out)))
        f.write(out.tobytes())
    os.replace(DST + '.vbshrubs.part', DST + '.vbshrubs')
    log('.vbshrubs: %d on the new sand left out, %d kept' % (int(gone.sum()), len(out)))


PRE = '%s/%s' % (DEM_DIR, arg('--pre')) if arg('--pre') else None   # the map before island_coast (its rocks)
ROCK_CLEAR = 5.0


def rocks():
    """...AND ITS ROCKS BACK (user 2026-10-31: "also put rocks on the beaches"): island_coast left every boulder and outcrop
    out BEACH_M x 1.6 in from the water, with the trees; the lidar's own, where they were, come back on the sand -- only
    ROCK_CLEAR m at the water's edge kept clear."""
    b = open(PRE + '.vbboulders', 'rb').read()
    n = struct.unpack('<i', b[8:12])[0]
    rec = np.frombuffer(b[12:12 + 32 * n], np.float32).reshape(n, 8)
    d = coast(rec[:, 0].astype(np.float64), rec[:, 1].astype(np.float64))
    keep = d > ROCK_CLEAR
    if ROCK_KEEP < 1.0:   # (the sand's boulders thinned, a fixed hash -- inland ones as they are)
        h = (np.arange(len(rec), dtype=np.uint64) * np.uint64(2654435761)) % np.uint64(1000)
        keep &= ~((d < 320.0) & (h >= np.uint64(int(1000 * ROCK_KEEP))))
    out = rec[keep]
    with open(DST + '.vbboulders.part', 'wb') as f:
        f.write(b'VBBOULD1' + struct.pack('<i', len(out)))
        f.write(out.tobytes())
    os.replace(DST + '.vbboulders.part', DST + '.vbboulders')
    old = struct.unpack('<i', open(SRC + '.vbboulders', 'rb').read(12)[8:12])[0]
    log('.vbboulders: %d (%d of them back on the beaches)' % (len(out), len(out) - old))
    t0 = time.time()
    r = subprocess.run([os.path.join(TOOLS, 'rockclip.exe'), PRE + '.vboutcrops', DST + '.vboutcrops.part', '%.0f' % R0,
                        '%.0f' % NOISE, '%.0f' % ROCK_CLEAR, '320' if ROCK_KEEP < 1.0 else '0', '%.2f' % ROCK_KEEP,
                        '%.0f' % (cs.CORNER if cs.SHAPE != 'circle' else 0), '%.0f' % (cs.LOBE if cs.SHAPE in ('organic', 'rugged') else 0), '1' if cs.SHAPE == 'rugged' else '0'], capture_output=True, text=True)
    if r.returncode != 0:
        sys.exit('rockclip failed: ' + (r.stderr or r.stdout))
    os.replace(DST + '.vboutcrops.part', DST + '.vboutcrops')
    log('%s (%.0f s)' % (r.stdout.strip(), time.time() - t0))


def links():
    for ext in ('.vbdem', '.vbtrees', '.vbcavesites', '.vbevt', '.vbplace', '.vbbed', '.vbbed.coarse') + \
               (() if PRE else ('.vbboulders', '.vboutcrops')):
        if os.path.exists(SRC + ext):
            if os.path.exists(DST + ext):
                os.remove(DST + ext)
            os.link(SRC + ext, DST + ext)
    log('the rest hard linked to %s' % os.path.basename(SRC))


def tiles():
    t0 = time.time()
    r = subprocess.run([os.path.join(TOOLS, 'vbtiles.exe'), DST + '.vbdem', DST + '.vbcov', DST + '.vbtile',
                        '--align-datum', '%.6f' % OLD_DATUM], capture_output=True, text=True)
    if r.returncode != 0:
        sys.exit('vbtiles failed: ' + (r.stderr or r.stdout))
    log('tiles: %s (%.0f s)' % (r.stdout.strip().splitlines()[-1], time.time() - t0))


def main():
    t0 = time.time()
    line = tree_line()
    links()
    if PRE:
        rocks()
    cover(line)
    shrubs(line)
    tiles()
    log('done in %.0f min' % ((time.time() - t0) / 60))


if __name__ == '__main__':
    main()
