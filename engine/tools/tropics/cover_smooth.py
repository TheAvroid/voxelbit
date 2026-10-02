# THE TROPICS' COVER, OFF ITS 10 m GRID (user 2026-10-02: "getting square patches in
# the tropics" / "The square patches might be from the data itself? ... investigate
# and fix").
#
# MEASURED: 68.8% of the forest|meadow boundary edges in kualoa.vbcov lie on the 10 m
# grid lines (chance would be 10%). The classes were drawn at 10 m -- Sentinel-2's
# pixels, and kualoa_cover.py's lidar reclass, which counted crowns per 10 m cell and
# np.repeat-ed the count up to 1 m -- and the grass takes its density from the class
# (pasture 0.24 against the forest floor's 0.06), so every block shows as a square of
# sward against a square of litter.
#
# THE MEND: the meadow/forest split is re-drawn as a smooth field -- the class
# indicator blurred over ~5 m, a two-scale noise added so the edge wanders as a real
# pasture edge does, thresholded again. Only cells already forest or meadow change;
# sea, sand, basalt and red earth stay. The ramp entry follows the class (forest
# floor 4/5, pasture 6/7, kept where it was already that class). Written to
# kualoa.vbcov and the joined forest.vbcov (the tropics block at column +26000); the
# class planes are saved first (source/kualoa/cover_before_smooth.npy) for --undo.
import os, sys, time
import numpy as np
from scipy import ndimage as ndi

D = "C:/voxelbit/engine/assets/dem/"
SRC = "C:/voxelbit/source/kualoa/"
W, H, JW, COL0 = 8000, 6000, 34000, 26000
kc = np.memmap(D + "kualoa.vbcov", np.uint8, "r+", offset=210, shape=(2, H, W))
fc = np.memmap(D + "forest.vbcov", np.uint8, "r+", offset=210, shape=(2, H, JW))
cov = np.array(kc[0])
# the join cut its 400 m strait out of the block's west edge (water in forest.vbcov): leave it
STRAIT = 400
assert (np.array(fc[0, :, COL0 + STRAIT:COL0 + W]) == cov[:, STRAIT:]).all(), "the joined cover's tropics block differs from kualoa.vbcov"
BK = SRC + "cover_before_smooth.npy"
if "--undo" in sys.argv:
    b = np.load(BK)
    kc[0] = b; fc[0, :, COL0 + STRAIT:COL0 + W] = b[:, STRAIT:]
    kc.flush(); fc.flush()
    print("undone"); sys.exit(0)
if not os.path.exists(BK):
    np.save(BK, cov)

cls = cov >> 4
idx = cov & 15
land = (cls == 1) | (cls == 2)
red = (cls == 2) & (idx == 3)          # the red earth (ranch tracks, slips): kept as it is
grassy = land & ~red
m = (cls == 2).astype(np.float32)
# blur the meadow indicator ONLY among forest/meadow cells (normalised), so a coast
# or a rock face does not bleed into it
w = grassy.astype(np.float32)
num = ndi.gaussian_filter(m * w, 5.0)
den = ndi.gaussian_filter(w, 5.0)
f = np.where(den > 1e-3, num / np.maximum(den, 1e-3), m)
rng = np.random.default_rng(2026)
noise = ndi.gaussian_filter(rng.standard_normal((H, W)).astype(np.float32), 4.0) * 7.0 \
      + ndi.gaussian_filter(rng.standard_normal((H, W)).astype(np.float32), 12.0) * 12.0
noise *= 0.16 / max(1e-6, float(noise.std()))
newMeadow = (f + noise) > 0.5
ncls = np.where(grassy, np.where(newMeadow, 2, 1), cls).astype(np.uint8)
changed = grassy & (ncls != cls)
# the ramp entry for a cell that changed class: pasture 6/7, forest floor 4/5, by a fine noise
fine = ndi.gaussian_filter(rng.standard_normal((H, W)).astype(np.float32), 2.0)
nidx = idx.copy()
nidx[changed & (ncls == 2)] = np.where(fine[changed & (ncls == 2)] > 0, 6, 7)
nidx[changed & (ncls == 1)] = np.where(fine[changed & (ncls == 1)] > 0, 4, 5)
out = ((ncls << 4) | nidx).astype(np.uint8)
print("cells changing class: %d (%.1f%% of forest/meadow)" % (changed.sum(), 100.0 * changed.sum() / max(1, grassy.sum())))
# the check: boundary edges on the 10 m lines, after
bx = (ncls[:, 1:] != ncls[:, :-1]) & grassy[:, 1:] & grassy[:, :-1]
xs = np.nonzero(bx)[1] + 1
print("boundary edges on the 10 m grid lines now: %.1f%% (was 68.8%%)" % (100 * np.mean(xs % 10 == 0)))
kc[0] = out
fc[0, :, COL0 + STRAIT:COL0 + W] = out[:, STRAIT:]
kc.flush(); fc.flush()
now = time.time()
for fn in ("kualoa.vbcov", "forest.vbcov"):
    os.utime(D + fn, (now, now))   # memmap writes leave the mtime: the cover cache keys on it
print("written")
