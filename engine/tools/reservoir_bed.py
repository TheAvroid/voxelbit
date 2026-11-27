"""THE RESERVOIRS' BEDS, RECONSTRUCTED (user 2026-11-27: "go ahead and implement all 4" -- #2, "real lake depth").

The DEM is hydro-flattened: Ross, Diablo and Gorge lakes are flats at their surfaces, and the engine dug every lake by its
distance to the shore (a shelf, then 15-60 m). No bathymetric survey of the three is public (the Skagit relicensing,
FERC P-553, has none online), so the beds are rebuilt from what IS published -- each lake's storage and greatest depth
-- over the lake's real outline:

    depth(cell) = Dmax * (d / dmax) ** p        d = the cell's distance to the shore, dmax the lake's farthest

a drowned valley: deepest where the old river ran, shoaling to the banks. Dmax is the published greatest depth (where one
is published; else the shape's own), and p is solved so the lake holds its published volume. Smoothed (Gaussian, 3
cells). The engine holds the bed to its shore slope within its shore band (ClipGround::waterDepthM, kShoreM), so the
banks keep the shelf they have now.

Writes <map>.vbbed (VBBED1, 4 m cells -- bedtiles.h) and <map>.vbbed.levels (each lake's surface, one a line -- the
engine's BedTiles::levels). Always NEW files: refuses to overwrite either (move them aside first). The .coarse beside the
bed is built by the engine at its first open.

    py -3 engine/tools/reservoir_bed.py C:/voxelbit/source/places/diablo/bake/dia100.vbdem [--dry]
"""
import os, struct, sys
import numpy as np
from scipy import ndimage as nd

AF = 1233.48184   # m3 an acre-foot
# name, a seed (world x, z) in it, a window round it (x0, x1, z0, z1), the published storage (acre-feet), greatest depth (m)
LAKES = [
    # Ross Lake: 1,435,000 acre-ft at full pool (1602.5 ft), 11,678 acres, ~540 ft deep at the dam (Seattle City Light /
    # USGS); the DEM's flat is 488.40 m = 1602.4 ft, 49 km2 on this map (2.8 km of it in Canada, as the lake runs)
    # (the seed: the lake's farthest-from-shore cell, near Hozomeen -- 928 m out)
    ('Ross', (904.0, -31262.0), (-1500, 8500, -35500, -500), 1435000.0, 165.0),
    # Diablo Lake: 90,000 acre-ft, 390 ft deep (Wikipedia; USGS 12176500: 87,752 acre-ft at 1203.66 ft, 2001)
    ('Diablo', (0.0, 0.0), (-2600, 3200, -2800, 4000), 90000.0, 119.0),
    # Gorge Lake: 220 acres; 7,664 acre-ft at 871.45 ft (USGS 12177700, 2001) -- Wikipedia's 5,000 is the older figure;
    # no greatest depth published -> the shape's own (Dmax from the volume at p = 1)
    # (the seed: its farthest-from-shore cell, 129 m out, the surface 267.02 m = 876 ft; the upstream reach at 268.68 m is the
    #  river's and keeps the shore rule)
    ('Gorge', (-3620.0, -100.0), (-8200, -1500, -1000, 2400), 7664.0, None),
]
CELL = 4.0
TC = 256


def main():
    dem_path = sys.argv[1]
    dry = '--dry' in sys.argv
    base = dem_path[:-len('.vbdem')]
    out, outl = base + '.vbbed', base + '.vbbed.levels'
    if not dry and (os.path.exists(out) or os.path.exists(outl)):
        sys.exit('reservoir_bed: %s or its .levels exists -- move it aside first (never overwritten)' % out)
    W = 100000
    ox = (W - 1) / 2
    dem = np.memmap(dem_path, dtype='<f4', mode='r', offset=104, shape=(W, W))
    cov = np.memmap(base + '.vbcov', dtype=np.uint8, mode='r', offset=210, shape=(W, W))
    S = int(CELL)
    beds = []   # (x0, z0, depth array in cm at CELL)
    levels = []
    for name, (sx, sz), (wx0, wx1, wz0, wz1), vol_af, dmax_pub in LAKES:
        r0, r1, c0, c1 = int(wz0 + ox), int(wz1 + ox), int(wx0 + ox), int(wx1 + ox)
        a = np.asarray(dem[r0:r1:S, c0:c1:S]).astype(np.float64)
        c = np.asarray(cov[r0:r1:S, c0:c1:S]) >> 4
        lvl = float(dem[int(round(sz + ox)), int(round(sx + ox))])
        wet = (c == 5) & (np.abs(a - lvl) < 0.25)
        lab, n = nd.label(wet, structure=np.ones((3, 3)))
        i, j = int((sz - wz0) / S), int((sx - wx0) / S)
        win = lab[max(0, i - 25):i + 25, max(0, j - 25):j + 25]
        ids, cnt = np.unique(win[win > 0], return_counts=True)
        if not len(ids):
            sys.exit('reservoir_bed: %s -- no water at the seed' % name)
        m = lab == ids[np.argmax(cnt)]
        # holes under 400 m2 are specks in the water mask -- filled; bigger ones are islands -- kept
        holes = nd.binary_fill_holes(m) & ~m
        hl, hn = nd.label(holes)
        if hn:
            hs = nd.sum(holes, hl, index=np.arange(1, hn + 1)) * CELL * CELL
            m = m | np.isin(hl, np.nonzero(hs < 400.0)[0] + 1)
        area = m.sum() * CELL * CELL
        d = nd.distance_transform_edt(m) * CELL   # metres to the nearest non-lake cell
        dmax = d.max()
        V = vol_af * AF

        def volume(p, D):
            return float(np.sum(D * (d[m] / dmax) ** p)) * CELL * CELL

        if dmax_pub is None:
            D = V / (float(np.sum(d[m] / dmax)) * CELL * CELL)   # p = 1
            p = 1.0
        else:
            D = dmax_pub
            lo, hi = 0.05, 8.0   # volume falls as p rises
            for _ in range(60):
                mid = 0.5 * (lo + hi)
                lo, hi = (mid, hi) if volume(mid, D) > V else (lo, mid)
            p = 0.5 * (lo + hi)
        z = np.zeros_like(d)
        z[m] = D * (d[m] / dmax) ** p
        z = nd.gaussian_filter(z, 3.0) * m
        got = float(z[m].sum()) * CELL * CELL
        z[m] *= V / got   # (the smoothing's loss, given back)
        gy, gx = np.gradient(z, CELL)
        sl = np.degrees(np.arctan(np.hypot(gx, gy)))[m & (d > 30.0)]
        print('%-6s surface %.2f m | %.1f km2 | farthest from shore %.0f m | Dmax %.0f m, p %.2f | volume %.0f acre-ft (published %.0f) '
              '| mean depth %.1f m | slope past 30 m from shore: median %.1f deg, 90%% %.1f, max %.1f, over 12 deg %.0f%%'
              % (name, lvl, area / 1e6, dmax, z.max(), p, z[m].sum() * CELL * CELL / AF, vol_af, z[m].mean(),
                 np.median(sl), np.percentile(sl, 90), sl.max(), 100.0 * (sl > 12.0).mean()), flush=True)
        beds.append((wx0, wz0, np.clip(np.round(z * 100.0), 0, 65535).astype(np.uint16)))
        levels.append(lvl)
    if dry:
        print('dry run -- nothing written')
        return
    # one VBBED1 over all of them: their windows' union at CELL, tiles of TC
    X0 = min(b[0] for b in beds)
    Z0 = min(b[1] for b in beds)
    X1 = max(b[0] + b[2].shape[1] * CELL for b in beds)
    Z1 = max(b[1] + b[2].shape[0] * CELL for b in beds)
    tx, ty = int(np.ceil((X1 - X0) / CELL / TC)), int(np.ceil((Z1 - Z0) / CELL / TC))
    grid = np.zeros((ty * TC, tx * TC), np.uint16)
    for bx, bz, cm in beds:
        r, q = int(round((bz - Z0) / CELL)), int(round((bx - X0) / CELL))
        sub = grid[r:r + cm.shape[0], q:q + cm.shape[1]]
        np.maximum(sub, cm[:sub.shape[0], :sub.shape[1]], out=sub)
    offs = np.zeros(tx * ty, np.int64)
    hdr = 8 + 12 + 12
    at = hdr + 8 * tx * ty
    tiles = []
    for b in range(ty):
        for a in range(tx):
            t = grid[b * TC:(b + 1) * TC, a * TC:(a + 1) * TC]
            if t.any():
                offs[b * tx + a] = at
                tiles.append(t.astype('<u2').tobytes())
                at += TC * TC * 2
    with open(out + '.part', 'wb') as f:
        f.write(b'VBBED1\0\0' + struct.pack('<3f', X0, Z0, CELL) + struct.pack('<3i', TC, tx, ty))
        f.write(offs.astype('<i8').tobytes())
        for t in tiles:
            f.write(t)
    os.replace(out + '.part', out)
    with open(outl, 'w') as f:
        for lv in levels:
            f.write('%.3f\n' % lv)
    print('wrote %s (%d x %d tiles of %.0f m, %d stored) and %s' % (out, tx, ty, TC * CELL, len(tiles), outl))


if __name__ == '__main__':
    main()
