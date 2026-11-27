"""ONE POND, ONE SURFACE (user 2026-11-27, Big Beaver Creek's pond, 9 km north of Diablo: "the water is artifacting: theres
lines" + "also round out that lake as well. theres a sharp corner").

Two lidar surveys flattened the pond on different days: one at 495.00 m, the other at 495.41 m over a straight-edged
polygon (its breakline -- the sharp corner) and thin slivers along the creek. The cover calls all of it water, so the
engine drew one water body over ground standing 41 cm proud along the slivers -- each outlined by the waterline's foam
(the lines) -- and the polygon's straight edges as shore.

Here, in a square round (--x, --z, --r): the cover-water body at the point; its MAIN surface (the level most of it is
flattened at); every part of it flattened higher (within --rise, default 1 m) is lowered to that surface -- except where
the higher polygon's outline is rounded (a morphological opening, --round m, default 20) to take off its straight edges
and corner: what that trims becomes shore (the cover of the shore nearest it; its ground left as it was). Thin parts of
the higher surface (slivers, under 1000 m2) are all lowered, never trimmed.

    py -3 tools/pond_unify.py BLOCK.vbdem --x 316 --z -9021 --r 400 [--round 20] [--dry]
    py -3 tools/pond_unify.py BLOCK.vbdem --undo        (from BLOCK.pondunify-undo.npz)

Writes the DEM and the cover in place (their undo first), then rebuilds the .vbtile (vbtiles.exe). Refuses while v1.exe
runs (the game streams the .vbtile this rewrites).
"""
import os, subprocess, sys
import numpy as np
from scipy import ndimage as nd

TOOLS = os.path.dirname(os.path.abspath(__file__))
W = 100000


def arg(name, default=None, cast=float):
    return cast(sys.argv[sys.argv.index(name) + 1]) if name in sys.argv else default


def game_running():
    out = subprocess.run(['tasklist', '/FI', 'IMAGENAME eq v1.exe', '/NH'], capture_output=True, text=True).stdout
    return 'v1.exe' in out


def retile(base):
    r = subprocess.run([os.path.join(TOOLS, 'vbtiles.exe'), base + '.vbdem', base + '.vbcov', base + '.vbtile.part'],
                       capture_output=True, text=True)
    print('vbtiles exit %d %s' % (r.returncode, (r.stdout.strip().splitlines() or [''])[-1]), flush=True)
    if r.returncode != 0:
        sys.exit('pond_unify: vbtiles failed -- the old .vbtile is untouched')
    os.replace(base + '.vbtile.part', base + '.vbtile')


def main():
    dem_path = sys.argv[1]
    base = dem_path[:-len('.vbdem')]
    undo = base + '.pondunify-undo.npz'
    dry = '--dry' in sys.argv
    if not dry and game_running():
        sys.exit('pond_unify: the game is running -- it streams this map from the .vbtile this rewrites. Close it first.')
    ox = (W - 1) / 2
    mode = 'r' if dry else 'r+'
    dem = np.memmap(dem_path, dtype='<f4', mode=mode, offset=104, shape=(W, W))
    cov = np.memmap(base + '.vbcov', dtype=np.uint8, mode=mode, offset=210, shape=(W, W))
    if '--undo' in sys.argv:
        with np.load(undo) as u:
            rr, cc = u['rows'], u['cols']
            dem[rr, cc] = u['dem']
            cov[rr, cc] = u['cov']
        dem.flush(), cov.flush()
        os.replace(undo, undo + '.used')
        print('pond_unify: undone (%d cells)' % len(rr))
        retile(base)
        return
    if not dry and os.path.exists(undo):
        sys.exit('pond_unify: %s exists -- undo it first (or move it aside)' % undo)
    cx, cz, R = arg('--x'), arg('--z'), arg('--r', 400.0)
    rnd, rise = arg('--round', 20.0), arg('--rise', 1.0)
    r0, c0 = int(round(cz + ox - R)), int(round(cx + ox - R))
    n = int(2 * R)
    a = np.asarray(dem[r0:r0 + n, c0:c0 + n]).astype(np.float64)
    c = np.asarray(cov[r0:r0 + n, c0:c0 + n])
    wet = (c >> 4) == 5
    lab, _ = nd.label(wet, structure=np.ones((3, 3)))
    k = lab[n // 2, n // 2]
    if not k:
        win = lab[n // 2 - 25:n // 2 + 25, n // 2 - 25:n // 2 + 25]
        k = int(np.bincount(win[win > 0]).argmax()) if (win > 0).any() else 0
    if not k:
        sys.exit('pond_unify: no cover water at the point')
    body = lab == k
    v, cnt = np.unique(np.round(a[body], 2), return_counts=True)
    lvl = float(v[np.argmax(cnt)])
    hi = body & (a > lvl + 0.05) & (a <= lvl + rise)
    hl, hn = nd.label(hi, structure=np.ones((3, 3)))
    sizes = nd.sum(hi, hl, index=np.arange(1, hn + 1)) if hn else np.zeros(0)
    big = np.isin(hl, np.nonzero(sizes >= 1000)[0] + 1)
    thin = hi & ~big
    yy, xx = np.mgrid[-int(rnd):int(rnd) + 1, -int(rnd):int(rnd) + 1]
    disk = xx * xx + yy * yy <= rnd * rnd
    rounded = nd.binary_opening(body, structure=disk)
    keep_big = big & rounded
    trim = big & ~rounded
    lower = thin | keep_big
    print('pond_unify: the body %.0f m2, main surface %.2f m; higher parts %d (%.0f m2): %.0f m2 lowered to the surface, '
          '%.0f m2 of their outline rounded off to shore (--round %.0f m)'
          % (body.sum(), lvl, hn, hi.sum(), lower.sum(), trim.sum(), rnd), flush=True)
    if dry:
        print('dry run -- nothing written')
        return
    # the shore's cover for the trimmed cells: the nearest cell that is not water
    land = (c >> 4) != 5
    _, (iy, ix) = nd.distance_transform_edt(~land, return_indices=True)
    nc = c.copy()
    nc[trim] = c[iy[trim], ix[trim]]
    na = a.copy()
    na[lower] = lvl
    ch = lower | trim
    rr, cc = np.nonzero(ch)
    np.savez(undo, rows=(rr + r0).astype(np.int64), cols=(cc + c0).astype(np.int64),
             dem=a[ch].astype('<f4'), cov=c[ch].astype(np.uint8))
    dem[r0 + rr, c0 + cc] = na[ch].astype('<f4')
    cov[r0 + rr, c0 + cc] = nc[ch]
    dem.flush(), cov.flush()
    print('pond_unify: %d cells written (undo: %s)' % (len(rr), undo), flush=True)
    retile(base)


if __name__ == '__main__':
    main()
