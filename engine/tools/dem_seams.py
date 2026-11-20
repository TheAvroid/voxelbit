"""THE LIDAR'S EDGE, BLENDED (user 2026-11-19, earth.bat on North Cascades, a straight 12 m stone wall in the wood: "theres
a wall of stone at these coords ... looks terrible. blend it in better").

A place's ground (geobake, tools/tahoe_sections.py) is the 3DEP 1 m lidar DEM where it was flown and the 10 m statewide
3DEP (fill10/, bilinear) everywhere else. The two disagree -- by 10+ m on a steep slope -- so where a survey's coverage
ends the ground steps in one 1 m cell: a straight cliff along the survey's edge, drawn as rock.

This moves the 10 m side to meet the lidar, never the lidar:
  1. L = the cells a 1 m tile has data for (dem/*.tif, their nodata masks) -- the lidar; the rest is the fill.
  2. Along L's edge (the lidar cells within kBand of the fill) D = ground - fill there: how far the lidar sits from the
     10 m model at the seam.
  3. Every fill cell takes a gaussian-weighted average of the edge's D -- narrow beside the edge, wider farther out
     (kScales, kWiden) -- faded out over kReach by its distance (smoothstep); added to the FILL cells only.
Water cells are never sampled (a lake's surface is flat in both), but move with the fill round them.

    py -3.13 tools/dem_seams.py --place diablo --km 50 --at 4101 -4639 --preview out.png   one block, nothing written
    py -3.13 tools/dem_seams.py --place diablo --km 50 [--dry]                             the whole map
    py -3.13 tools/dem_seams.py --place diablo --km 50 --undo

Undo: bake/<prefix><km>.seams-undo/ holds each block's correction (savez_compressed); --undo takes it off again and
rebuilds the .vbtile. Refuses to write while a game has this map's .vbtile open (it streams its ground from it).
"""
import glob, os, shutil, subprocess, sys, time

import numpy as np
import rasterio
from rasterio.transform import from_origin
from rasterio.warp import reproject, Resampling
from rasterio.windows import from_bounds
from scipy import ndimage

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from places import P

KM = int(sys.argv[sys.argv.index('--km') + 1]) if '--km' in sys.argv else P['km']
W = KM * 1000
BAKE = P['dir'] + '/bake/%s%d' % (P['prefix'], KM)
E0, N1 = float(P['ce']) - W / 2, float(P['cn']) + W / 2
EPSG = 26900 + int(P['zone'])
TOOLS = os.path.dirname(os.path.abspath(__file__))
UNDO = BAKE + '.seams-undo'

kBlock = 2000      # m, a block's own square
kPad = 600         # m read round it (kReach + the smoothing)
kBand = 3          # m: the lidar cells this close to the fill are the seam's samples
kReach = 350.0     # m: the correction fades to nothing this far into the fill
kScales = (3.0, 9.0, 27.0, 81.0, 160.0)   # m: the widths D is averaged over (see block_fix)
kMaxD = 25.0       # m: the most a seam's offset counts for (see block_fix)
kWiden = 0.6       # ...the width a cell takes: kScales[0] + this x its distance from the edge


def log(s):
    print(s, flush=True)


def game_running():
    """The map's .vbtile in use -- a game streaming THIS map (ui.bat's empty world, another map's game: not). Windows will
    not rename a file another process has open, so a rename there and back is the test."""
    t = BAKE + '.vbtile'
    if not os.path.exists(t):
        return False
    try:
        os.rename(t, t + '.chk')
        os.rename(t + '.chk', t)
        return False
    except PermissionError:
        return True


ONE_M = []
for f in sorted(glob.glob(P['dir'] + '/dem/*.tif')):
    d = rasterio.open(f)
    ONE_M.append((d, d.bounds))
FILL = [rasterio.open(f) for f in sorted(glob.glob(P['dir'] + '/fill10/*.tif'))]


def lidar_mask(c0, r0, n):
    """L for the map cells [r0, r0+n) x [c0, c0+n): True where a 1 m tile has data."""
    e0, n1 = E0 + c0, N1 - r0
    e1, n0 = e0 + n, n1 - n
    m = np.zeros((n, n), bool)
    for d, b in ONE_M:
        if b.right <= e0 or b.left >= e1 or b.top <= n0 or b.bottom >= n1:
            continue
        le, ri, bo, to = max(b.left, e0), min(b.right, e1), max(b.bottom, n0), min(b.top, n1)
        win = from_bounds(le, bo, ri, to, d.transform).round_offsets().round_lengths()
        a = d.read(1, window=win)
        ok = (a != d.nodata) & np.isfinite(a) & (a > -500)
        i0, j0 = int(round(le - e0)), int(round(n1 - to))
        m[j0:j0 + a.shape[0], i0:i0 + a.shape[1]] |= ok[:n - j0, :n - i0]
    return m


def fill_dem(c0, r0, n):
    """The 10 m fill on the map's 1 m grid there (bilinear -- geobake's warp)."""
    out = np.full((n, n), np.nan, np.float32)
    tr = from_origin(E0 + c0, N1 - r0, 1.0, 1.0)
    for s in FILL:
        tmp = np.full((n, n), np.nan, np.float32)
        reproject(rasterio.band(s, 1), tmp, src_nodata=s.nodata, dst_transform=tr, dst_crs='EPSG:%d' % EPSG,
                  dst_nodata=np.nan, resampling=Resampling.bilinear)
        put = np.isnan(out) & np.isfinite(tmp)
        out[put] = tmp[put]
    return out


def block_fix(dem, cov, bx, bz):
    """The correction for block (bx, bz) -- K over its own square (0 where nothing moves), and its stats."""
    c0, r0 = bx * kBlock - kPad, bz * kBlock - kPad
    n = kBlock + 2 * kPad
    cc0, rr0 = max(c0, 0), max(r0, 0)
    cc1, rr1 = min(c0 + n, W), min(r0 + n, W)
    L = np.zeros((n, n), bool)
    L[rr0 - r0:rr1 - r0, cc0 - c0:cc1 - c0] = lidar_mask_rect(cc0, rr0, cc1 - cc0, rr1 - rr0)
    inside = np.zeros((n, n), bool)
    inside[rr0 - r0:rr1 - r0, cc0 - c0:cc1 - c0] = True
    C = inside & ~L
    if not L.any() or not C.any():
        return None, None
    band = L & ndimage.binary_dilation(C, iterations=kBand)
    if not band.any():
        return None, None
    h = np.zeros((n, n), np.float64)
    h[rr0 - r0:rr1 - r0, cc0 - c0:cc1 - c0] = dem[rr0:rr1, cc0:cc1]
    water = np.zeros((n, n), bool)
    water[rr0 - r0:rr1 - r0, cc0 - c0:cc1 - c0] = (cov[0, rr0:rr1, cc0:cc1] >> 4) == 5
    F = np.full((n, n), np.nan, np.float32)
    F[rr0 - r0:rr1 - r0, cc0 - c0:cc1 - c0] = fill_dem(cc0, rr0, max(cc1 - cc0, rr1 - rr0))[:rr1 - rr0, :cc1 - cc0]
    samp = band & ~water & np.isfinite(F)
    if samp.sum() < 20:
        return None, None
    # (CAPPED -- a first run moved one corner 127.8 m: on a few steep faces the 10 m model and the lidar disagree by 100 m+
    #  (a cliff a few metres off between them), and pulling the fill that far dug craters. A seam's offset counts up to
    #  kMaxD; past that the step is a cliff's, and stays one -- drawn as rock, as a cliff is)
    D = np.where(samp, np.clip(h - F, -kMaxD, kMaxD), 0.0)
    # THE OFFSET, SPREAD SMOOTHLY: a gaussian-weighted average of the edge's D (normalised -- only the samples count) at
    # several widths, kScales; a cell takes the narrow one beside the edge (it meets the lidar cell for cell) and wider
    # ones the farther it lies (so a long way out it is the edge's mean, no streaks out from it), then fades to nothing
    # over kReach. (Taking each cell's NEAREST edge value instead drew rays out from every bump along the edge.)
    m = samp.astype(np.float64)
    dist = ndimage.distance_transform_edt(~samp)
    nc = []
    q = 4   # (the wide ones on a 4x coarser grid -- summed down, smoothed, back up: smooth either way, 10x quicker)
    Dq = (D * m).reshape(n // q, q, n // q, q).sum(axis=(1, 3))
    mq = m.reshape(n // q, q, n // q, q).sum(axis=(1, 3))
    for sg in kScales:
        if sg < 20.0:
            num = ndimage.gaussian_filter(D, sg)
            den = ndimage.gaussian_filter(m, sg)
        else:
            num = ndimage.zoom(ndimage.gaussian_filter(Dq, sg / q), q, order=1)
            den = ndimage.zoom(ndimage.gaussian_filter(mq, sg / q), q, order=1)
        nc.append(np.where(den > 1e-9, num / np.maximum(den, 1e-12), np.nan))
    want = np.clip(kScales[0] + dist * kWiden, kScales[0], kScales[-1])
    lk = np.log(np.array(kScales))
    f = np.interp(np.log(want), lk, np.arange(len(kScales)))
    k0 = np.clip(np.floor(f).astype(int), 0, len(kScales) - 2)
    w = f - k0
    stack = np.stack(nc)
    a = np.take_along_axis(stack, k0[None], 0)[0]
    b2 = np.take_along_axis(stack, (k0 + 1)[None], 0)[0]
    a = np.where(np.isfinite(a), a, b2)
    b2 = np.where(np.isfinite(b2), b2, a)
    Kraw = np.nan_to_num(a * (1.0 - w) + b2 * w)
    t = np.clip(1.0 - dist / kReach, 0.0, 1.0)
    K = Kraw * (t * t * (3.0 - 2.0 * t))
    K = np.where(C, K, 0.0)   # (water too: a pond in the fill moves with the ground round it)
    core = (slice(kPad, kPad + kBlock), slice(kPad, kPad + kBlock))
    Kc = K[core].astype(np.float32)
    # (how well the fill was rebuilt: on fill cells ground - fill should be ~0)
    chk = C[core] & np.isfinite(F[core])
    resid = float(np.median(np.abs(h[core][chk] - F[core][chk]))) if chk.any() else float('nan')
    st = dict(seam=int(samp[core].sum()), moved=int((np.abs(Kc) > 0.05).sum()), maxK=float(np.abs(Kc).max()),
              medD=float(np.median(np.abs((h - F)[samp]))), resid=resid)
    return Kc, st


def lidar_mask_rect(c0, r0, w, hgt):
    n = max(w, hgt)
    return lidar_mask(c0, r0, n)[:hgt, :w]


def shade(h):
    gy, gx = np.gradient(h)
    s = np.clip(0.5 + (-gx * 0.7 - gy * 0.7) * 0.5, 0, 1)
    return (s * 255).astype(np.uint8)


def retile():
    r = subprocess.run([os.path.join(TOOLS, 'vbtiles.exe'), BAKE + '.vbdem', BAKE + '.vbcov', BAKE + '.vbtile.part'],
                       capture_output=True, text=True)
    log('vbtiles exit %d %s' % (r.returncode, (r.stdout.strip().splitlines() or [''])[-1]))
    if r.returncode:
        sys.exit(r.stderr[-2000:])
    os.replace(BAKE + '.vbtile.part', BAKE + '.vbtile')


def main():
    dry = '--dry' in sys.argv
    if '--undo' in sys.argv:
        if game_running():
            sys.exit('dem_seams: a game has this map open -- close it first')
        dem = np.memmap(BAKE + '.vbdem', np.float32, 'r+', 104, (W, W))
        for f in sorted(glob.glob(UNDO + '/b_*.npz')):
            with np.load(f) as z:   # (closed after -- an open .npz cannot be deleted below)
                bx, bz, K = int(z['bx']), int(z['bz']), np.array(z['K'])
            sl = (slice(bz * kBlock, (bz + 1) * kBlock), slice(bx * kBlock, (bx + 1) * kBlock))
            dem[sl] = (dem[sl] - K).astype(np.float32)
        dem.flush()
        del dem
        shutil.rmtree(UNDO)
        retile()
        log('dem_seams: undone')
        return
    dem = np.memmap(BAKE + '.vbdem', np.float32, 'r', 104, (W, W))
    cov = np.memmap(BAKE + '.vbcov', np.uint8, 'r', 210, (2, W, W))
    if '--at' in sys.argv:
        i = sys.argv.index('--at')
        x, z = float(sys.argv[i + 1]), float(sys.argv[i + 2])
        bx, bz = int((x + W / 2) // kBlock), int((z + W / 2) // kBlock)
        t = time.time()
        K, st = block_fix(dem, cov, bx, bz)
        log('dem_seams: block %d,%d in %.1f s: %s' % (bx, bz, time.time() - t, st))
        if K is not None and '--preview' in sys.argv:
            from PIL import Image
            out = sys.argv[sys.argv.index('--preview') + 1]
            c, r = int(x + W / 2) - bx * kBlock, int(z + W / 2) - bz * kBlock
            R = 400
            r0, r1, c0, c1 = max(r - R, 0), min(r + R, kBlock), max(c - R, 0), min(c + R, kBlock)
            h0 = np.array(dem[bz * kBlock + r0:bz * kBlock + r1, bx * kBlock + c0:bx * kBlock + c1], np.float64)
            h1 = h0 + K[r0:r1, c0:c1]
            Image.fromarray(np.hstack([shade(h0), np.full((h0.shape[0], 8), 255, np.uint8), shade(h1)])).save(out)
            log('dem_seams: before | after -> %s' % out)
        return
    if not dry:
        if game_running():
            sys.exit('dem_seams: a game has this map open -- it streams it from the .vbtile this rewrites. Close it first.')
        if os.path.isdir(UNDO) and glob.glob(UNDO + '/b_*.npz'):
            sys.exit('dem_seams: already applied (%s) -- --undo first to run it again' % UNDO)
        os.makedirs(UNDO, exist_ok=True)
        demw = np.memmap(BAKE + '.vbdem', np.float32, 'r+', 104, (W, W))
    nb = W // kBlock
    t0 = time.time()
    tot = 0
    worst = 0.0
    for bz in range(nb):
        for bx in range(nb):
            K, st = block_fix(dem, cov, bx, bz)
            if K is None or st['moved'] == 0:
                continue
            tot += st['moved']
            worst = max(worst, st['maxK'])
            log('  block %2d,%2d: seam %7d cells, moved %8d, max %.1f m, |D| median %.1f m, fill check %.2f m' % (
                bx, bz, st['seam'], st['moved'], st['maxK'], st['medD'], st['resid']))
            if not dry:
                sl = (slice(bz * kBlock, (bz + 1) * kBlock), slice(bx * kBlock, (bx + 1) * kBlock))
                np.savez_compressed(UNDO + '/b_%02d_%02d.npz' % (bx, bz), K=K, bx=bx, bz=bz)
                demw[sl] = (np.array(demw[sl], np.float32) + K).astype(np.float32)
                demw.flush()
    log('dem_seams: %d cells moved (worst %.1f m) in %.0f s%s' % (tot, worst, time.time() - t0, ' -- DRY, nothing written' if dry else ''))
    if not dry:
        del demw
        retile()


if __name__ == '__main__':
    main()
