"""CAVES ALL OVER THE MAP, SOMEWHAT RARE (user 2026-10-27: "Can you put the caves all over the map?" + "keep them somewhat
rare"): every site where a cave can open -- the FOOT of a steep face, as the first cave's (world -8377 11529: the ground
rises 18 m in the first 20 m in, 49 m in 60, 81 m in 100) -- scored, and the best kept no nearer than SPACING m to each
other. The way in is up the face (the 50 m-smoothed ground's steepest climb). Out: <map>.vbcavesites beside the .vbdem,
a line a cave: world x z (the mouth), the way in ux uz, the noise seed. The first cave is always the first line (its
own seed 13); the engine grows only the nearest one (ForestApp::tickCaves).

    py -3 tools/cave_spread.py [--dem engine/assets/dem/tahoe80.vbdem] [--spacing 4000]
"""
import os, sys, time
import numpy as np
from scipy import ndimage

def arg(n, d):
    return sys.argv[sys.argv.index(n) + 1] if n in sys.argv else d

DEM = arg('--dem', 'C:/voxelbit/engine/assets/dem/tahoe80.vbdem')
SPACING = float(arg('--spacing', 4000))
EDGE = 2000.0          # m kept off the map's edge
WATER_M = 120.0        # no water this near the mouth
G = 10                 # the coarse grid, m
FIRST = (-8377.0, 11529.0, 0.70710678, -0.70710678, 13)
t0 = time.time()

def log(m):
    print('[%4.0f s] %s' % (time.time() - t0, m), flush=True)

W = int(np.fromfile(DEM, np.int32, 1, offset=8)[0])
dem = np.memmap(DEM, np.float32, 'r', 104, (W, W))
n = W // G
h = np.empty((n, n), np.float32)
for r in range(n):
    h[r] = dem[r * G][::G][:n]
log('ground at %d m: %d x %d' % (G, n, n))
cov = np.memmap(DEM[:-6] + '.vbcov', np.uint8, 'r', 210, (2, W, W))
wat = np.empty((n, n), bool)
for r in range(n):
    wat[r] = (cov[0, r * G][::G][:n] >> 4) == 5
wat = ndimage.binary_dilation(wat, iterations=int(WATER_M / G))
log('water (and %d m round it): %.1f%%' % (WATER_M, 100.0 * wat.mean()))
# THE WAY IN: up the 50 m-smoothed ground
hs = ndimage.gaussian_filter(h, 50.0 / G / 2.0)
gz, gx = np.gradient(hs)
gl = np.hypot(gx, gz) + 1e-6
ux, uz = gx / gl, gz / gl
jj, ii = np.mgrid[0:n, 0:n].astype(np.float32)

def rise(m):
    return ndimage.map_coordinates(h, [jj + uz * (m / G), ii + ux * (m / G)], order=1, mode='nearest') - h

r10, r30, r60, r100 = rise(10), rise(30), rise(60), rise(100)
back = ndimage.map_coordinates(h, [jj - uz * 1.0, ii - ux * 1.0], order=1, mode='nearest') - h   # 10 m out from the face
log('rises measured')
ok = (r30 >= 18.0) & (r60 >= 30.0) & (r100 >= 45.0) & (r10 <= 12.0) & (back >= -8.0) & ~wat
e = int(EDGE / G)
ok[:e] = ok[-e:] = False
ok[:, :e] = ok[:, -e:] = False
# ...AND OFF THE INNER MAP'S SEAM (tahoe_paste_inner.py: the 70 km's middle feathered into the 80 km over 300 m -- its
# blend can stand a face no survey saw; 35275 m east was the first two picks)
for inner in (70000,):
    lo, hi = (W - inner) // 2, (W + inner) // 2
    for b in (lo, hi):
        a0, a1 = max(0, (b - 500) // G), min(n, (b + 500) // G)
        ok[a0:a1] = False
        ok[:, a0:a1] = False
score = np.where(ok, r60 + 0.5 * r100, -1.0)
cand = np.argwhere(ok)
log('%d candidate feet (%.2f%% of the map)' % (len(cand), 100.0 * ok.mean()))
order = np.argsort(-score[cand[:, 0], cand[:, 1]])
# (Tahoe's first cave first -- another place has none of its own: 2026-10-28, the Weminuche)
TAHOE_MAP = os.path.basename(DEM).startswith('tahoe')
picked = [(FIRST[0] + W / 2, FIRST[1] + W / 2)] if TAHOE_MAP else []
lines = ['%.1f %.1f %.6f %.6f %d' % FIRST] if TAHOE_MAP else []
cell = SPACING
grid = {}
def near(x, z):
    gi, gj = int(x // cell), int(z // cell)
    for a in range(gi - 1, gi + 2):
        for b in range(gj - 1, gj + 2):
            for (px, pz) in grid.get((a, b), ()):
                if (px - x) ** 2 + (pz - z) ** 2 < SPACING ** 2:
                    return True
    return False
for p0 in picked:
    grid.setdefault((int(p0[0] // cell), int(p0[1] // cell)), []).append(p0)
for k in order:
    j, i = cand[k]
    x, z = (i + 0.5) * G, (j + 0.5) * G
    if near(x, z):
        continue
    grid.setdefault((int(x // cell), int(z // cell)), []).append((x, z))
    seed = (int(i) * 73856093 ^ int(j) * 19349663) & 0x7fffffff
    lines.append('%.1f %.1f %.6f %.6f %d' % (x - W / 2, z - W / 2, ux[j, i], uz[j, i], seed))
out = DEM[:-6] + '.vbcavesites'
open(out, 'w').write('\n'.join(lines) + '\n')
log('%d caves, %.0f m apart at least -> %s' % (len(lines), SPACING, out))
