# fill one water body of a .vbdem/.vbcov with a smooth land surface (Laplace from its banks), cover from the nearest land
import os, shutil, struct, sys
import numpy as np
from scipy import ndimage
p = r'C:\voxelbit\source\places\lake\bake\lake1.vbdem'
cpath = p[:-6] + '.vbcov'
px, pz = float(sys.argv[1]), float(sys.argv[2])
DEMH = struct.Struct('<8s2i6d2f8i'); COVH = struct.Struct('<8s2i6di30s28i')
with open(p, 'rb') as f: hdr = f.read(DEMH.size)
h = DEMH.unpack(hdr); W, H = h[1], h[2]
dem = np.fromfile(p, '<f4', offset=DEMH.size, count=W * H).reshape(H, W).astype(np.float64)
raw = np.fromfile(cpath, np.uint8, offset=COVH.size); P = raw.size // (W * H)
cov = raw.reshape(P, H, W).copy()
water = (cov[0] >> 4) == 5
lab, n = ndimage.label(water)
k = lab[int(np.floor(pz + H / 2)), int(np.floor(px + W / 2))]
assert k > 0, 'no water there'
m = lab == k
print('body', k, 'cells', int(m.sum()))
for path in (p, cpath):
    bak = path + '.before-dry-2026-11-30'
    if not os.path.exists(bak): shutil.copy2(path, bak); print('kept', bak)
# Laplace fill over the body, banks fixed
ys, xs = np.where(m); y0, y1, x0, x1 = ys.min() - 3, ys.max() + 4, xs.min() - 3, xs.max() + 4
sub = dem[y0:y1, x0:x1].copy(); mm = m[y0:y1, x0:x1]
bank = ndimage.binary_dilation(mm, iterations=2) & ~mm
sub[mm] = sub[bank].mean()
for _ in range(4000):
    av = 0.25 * (np.roll(sub, 1, 0) + np.roll(sub, -1, 0) + np.roll(sub, 1, 1) + np.roll(sub, -1, 1))
    sub[mm] = av[mm]
# a soft blend over the edge, so the old pond's rim does not show as a crease
zone = ndimage.binary_dilation(mm, iterations=3)
sm = ndimage.gaussian_filter(sub, 1.5)
w = ndimage.gaussian_filter(zone.astype(float), 1.0)
sub = sub + (sm - sub) * np.clip(w, 0, 1) * 0.8
dem[y0:y1, x0:x1] = np.where(ndimage.binary_dilation(mm, iterations=3), sub, dem[y0:y1, x0:x1])
# cover: the nearest land cell's byte, every plane
_, (iy, ix) = ndimage.distance_transform_edt(water, return_indices=True)
for pl in range(P):
    cov[pl][m] = cov[pl][iy[m], ix[m]]
print('fill range %.2f .. %.2f m, cover now classes %s' % (dem[m].min(), dem[m].max(), np.unique(cov[0][m] >> 4)))
with open(p, 'r+b') as f:
    f.seek(DEMH.size); f.write(dem.astype('<f4').tobytes())
    hh = list(h); hh[9], hh[10] = float(dem.min()), float(dem.max()); f.seek(0); f.write(DEMH.pack(*hh))
with open(cpath, 'r+b') as f:
    f.seek(COVH.size); f.write(cov.tobytes())
print('written')
