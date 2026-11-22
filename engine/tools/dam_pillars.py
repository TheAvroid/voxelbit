"""THE DAMS' WATER PILLARS TAKEN BACK (user 2026-11-21, earth.bat dia80 at Diablo Dam: "theres this weird peicces of
water"): water_clean's rule D (thin land into big water) had no floor under the water's level, so a dam's downstream
top -- 50-100 m UNDER its lake -- read as a pier and was raised to the lake's level as lake: a block of "lake" standing in
front of the dam face. water_clean.py has the floor now (kSinkM); this puts dia80's cells back from the run's own undo.

    py -3 dam_pillars.py --place diablo --km 80 [--dry-run]       (--undo puts them back as they were)

Cells: in the --again 2 / --again 3 runs' undo files (the D runs), within kR of each dam, still water, and more than
kRiseM over what they were -- their old height and cover byte back (the 2nd run's where both touched one). Own undo:
<bake>.dampillar-undo.npz. Writes .vbdem / .vbcov only -- rebuild the .vbtile after (dam_road.py --touchup does).
"""
import os
import sys

import numpy as np

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from places import P  # noqa: E402

KM = int(sys.argv[sys.argv.index('--km') + 1]) if '--km' in sys.argv else P['km']
W = KM * 1000
BAKE = P['dir'] + '/bake/%s%d' % (P['prefix'], KM)
UNDO = BAKE + '.dampillar-undo.npz'
DAMS = {'Diablo': (-1959.0, -106.0), 'Ross': (2684.0, -2277.0), 'Gorge': (-7621.0, 1750.0)}   # WORLD m (11-21 scan)
# (ROSS: reservoir_pool raised the lake 473.3 -> 488.4 m AFTER the D run, and took the raised cells along as LAND at
#  488.4 -- a land pillar, not a water one. There a cell goes back if it was more than kSinkM under the lake the D run
#  levelled it to, whatever its cover now)
LAKE_AT_D = {'Ross': 473.3}
kSinkM = 3.0
kR, kRiseM = 300.0, 3.0


def main():
    dem = np.memmap(BAKE + '.vbdem', np.float32, 'r' if '--dry-run' in sys.argv else 'r+', 104, (W, W))
    cov = np.memmap(BAKE + '.vbcov', np.uint8, 'r' if '--dry-run' in sys.argv else 'r+', 210, (2, W, W))
    if '--undo' in sys.argv:
        u = np.load(UNDO)
        r, c = u['cells'] // W, u['cells'] % W
        dem[r, c] = u['h']
        cov[0, r, c] = u['c']
        dem.flush(); cov.flush()
        os.remove(UNDO)
        print('dam_pillars: undone, %d cells' % len(r))
        return
    if os.path.exists(UNDO):
        sys.exit('dam_pillars: already applied (%s)' % UNDO)
    take = {}
    for f in (BAKE + '.waterclean3-undo.npz', BAKE + '.waterclean2-undo.npz'):   # (the 2nd run's last: its old wins)
        if not os.path.exists(f):
            continue
        u = np.load(f)
        cells = u['cells'].astype(np.int64)
        wx, wz = cells % W - W // 2, cells // W - W // 2
        near = np.zeros(len(cells), bool)
        for x, z in DAMS.values():
            near |= np.hypot(wx - x, wz - z) <= kR
        for k in np.flatnonzero(near):
            take[int(cells[k])] = (float(u['oldh'][k]), int(u['oldc'][k]))
    cells = np.array(sorted(take), np.int64)
    r, c = cells // W, cells % W
    curh = np.asarray(dem[r, c]) if len(cells) else np.zeros(0)
    curc = np.asarray(cov[0, r, c]) if len(cells) else np.zeros(0, np.uint8)
    oldh = np.array([take[int(k)][0] for k in cells], np.float32)
    oldc = np.array([take[int(k)][1] for k in cells], np.uint8)
    wx, wz = c - W // 2, r - W // 2
    fix = ((curc >> 4) == 5) & (curh - oldh > kRiseM)
    for name, lvl in LAKE_AT_D.items():
        x, z = DAMS[name]
        here = np.hypot(wx - x, wz - z) <= kR
        fix = np.where(here, (curh - oldh > kRiseM) & (oldh < lvl - kSinkM), fix)
    for name, (x, z) in DAMS.items():
        m = fix & (np.hypot(wx - x, wz - z) <= kR)
        print('dam_pillars: %-6s %4d cells back (were raised %.0f..%.0f m)' % (
            name, int(m.sum()), float((curh - oldh)[m].min()) if m.any() else 0, float((curh - oldh)[m].max()) if m.any() else 0))
    if '--dry-run' in sys.argv or not fix.any():
        return
    np.savez(UNDO, cells=cells[fix], h=curh[fix], c=curc[fix])
    dem[r[fix], c[fix]] = oldh[fix]
    cov[0, r[fix], c[fix]] = oldc[fix]
    dem.flush(); cov.flush()
    print('dam_pillars: %d cells written (undo %s) -- rebuild the .vbtile' % (int(fix.sum()), UNDO))


if __name__ == '__main__':
    main()
