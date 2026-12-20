"""BAKE ONE dia100 LIDAR WINDOW FROM WA DNR TILES (after tools/dnr2utm.py has put them in its laz/ -- see that file).

    python tools/dnr_bake_window.py <i> <j>

The window was an EMPTY one (tahoe100_lidar.empty_window: no lidar in November): its empty trees / shrubs / rocks are
moved to empty-before-dnr/ (kept, not deleted) and tahoe100_lidar.bake_window bakes the three layers from the DNR points
alone (no fillers: the DNR survey covers the whole window). bake_window drops laz/ when it is done, as it does for every
window. The merge into dia100 (tahoe100_lidar.py merge + the finish) is a separate step."""
import os, shutil, sys

i, j = int(sys.argv[1]), int(sys.argv[2])
sys.argv = [sys.argv[0], '--place', 'diablo', '--km', '100']
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import tahoe100_lidar as T

wd = os.path.join(T.WORK, 'win_%d_%d' % (i, j))
lz = os.path.join(wd, 'laz')
assert os.path.isdir(lz) and any(f.startswith('DNR_') for f in os.listdir(lz)), 'no DNR tiles in ' + lz
keep = os.path.join(wd, 'empty-before-dnr')
os.makedirs(keep, exist_ok=True)
for f in ('trees.vbtrees', 'shrubs.vbtrees', 'rocks.vbrock'):
    p = os.path.join(wd, f)
    if os.path.exists(p) and os.path.getsize(p) <= 28:
        shutil.move(p, os.path.join(keep, f))
T.fill_plan = lambda ce, cn: {}
ce = float(i * 1000) + T.E0 % 1000   # (a window is named by its NW corner's km)
cn = float(j * 1000) + T.N1 % 1000
print('dnr bake: win_%d_%d at E %.0f N %.0f' % (i, j, ce, cn), flush=True)
ok = T.bake_window(i, j, ce, cn, [])
print('dnr bake: %s' % ('done' if ok else 'FAILED -- see lpc2*.log in ' + wd), flush=True)
sys.exit(0 if ok else 1)
