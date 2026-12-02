"""WATER.BAT'S SHORES INTO EARTH.BAT (user 2026-12-01: "can you also apply the water.bat beach changes to earth.bat to the
same 2km area").

water.bat's lake3 is a 2 km crop of dia100, cut EXACTLY (its .before-shore-2026-11-30 files = dia100's cells at
i 55218.., j 64702.. -- checked to the bit, heights and both cover planes). tools/smoothshore.py reshaped it (exposed bed,
puddles, islands, shores, banks, steep sand laid back). This puts the result into dia100's own .vbdem / .vbcov:
  * the change FADED OUT over the last FADE_M inside the square's edge (the lake goes on past it in earth.bat: an edit
    stopping dead at the edge would stand as a step) -- heights by the weight, cover where the weight is over a half
  * trees / shrubs / loose boulders on cells that became WATER dropped (the lean file kept in step with the trees)
  * the .vbtile built again (vbtiles.exe, as pond_unify / reservoir_pool do)
Undo: bake/dia100.lake3-undo.npz (the square's old cells) + <file>.before-lake3 for the plant/boulder files (python this --undo).
WAITS for the game (v1.exe) to close.   python tools/lake3_to_dia100.py [--now] [--undo]   (log dnr/lake3_to_dia100.log)"""
import os, struct, subprocess, sys, time
import numpy as np
from scipy import ndimage

TOOLS = os.path.dirname(os.path.abspath(__file__))
W = 100000
I0, J0, N = 55218, 64702, 2000
FADE_M = 50
BAKE = 'C:/voxelbit/source/places/diablo/bake/dia100'
LK = 'C:/voxelbit/source/places/lake/bake/lake3'
TAG = '.before-shore-2026-11-30'
UNDO = BAKE + '.lake3-undo.npz'
LOG = open('C:/voxelbit/source/places/diablo/dnr/lake3_to_dia100.log', 'a', buffering=1, encoding='utf-8')


def log(*a):
    s = time.strftime('%H:%M:%S ') + ' '.join(str(x) for x in a)
    print(s, flush=True)
    LOG.write(s + '\n')


def game_running():
    r = subprocess.run(['tasklist', '/FI', 'IMAGENAME eq v1.exe'], capture_output=True, text=True)
    return 'v1.exe' in r.stdout.lower()


def retile():
    t0 = time.time()
    r = subprocess.run([os.path.join(TOOLS, 'vbtiles.exe'), BAKE + '.vbdem', BAKE + '.vbcov', BAKE + '.vbtile.part'],
                       capture_output=True, text=True)
    log('vbtiles exit %d in %.0f s: %s' % (r.returncode, time.time() - t0, (r.stdout.strip().splitlines() or [''])[-1]))
    if r.returncode:
        log('vbtiles FAILED -- the old .vbtile is untouched: ' + r.stderr[-500:])
        sys.exit(1)
    os.replace(BAKE + '.vbtile.part', BAKE + '.vbtile')


def plants(newwater):
    """records standing on a cell that became water: out (block metres for trees / shrubs, world for boulders)"""
    for ext, stride, off in (('.vbtrees', 4, 0.0), ('.vbshrubs', 4, 0.0), ('.vbboulders', 8, W / 2)):
        p = BAKE + ext
        b = open(p, 'rb').read()
        n = struct.unpack('<i', b[8:12])[0]
        a = np.frombuffer(b[12:12 + 4 * stride * n], np.float32).reshape(n, stride)
        i = a[:, 0].astype(np.float64) + off - I0
        j = a[:, 1].astype(np.float64) + off - J0
        inb = (i >= 0) & (i < N) & (j >= 0) & (j < N)
        gone = np.zeros(n, bool)
        k = np.flatnonzero(inb)
        gone[k] = newwater[j[k].astype(int), i[k].astype(int)]
        log('  %s: %d in the square, %d on new water -> out' % (ext, int(inb.sum()), int(gone.sum())))
        if not gone.any():
            continue
        with open(p + '.part', 'wb') as f:
            f.write(b[:8] + struct.pack('<i', int(n - gone.sum())) + a[~gone].tobytes() + b[12 + 4 * stride * n:])
        if ext == '.vbtrees':
            lb = open(p + '.lean', 'rb').read()
            assert struct.unpack('<i', lb[8:12])[0] == n, 'lean file out of step'
            la = np.frombuffer(lb[12:12 + n], np.uint8)
            with open(p + '.lean.part', 'wb') as f:
                f.write(lb[:8] + struct.pack('<i', int(n - gone.sum())) + la[~gone].tobytes())
            if not os.path.exists(p + '.lean.before-lake3'):
                os.link(p + '.lean', p + '.lean.before-lake3')
            os.replace(p + '.lean.part', p + '.lean')
        if not os.path.exists(p + '.before-lake3'):
            os.link(p, p + '.before-lake3')
        os.replace(p + '.part', p)


def undo():
    if not os.path.exists(UNDO):
        sys.exit('no ' + UNDO)
    u = np.load(UNDO)
    dem = np.memmap(BAKE + '.vbdem', np.float32, 'r+', 104, (W, W))
    cov = np.memmap(BAKE + '.vbcov', np.uint8, 'r+', 210, (2, W, W))
    dem[J0:J0 + N, I0:I0 + N] = u['dem']
    cov[:, J0:J0 + N, I0:I0 + N] = u['cov']
    dem.flush(), cov.flush()
    del dem, cov
    for ext in ('.vbtrees', '.vbtrees.lean', '.vbshrubs', '.vbboulders'):
        if os.path.exists(BAKE + ext + '.before-lake3'):
            os.replace(BAKE + ext + '.before-lake3', BAKE + ext)
    retile()
    os.replace(UNDO, UNDO + '.undone')
    log('undo: done')


def main():
    if '--now' not in sys.argv:
        said = False
        while game_running():
            if not said:
                log('waiting for the game (v1.exe) to close')
                said = True
            time.sleep(60)
    if game_running():
        sys.exit('the game is running')
    if '--undo' in sys.argv:
        return undo()
    if os.path.exists(UNDO):
        sys.exit('already applied (%s) -- --undo first' % UNDO)
    d0 = np.fromfile(LK + '.vbdem' + TAG, '<f4', offset=104).reshape(N, N)
    d1 = np.fromfile(LK + '.vbdem', '<f4', offset=104).reshape(N, N)
    c0 = np.fromfile(LK + '.vbcov' + TAG, np.uint8, offset=210).reshape(2, N, N)
    c1 = np.fromfile(LK + '.vbcov', np.uint8, offset=210).reshape(2, N, N)
    dem = np.memmap(BAKE + '.vbdem', np.float32, 'r+', 104, (W, W))
    cov = np.memmap(BAKE + '.vbcov', np.uint8, 'r+', 210, (2, W, W))
    old_d = np.asarray(dem[J0:J0 + N, I0:I0 + N]).copy()
    old_c = np.asarray(cov[:, J0:J0 + N, I0:I0 + N]).copy()
    if not (np.array_equal(old_d, d0) and np.array_equal(old_c, c0)):
        sys.exit('dia100 is no longer what lake3 was cut from -- nothing done')
    np.savez(UNDO, dem=old_d, cov=old_c)
    e = np.minimum(np.arange(N), np.arange(N)[::-1]).astype(np.float64)
    w = np.clip(np.minimum(e[:, None], e[None, :]) / FADE_M, 0.0, 1.0)
    nd = (d0 + w * (d1.astype(np.float64) - d0)).astype(np.float32)
    nc = np.where((w >= 0.5)[None], c1, c0)
    newwater = ((nc[0] >> 4) == 5) & ((c0[0] >> 4) != 5)
    log('lake3 -> dia100: %d heights changed (max %.1f m), %d cover cells, %d cells new water, %d no longer water' % (
        int((np.abs(nd - d0) > 1e-3).sum()), float(np.abs(nd - d0).max()), int((nc != c0).any(0).sum()), int(newwater.sum()),
        int((((c0[0] >> 4) == 5) & ((nc[0] >> 4) != 5)).sum())))
    dem[J0:J0 + N, I0:I0 + N] = nd
    cov[:, J0:J0 + N, I0:I0 + N] = nc
    dem.flush(), cov.flush()
    del dem, cov
    plants(newwater)
    retile()
    log('DONE -- undo: python tools/lake3_to_dia100.py --undo')


if __name__ == '__main__':
    try:
        main()
    except SystemExit:
        raise
    except BaseException as ex:
        log('FAILED -- %r' % (ex,))
        raise
