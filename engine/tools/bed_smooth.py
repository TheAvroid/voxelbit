"""LAKE TAHOE'S SHALLOWS SMOOTHED (user 2026-10-31, a screenshot over the lake: "artifacts in the water" -- octagons with
light rims). The 1998 multibeam survey never reached the shallows; the .vbbed's cells there were filled from the nearest
surveyed ones (a chamfer: octagonal cones, ridge lines between them), and the water's shallow tint drew every ridge as a
ring. This blends the bed toward its own smooth (a Gaussian of SIGMA_M, over the lake's cells only) where it is shallow:
all of it under SHALLOW_M, easing back to the survey as it is by DEEP_M -- the deep lake keeps every surveyed metre, the
shore stays where it is (no cell gains or loses a depth).

    py -3 tools/bed_smooth.py --src tahoe80V            (rewrites <src>.vbbed in place of its hard link; .coarse goes)

The engine rebuilds <src>.vbbed.coarse from it on the next load (BedTiles: a cache older than the .vbbed is redone).
"""
import os, struct, sys, time
import numpy as np
from scipy import ndimage

DEM_DIR = 'C:/voxelbit/engine/assets/dem'


def arg(name, default=None):
    return sys.argv[sys.argv.index(name) + 1] if name in sys.argv else default


SRC = '%s/%s' % (DEM_DIR, arg('--src', 'tahoe80V'))
SIGMA_M = float(arg('--sigma', 80.0))
SHALLOW_M, DEEP_M = 100.0, 200.0


def log(m):
    print('[%s] %s' % (time.strftime('%H:%M:%S'), m), flush=True)


def main():
    t0 = time.time()
    with open(SRC + '.vbbed', 'rb') as f:
        head = f.read(32)
        mg = head[:8]
        x0, z0, cell = struct.unpack('<3f', head[8:20])
        tc, tx, ty = struct.unpack('<3i', head[20:32])
        offs = np.frombuffer(f.read(8 * tx * ty), np.int64).reshape(ty, tx).copy()
        grid = np.zeros((ty * tc, tx * tc), np.uint16)
        for j in range(ty):
            for i in range(tx):
                if offs[j, i] > 0:
                    f.seek(int(offs[j, i]))
                    grid[j * tc:(j + 1) * tc, i * tc:(i + 1) * tc] = np.frombuffer(f.read(tc * tc * 2), np.uint16).reshape(tc, tc)
    if mg[:6] != b'VBBED1':
        sys.exit('not a VBBED1')
    log('read: %d x %d cells of %.0f m, %d tiles stored' % (grid.shape[1], grid.shape[0], cell, int((offs > 0).sum())))
    wet = grid > 0
    dep = grid.astype(np.float32) / 100.0
    s = SIGMA_M / cell
    num = ndimage.gaussian_filter(dep, s)
    den = ndimage.gaussian_filter(wet.astype(np.float32), s)
    smooth = np.where(den > 1e-3, num / np.maximum(den, 1e-3), dep)
    del num, den
    t = np.clip((DEEP_M - dep) / (DEEP_M - SHALLOW_M), 0.0, 1.0)
    w = t * t * (3 - 2 * t)
    new = np.where(wet, np.maximum(0.05, dep * (1 - w) + smooth * w), 0.0)
    changed = wet & (np.abs(new - dep) > 0.5)
    log('smoothed: %.1f%% of the lake moved more than 0.5 m (max %.1f m)' % (100.0 * changed.sum() / max(1, wet.sum()),
                                                                       float(np.abs(new - dep)[wet].max())))
    out = np.clip(np.rint(new * 100.0), 0, 65535).astype(np.uint16)
    out[~wet] = 0
    out[wet & (out == 0)] = 5
    tmp = SRC + '.vbbed.part'
    with open(tmp, 'wb') as f:
        f.write(head)
        noff = np.zeros_like(offs)
        f.write(noff.tobytes())
        at = 32 + 8 * tx * ty
        for j in range(ty):
            for i in range(tx):
                if offs[j, i] > 0:
                    noff[j, i] = at
                    f.write(out[j * tc:(j + 1) * tc, i * tc:(i + 1) * tc].tobytes())
                    at += tc * tc * 2
        f.seek(32)
        f.write(noff.tobytes())
    # (its own file now, not the shared hard link -- the other maps keep theirs)
    if os.path.exists(SRC + '.vbbed'):
        os.remove(SRC + '.vbbed')
    os.replace(tmp, SRC + '.vbbed')
    if os.path.exists(SRC + '.vbbed.coarse'):
        os.remove(SRC + '.vbbed.coarse')
    log('written %s.vbbed (%.0f s); its .coarse is rebuilt on load' % (SRC, time.time() - t0))


if __name__ == '__main__':
    main()
