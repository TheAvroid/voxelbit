"""
dfir_scan.py -- REAL DOUGLAS-FIRS FROM GROUND LASER SCANS, AT THE GAME'S 10 CM (user 2026-11-28: "do the real step data for
the douglas firs" -- after "are the branches from lidar or are they procedurally generated" / "we dont have branch data?").

THE DATA: Weiser et al. (2022), ESSD 14, 2989-3012, doi:10.5194/essd-14-2989-2022; PANGAEA doi:10.1594/PANGAEA.942856,
CC-BY-SA-4.0 (ShareAlike: a model made from it is under the same licence, with the attribution). Single-tree TLS point
clouds (RIEGL VZ-400, 1550 nm, leaf-on) of Douglas-firs in Baden-Wuerttemberg, 44.8-51.0 m, cut out of their plots by the
authors: C:/voxelbit/storage/scans/douglas_fir_weiser2022/laz (SOURCE.txt there).

HOW A TREE IS MADE, at VOX = 10 cm (the game's grid, never scaled):
  * THE TRUNK from the scan's own bole: a circle fitted to the WOOD returns (Reflectance > -5.5 dB -- bark returns
    -4 dB, needles -9..-13 at 1550 nm, which water absorbs) in each 0.5 m slice up the stem, its centre following the
    lean; where the crown hides the stem the axis runs on to the scan's apex and the radius tapers to it. Solid discs
    of that radius, the game's two bark colours in vertical strips.
  * THE LIMBS from the scan's wood returns off the trunk: a cell holding two or more wood returns, most of its returns
    wood, is limb wood.
  * THE NEEDLES from every other cell the scan hit (two returns or more, nothing left alone with no neighbour): the
    game's four Douglas-fir greens, by height in the crown and how far out the cell is (pinegen's bright = 0.25 + 0.45 u).
  * THE PALETTE is the game's own Douglas-fir's (library/trees/douglas-fir/083_douglas-fir_50m.vox, pinegen slot 84), so
    the scanned trees light, sway (needle colours) and snow as the grown ones do.

  py -I dfir_scan.py build [TREE ...] [--out C:/voxelbit/library/trees_scan/douglas-fir] [--preview DIR]
  py -I dfir_scan.py list
"""
import argparse
import glob
import os
import sys

import numpy as np

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import voxio  # noqa: E402

SRC = 'C:/voxelbit/storage/scans/douglas_fir_weiser2022/laz'
OUT = 'C:/voxelbit/library/trees_scan/douglas-fir'
REF = 'C:/voxelbit/library/trees/douglas-fir/083_douglas-fir_50m.vox'
VOX = 0.1
WOOD_DB = -5.5
BARK_A, BARK_B = 1, 2           # the reference palette's bark (94,73,53) and red-brown (138,80,54)
LIMB = 1
GREENS = [7, 8, 9, 10]           # N0, BG1, N1, B4 -- pinegen's Douglas-fir ramp, dark to light


def load(path):
    import laspy
    f = laspy.read(path)
    x, y, z = np.asarray(f.x), np.asarray(f.y), np.asarray(f.z)
    R = np.asarray(f.Reflectance, np.float32)
    D = np.asarray(f.Deviation, np.float32)
    return x, y, z, R, D


def circle(px, py):
    """Kasa fit: centre, radius (about the points' own mean -- UTM's 10^6 m squared loses every digit the fit needs)"""
    mx, my = px.mean(), py.mean()
    qx, qy = px - mx, py - my
    A = np.stack([qx, qy, np.ones_like(qx)], 1)
    b = qx * qx + qy * qy
    c, *_ = np.linalg.lstsq(A, b, rcond=None)
    cx, cy = c[0] / 2, c[1] / 2
    r = np.sqrt(max(1e-6, c[2] + cx * cx + cy * cy))
    return cx + mx, cy + my, r


def trunk_axis(x, y, h, wood, H):
    """per 0.5 m slice: centre (cx, cy) and radius, fitted on the wood returns; NaN where the crown hides the stem"""
    dz = 0.5
    n = int(H / dz) + 1
    C = np.full((n, 2), np.nan)
    Rr = np.full(n, np.nan)
    base = wood & (h < 1.5)
    if base.sum() < 50: base = h < 1.5
    cx, cy = np.median(x[base]), np.median(y[base])
    r = 0.4
    misses = 0
    for i in range(n):
        lo = i * dz
        m = wood & (h >= lo) & (h < lo + dz)
        d = np.hypot(x[m] - cx, y[m] - cy)
        sel = d < max(0.35, r * 1.6 + 0.15)
        if sel.sum() >= 40:
            fx, fy, fr = circle(x[m][sel], y[m][sel])
            if 0.03 < fr < 1.1 and np.hypot(fx - cx, fy - cy) < 0.35:
                C[i] = fx, fy
                Rr[i] = fr
                cx, cy, r = fx, fy, fr
                misses = 0
                continue
        misses += 1
    return C, Rr, dz


def smooth_axis(C, Rr, dz, apex, H):
    n = len(Rr)
    ok = ~np.isnan(Rr)
    idx = np.arange(n)
    if ok.sum() < 3:
        raise RuntimeError('no stem found')
    # radius: a running median, never growing upward, tapering past the last fit to a twig at the apex
    r = Rr.copy()
    for i in idx[ok]:
        w = Rr[max(0, i - 4):i + 5]
        r[i] = np.nanmedian(w)
    last = idx[ok][-1]
    rr = np.interp(idx, idx[ok], r[ok])
    top = n - 1
    if last < top:
        rr[last:] = np.interp(idx[last:], [last, top], [rr[last], 0.04])
    for i in range(1, n):
        rr[i] = min(rr[i], rr[i - 1])
    # centre: interpolated over the misses, on to the apex
    cx = np.interp(idx, list(idx[ok]) + [top], list(C[ok, 0]) + [apex[0]])
    cy = np.interp(idx, list(idx[ok]) + [top], list(C[ok, 1]) + [apex[1]])
    k = 5
    cx = np.convolve(np.pad(cx, k, mode='edge'), np.ones(2 * k + 1) / (2 * k + 1), 'valid')
    cy = np.convolve(np.pad(cy, k, mode='edge'), np.ones(2 * k + 1) / (2 * k + 1), 'valid')
    return cx, cy, rr, ok.sum(), last * dz


def hash01(a, b, c=0):
    v = (a.astype(np.uint64) * np.uint64(73856093)) ^ (b.astype(np.uint64) * np.uint64(19349663)) ^ np.uint64(c * 83492791)
    v ^= v >> np.uint64(13)
    v *= np.uint64(0x5bd1e995)
    v ^= v >> np.uint64(15)
    return (v & np.uint64(0xFFFF)).astype(np.float32) / 65535.0


def build(path, out_dir, preview=None):
    name = os.path.basename(path).split('_2019')[0]
    x, y, z, R, D = load(path)
    # the foot: the lowest returns round the stem's base
    zlo = np.percentile(z, 0.05)
    h = z - zlo
    keep = h > -0.3
    x, y, h, R, D = x[keep], y[keep], h[keep], R[keep], D[keep]
    wood = (R > WOOD_DB) & (D < 40)
    H = float(np.percentile(h, 99.995))
    topm = h > H - 1.0
    apex = (float(np.median(x[topm])), float(np.median(y[topm])))
    C, Rr, dz = trunk_axis(x, y, h, wood, H)
    cx, cy, rr, nfit, stemTo = smooth_axis(C, Rr, dz, apex, H)
    # the grid: the foot's centre at the box's middle
    x0, y0 = cx[0], cy[0]
    gx = np.floor((x - x0) / VOX).astype(np.int64)
    gy = np.floor((y - y0) / VOX).astype(np.int64)
    gz = np.floor(h / VOX).astype(np.int64)
    gz = np.maximum(gz, 0)
    half = int(max(np.abs(gx).max(), np.abs(gy).max())) + 2
    sx = sy = 2 * half + 1
    sz = int(gz.max()) + 1
    gx += half
    gy += half
    lin = (gz * sy + gy) * sx + gx
    cnt = np.bincount(lin, minlength=sx * sy * sz)
    wcnt = np.bincount(lin[wood], minlength=sx * sy * sz)
    cnt = cnt.reshape(sz, sy, sx)
    wcnt = wcnt.reshape(sz, sy, sx)
    occ = cnt >= 2
    # alone in the air: noise (a bird, a sensor ghost) -- a cell with no hit neighbour goes
    nb = np.zeros_like(cnt, np.int32)
    o = occ.astype(np.int32)
    for dzz in (-1, 0, 1):
        for dyy in (-1, 0, 1):
            for dxx in (-1, 0, 1):
                if dzz == dyy == dxx == 0: continue
                nb += np.roll(np.roll(np.roll(o, dzz, 0), dyy, 1), dxx, 2)
    occ &= nb > 0
    g = np.zeros((sz, sy, sx), np.uint8)
    # the needles: shade by height in the crown and how far out
    zz, yy, xx = np.nonzero(occ)
    cell_h = (zz + 0.5) * VOX
    si = np.clip((cell_h / dz).astype(int), 0, len(rr) - 1)
    ax = (cx[si] - x0) / VOX + half
    ay = (cy[si] - y0) / VOX + half
    rad = np.hypot(xx - ax, yy - ay) * VOX
    # the crown's reach at each height (the 95th percentile of the cells' radii, smoothed)
    hb = (cell_h // 1.0).astype(int)
    reach = np.zeros(hb.max() + 1)
    for k in range(len(reach)):
        m = hb == k
        reach[k] = np.percentile(rad[m], 95) if m.sum() > 20 else 0
    reach = np.maximum(np.convolve(np.pad(reach, 2, mode='edge'), np.ones(5) / 5, 'valid'), 0.5)
    crown_lo = float(np.percentile(cell_h[rad > 1.0], 2)) if (rad > 1.0).sum() > 100 else 0.0
    u = np.clip((cell_h - crown_lo) / max(1.0, H - crown_lo), 0, 1)
    outer = np.clip(rad / reach[hb], 0, 1)
    bright = 0.25 + 0.45 * u + 0.18 * (outer - 0.5) + (hash01(xx, yy, 7) - 0.5) * 0.16 + (hash01(zz, xx, 3) - 0.5) * 0.08
    gi = np.clip((bright * 4).astype(int), 0, 3)
    g[zz, yy, xx] = np.array(GREENS, np.uint8)[gi]
    # the limbs: wood-dominated cells
    limb = occ & (wcnt >= 2) & (wcnt * 2 >= cnt)
    g[limb] = LIMB
    # the trunk: solid discs on the fitted axis
    nTrunk = 0
    for k in range(sz):
        hz = (k + 0.5) * VOX
        i = min(len(rr) - 1, int(hz / dz))
        if hz > H: break
        r = rr[i] / VOX
        acx = (cx[i] - x0) / VOX + half
        acy = (cy[i] - y0) / VOX + half
        ri = int(np.ceil(r)) + 1
        X0, Y0 = int(acx), int(acy)
        ys, xs = np.mgrid[Y0 - ri:Y0 + ri + 1, X0 - ri:X0 + ri + 1]
        d = np.hypot(xs + 0.5 - acx, ys + 0.5 - acy)
        inside = d <= max(r, 0.5)
        ys, xs = ys[inside], xs[inside]
        okk = (xs >= 0) & (xs < sx) & (ys >= 0) & (ys < sy)
        ys, xs = ys[okk], xs[okk]
        ang = np.floor((np.arctan2(ys - acy, xs - acx) + np.pi) / (2 * np.pi) * 14).astype(np.int64)
        strip = hash01(ang, np.full_like(ang, k // 4), 11) < 0.45
        g[k, ys, xs] = np.where(strip, BARK_B, BARK_A)
        nTrunk += len(xs)
    # trimmed to what it holds, the foot's centre kept at the middle of x/y
    nz = np.nonzero(g)
    zmax = nz[0].max() + 1
    g = g[:zmax]
    used = np.nonzero(g.any(axis=0))
    r_y = max(half - used[0].min(), used[0].max() - half)
    r_x = max(half - used[1].min(), used[1].max() - half)
    rh = max(r_x, r_y)
    g = g[:, half - rh:half + rh + 1, half - rh:half + rh + 1]
    _, refpal = voxio.read(REF)
    os.makedirs(out_dir, exist_ok=True)
    fn = os.path.join(out_dir, '%s_%02dm.vox' % (name.replace('PseMen_', 'dfir_scan_'), int(round(H))))
    voxio.write(fn, g, refpal[:255])
    vals, cnts = np.unique(g[g > 0], return_counts=True)
    stats = dict(zip(vals.tolist(), cnts.tolist()))
    leaf = sum(cnts[i] for i, v in enumerate(vals) if v in GREENS)
    print('%-26s %5.1f m  box %3d x %3d x %3d  stem fitted to %4.1f m (%d slices)  trunk %6d  limb %6d  needles %7d  -> %s' % (
        name, H, g.shape[2], g.shape[1], g.shape[0], stemTo, nfit, nTrunk, stats.get(LIMB, 0) - 0, leaf, os.path.basename(fn)))
    if preview:
        os.makedirs(preview, exist_ok=True)
        side(g, refpal, os.path.join(preview, os.path.basename(fn).replace('.vox', '.png')))
    return fn


def side(g, pal, png):
    """an orthographic side view (looking down +y): each column's nearest cell"""
    from PIL import Image
    sz, sy, sx = g.shape
    img = np.full((sz, sx, 3), 235, np.uint8)
    hit = g > 0
    first = np.argmax(hit, axis=1)          # (sz, sx) the nearest y
    any_ = hit.any(axis=1)
    zi, xi = np.nonzero(any_)
    c = g[zi, first[zi, xi], xi]
    img[zi, xi] = pal[c.astype(int) - 1][:, :3]
    Image.fromarray(img[::-1]).save(png)


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument('cmd', choices=['build', 'list'])
    ap.add_argument('trees', nargs='*')
    ap.add_argument('--out', default=OUT)
    ap.add_argument('--preview')
    a = ap.parse_args()
    files = sorted(glob.glob(os.path.join(SRC, '*.laz')))
    if a.trees:
        files = [f for f in files if any(t in os.path.basename(f) for t in a.trees)]
    if a.cmd == 'list':
        for f in files: print(os.path.basename(f), os.path.getsize(f) // 1000000, 'MB')
        return
    for f in files:
        try:
            build(f, a.out, a.preview)
        except Exception as e:  # noqa: BLE001
            print('FAILED', os.path.basename(f), e)


if __name__ == '__main__':
    main()
