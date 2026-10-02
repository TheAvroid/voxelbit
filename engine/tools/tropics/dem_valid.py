# Where the 1 m 3DEP tiles have data, on the block grid (tmerc centred 21.53 -157.855 -> tile CRS)
import glob, numpy as np, rasterio
from pyproj import Transformer
W, H = 8000, 6000
valid = np.zeros((H, W), bool)
for f in sorted(glob.glob("C:/voxelbit/source/kualoa/dem/*.tif")):
    with rasterio.open(f) as s:
        tm = Transformer.from_crs("+proj=tmerc +lat_0=21.53 +lon_0=-157.855 +k=1 +x_0=0 +y_0=0 +ellps=WGS84", s.crs, always_xy=True)
        a = s.read(1, masked=True)
        m = ~np.ma.getmaskarray(a)
        print(f.split('/')[-1], s.crs.to_epsg(), s.shape, m.mean())
        for j0 in range(0, H, 500):
            J, I = np.mgrid[j0:j0 + 500, 0:W]
            x, y = tm.transform(I + 0.5 - W / 2, H / 2 - J - 0.5)
            r, c = rasterio.transform.rowcol(s.transform, x.ravel(), y.ravel())
            r = np.asarray(r).reshape(J.shape); c = np.asarray(c).reshape(J.shape)
            ok = (r >= 0) & (r < s.height) & (c >= 0) & (c < s.width)
            v = np.zeros(J.shape, bool)
            v[ok] = m[r[ok], c[ok]]
            valid[j0:j0 + 500] |= v
print("valid %.1f%%" % (100 * valid.mean()))
np.save("C:/voxelbit/source/kualoa/kualoa_dem_valid.npy", valid)
from PIL import Image
Image.fromarray((valid[::8, ::8] * 255).astype(np.uint8)).save("C:/Users/mrwbh/AppData/Local/Temp/claude/c--Users-mrwbh-pbrt-v4/204b885e-9046-44fc-8d80-0ead44e9acff/scratchpad/kualoa_valid.png")
