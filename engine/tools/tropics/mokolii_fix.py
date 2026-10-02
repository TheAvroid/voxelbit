# MOKOLI'I, MADE WHOLE (user 2026-10-02: "the island located 19645 2213 is messed up.
# investigate this island and make it look more natural").
#
# THE FAULT: NOAA's 1 m lidar (HI_NOAAMauiOahu_2020) stops on a straight diagonal line
# across the islet's north-east flank, 13-16 m up its slope; kualoa_cover.py took
# everything past it -- no data, dark in the gap's mean NIR -- for sea. So the islet
# lost a slice: a sheer straight-cut wall standing in the water, which the 1 m grid
# turns into a sawtooth of vertical slabs (the "fins" in the user's screenshot), and
# 1.4 ha of land against Wikipedia's 5.1.
#
# THE MEND, from the same data the block was built from:
#   * WHERE THE LAND IS: Sentinel-2 (the same 2020-12-01 scene) sees the rest of the
#     islet past the cut -- brown rock and scrub, white surf on its windward shore.
#     Land = NIR above the sea's and not surf; smoothed to a natural line at 10 m pixels.
#   * ITS HEIGHT: a membrane (Laplace) surface from the measured slope at the cut down
#     to 1 m at the new shore, the cut itself re-solved 4 m either side so the slab
#     staircase goes; plus rock-scale roughness that fades to nothing at the water.
#   * ITS GROUND: basalt at the shore (the windward side is a surf-beaten rock bench),
#     green where Sentinel-2 is green, weathered rock elsewhere.
# Written into kualoa.vbdem/.vbcov AND the joined forest.vbdem/.vbcov (the tropics block
# is the kualoa grid at column +26000, raised by the join's 1897.85 m) -- so no re-join.
# The two windows are saved first (source/kualoa/mokolii_before_*.npy) for an undo.
import os, sys, time
import numpy as np
from scipy import ndimage as ndi

D = "C:/voxelbit/engine/assets/dem/"
SRC = "C:/voxelbit/source/kualoa/"
W, H = 8000, 6000
JW = 34000
COL0 = 26000                 # the tropics block in the joined grid
j0, j1, i0, i1 = 5050, 5500, 6400, 6900

kd = np.memmap(D + "kualoa.vbdem", np.float32, "r+", offset=104, shape=(H, W))
kc = np.memmap(D + "kualoa.vbcov", np.uint8, "r+", offset=210, shape=(2, H, W))
fd = np.memmap(D + "forest.vbdem", np.float32, "r+", offset=104, shape=(H, JW))
fc = np.memmap(D + "forest.vbcov", np.uint8, "r+", offset=210, shape=(2, H, JW))

h = np.array(kd[j0:j1, i0:i1])
cov = np.array(kc[0, j0:j1, i0:i1]); shore = np.array(kc[1, j0:j1, i0:i1])
fh = np.array(fd[j0:j1, i0 + COL0:i1 + COL0])
off = float(np.median(fh - h))
assert np.abs(fh - h - off).max() < 0.01, "the joined window is not the kualoa window"
assert (np.array(fc[0, j0:j1, i0 + COL0:i1 + COL0]) == cov).all(), "the joined cover differs"
print("join offset %.3f m; windows match" % off)
if "--undo" in sys.argv:
    hb = np.load(SRC + "mokolii_before_h.npy"); cb = np.load(SRC + "mokolii_before_cov.npy")
    kd[j0:j1, i0:i1] = hb; fd[j0:j1, i0 + COL0:i1 + COL0] = hb + off
    kc[:, j0:j1, i0:i1] = cb; fc[:, j0:j1, i0 + COL0:i1 + COL0] = cb
    print("undone"); sys.exit(0)
if not os.path.exists(SRC + "mokolii_before_h.npy"):
    np.save(SRC + "mokolii_before_h.npy", h); np.save(SRC + "mokolii_before_cov.npy", np.stack([cov, shore]))

S = np.load(SRC + "kualoa_s2_bgrn.npy", mmap_mode="r")
B, G, R, N = [np.array(S[k, j0:j1, i0:i1]).astype(np.float32) / 10000.0 for k in range(4)]
ndvi = (N - R) / (N + R + 1e-4)
island = h > 0.05
lab, n = ndi.label(island)
k = np.bincount(lab.ravel())[1:].argmax() + 1
island = lab == k

# THE MISSING SLICE, BY THE ISLET'S OWN SHAPE. Sentinel-2's 10 m pixels past the
# cut show mostly surf and offshore rock, too coarse to draw a coast from, so the
# islet is read in polar form about its summit: the coast's radius r(theta) where the
# lidar measured it, and the HEIGHT PROFILE h(u) along each bearing, u = r / r_coast.
# Across the bearings the cut took, the coast is interpolated from the measured
# bearings either side (a smooth arc), and the height from the two neighbouring
# flanks' profiles, blended by bearing -- the cone carried round.
coast_isl = island & (ndi.distance_transform_edt(island) < 1.5)
cut = coast_isl & (h > 6.0)
iy, ix = np.where(island)
top = np.unravel_index(np.argmax(np.where(island, h, -1)), h.shape)
cy0, cx0 = float(top[0]), float(top[1])
YY, XX = np.mgrid[0:h.shape[0], 0:h.shape[1]]
rr = np.hypot(YY - cy0, XX - cx0)
th = (np.degrees(np.arctan2(YY - cy0, XX - cx0)) + 360.0) % 360.0
NB = 360
tb = np.minimum((th / (360.0 / NB)).astype(int), NB - 1)
rc = np.zeros(NB); isCut = np.zeros(NB, bool)
for b in range(NB):
    m = island & (tb == b)
    if m.any():
        rc[b] = rr[m].max()
        mc = cut & (tb == b)
        isCut[b] = mc.any() and rr[mc].max() >= rc[b] - 2.0
# the bearings the cut took, widened 3 degrees each way so the arc meets the coast cleanly
miss = ndi.binary_dilation(isCut, iterations=3, border_value=0)
good = ~miss & (rc > 0)
bins = np.arange(NB)
gb = bins[good]
ext = np.concatenate([gb - NB, gb, gb + NB]); extv = np.tile(rc[good], 3)
rc_fill = np.interp(bins, ext, extv)
# the profile of each good bearing: h at u = r / r_coast, sampled at 40 steps
U_ = np.linspace(0.0, 1.0, 41)
prof = np.zeros((NB, 41))
for b in gb:
    m = island & (tb == b)
    u = rr[m] / max(rc[b], 1.0)
    o = np.argsort(u)
    prof[b] = np.interp(U_, u[o], h[m][o])
prof = ndi.uniform_filter1d(prof, 5, axis=0, mode="wrap")   # a little smoothing across bearings
# for each missed bearing, the nearest good bearing on each side, and the blend
lo = np.zeros(NB, int); hi = np.zeros(NB, int); wgt = np.zeros(NB)
for b in bins[miss]:
    a = b
    while miss[a % NB]: a -= 1
    c = b
    while miss[c % NB]: c += 1
    lo[b], hi[b] = a % NB, c % NB
    span = (c - a) if c > a else 1
    wgt[b] = (b - a) / span
# the new land: in a missed bearing, inside the interpolated coast, not already measured
rcm = rc_fill[tb]
new = miss[tb] & (rr <= rcm) & ~island
uu = np.clip(rr / np.maximum(rcm, 1.0), 0, 1)
k = np.clip((uu * 40).astype(int), 0, 39); f = uu * 40 - k
def P(b): return prof[b, k] * (1 - f) + prof[b, k + 1] * f
hmod = P(lo[tb]) * (1 - wgt[tb]) + P(hi[tb]) * wgt[tb]
whole = island | new
dcut, (cr, cc) = ndi.distance_transform_edt(~cut, return_indices=True)
# AT THE CUT, the measured slope carried straight on (the cone's own gradient just
# inside it), handing over to the profile model over 15 m -- no crease at the seam
gy, gx = np.gradient(h)
band = island & (dcut > 4) & (dcut < 16)
slope = float(np.median(np.hypot(gx, gy)[band]))
cone = h[cr, cc] - slope * dcut
w = np.clip(dcut / 15.0, 0, 1); w = w * w * (3 - 2 * w)
hz = h.copy().astype(np.float64)
hz[new] = ((1 - w) * np.maximum(cone, hmod) + w * hmod)[new]
# the cut's staircase and the seam, smoothed across 4 m either side
U = new | (island & (dcut <= 6.0))
sm = ndi.gaussian_filter(np.where(whole, hz, 0.4), 2.2)
hz[U] = sm[U]
dco = ndi.distance_transform_edt(whole)
rng = np.random.default_rng(1966)
rough = ndi.gaussian_filter(rng.standard_normal(hz.shape), 1.5) * 2.5 + ndi.gaussian_filter(rng.standard_normal(hz.shape), 5.0) * 6.0
hz[U] += (rough * 0.5 * np.clip(dco / 6.0, 0, 1))[U]
hz[new] = np.maximum(hz[new], 0.5)
s2 = whole
print("missed bearings %d; islet %d m2 -> %d m2; new land h median %.1f max %.1f" % (miss.sum(), island.sum(), whole.sum(), np.median(hz[new]), hz[new].max()))

# ITS GROUND (cls << 4 | ramp index): basalt at the water, green where it is green
c2 = cov.copy()
cls = np.where(dco < 3.5, 3, np.where(ndvi > 0.30, 2, 3))
idx = np.where(dco < 2.0, 0, np.where(dco < 3.5, 1, np.where(ndvi > 0.45, 6, np.where(ndvi > 0.30, 7, 2))))
c2[new] = ((cls << 4) | idx)[new].astype(np.uint8)
# the shore byte: metres out to the land, for the sea round it
sh2 = shore.copy()
sh2[s2] = 0
dsea_new = ndi.distance_transform_edt(~s2)
sh2[~s2] = np.minimum(shore[~s2], np.clip(dsea_new[~s2], 0, 255)).astype(np.uint8)

kd[j0:j1, i0:i1] = hz.astype(np.float32)
fd[j0:j1, i0 + COL0:i1 + COL0] = (hz + off).astype(np.float32)
kc[0, j0:j1, i0:i1] = c2; kc[1, j0:j1, i0:i1] = sh2
fc[0, j0:j1, i0 + COL0:i1 + COL0] = c2; fc[1, j0:j1, i0 + COL0:i1 + COL0] = sh2
for m in (kd, kc, fd, fc): m.flush()
now = time.time()
for f in ("kualoa.vbdem", "kualoa.vbcov", "forest.vbdem", "forest.vbcov"):
    os.utime(D + f, (now, now))   # memmap writes leave the mtime: the cover cache keys on it
print("written; high coast cells left:", int((s2 & (dco < 1.5) & (hz > 8)).sum()))
