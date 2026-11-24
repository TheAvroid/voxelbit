"""THE BORDER'S SEAM, BRIDGED (user 2026-11-20, the 80 km North Cascades's west: "theres a wall here" -- a straight wall
hundreds of metres tall -- and "cut through the terrain" -- a trench through a snowy ridge).

dia80's ground is the US 3DEP south of the 49th parallel and Canada's HRDEM / MRDEM-30 north of it (ca_sources.py). Where
neither reached, a strip along the border came out wrong: a flat plateau of one height (a nodata fill: 1565 m on a 2000 m
slope, 1082 m on a 900 m one) and, north of it, Canada's 30 m model resampled into the gap (wild values). High, it is a
wall; low, a trench. Measured 11-20: steps of 58-442 m along the west ~18 km; the east is seamless.

Per column (1 m, the whole map's width): the border's line zb (ca_sources.border_n); if the band [zb - kNorthM, zb + kSouthM]
holds a 1 m step over kStepM, the band is replaced by a cubic (Hermite) between the clean ground either side -- each side's
height and slope from a straight fit over kAnchorM beyond the band -- so the ground meets itself with no edge. Columns are
chosen per 1 m and the choice widened by kWidenM along the border, so a fixed stretch never ends in a step either.

    py -3 border_seam.py --place diablo --km 80 [--dry]
    py -3 border_seam.py --place diablo --km 80 --undo
Undo: <bake>.borderseam-undo.npz (the band's old heights). Rebuilds the .vbtile after; refuses while a game runs.
"""
import os
import subprocess
import sys
import time

import numpy as np
from scipy import ndimage

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from places import P  # noqa: E402

KM = int(sys.argv[sys.argv.index('--km') + 1]) if '--km' in sys.argv else P['km']
W = KM * 1000
BAKE = P['dir'] + '/bake/%s%d' % (P['prefix'], KM)
TOOLS = os.path.dirname(os.path.abspath(__file__))
UNDO = BAKE + '.borderseam-undo.npz'
CE, CN = float(P['ce']), float(P['cn'])
kNorthM, kSouthM = 170, 130   # the band round the border's line (the bad strip: the plateau south of it, the wild band north)
kAnchorM = 60                 # each side's clean ground, fitted for its height and slope
kStepM = 8.0                  # a column is fixed when its band holds a 1 m step over this
kWidenM = 150                 # ...and its neighbours this far along the border


def log(s):
    print(time.strftime('%H:%M:%S'), s, flush=True)


def game_running():
    # A GAME WITH THIS MAP OPEN (its command line names the bake -- earth.bat's --places list does too), not any game:
    # 2026-11-23, another session's headless tests on joshua's jtr10 kept this tool waiting between its own steps
    r = subprocess.run(['powershell', '-NoProfile', '-Command',
                        "Get-CimInstance Win32_Process -Filter \"Name='v1.exe'\" | ForEach-Object { $_.CommandLine }"],
                       capture_output=True, text=True)
    name = os.path.basename(BAKE).lower()
    return any(name in ln.lower() for ln in r.stdout.splitlines())


def border_z():
    """the border's world z for every column x (world x = E - ce, z = cn - N)"""
    from pyproj import Transformer
    utm = 'EPSG:%d' % (26900 + int(P['zone']))
    t = Transformer.from_crs(utm, 'EPSG:4269', always_xy=True)
    ti = Transformer.from_crs('EPSG:4269', utm, always_xy=True)
    es = np.arange(CE - W / 2 - 1000, CE + W / 2 + 1001, 500.0)
    ns = []
    for e in es:
        lon, _ = t.transform(e, 5430000.0)
        ns.append(ti.transform(lon, 49.0)[1])
    xs = np.arange(-W // 2, W // 2) + 0.5
    n = np.interp(xs + CE, es, np.array(ns))
    return CN - n


def pull_push(h, w):
    """h filled where w == 0 from where w == 1: a mean pyramid down, a bilinear blend back up"""
    from scipy.ndimage import zoom
    levels = [(h * w, w)]
    while min(levels[-1][1].shape) > 4:
        v, ww = levels[-1]
        H, Wd = (v.shape[0] // 2) * 2, (v.shape[1] // 2) * 2
        v2 = v[:H, :Wd].reshape(H // 2, 2, Wd // 2, 2).sum(axis=(1, 3))
        w2 = ww[:H, :Wd].reshape(H // 2, 2, Wd // 2, 2).sum(axis=(1, 3))
        levels.append((v2, w2))
    v, ww = levels[-1]
    cur = np.where(ww > 0, v / np.maximum(ww, 1e-6), np.float32(np.nanmean(np.where(w > 0, h, np.nan))))
    for v, ww in reversed(levels[:-1]):
        up = zoom(cur, (v.shape[0] / cur.shape[0], v.shape[1] / cur.shape[1]), order=1)
        a = np.clip(ww, 0, 1)
        cur = a * (v / np.maximum(ww, 1e-6)) + (1 - a) * up
    return cur.astype(np.float32)


def glo30(ra, rb, ca, cb):
    """Copernicus GLO-30 heights on the map's 1 m grid, rows ra..rb (map rows) x columns ca..cb -- bilinear"""
    import rasterio
    from rasterio.transform import from_origin
    from rasterio.warp import reproject, Resampling
    url = '/vsicurl/https://copernicus-dem-30m.s3.amazonaws.com/Copernicus_DSM_COG_10_%s_DEM/Copernicus_DSM_COG_10_%s_DEM.tif'
    from rasterio.merge import merge
    from pyproj import Transformer
    out = np.full((rb - ra, cb - ca), np.nan, np.float32)
    tr = from_origin(CE - W / 2 + ca, CN + W / 2 - ra, 1.0, 1.0)
    utm = 'EPSG:%d' % (26900 + int(P['zone']))
    # THE TILES MERGED FIRST, THEN ONE REPROJECTION (2026-11-23, dia100): each 1-degree tile was reprojected alone and the
    # next filled only the first's holes -- at the tiles' shared edge, 49 N (the border itself), the first tile's last row
    # was interpolated against nothing: a seam of up to ~50 m in the bridge, 15 m north of the line
    t = Transformer.from_crs(utm, 'EPSG:4326', always_xy=True)
    xs = [CE - W / 2 + ca, CE - W / 2 + cb]
    ys = [CN + W / 2 - ra, CN + W / 2 - rb]
    lons, lats = zip(*[t.transform(x, y) for x in xs for y in ys])
    bounds = (min(lons) - 0.01, min(lats) - 0.01, max(lons) + 0.01, max(lats) + 0.01)
    srcs = []
    for lat in (48, 49):
        for lon in (123, 122, 121, 120):
            tid = 'N%02d_00_W%03d_00' % (lat, lon)
            try:
                srcs.append(rasterio.open(url % (tid, tid)))
            except Exception:
                continue
    try:
        if srcs:
            mos, mtr = merge(srcs, bounds=bounds, nodata=np.nan, dtype='float32')
            reproject(mos[0], out, src_transform=mtr, src_crs=srcs[0].crs, src_nodata=np.nan, dst_transform=tr,
                      dst_crs=utm, dst_nodata=np.nan, resampling=Resampling.bilinear)
    finally:
        for s in srcs:
            s.close()
    log('border_seam: GLO-30 sampled, %.1f%% of the window covered' % (100.0 * (~np.isnan(out)).mean()))
    return np.nan_to_num(out, nan=float(np.nanmean(out)) if (~np.isnan(out)).any() else 0.0)


def gap_mask(dem):
    """THE GAP, as run() finds it: (r0, r1, bad) -- the map's rows r0..r1 and, over them, the cells to replace, widened
    along the border, BEFORE the water is taken out (border_water_fix makes the gap's water land first -- 2026-11-23,
    dia100's west: the plateau was water in the cover, so it was skipped and stood as a 1,125 m wall)"""
    zb = border_z()
    inside = (zb > -W / 2 + kNorthM + kAnchorM + 2) & (zb < W / 2 - kSouthM - kAnchorM - 2)
    if not inside.any():
        sys.exit('border_seam: the border is not on this map')
    r0 = max(0, int(np.floor(zb[inside].min())) - 1100 + W // 2)
    r1 = min(W, int(np.ceil(zb[inside].max())) + 1100 + W // 2)
    band = np.asarray(dem[r0:r1, :]).astype(np.float32)
    bad, nfix = _find_gap(band, zb, inside, r0)
    return r0, r1, bad


def _find_gap(band, zb, inside, r0):
    # THE GAP, BY WHERE IT IS: south from the border's line, a WILD band (Canada's 30 m model resampled into no data --
    # swings of hundreds of metres, 45-60 m) and then a PLATEAU (one exact height, 60-100 m -- geobake's fill), then the US
    # ground. Per column: the longest run of one exact height (kRunM+) starting within kSearchM south of the line; the strip
    # from kNorthPadM north of the line to kSouthPadM past the run's end. A column with no run is left alone (the east)
    # (kSearchM 260 -> 400, 2026-11-23: dia100's west plateau ends ~236-260 m south of the line -- cut off at 260, its last
    #  strip was taken for the US ground and bridged UP TO: a 400 m cliff at x -48,000)
    # (kSouthPadM 3 -> 30, the same day: the plateau's edge is smeared over 10-30 m (resampled), and 3 m past the run the
    #  south anchor still stood in that smear -- the bridge ended at 925 m over 709 m ground: a 215 m step, x -49,700..-47,700)
    # (kNorthPadM 10 -> 40, the same day: at x -44,225..-43,850 the wild data began 13 m north of the line, a 194 m drop
    #  just outside the strip; the feather above meets the ground 40 m north instead)
    kNorthPadM, kSouthPadM, kSearchM, kRunM = 40, 30, 400, 12
    bad = np.zeros(band.shape, bool)
    nfix = 0
    for i in np.nonzero(inside)[0]:
        z0 = int(round(zb[i])) + W // 2 - r0
        seg = band[z0 - 20:z0 + kSearchM, i]
        same = np.concatenate([[False], seg[1:] == seg[:-1], [False]])
        dd = np.diff(same.astype(np.int8))
        st, en = np.nonzero(dd == 1)[0], np.nonzero(dd == -1)[0]
        ln = en - st
        k = np.nonzero(ln >= kRunM)[0]
        if len(k):
            jbest = k[np.argmax(ln[k])]
            pe = z0 - 20 + en[jbest]
        else:
            # (NO PLATEAU, THE WILD BAND ALONE -- the double lines left after the first pass: swings over kWildTol within
            #  kWildM south of the line; the strip to just past the last)
            kWildM, kWildTol = 120, 3.0
            d2 = np.abs(np.diff(band[z0:z0 + kWildM, i].astype(np.float64), 2))
            wi = np.nonzero(d2 > kWildTol)[0]
            if len(wi) < 3:
                continue
            pe = z0 + int(wi.max()) + 4
        bad[z0 - kNorthPadM:pe + kSouthPadM, i] = True
        nfix += 1
    if nfix:
        bad = ndimage.binary_dilation(bad, structure=np.ones((1, 2 * kWidenM + 1), bool))
    return bad, nfix


def run(dry):
    if not dry and game_running():
        sys.exit('border_seam: the game is running -- close it first.')
    if not dry and os.path.exists(UNDO):
        sys.exit('border_seam: already applied -- --undo first')
    zb = border_z()
    inside = (zb > -W / 2 + kNorthM + kAnchorM + 2) & (zb < W / 2 - kSouthM - kAnchorM - 2)
    if not inside.any():
        sys.exit('border_seam: the border is not on this map')
    r0 = max(0, int(np.floor(zb[inside].min())) - 1100 + W // 2)
    r1 = min(W, int(np.ceil(zb[inside].max())) + 1100 + W // 2)
    log('border_seam: the border from z %.0f to %.0f; rows %d..%d' % (zb[inside].min(), zb[inside].max(), r0, r1))
    dem = np.memmap(BAKE + '.vbdem', np.float32, 'r' if dry else 'r+', 104, (W, W))
    cov = np.memmap(BAKE + '.vbcov', np.uint8, 'r', 210, (2, W, W))
    band = np.asarray(dem[r0:r1, :]).astype(np.float32)
    old = band.copy()
    water = (np.asarray(cov[0, r0:r1, :]) >> 4) == 5
    bad, nfix = _find_gap(band, zb, inside, r0)   # (the gap -- see _find_gap; gap_mask is the same for border_water_fix)
    if nfix:
        bad &= ~water   # (a river that crosses the gap is left -- border_water_fix makes the gap's own water land first)
    log('border_seam: %d columns with the gap, %.2f km2 replaced' % (nfix, bad.sum() / 1e6))
    # THE FILL: Copernicus GLO-30 (ESA, the 30 m global DEM -- one model across the border) for the strip's SHAPE, lifted to
    # meet the ground either side: per column an offset from the Canadian side's edge (north) to the US side's (south), each
    # side's mean difference to GLO-30 over kEdgeM, both smoothed along the border (kSmoothM) so the strip never stripes
    cols = np.nonzero(bad.any(axis=0))[0]
    if len(cols):
        c0, c1 = int(cols.min()), int(cols.max()) + 1
        rr = np.nonzero(bad[:, c0:c1].any(axis=1))[0]
        q0, q1 = max(0, int(rr.min()) - 20), min(band.shape[0], int(rr.max()) + 21)
        glo = glo30(r0 + q0, r0 + q1, c0, c1)
        sub = band[q0:q1, c0:c1]
        bm = bad[q0:q1, c0:c1]
        kEdgeM, kSmoothM = 5, 61
        n_ = c1 - c0
        top = np.full(n_, -1, np.int64)
        bot = np.full(n_, -1, np.int64)
        offN = np.full(n_, np.nan, np.float32)
        offS = np.full(n_, np.nan, np.float32)
        for k in range(n_):
            r = np.nonzero(bm[:, k])[0]
            if not len(r):
                continue
            t0, t1 = int(r.min()), int(r.max())
            top[k], bot[k] = t0, t1
            if t0 - kEdgeM >= 0:
                offN[k] = float(np.mean(sub[t0 - kEdgeM:t0, k] - glo[t0 - kEdgeM:t0, k]))
            if t1 + 1 + kEdgeM <= sub.shape[0]:
                offS[k] = float(np.mean(sub[t1 + 1:t1 + 1 + kEdgeM, k] - glo[t1 + 1:t1 + 1 + kEdgeM, k]))
        def smooth(v):
            ok = ~np.isnan(v)
            if not ok.any():
                return np.zeros_like(v)
            idx = np.arange(len(v))
            v = np.interp(idx, idx[ok], v[ok]).astype(np.float32)
            return ndimage.median_filter(v, size=kSmoothM, mode='nearest')
        offN, offS = smooth(offN), smooth(offS)
        for k in range(n_):
            if top[k] < 0:
                continue
            t0, t1 = top[k], bot[k]
            tt = (np.arange(t0, t1 + 1, dtype=np.float32) - t0 + 0.5) / (t1 - t0 + 1)
            # (the ground either side, read BEFORE this column's strip is written -- the feather below meets it)
            gN = float(sub[t0 - 1, k]) if t0 > 0 else None
            gS = float(sub[t1 + 1, k]) if t1 + 1 < sub.shape[0] else None
            sub[t0:t1 + 1, k] = glo[t0:t1 + 1, k] + offN[k] + (offS[k] - offN[k]) * tt
            # FEATHERED TO MEET THE GROUND EXACTLY (2026-11-23, dia100: on steep slopes the offsets, smoothed over kSmoothM
            # columns so the strip never stripes, left a column's bridge 60-140 m off the ground at its edge -- a step at
            # x -43,950, -44,200, -7,950): what is left at each end is taken out over the last kFeatherM metres
            kFeatherM = 30
            L = t1 - t0 + 1
            f = min(kFeatherM, L // 2)
            if f > 0:
                ramp = 1.0 - (np.arange(f, dtype=np.float32) + 0.5) / f
                if gN is not None:
                    sub[t0:t0 + f, k] += (gN - float(sub[t0, k])) * ramp
                if gS is not None:
                    sub[t1 - f + 1:t1 + 1, k] += (gS - float(sub[t1, k])) * ramp[::-1]
        band[q0:q1, c0:c1] = sub
    if dry:
        global DRY_OUT
        DRY_OUT = (band, old, bad, r0)
        d = np.abs(band - old)
        log('border_seam (dry): max change %.0f m, mean over the fixed band %.1f m' % (float(d.max()), float(d[bad].mean()) if bad.any() else 0))
        return
    ch = np.nonzero(np.any(band != old, axis=0))[0]
    np.savez(UNDO, r0=r0, r1=r1, cols=ch, old=old[:, ch])
    dem[r0:r1, :] = band
    dem.flush()
    del dem
    log('border_seam: written (%d columns); rebuilding the tiles' % len(ch))
    retile()


def retile():
    r = subprocess.run([os.path.join(TOOLS, 'vbtiles.exe'), BAKE + '.vbdem', BAKE + '.vbcov', BAKE + '.vbtile.part'],
                       capture_output=True, text=True)
    log('vbtiles exit %d %s' % (r.returncode, (r.stdout.strip().splitlines() or [''])[-1]))
    if r.returncode:
        sys.exit(r.stderr[-2000:])
    os.replace(BAKE + '.vbtile.part', BAKE + '.vbtile')


def undo():
    if game_running():
        sys.exit('border_seam: the game is running -- close it first.')
    with np.load(UNDO) as u:
        r0, r1, cols, old = int(u['r0']), int(u['r1']), u['cols'], u['old']
    dem = np.memmap(BAKE + '.vbdem', np.float32, 'r+', 104, (W, W))
    band = np.asarray(dem[r0:r1, :])
    band[:, cols] = old
    dem[r0:r1, :] = band
    dem.flush()
    del dem
    os.remove(UNDO)
    log('border_seam: undone')
    retile()


if __name__ == '__main__':
    if '--undo' in sys.argv:
        undo()
    else:
        run('--dry' in sys.argv)
