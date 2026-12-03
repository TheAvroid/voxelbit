"""WATER.BAT'S SHORE FIX ON ANY 2 KM SQUARE OF EARTH.BAT (user 2026-12-02, Gorge Lake at x -3293 z -352: "theres water walls.
can you fix?" -> "the 2km map fix fixed this earlier" -> "and can you compile it").

lake3_to_dia100.py did this once, for the square water.bat was cut from. This does it anywhere:
  1. the square (N m, centred on --x --z, world metres) is cut out of dia100's .vbdem / .vbcov into bake/squares/<name>/
  2. tools/smoothshore.py reshapes it as it did lake3 (exposed bed, puddles, islands, shores, banks, steep sand)
  3. ONE BODY, NO STEP: the lidar is hydro-flattened in pools, and one lake can hold two of them (Gorge Lake: 267.04 and
     268.68 m side by side -- a 1.6 m wall of water where they meet; earth.bat draws each cell at its own level outside
     V2_FINE_BOX). smoothshore's 6 m smoothing makes that a steep ramp; here every body whose water spans more than
     STEP_MIN_M is smoothed again inside itself only (a normalised Gaussian, LONG_SIGMA_M) -- the step becomes a fall of
     a percent or so -- and land beside water that came up is held a voxel over it, falling away (smoothshore's floor)
  4. the result goes into dia100, FADED OUT over the last FADE_M inside the square (as lake3); trees / shrubs / loose
     boulders on cells that became water dropped
  5. game running: earth.bat's live map watch (V2_SHOT_WATCH) sees the .vbdem change and bakes the map again on a worker
     ("map ... taken live" in earth.log). Game closed (or --retile): vbtiles.exe now.
Undo: python shore_square.py --undo <name>   (bake/squares/<name>/undo.npz + <file>.before-<name>)
   python shore_square.py --x X --z Z [--n 2000] [--retile]          log: bake/squares/shore_square.log"""
import argparse, os, struct, subprocess, sys, time
import numpy as np
from scipy import ndimage

TOOLS = os.path.dirname(os.path.abspath(__file__))
W = 100000
FADE_M = 50
STEP_MIN_M, LONG_SIGMA_M = 0.3, 40.0
FLOOR_EDGE_M, FLOOR_SLOPE, FLOOR_REACH_M = 0.15, 0.25, 40.0
FLOOR_MAX_RISE_M, FLOOR_FADE_M = 2.0, 12.0   # (2026-12-02: beside PERCHED water (a reservoir 20 m over a falling hillside) the floor
#  never met the ground: raised flat out to FLOOR_REACH_M, ending in a 20 m cliff in 19 squares -- the rise is now a soft cap,
#  faded out over the reach's last FLOOR_FADE_M, as smoothshore's DEP_MAX_RISE_M)
BAKE = 'C:/voxelbit/source/places/diablo/bake/dia100'
SQ = 'C:/voxelbit/source/places/diablo/bake/squares'
DEMH = struct.Struct('<8s2i6d2f8i')
COVH = struct.Struct('<8s2i6di30s28i')
# squares already done another way (lake3_to_dia100.py): never overlapped
OTHER = [('lake3', 55218, 64702, 2000)]
os.makedirs(SQ, exist_ok=True)
LOG = open(SQ + '/shore_square.log', 'a', buffering=1, encoding='utf-8')


def log(*a):
    s = time.strftime('%I:%M:%S %p ') + ' '.join(str(x) for x in a)
    print(s, flush=True)
    LOG.write(s + '\n')


def game_running():
    r = subprocess.run(['tasklist', '/FI', 'IMAGENAME eq v1.exe'], capture_output=True, text=True)
    return 'v1.exe' in r.stdout.lower()


def patch_tiles(i0, j0, n, squares=None):
    """the square's tiles made again (tools/vbtpatch), the rest of the 100 km copied, into <map>.vbtile.patch -- user
    2026-12-02: "dont do the whole 100km, just do my current area". A patch already waiting is built on (two squares)"""
    t0 = time.time()
    src = BAKE + '.vbtile.patch' if os.path.exists(BAKE + '.vbtile.patch') else BAKE + '.vbtile'
    if squares:   # (many: one pass over the file -- vbtpatch --list)
        lst = SQ + '/batch-squares.txt'
        with open(lst, 'w') as f:
            f.write(''.join('%d %d %d\n' % q for q in squares))
        args = ['--list', lst]
    else:
        args = [str(i0), str(j0), str(n)]
    r = subprocess.run([os.path.join(TOOLS, 'vbtpatch.exe'), src, BAKE + '.vbdem', BAKE + '.vbcov', BAKE + '.vbtile.patch.part'] + args,
                       capture_output=True, text=True)
    for ln in r.stdout.strip().splitlines():
        log('  ' + ln.strip())
    if r.returncode:
        log('vbtpatch FAILED -- the .vbtile is untouched: ' + r.stderr[-500:])
        sys.exit(1)
    os.replace(BAKE + '.vbtile.patch.part', BAKE + '.vbtile.patch')
    log('  tiles patched in %.0f s' % (time.time() - t0))


def retile():
    t0 = time.time()
    r = subprocess.run([os.path.join(TOOLS, 'vbtiles.exe'), BAKE + '.vbdem', BAKE + '.vbcov', BAKE + '.vbtile.part'],
                       capture_output=True, text=True)
    log('vbtiles exit %d in %.0f s: %s' % (r.returncode, time.time() - t0, (r.stdout.strip().splitlines() or [''])[-1]))
    if r.returncode:
        log('vbtiles FAILED -- the old .vbtile is untouched: ' + r.stderr[-500:])
        sys.exit(1)
    os.replace(BAKE + '.vbtile.part', BAKE + '.vbtile')


def squares_done():
    out = list(OTHER)
    for nm in os.listdir(SQ):
        if os.path.exists('%s/%s/undo.npz' % (SQ, nm)):
            _, i, j, n = nm.split('_')
            out.append((nm, int(i), int(j), int(n)))
    return out


def plants(name, i0, j0, n, newwater):
    plants_many(name, [(i0, j0, n, newwater)])


def plants_many(tag_name, sqs):
    """records standing on a cell that became water, in any of the squares (i0, j0, n, newwater mask): out (block metres for
    trees / shrubs, world for boulders). Each file read and written once"""
    tag = '.before-' + tag_name
    for ext, stride, off in (('.vbtrees', 4, 0.0), ('.vbshrubs', 4, 0.0), ('.vbboulders', 8, W / 2)):
        p = BAKE + ext
        b = open(p, 'rb').read()
        cnt = struct.unpack('<i', b[8:12])[0]
        a = np.frombuffer(b[12:12 + 4 * stride * cnt], np.float32).reshape(cnt, stride)
        gone = np.zeros(cnt, bool)
        nin = 0
        for i0, j0, n, newwater in sqs:
            i = a[:, 0].astype(np.float64) + off - i0
            j = a[:, 1].astype(np.float64) + off - j0
            inb = (i >= 0) & (i < n) & (j >= 0) & (j < n)
            k = np.flatnonzero(inb)
            nin += len(k)
            gone[k] |= newwater[j[k].astype(int), i[k].astype(int)]
        log('  %s: %d in the square(s), %d on new water -> out' % (ext, nin, int(gone.sum())))
        if not gone.any():
            continue
        with open(p + '.part', 'wb') as f:
            f.write(b[:8] + struct.pack('<i', int(cnt - gone.sum())) + a[~gone].tobytes() + b[12 + 4 * stride * cnt:])
        if ext == '.vbtrees':
            lb = open(p + '.lean', 'rb').read()
            assert struct.unpack('<i', lb[8:12])[0] == cnt, 'lean file out of step'
            la = np.frombuffer(lb[12:12 + cnt], np.uint8)
            with open(p + '.lean.part', 'wb') as f:
                f.write(lb[:8] + struct.pack('<i', int(cnt - gone.sum())) + la[~gone].tobytes())
            if not os.path.exists(p + '.lean' + tag):
                os.link(p + '.lean', p + '.lean' + tag)
            os.replace(p + '.lean.part', p + '.lean')
        if not os.path.exists(p + tag):
            os.link(p, p + tag)
        os.replace(p + '.part', p)


def undo(name):
    d = '%s/%s' % (SQ, name)
    u = np.load(d + '/undo.npz')
    _, i0, j0, n = name.split('_')
    i0, j0, n = int(i0), int(j0), int(n)
    dem = np.memmap(BAKE + '.vbdem', np.float32, 'r+', DEMH.size, (W, W))
    cov = np.memmap(BAKE + '.vbcov', np.uint8, 'r+', COVH.size, (2, W, W))
    dem[j0:j0 + n, i0:i0 + n] = u['dem']
    cov[:, j0:j0 + n, i0:i0 + n] = u['cov']
    dem.flush(), cov.flush()
    del dem, cov
    for ext in ('.vbtrees', '.vbtrees.lean', '.vbshrubs', '.vbboulders'):
        if os.path.exists(BAKE + ext + '.before-' + name):
            os.replace(BAKE + ext + '.before-' + name, BAKE + ext)
    os.replace(d + '/undo.npz', d + '/undo.npz.undone')
    patch_tiles(i0, j0, n)
    if not game_running():
        finish(name)
    log('undo %s: written -- the map takes it when the game next starts (--finish %s swaps the tiles in at its close)' % (name, name))


def one_body_no_step(dem, cov):
    """step 3 above, on the reshaped square: returns how many water / land cells moved"""
    water = (cov[0] >> 4) == 5
    lab, nb = ndimage.label(water)
    if nb == 0:
        return 0, 0
    lo = ndimage.minimum(dem, lab, np.arange(1, nb + 1))
    hi = ndimage.maximum(dem, lab, np.arange(1, nb + 1))
    old = dem.copy()
    nw = 0
    objs = ndimage.find_objects(lab)
    for k in np.flatnonzero(hi - lo > STEP_MIN_M) + 1:
        sl = objs[k - 1]
        pad = int(3 * LONG_SIGMA_M)
        y0, y1 = max(sl[0].start - pad, 0), min(sl[0].stop + pad, dem.shape[0])
        x0, x1 = max(sl[1].start - pad, 0), min(sl[1].stop + pad, dem.shape[1])
        m = lab[y0:y1, x0:x1] == k
        sub = dem[y0:y1, x0:x1]
        num = ndimage.gaussian_filter(np.where(m, sub, 0.0), LONG_SIGMA_M)
        den = ndimage.gaussian_filter(m.astype(np.float64), LONG_SIGMA_M)
        sm = np.where(den > 1e-6, num / np.maximum(den, 1e-6), sub)
        sub[m] = sm[m]
        nw += int(m.sum())
        log('  body %d: %d cells, water %.2f..%.2f m -> %.2f..%.2f m (sigma %.0f m)' % (
            k, int(m.sum()), lo[k - 1], hi[k - 1], float(sm[m].min()), float(sm[m].max()), LONG_SIGMA_M))
    # land beside water that came up: never under it -- a floor a voxel and a half over the water, falling away
    rose = water & (dem > old + 0.01)
    if not rose.any():
        return nw, 0
    dd, (ny, nx) = ndimage.distance_transform_edt(~water, return_indices=True)
    base = dem[ny, nx] + FLOOR_EDGE_M
    floor = base - FLOOR_SLOPE * np.maximum(0.0, dd - 1.5)
    near_rose = ndimage.binary_dilation(rose, iterations=int(FLOOR_REACH_M))
    up = ~water & near_rose & (dd < FLOOR_REACH_M) & (dem < floor)
    fade = np.clip((FLOOR_REACH_M - dd) / FLOOR_FADE_M, 0.0, 1.0); fade = fade * fade * (3.0 - 2.0 * fade)
    rise = FLOOR_MAX_RISE_M * np.tanh(np.clip(floor - dem, 0.0, None) / FLOOR_MAX_RISE_M) * fade
    lipc = dd <= 1.5   # (the cells touching the water still a voxel over it -- never under its level)
    rise = np.where(lipc, np.clip(floor - dem, 0.0, None), rise)
    dem[up] = (dem + rise)[up]
    return nw, int(up.sum())


def finish(name):
    finish_many([name])


def finish_many(names):
    """the game closed: the plants on new water out (their files were open), and <map>.vbtile.patch (tools/vbtpatch, the
    squares' tiles made again, the rest copied) in as the map's .vbtile -- the old one kept as .vbtile.before-<first name>"""
    said = False
    while game_running():
        if not said:
            log('finish %d square(s): waiting for the game (v1.exe) to close' % len(names))
            said = True
        time.sleep(5)
    sqs = []
    cov = np.memmap(BAKE + '.vbcov', np.uint8, 'r', COVH.size, (2, W, W))
    for name in names:
        _, i0, j0, n = name.split('_')
        i0, j0, n = int(i0), int(j0), int(n)
        u = np.load('%s/%s/undo.npz' % (SQ, name))
        now = np.asarray(cov[0, j0:j0 + n, i0:i0 + n])
        sqs.append((i0, j0, n, ((now >> 4) == 5) & ((u['cov'][0] >> 4) != 5)))
    del cov
    plants_many(names[0] if len(names) == 1 else 'batch-' + time.strftime('%Y%m%d-%H%M'), sqs)
    patch = BAKE + '.vbtile.patch'
    if os.path.exists(patch):
        keep = BAKE + '.vbtile.before-' + names[0]
        if not os.path.exists(keep):
            os.replace(BAKE + '.vbtile', keep)
        else:
            os.remove(BAKE + '.vbtile')   # (an older copy is kept already -- the first square's)
        os.replace(patch, BAKE + '.vbtile')
        os.utime(BAKE + '.vbtile', None)   # (newer than the .vbdem: the launch never bakes it again)
        log('finish: the patched .vbtile is the map now (old kept: %s)' % keep)
    log('finish %d square(s): DONE' % len(names))


def apply_square(x, z, n, dry=False):
    """steps 1-4 for one square; its name, or None (overlap / failure)"""
    i0, j0 = int(round(x + W / 2 - n / 2)), int(round(z + W / 2 - n / 2))
    i0, j0 = min(max(i0, 0), W - n), min(max(j0, 0), W - n)   # (inside the map: a square off its edge crops short)
    name = 'sq_%d_%d_%d' % (i0, j0, n)
    for nm, i, j, m in squares_done() + [('fine box', 54800, 62800, 2500)]:
        if nm == 'fine box':   # (V2_FINE_BOX's main lake, x 4800..7300 z 12800..16800: one level a body there already)
            if i0 < 57300 and 54800 < i0 + n and j0 < 66800 and 62800 < j0 + n:
                log('%s: in the main lake\'s fine box -- skipped' % name)
                return None
            continue
        if i0 < i + m and i < i0 + n and j0 < j + m and j < j0 + n:
            log('%s: overlaps %s -- skipped' % (name, nm))
            return None
    d = '%s/%s' % (SQ, name)
    os.makedirs(d, exist_ok=True)
    log('%s: world x %.0f..%.0f z %.0f..%.0f' % (name, i0 - W / 2, i0 + n - W / 2, j0 - W / 2, j0 + n - W / 2))
    with open(BAKE + '.vbdem', 'rb') as f:
        dh = list(DEMH.unpack(f.read(DEMH.size)))
    with open(BAKE + '.vbcov', 'rb') as f:
        ch = list(COVH.unpack(f.read(COVH.size)))
    dem = np.memmap(BAKE + '.vbdem', np.float32, 'r', DEMH.size, (W, W))
    cov = np.memmap(BAKE + '.vbcov', np.uint8, 'r', COVH.size, (2, W, W))
    d0 = np.asarray(dem[j0:j0 + n, i0:i0 + n]).copy()
    c0 = np.asarray(cov[:, j0:j0 + n, i0:i0 + n]).copy()
    del dem, cov
    # 1. the crop, a map of its own (only its size and lowest ground matter to smoothshore)
    for ext in ('.vbdem', '.vbcov'):
        for p in (d + '/crop' + ext, d + '/crop' + ext + '.before-shore-2026-11-30'):
            if os.path.exists(p):
                os.remove(p)
    dh[1], dh[2], dh[9], dh[10] = n, n, float(d0.min()), float(d0.max())
    ch[1], ch[2] = n, n
    with open(d + '/crop.vbdem', 'wb') as f:
        f.write(DEMH.pack(*dh) + d0.astype('<f4').tobytes())
    with open(d + '/crop.vbcov', 'wb') as f:
        f.write(COVH.pack(*ch) + c0.tobytes())
    # 2. water.bat's shore pass
    r = subprocess.run([sys.executable, '-I', os.path.join(TOOLS, 'smoothshore.py'), d + '/crop.vbdem'],
                       capture_output=True, text=True)
    for ln in r.stdout.strip().splitlines():
        log('  smoothshore: ' + ln.strip())
    if r.returncode:
        log('smoothshore FAILED -- this square untouched: ' + r.stderr[-800:])
        return None
    d1 = np.fromfile(d + '/crop.vbdem', '<f4', offset=DEMH.size).reshape(n, n).astype(np.float64)
    c1 = np.fromfile(d + '/crop.vbcov', np.uint8, offset=COVH.size).reshape(2, n, n)
    # 3. one body, no step
    nw, nl = one_body_no_step(d1, c1)
    log('  one body, no step: %d water cells smoothed, %d land cells held over them' % (nw, nl))
    # 4. into dia100, faded out at the square's edge
    e = np.minimum(np.arange(n), np.arange(n)[::-1]).astype(np.float64)
    w = np.clip(np.minimum(e[:, None], e[None, :]) / FADE_M, 0.0, 1.0)
    nd = (d0 + w * (d1 - d0)).astype(np.float32)
    nc = np.where((w >= 0.5)[None], c1, c0)
    newwater = ((nc[0] >> 4) == 5) & ((c0[0] >> 4) != 5)
    log('  -> dia100: %d heights changed (max %.1f m), %d cover cells, %d cells new water, %d no longer water' % (
        int((np.abs(nd - d0) > 1e-3).sum()), float(np.abs(nd - d0).max()), int((nc != c0).any(0).sum()), int(newwater.sum()),
        int((((c0[0] >> 4) == 5) & ((nc[0] >> 4) != 5)).sum())))
    if dry:
        log('  --dry: dia100 untouched')
        return None
    np.savez(d + '/undo.npz', dem=d0, cov=c0)
    dem = np.memmap(BAKE + '.vbdem', np.float32, 'r+', DEMH.size, (W, W))
    cov = np.memmap(BAKE + '.vbcov', np.uint8, 'r+', COVH.size, (2, W, W))
    dem[j0:j0 + n, i0:i0 + n] = nd
    cov[:, j0:j0 + n, i0:i0 + n] = nc
    dem.flush(), cov.flush()
    del dem, cov
    return name


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument('--finish')
    ap.add_argument('--batch')
    ap.add_argument('--no-tiles', action='store_true')   # (batch: the map data only -- --tiles-all later)
    ap.add_argument('--tiles-all', action='store_true')   # (every square with an undo: ONE tile pass, then the plants + swap)   # (a file of "x z" lines, world metres: every square, then ONE tile pass and ONE plant pass)
    ap.add_argument('--x', type=float)
    ap.add_argument('--z', type=float)
    ap.add_argument('--n', type=int, default=2000)
    ap.add_argument('--retile', action='store_true')
    ap.add_argument('--undo')
    ap.add_argument('--dry', action='store_true')   # (everything up to dia100: the numbers only)
    a = ap.parse_args()
    if a.finish:
        return finish_many(a.finish.split(','))
    if a.undo:
        return undo(a.undo)
    if a.tiles_all:
        names = sorted(nm for nm in os.listdir(SQ) if nm.startswith('sq_') and os.path.exists('%s/%s/undo.npz' % (SQ, nm)))
        log('tiles-all: %d square(s)' % len(names))
        patch_tiles(0, 0, 0, squares=[tuple(int(v) for v in nm.split('_')[1:]) for nm in names])
        with open(SQ + '/batch-names.txt', 'w') as f:
            f.write(','.join(names))
        if not game_running():
            finish_many(names)
        else:
            log('  game running: the plants and the tiles go in when it closes -- python tools/shore_square.py --finish "$(cat %s/batch-names.txt)"' % SQ)
        return
    if a.batch:
        xs = [tuple(float(v) for v in ln.split()[:2]) for ln in open(a.batch) if ln.strip() and not ln.startswith('#')]
        names = []
        for k, (x, z) in enumerate(xs):
            log('batch %d / %d' % (k + 1, len(xs)))
            nm = apply_square(x, z, a.n, a.dry)
            if nm:
                names.append(nm)
        if a.dry or not names or a.no_tiles:
            log('batch: %d square(s) written' % len(names))
            return
        with open(SQ + '/batch-names.txt', 'w') as f:
            f.write(','.join(names))
        patch_tiles(0, 0, 0, squares=[tuple(int(v) for v in nm.split('_')[1:]) for nm in names])
        if not game_running():
            finish_many(names)
        else:
            log('  game running: the plants and the tiles go in when it closes -- python tools/shore_square.py --finish "$(cat %s/batch-names.txt)"' % SQ)
        log('batch DONE: %d square(s)' % len(names))
        return
    name = apply_square(a.x, a.z, a.n, a.dry)
    if not name:
        return
    _, i0, j0, n = name.split('_')
    patch_tiles(int(i0), int(j0), int(n))
    if a.retile:
        retile()
    elif not game_running():
        finish(name)
    else:
        log('  game running: the plants and the tiles go in when it closes -- python tools/shore_square.py --finish %s' % name)
    log('DONE %s -- undo: python tools/shore_square.py --undo %s' % (name, name))


if __name__ == '__main__':
    try:
        main()
    except SystemExit:
        raise
    except BaseException as ex:
        log('FAILED -- %r' % (ex,))
        raise
