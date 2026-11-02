"""THE CANYON'S SHAPE FROM THE CANYON ITSELF (user 2026-11-02: "the canyons look like a rounded square cutout. can you make
it more irregular like this picture" -- a Fortnite map's desert -- and "where the red circle is, the land is very flat, no
canyons" + "THE CANYONS tree patches are not being loaded correctly").

The square-and-waves seam (tahoe_paste_canyon.py --warp 1/2) took the whole square; this takes only the canyon worth having:
where its ground is RUGGED (over 1.5 km, a rise of 150..350 m and up) AND its own lidar trees were flown (gca40's trees
cover the middle only, in square tiles -- the plateaus past them were bare red ground with forest in blocks). Smoothed,
given a wobble, the biggest piece kept and its holes filled: the edge is the canyon's own. The flat plateaus and the
unflown rims go back to the island's forest.

Out: <out>.vbcanyon -- 'VBCANYM1', int32 n, float cell, float x0, float z0 (the square's NW corner, world m), float feather,
then n x n float32 weights 0..1, rows z, nodes at x0 + i * cell (n - 1 cells span the square). Read by
tahoe_paste_canyon.py --mask, rockmerge (12th arg), place.h canyonWeight and TraceGround's canyonHere (gCanyonMask) --
bilinear, the same everywhere. The seam sides (SEAMS: 1 west 2 north 4 east 8 south) are 0 with 300 m to spare.

    py -3 tools/canyon_mask.py --canyon .../bake/gca40 --x0 0 --z0 0 --out .../tahoe80CK [--seams 3] [--feather 2500]
                               [--preview png --map tahoe80CA]
"""
import struct, sys
import numpy as np
from scipy import ndimage


def arg(name, default=None):
    return sys.argv[sys.argv.index(name) + 1] if name in sys.argv else default


CAN = arg('--canyon')
X0, Z0 = float(arg('--x0', 0)), float(arg('--z0', 0))
OUT = arg('--out')
SEAMS = int(arg('--seams', 3))
FEATHER = float(arg('--feather', 2500))
CELL = 50
WG = struct.unpack('<i', open(CAN + '.vbdem', 'rb').read(12)[8:12])[0]
N = WG // CELL + 1


def log(m):
    print(m, flush=True)


# the canyon's heights and trees at 50 m
dem = np.memmap(CAN + '.vbdem', np.float32, 'r', 104, (WG, WG))
idx = np.minimum(np.arange(N) * CELL, WG - 1)
h = np.array(dem[idx][:, idx], np.float64)
relief = ndimage.maximum_filter(h, 31) - ndimage.minimum_filter(h, 31)
t = np.clip((relief - 150.0) / 200.0, 0, 1)
rugged = t * t * (3 - 2 * t)
b = open(CAN + '.vbtrees', 'rb').read()
k = struct.unpack('<i', b[8:12])[0]
tr = np.frombuffer(b[12:], np.float32).reshape(k, 4)
dens, _, _ = np.histogram2d(tr[:, 1], tr[:, 0], bins=N, range=[[-CELL / 2, WG + CELL / 2]] * 2)
flown = ndimage.binary_closing(dens > 0, ndimage.generate_binary_structure(2, 1), iterations=30)
flown = ndimage.binary_fill_holes(flown)
flown = ndimage.binary_erosion(flown, iterations=4)   # (200 m in from the tiles' edge)
log('canyon %d m, %d trees; rugged %.0f km2, flown %.0f km2' % (WG, k, (rugged > 0.5).sum() * CELL * CELL / 1e6,
                                                                flown.sum() * CELL * CELL / 1e6))

gx = X0 + np.arange(N) * CELL
wx, wz = np.meshgrid(gx, Z0 + np.arange(N) * CELL)

# --bays: THE OUTLINE THE USER PICKED (2026-11-02, a screenshot of the bays preview: "this is what the new canyon map should
# have look like" -- recordings/172's right side), less only its FLAT plateau (the same day's "where the red circle is, the
# land is very flat"; recordings/174): the bays seam (a rounded square pulled in by waves round the south-east corner, as
# tahoe_paste_canyon.py's warp 2 with deeper bays) times the canyon's rugged ground -- the lidar-tree rule left out, so
# the bare canyon walls inside the outline stay
if '--bays' in sys.argv:
    rr = 18000.0
    xr, zr = wx - X0, wz - Z0
    d = np.where((xr < rr) & (zr < rr), rr - np.hypot(rr - np.minimum(xr, rr), rr - np.minimum(zr, rr)), np.minimum(xr, zr))
    th = np.arctan2(X0 + WG - wz, X0 + WG - wx)
    L = 1.0 + 0.35 * np.sin(5 * th + 0.7) + 0.3 * np.sin(9 * th + 2.1) + 0.2 * np.sin(15 * th + 0.4) + 0.15 * np.sin(24 * th + 1.3)
    d = d - 4500.0 * L - 1320.0 + 900.0 * np.sin(wx / 2300.0 + 1.3) * np.cos(wz / 1900.0 + 0.7) + 420.0 * np.sin((wx + wz) / 830.0 + 2.1)
    d -= 3000.0 * (0.5 + 0.28 * np.sin(wx / 4100.0 + 0.4) * np.cos(wz / 3700.0 + 1.9) + 0.22 * np.sin((wx - 0.6 * wz) / 2900.0 + 0.8))
    t = np.clip(d / FEATHER, 0, 1)
    outline = t * t * (3 - 2 * t)
    rug = np.clip((ndimage.gaussian_filter(rugged, 12.0) - 0.35) / 0.3, 0, 1)
    w = (outline * rug).astype(np.float32)
    log('bays outline less the flats: %.0f km2 (weight over half), %.0f km2 touched' %
        ((w > 0.5).sum() * CELL * CELL / 1e6, (w > 0).sum() * CELL * CELL / 1e6))
    with open(OUT + '.vbcanyon.part', 'wb') as fo:
        fo.write(b'VBCANYM1' + struct.pack('<iffff', N, float(CELL), X0, Z0, FEATHER))
        fo.write(w.tobytes())
    import os
    os.replace(OUT + '.vbcanyon.part', OUT + '.vbcanyon')
    log('wrote %s.vbcanyon (%d x %d, %d m)' % (OUT, N, N, CELL))
    sys.exit(0)

# smoothed, a wobble, one piece
f = ndimage.gaussian_filter(rugged * flown, 12.0)
f += 0.14 * (np.sin(wx / 3100.0 + 0.7) * np.cos(wz / 2700.0 + 1.9) + 0.6 * np.sin((wx - 0.8 * wz) / 1700.0 + 0.4))
region = f > 0.5
lab, n = ndimage.label(region)
if n:
    sizes = ndimage.sum(region, lab, range(1, n + 1))
    region = lab == (1 + int(np.argmax(sizes)))
region = ndimage.binary_fill_holes(region)

# metres in from its edge (out: negative), a finer wave on it, never past a seam side
d = ndimage.distance_transform_edt(region) * CELL - ndimage.distance_transform_edt(~region) * CELL
d += 0.4 * (900.0 * np.sin(wx / 2300.0 + 1.3) * np.cos(wz / 1900.0 + 0.7) + 420.0 * np.sin((wx + wz) / 830.0 + 2.1))
xr, zr = wx - X0, wz - Z0
for bit, s in ((1, xr), (2, zr), (4, WG - xr), (8, WG - zr)):
    if SEAMS & bit:
        d = np.minimum(d, s - 300.0)
t = np.clip(d / FEATHER, 0, 1)
w = (t * t * (3 - 2 * t)).astype(np.float32)
log('canyon now %.0f km2 (weight over half), %.0f km2 touched' % ((w > 0.5).sum() * CELL * CELL / 1e6,
                                                                    (w > 0).sum() * CELL * CELL / 1e6))
with open(OUT + '.vbcanyon.part', 'wb') as fo:
    fo.write(b'VBCANYM1' + struct.pack('<iffff', N, float(CELL), X0, Z0, FEATHER))
    fo.write(w.tobytes())
import os
os.replace(OUT + '.vbcanyon.part', OUT + '.vbcanyon')
log('wrote %s.vbcanyon (%d x %d, %d m)' % (OUT, N, N, CELL))
