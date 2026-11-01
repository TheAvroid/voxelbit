"""LAKE TAHOE'S BEACH, THREE TIMES OVER (user 2026-10-31: "create much larger sandy banks on the lake tahoe shores. 3x the
surface area of the sandy banks of lake tahoe").

tools/tahoe_roads_beaches.py's beach, again, on LAKE TAHOE ALONE (the water body under home 2, world (-401, -703) -- not the
island's sea, not the other lakes): its width 3x (14..37 m -> 42..111 m, the same wandering noise), the shore it may climb
6 -> 15 m over the water, the land behind eased in over 60 m (40). The sand's own rise, swell and the plants taken off it
are that tool's. Nothing of the water is taken.

    py -3 tools/tahoe_lake_beach.py --src tahoe80F --dst tahoe80V

Writes <dst>.vbdem/.vbcov/.vbtrees/.vbshrubs/.vbtile; the rest hard links to --src's.
"""
import os, shutil, struct, subprocess, sys, time
import numpy as np
from scipy import ndimage

TOOLS = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, TOOLS)
DEM_DIR = 'C:/voxelbit/engine/assets/dem'


def arg(name, default=None):
    return sys.argv[sys.argv.index(name) + 1] if name in sys.argv else default


SRC_NAME, DST_NAME = arg('--src', 'tahoe80F'), arg('--dst', 'tahoe80V')
_argv = sys.argv
sys.argv = [_argv[0], '--src', SRC_NAME, '--dst', DST_NAME]
import tahoe_roads_beaches as rb   # (its beach: the same sand, rise, swell and blend)
sys.argv = _argv
SRC, DST = rb.SRC, rb.DST
W, C = rb.W, rb.C
SCALE = float(arg('--scale', 3.0))
rb.BEACH_MIN, rb.BEACH_MAX = 14.0 * SCALE, 37.0 * SCALE
rb.BEACH_HIGH = 15.0
rb.BLEND_M = 60.0
LAKE_AT = (-401.0, -703.0)   # world: Lake Tahoe's water (home 2)
OLD_DATUM = 857.035


def log(m):
    print('[%s] %s' % (time.strftime('%H:%M:%S'), m), flush=True)


def tahoe5(cls):
    """Lake Tahoe on the 5 m grid: the water body under LAKE_AT."""
    water = cls == 5
    lab, m = ndimage.label(water, structure=np.ones((3, 3)))
    j, i = int((LAKE_AT[1] + W / 2) // C), int((LAKE_AT[0] + W / 2) // C)
    k = lab[j, i]
    if k == 0:
        sys.exit('no water under %s on the 5 m grid' % (LAKE_AT,))
    lake = lab == k
    log('Lake Tahoe: %.0f km2 of water (5 m grid)' % (lake.sum() * C * C / 1e6))
    return lake


def old_sand(cov, lake):
    """Its sand now: beach cells within 60 m of it (5 m grid)."""
    near = ndimage.distance_transform_edt(~lake) * C <= 60.0
    cls = rb.grid5(cov)
    return float(((cls == 9) & near & ~lake).sum() * C * C / 1e6)


def main():
    t0 = time.time()
    lay = {'trees': rb.recs(SRC + '.vbtrees'), 'shrubs': rb.recs(SRC + '.vbshrubs')}
    src_cov = np.memmap(SRC + '.vbcov', np.uint8, 'r', 210, (2, W, W))
    cls = rb.grid5(src_cov)
    lake = tahoe5(cls)
    log("its sand now: %.2f km2 (5 m grid)" % old_sand(src_cov, lake))
    del src_cov
    for ext in ('.vbdem', '.vbcov'):
        shutil.copyfile(SRC + ext, DST + ext + '.part')
        os.replace(DST + ext + '.part', DST + ext)
    log('copied the ground and cover (%.0f s)' % (time.time() - t0))
    dem = np.memmap(DST + '.vbdem', np.float32, 'r+', 104, (W, W))
    cov = np.memmap(DST + '.vbcov', np.uint8, 'r+', 210, (2, W, W))
    kill = rb.beaches(np.memmap(SRC + '.vbdem', np.float32, 'r', 104, (W, W)), dem, cov, lake, lay)
    del dem, cov
    log("its sand after: %.2f km2 (5 m grid)" % old_sand(np.memmap(DST + '.vbcov', np.uint8, 'r', 210, (2, W, W)), lake))
    for name, ext in (('trees', '.vbtrees'), ('shrubs', '.vbshrubs')):
        rb.write_recs(DST + ext + '.part', lay[name][~kill[name]])
        os.replace(DST + ext + '.part', DST + ext)
    r = subprocess.run([os.path.join(TOOLS, 'vbtiles.exe'), DST + '.vbdem', DST + '.vbcov', DST + '.vbtile', '--align-datum',
                        '%.6f' % OLD_DATUM], capture_output=True, text=True)
    if r.returncode != 0:
        sys.exit('vbtiles failed: ' + (r.stderr or r.stdout))
    log('tiles: %s' % r.stdout.strip().splitlines()[-1])
    for ext in ('.vbbed', '.vbbed.coarse', '.vbevt', '.vboutcrops', '.vbboulders', '.vbcavesites', '.vbplace'):
        if os.path.exists(SRC + ext):
            if os.path.exists(DST + ext):
                os.remove(DST + ext)
            os.link(SRC + ext, DST + ext)
    log('done in %.0f min' % ((time.time() - t0) / 60))


if __name__ == '__main__':
    main()
