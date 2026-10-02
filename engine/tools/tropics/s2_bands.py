# Sentinel-2 L2A 2020-12-01 B02/B03/B04/B08 (10 m surface reflectance) resampled onto the
# Kualoa block grid (8000x6000, 1 m, tmerc centred on 21.53 -157.855), same mapping as the
# visual: a 25 m lattice through pyproj, bilinear between. -> source/kualoa/kualoa_s2_bgrn.npy (uint16 x4)
import json, urllib.request
import numpy as np, rasterio
from rasterio.windows import from_bounds
from pyproj import Transformer
from scipy.ndimage import map_coordinates

W, H, LAT0, LON0 = 8000, 6000, 21.53, -157.855
items = json.load(open("C:/voxelbit/source/kualoa/s2_items.json"))
it = [x for x in items if "20201201" in x["id"]][0]
tok = json.load(urllib.request.urlopen("https://planetarycomputer.microsoft.com/api/sas/v1/token/sentinel2l2a01/sentinel2-l2"))["token"]
tm = Transformer.from_crs(f"+proj=tmerc +lat_0={LAT0} +lon_0={LON0} +k=1 +x_0=0 +y_0=0 +ellps=WGS84", "EPSG:32604", always_xy=True)
# lattice of block coordinates every 25 m
li = np.arange(0, W + 25, 25, dtype=np.float64); lj = np.arange(0, H + 25, 25, dtype=np.float64)
LI, LJ = np.meshgrid(li, lj)
ux, uy = tm.transform(LI + 0.5 - W / 2, H / 2 - LJ - 0.5)
out = np.zeros((4, H, W), np.uint16)
for c, band in enumerate(["B02", "B03", "B04", "B08"]):
    href = it["assets"][band]["href"] + "?" + tok
    with rasterio.open(href) as src:
        win = from_bounds(ux.min() - 50, uy.min() - 50, ux.max() + 50, uy.max() + 50, src.transform)
        a = src.read(1, window=win).astype(np.float32)
        t = src.window_transform(win)
    # source pixel coords on the lattice, then bilinear-upsampled to every cell
    px = (ux - t.c) / t.a - 0.5; py = (uy - t.f) / t.e - 0.5
    gi = np.arange(W) / 25.0; gj = np.arange(H) / 25.0
    GJ, GI = np.meshgrid(gj, gi, indexing="ij")
    PX = map_coordinates(px, [GJ, GI], order=1); PY = map_coordinates(py, [GJ, GI], order=1)
    out[c] = np.clip(map_coordinates(a, [PY, PX], order=1), 0, 65535).astype(np.uint16)
    print(band, a.shape, out[c].min(), np.median(out[c]), out[c].max(), flush=True)
np.save("C:/voxelbit/source/kualoa/kualoa_s2_bgrn.npy", out)
print("ok")
