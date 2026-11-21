"""A RESERVOIR AT FULL POOL (user 2026-11-20, the 80 km North Cascades: "the Ross flats look terrible").

The photo and the lidar caught Ross Lake drawn down -- its water at 473.3 m, 15 m under its full pool of 488.4 m
(1602.5 ft, Seattle City Light's normal maximum; it is full from late June to the fall drawdown). The dry lakebed came
out as a maze of mud flats, braided channels and grey stumps at the north end and a bare ring round the rest, and every
later pass (water_clean, shore_sand) made it worse by treating it as shore.

Every cell under the pool's level joined to the reservoir's water through cells under it becomes water at that level:
cover byte of the nearest old water cell, height = the level (the engine makes the bed from the surface). A cell lower
than --block that is not the reservoir's own water is never flooded or crossed -- it stops the fill running over the
dam into the valley below. Roads (class 12) are left. Trees, shrubs and boulders on the new water go.

    py -3 reservoir_pool.py --place diablo --km 80 --box X0 Z0 X1 Z1 --lake 473.3 --level 488.4 --block 472
                            [--dry] [--preview out.png] [--no-retile]
    py -3 reservoir_pool.py --place diablo --km 80 --undo

(--box in world metres, x east, z south; --lake = the reservoir's water height in the DEM as baked.)
Undo: <bake>.pool-undo.npz + <bake>.{vbtrees,vbshrubs,vbboulders}.before-pool. Refuses while v1.exe runs.
"""
import os, shutil, struct, subprocess, sys, time

import numpy as np
from scipy import ndimage

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from places import P  # noqa: E402

KM = int(sys.argv[sys.argv.index('--km') + 1]) if '--km' in sys.argv else P['km']
W = KM * 1000
BAKE = P['dir'] + '/bake/%s%d' % (P['prefix'], KM)
TOOLS = os.path.dirname(os.path.abspath(__file__))
UNDO = BAKE + '.pool-undo.npz'
PTS = (('.vbtrees', 4, 0.0), ('.vbshrubs', 4, 0.0), ('.vbboulders', 8, W / 2))   # (as dam_road / shore_sand)


def arg(name, n=1, cast=float):
    k = sys.argv.index(name)
    v = [cast(s) for s in sys.argv[k + 1:k + 1 + n]]
    return v if n > 1 else v[0]


def log(s):
    print(time.strftime('%H:%M:%S'), s, flush=True)


def game_running():
    r = subprocess.run(['tasklist', '/FI', 'IMAGENAME eq v1.exe', '/NH'], capture_output=True, text=True)
    return 'v1.exe' in r.stdout


def load_pts(path, stride):
    b = open(path, 'rb').read()
    n = struct.unpack('<i', b[8:12])[0]
    return b, np.frombuffer(b[12:12 + 4 * stride * n], np.float32).reshape(n, stride)


def retile():
    r = subprocess.run([os.path.join(TOOLS, 'vbtiles.exe'), BAKE + '.vbdem', BAKE + '.vbcov', BAKE + '.vbtile.part'],
                       capture_output=True, text=True)
    log('vbtiles exit %d %s' % (r.returncode, (r.stdout.strip().splitlines() or [''])[-1]))
    if r.returncode:
        sys.exit(r.stderr[-2000:])
    os.replace(BAKE + '.vbtile.part', BAKE + '.vbtile')


def run(dry):
    if not dry and game_running():
        sys.exit('reservoir_pool: the game is running -- close it first.')
    if not dry and os.path.exists(UNDO):
        sys.exit('reservoir_pool: already applied (%s) -- --undo first' % UNDO)
    x0, z0, x1, z1 = arg('--box', 4, int)
    lake, level, block = arg('--lake'), arg('--level'), arg('--block')
    a0, a1, b0, b1 = z0 + W // 2, z1 + W // 2, x0 + W // 2, x1 + W // 2
    cov = np.memmap(BAKE + '.vbcov', np.uint8, 'r' if dry else 'r+', 210, (2, W, W))
    dem = np.memmap(BAKE + '.vbdem', np.float32, 'r' if dry else 'r+', 104, (W, W))
    c8 = np.asarray(cov[0, a0:a1, b0:b1])
    h = np.asarray(dem[a0:a1, b0:b1])
    cls = c8 >> 4
    water = cls == 5
    own = water & (np.abs(h - lake) < 0.5)
    log('reservoir_pool: box %dx%d m, %d cells of the reservoir at %.1f m' % (x1 - x0, z1 - z0, int(own.sum()), lake))
    ok = (h < level) & ((h >= block) | own) & (cls != 12)
    lab, n = ndimage.label(ok, structure=np.ones((3, 3), bool))
    keep = np.zeros(n + 1, bool)
    keep[np.unique(lab[own])] = True
    keep[0] = False
    fill = keep[lab]
    del lab, ok
    # never past the box's own edge unknown: a fill touching it means the box is too small
    edge = fill[0, :].sum() + fill[-1, :].sum() + fill[:, 0].sum() + fill[:, -1].sum()
    new = fill & ~water
    raised = fill & water
    log('reservoir_pool: %.2f km2 of dry lakebed flooded, %.2f km2 of water raised to %.1f m; %d cells on the box edge'
        % (new.sum() / 1e6, raised.sum() / 1e6, level, int(edge)))
    jj, ii = np.nonzero(fill)
    log('  the fill spans x %d..%d, z %d..%d' % (ii.min() + x0, ii.max() + x0, jj.min() + z0, jj.max() + z0))
    if '--preview' in sys.argv:
        from PIL import Image
        s = 8
        img = np.zeros((fill.shape[0] // s, fill.shape[1] // s, 3), np.uint8)
        f, w_, nw = fill[::s, ::s], water[::s, ::s], new[::s, ::s]
        sub = h[::s, ::s]
        g = np.clip((sub - sub.min()) / max(1.0, float(np.percentile(sub, 99) - sub.min())) * 200 + 30, 0, 255).astype(np.uint8)
        img[...] = g[..., None]
        img[w_] = (30, 90, 200)
        img[nw[:img.shape[0], :img.shape[1]]] = (255, 120, 0)
        Image.fromarray(img).save(sys.argv[sys.argv.index('--preview') + 1])
        log('preview -> ' + sys.argv[sys.argv.index('--preview') + 1])
    if dry:
        return
    # the new water's look: the nearest old water cell's byte
    _, (wi, wj) = ndimage.distance_transform_edt(~water, return_indices=True)
    nj, ni = np.nonzero(new)
    cells = (jj.astype(np.int64) + a0) * W + (ii.astype(np.int64) + b0)
    np.savez(UNDO, cells=cells, oldc=c8[jj, ii], oldh=h[jj, ii])
    c8[nj, ni] = c8[wi[nj, ni], wj[nj, ni]]
    h[jj, ii] = level
    cov[0, a0:a1, b0:b1] = c8
    dem[a0:a1, b0:b1] = h
    cov.flush()
    dem.flush()
    del cov, dem
    log('reservoir_pool: written')
    for ext, stride, off in PTS:
        p = BAKE + ext
        if not os.path.exists(p):
            continue
        b, a = load_pts(p, stride)
        gi = np.floor(a[:, 0] + off).astype(np.int64) - b0
        gj = np.floor(a[:, 1] + off).astype(np.int64) - a0
        inb = (gi >= 0) & (gi < fill.shape[1]) & (gj >= 0) & (gj < fill.shape[0])
        wet = np.zeros(len(a), bool)
        wet[inb] = fill[gj[inb], gi[inb]]
        if not wet.any():
            continue
        shutil.copyfile(p, p + '.before-pool')
        k = a[~wet]
        with open(p + '.part', 'wb') as f:
            f.write(b[:8] + struct.pack('<i', len(k)) + k.tobytes())
        os.replace(p + '.part', p)
        log('  %s: %d of %d under the water, taken out' % (ext, int(wet.sum()), len(a)))
    if '--no-retile' not in sys.argv:
        retile()


def undo():
    if game_running():
        sys.exit('reservoir_pool: the game is running -- close it first.')
    with np.load(UNDO) as u:
        cells, oldc, oldh = u['cells'], u['oldc'], u['oldh']
    cov = np.memmap(BAKE + '.vbcov', np.uint8, 'r+', 210, (2, W, W))
    dem = np.memmap(BAKE + '.vbdem', np.float32, 'r+', 104, (W, W))
    cov[0].reshape(-1)[cells] = oldc
    dem.reshape(-1)[cells] = oldh
    cov.flush()
    dem.flush()
    del cov, dem
    for ext, _, _ in PTS:
        if os.path.exists(BAKE + ext + '.before-pool'):
            os.replace(BAKE + ext + '.before-pool', BAKE + ext)
    os.remove(UNDO)
    log('reservoir_pool: undone (%d cells back)' % len(cells))
    retile()


if __name__ == '__main__':
    undo() if '--undo' in sys.argv else run('--dry' in sys.argv)
