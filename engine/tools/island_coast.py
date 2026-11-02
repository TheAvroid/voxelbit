"""A MAP MADE AN ISLAND (user 2026-10-31: "the map needs to be turned into a circle. then make it into an island. also make it
to where we can expand at later time, and just readjust the sand banks ground around the island").

A post-step on a finished square block (the 80 km Tahoe + its canyon): the land inside a circle round the block's middle
is kept as it is; over COAST_M inside the coast it eases down to the sea's level (the land's own shape, flattened toward
the water -- no wall); a sand bank BEACH_M wide (+- noise) runs round it, gently rising from the water; past the coast is
the sea, flat at SEA (water class, its shore plane the metres out -- ClipGround::waterDepthHere's open sea). The source's
lakes in the coastal band become dry ground (they stood as lagoons), its trees, shrubs, boulders and caves in the sea or on
the sand are left out, the sea's LANDFIRE class is open water (7292 -- a town's class under it drained it as a pool).

TO EXPAND LATER: nothing of the source is changed -- run this again on a bigger block, or with a bigger --radius (the
.vbplace's `# island` line says what made this one).

    py -3 tools/island_coast.py --src tahoe80V --dst tahoe80W [--radius 37000] [--coast 2500] [--beach 60]

Writes <dst>.vbdem/.vbcov/.vbtrees/.vbshrubs/.vbboulders/.vbcavesites/.vbevt/.vbplace and .vbtile; the outcrops by
tools/rockclip.exe (the same coast).
"""
import os, shutil, struct, subprocess, sys, time
import numpy as np

TOOLS = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, TOOLS)
import coastshape as cs   # (the coast's shape: a circle or a round-cornered square -- one for every island tool)
DEM_DIR = 'C:/voxelbit/engine/assets/dem'


def arg(name, default=None):
    return sys.argv[sys.argv.index(name) + 1] if name in sys.argv else default


SRC = '%s/%s' % (DEM_DIR, arg('--src', 'tahoe80V'))
DST = '%s/%s' % (DEM_DIR, arg('--dst', 'tahoe80W'))
R0 = float(arg('--radius', 37000))        # the coast's radius round the block's middle (world 0, 0)
COAST_M = float(arg('--coast', 2500))     # the land eases down to the sea over this, inside the coast
BEACH_M = float(arg('--beach', 60))       # the sand bank, in from the water
NOISE = float(arg('--noise', 900))        # how far the coast wanders off the circle
DEM_HDR, COV_HDR = 104, 210
STRIP = 250
OLD_DATUM = 857.035


def log(m):
    print('[%s] %s' % (time.strftime('%H:%M'), m), flush=True)


cs.from_argv(sys.argv)
R0, NOISE = cs.R0, cs.NOISE   # (the same numbers as the shape's)


def coast(wx, wz):
    """Metres in from the coast at WORLD (wx, wz), negative out at sea -- tools/coastshape.py (rockclip.cpp's numbers)."""
    return cs.coast(wx, wz)


def width(p):
    return struct.unpack('<i', open(p, 'rb').read(12)[8:12])[0]


W = width(SRC + '.vbdem')


def sea_level():
    """The coastal band's low ground: the 5th percentile of the land just inside the coast -- the land eases to it."""
    dem = np.memmap(SRC + '.vbdem', np.float32, 'r', DEM_HDR, (W, W))
    th = np.linspace(0, 2 * np.pi, 4000, endpoint=False)
    hs = []
    for f in np.linspace(0.0, 1.0, 6):
        r = cs.boundary_r(th, f * COAST_M)
        x = np.clip((r * np.cos(th) + W / 2).astype(np.int64), 0, W - 1)
        z = np.clip((r * np.sin(th) + W / 2).astype(np.int64), 0, W - 1)
        hs.append(np.array(dem[z, x]))
    s = float(np.percentile(np.concatenate(hs), 5))
    log('sea level: %.1f m (the coastal band\'s 5th percentile)' % s)
    return s


# ON EVERY CORE (user 2026-11-02: "3 hours? how can we speed this up?"): the rows are independent, so blocks of BLOCK rows
# go to WORKERS processes, each with its own map of the files (was one core: 50 of this step's 56 minutes)
WORKERS = int(arg('--workers', 10))   # (20 when the game is closed: --workers 20)
# ...BELOW THE GAME (user 2026-11-02: "my computer is suffering right now"): this process and its workers at below-normal
# priority, so a running game keeps the CPU it asks for
if sys.platform == 'win32':
    import ctypes
    ctypes.windll.kernel32.SetPriorityClass(ctypes.windll.kernel32.GetCurrentProcess(), 0x4000)
BLOCK = 1000
STRIP_W = 100   # (a worker's strip: smaller than STRIP, so twenty at once stay in memory beside a running game)


def ground_rows(job):
    q0, q1, SEA = job
    dem = np.memmap(DST + '.vbdem', np.float32, 'r+', DEM_HDR, (W, W))
    cov = np.memmap(DST + '.vbcov', np.uint8, 'r+', COV_HDR, (2, W, W))
    lo, hi = 1e9, -1e9
    wx = (np.arange(W) - W / 2.0 + 0.5)[None, :]
    sea_m2 = land_m2 = 0
    for r0 in range(q0, q1, STRIP_W):
        r1 = min(q1, r0 + STRIP_W)
        wz = (np.arange(r0, r1) - W / 2.0 + 0.5)[:, None]
        d = coast(wx, wz)
        band = d < COAST_M + 10   # (the rows' cells the coast touches)
        h = np.array(dem[r0:r1])
        if band.any():
            c0 = np.array(cov[0, r0:r1]); c1 = np.array(cov[1, r0:r1])
            sea = d < 0
            t = np.clip(d / COAST_M, 0.0, 1.0)
            ease = t * t * (3 - 2 * t)
            bn = BEACH_M * (1.0 + 0.45 * np.sin(wx / 57.0) * np.cos(wz / 63.0))
            beach = (~sea) & (d < bn)
            land = SEA + 0.6 + np.maximum(h - SEA, 0.5) * ease
            # the sand rises gently from the water and meets the land's own rise at its inner edge (no step, wide or not)
            q = np.clip(d / bn, 0.0, 1.0) ** 3
            land = np.where(beach, (SEA + 0.12 + 0.012 * d) * (1 - q) + land * q, land)
            h = np.where(band, np.where(sea, SEA, land), h).astype(np.float32)
            lagoon = band & (~sea) & (~beach) & (d < COAST_M * 1.3) & ((c0 >> 4) == 5)
            c0 = np.where(lagoon, (6 << 4) | (c0 & 0x0F), c0)
            c1 = np.where(lagoon, 0, c1)
            c0 = np.where(sea, (5 << 4) | 5, np.where(beach, (9 << 4) | (c0 & 0x0F), c0)).astype(np.uint8)
            c1 = np.where(sea, np.minimum(255, np.rint(-d)).astype(np.uint8), np.where(beach, 0, c1)).astype(np.uint8)
            dem[r0:r1] = h
            cov[0, r0:r1] = c0
            cov[1, r0:r1] = c1
            sea_m2 += int(sea.sum())
        land_m2 += int((d >= 0).sum())
        lo, hi = min(lo, float(h.min())), max(hi, float(h.max()))
    dem.flush(), cov.flush()
    del dem, cov
    return lo, hi, sea_m2, land_m2


def ground(SEA):
    for ext in ('.vbdem', '.vbcov'):
        t0 = time.time()
        shutil.copyfile(SRC + ext, DST + ext + '.part')
        os.replace(DST + ext + '.part', DST + ext)
        log('copied %s (%.0f s)' % (ext, time.time() - t0))
    import multiprocessing as mp
    jobs = [(q0, min(W, q0 + BLOCK), SEA) for q0 in range(0, W, BLOCK)]
    lo, hi, sea_m2, land_m2 = 1e9, -1e9, 0, 0
    with mp.Pool(WORKERS) as pool:
        for k, (l, h, s, n) in enumerate(pool.imap_unordered(ground_rows, jobs)):
            lo, hi, sea_m2, land_m2 = min(lo, l), max(hi, h), sea_m2 + s, land_m2 + n
            if (k + 1) % 10 == 0:
                log('ground: %d of %d row blocks' % (k + 1, len(jobs)))
    with open(DST + '.vbdem', 'r+b') as f:
        f.seek(64); f.write(struct.pack('<2f', lo, hi))
    log('ground: an island of %.0f km2 in the sea (%.0f km2 of it), heights %.1f .. %.1f m' % (land_m2 / 1e6, sea_m2 / 1e6, lo, hi))


def plants():
    for ext in ('.vbtrees', '.vbshrubs'):
        b = open(SRC + ext, 'rb').read()
        n = struct.unpack('<i', b[8:12])[0]
        rec = np.frombuffer(b[12:12 + 16 * n], np.float32).reshape(n, 4)
        x, z = rec[:, 0].astype(np.float64) - W / 2, rec[:, 1].astype(np.float64) - W / 2
        # A RAGGED FOREST EDGE (user 2026-11-02: "make the sand and terrain line blend together better. its just a straight
        # line still"): the trees were cleared to one distance from the water, so the forest -- and the sand island_sand /
        # beach_clean fill up to it -- ran parallel to the coast. Now that distance wanders +-45% over 10..100 m and the
        # last 30 m thin out tree by tree (a fixed hash of the place, the same every run)
        ragged = 0.4 * np.sin(x / 97.0 + 0.3) * np.cos(z / 83.0 + 1.1) + 0.35 * np.sin(x / 23.0 + 2.0) * np.cos(z / 29.0 + 0.6) \
            + 0.25 * np.sin((x + z) / 11.0 + 1.4)
        hsh = np.sin(x * 12.9898 + z * 78.233) * 43758.5453
        keep = coast(x, z) > BEACH_M * 1.6 * (1.0 + 0.45 * ragged) + 30.0 * (hsh - np.floor(hsh) - 0.5)
        out = rec[keep]
        with open(DST + ext + '.part', 'wb') as f:
            f.write(b[:8] + struct.pack('<i', len(out)))
            f.write(out.tobytes())
        os.replace(DST + ext + '.part', DST + ext)
        log('%s: %d kept, %d in the sea or on the sand left out' % (ext, len(out), n - len(out)))


def boulders():
    b = open(SRC + '.vbboulders', 'rb').read()
    n = struct.unpack('<i', b[8:12])[0]
    rec = np.frombuffer(b[12:12 + 32 * n], np.float32).reshape(n, 8)
    out = rec[coast(rec[:, 0].astype(np.float64), rec[:, 1].astype(np.float64)) > BEACH_M * 1.6]
    with open(DST + '.vbboulders.part', 'wb') as f:
        f.write(b'VBBOULD1' + struct.pack('<i', len(out)))
        f.write(out.tobytes())
    os.replace(DST + '.vbboulders.part', DST + '.vbboulders')
    log('.vbboulders: %d kept, %d left out' % (len(out), n - len(out)))


def caves():
    keep = []
    if os.path.exists(SRC + '.vbcavesites'):
        for line in open(SRC + '.vbcavesites'):
            p = line.split()
            if len(p) >= 2 and coast(float(p[0]), float(p[1])) > 400.0:
                keep.append(line.rstrip('\r\n'))
        with open(DST + '.vbcavesites', 'w', newline='\r\n') as f:
            f.write('\n'.join(keep) + '\n')
    log('.vbcavesites: %d kept' % len(keep))


def evt():
    b = open(SRC + '.vbevt', 'rb').read()
    w, h = struct.unpack('<2i', b[8:16])
    x0, z0, cell = struct.unpack('<3f', b[16:28])
    g = np.frombuffer(b[28:], np.int16).reshape(h, w).copy()
    xs = x0 + (np.arange(w) + 0.5) * cell
    for j in range(h):
        g[j, coast(xs, np.full(w, z0 + (j + 0.5) * cell)) < 0] = 7292
    with open(DST + '.vbevt', 'wb') as f:
        f.write(b[:28] + g.tobytes())
    log('.vbevt: the sea open water')


def place(SEA):
    lines = []
    if os.path.exists(SRC + '.vbplace'):
        for line in open(SRC + '.vbplace'):
            k = line.split()
            if k and k[0] in ('plain', 'sea'):
                continue   # (the sea sets the horizon now)
            lines.append(line.rstrip('\n'))
    else:
        lines.append('name tahoe')
    lines.append('sea %.1f' % SEA)
    lines.append('# island: tools/island_coast.py --src %s %s --coast %.0f --beach %.0f (%s) -- run it again bigger to expand'
                 % (os.path.basename(SRC), cs.recipe(), COAST_M, BEACH_M, time.strftime('%Y-%m-%d')))
    with open(DST + '.vbplace', 'w', newline='\n') as f:
        f.write('\n'.join(lines) + '\n')
    log('.vbplace written (sea %.1f)' % SEA)


def tiles():
    t0 = time.time()
    r = subprocess.run([os.path.join(TOOLS, 'vbtiles.exe'), DST + '.vbdem', DST + '.vbcov', DST + '.vbtile',
                        '--align-datum', '%.6f' % OLD_DATUM], capture_output=True, text=True)
    if r.returncode != 0:
        sys.exit('vbtiles failed: ' + (r.stderr or r.stdout))
    log('tiles: %s (%.0f s)' % (r.stdout.strip().splitlines()[-1] if r.stdout.strip() else 'done', time.time() - t0))


def bed():
    """The middle lake's survey (Lake Tahoe's depth): the source's own, hard linked -- the coast is far from it."""
    for ext in ('.vbbed', '.vbbed.coarse'):
        if os.path.exists(SRC + ext):
            if os.path.exists(DST + ext):
                os.remove(DST + ext)
            os.link(SRC + ext, DST + ext)
            log('%s: linked' % ext)


def rocks():
    if not os.path.exists(SRC + '.vboutcrops'):
        return
    t0 = time.time()
    r = subprocess.run([os.path.join(TOOLS, 'rockclip.exe'), SRC + '.vboutcrops', DST + '.vboutcrops.part', '%.0f' % R0,
                        '%.0f' % NOISE, '%.0f' % (BEACH_M * 1.6), '0', '1', '%.0f' % (cs.CORNER if cs.SHAPE != 'circle' else 0), '%.0f' % (cs.LOBE if cs.SHAPE in ('organic', 'rugged') else 0), '1' if cs.SHAPE == 'rugged' else '0'],
                       capture_output=True, text=True)
    if r.returncode != 0:
        sys.exit('rockclip failed: ' + (r.stderr or r.stdout))
    os.replace(DST + '.vboutcrops.part', DST + '.vboutcrops')
    log('%s (%.0f s)' % (r.stdout.strip(), time.time() - t0))


def main():
    t0 = time.time()
    SEA = float(arg('--sea', sea_level()))
    ground(SEA)
    plants()
    boulders()
    caves()
    evt()
    place(SEA)
    bed()
    rocks()
    tiles()
    log('done in %.0f min' % ((time.time() - t0) / 60))


if __name__ == '__main__':
    main()
