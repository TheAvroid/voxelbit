# Kualoa (windward Oahu) -> the TROPICS block's cover, from the same data as every block:
# 3DEP 1 m DEM (rocky2vb's kualoa.vbdem) + imagery (Sentinel-2 L2A 2020-12-01, since NAIP
# never flew Hawaii) classified the naip2cov way (NDVI / NDWI / brightness), plus slope.
#
#   cover classes (CoverField): 1 forest, 2 meadow, 3 rock, 5 water
#   the TROPICS reading of Rock: colour 8/9 = beach sand, 0..2 = basalt (shore + cliff)
#   ramp (10): 0 wet basalt, 1 basalt, 2 weathered red rock, 3 red earth,
#              4/5 forest floor, 6/7 pasture ground, 8 dry sand, 9 wet sand
#
# The sea: every cell below 0.3 m (topobathy goes to -61) or imaged water below 1.5 m,
# 8-connected to the east edge, set to ONE level, 0.0 m.
import struct, sys
import numpy as np
from scipy import ndimage as ndi

D = "C:/voxelbit/engine/assets/dem/"
SRC = "C:/voxelbit/source/kualoa/"
W, H = 8000, 6000
SEA = 0.0
dry = "--dry" in sys.argv

hb = open(SRC + "kualoa_rocky.vbdem", "rb").read()
dem_hdr, h = hb[:104], np.frombuffer(hb[104:], np.float32).reshape(H, W).copy()
cb = open(SRC + "kualoa_rocky.vbcov", "rb").read()
cov_hdr = bytearray(cb[:210])
bgrn = np.load(SRC + "kualoa_s2_bgrn.npy").astype(np.float32) / 10000.0
B, G, R, N = bgrn
rgb = np.fromfile(SRC + "kualoa_s2_rgb.raw", np.uint8).reshape(H, W, 3)

ndvi = (N - R) / (N + R + 1e-4)
ndwi = (G - N) / (G + N + 1e-4)
vis = (R + G + B) / 3.0
hs = ndi.uniform_filter(h, 5)
gy, gx = np.gradient(hs)
slope = np.degrees(np.arctan(np.hypot(gx, gy)))
print("ndvi pct", np.percentile(ndvi, [5, 25, 50, 75, 95]).round(2), " vis pct", np.percentile(vis, [5, 25, 50, 75, 95]).round(3))

# --- WHERE THE 1 m LIDAR DEM HAS NO DATA: the sea (it stops at the waterline) and the
# Ko'olau interior in the SW (beyond NOAA's coastal flight), which rocky2vb filled from
# ReadyMap's 90 m. A gap component that images dark in NIR is sea; the rest is land and
# takes the 2025 3DEP 1/3 arc-second DEM, its offset to the 1 m edge feathered out.
valid = np.load(SRC + "kualoa_dem_valid.npy")
glab, gn = ndi.label(~valid, np.ones((3, 3), bool))
gnir = ndi.mean(N, glab, np.arange(1, gn + 1))
gsize = ndi.sum(np.ones_like(N), glab, np.arange(1, gn + 1))
gsea = np.zeros(gn + 1, bool); gsea[1:] = (gnir < 0.06) | (gsize < 2000)
gapsea = gsea[glab] & ~valid
gapland = (~valid) & ~gapsea
print("gap: sea %.1f%%, land %.1f%%" % (100 * gapsea.mean(), 100 * gapland.mean()))
if gapland.any():
    import rasterio
    from pyproj import Transformer
    from scipy.ndimage import map_coordinates
    with rasterio.open("C:/voxelbit/source/kualoa/dem/USGS_13_n22w158_20250611.tif") as s13:
        a13 = s13.read(1).astype(np.float32); t13 = s13.transform
        tm = Transformer.from_crs("+proj=tmerc +lat_0=21.53 +lon_0=-157.855 +k=1 +x_0=0 +y_0=0 +ellps=WGS84", s13.crs, always_xy=True)
    li = np.arange(0, W + 25, 25.0); lj = np.arange(0, H + 25, 25.0)
    LI, LJ = np.meshgrid(li, lj)
    lx, ly = tm.transform(LI + 0.5 - W / 2, H / 2 - LJ - 0.5)
    pc = (lx - t13.c) / t13.a - 0.5; pr = (ly - t13.f) / t13.e - 0.5
    GJ, GI = np.meshgrid(np.arange(H) / 25.0, np.arange(W) / 25.0, indexing="ij")
    PC = map_coordinates(pc, [GJ, GI], order=1); PR = map_coordinates(pr, [GJ, GI], order=1)
    h13 = map_coordinates(a13, [PR, PC], order=3).astype(np.float32)
    del GJ, GI, PC, PR
    diff = np.where(valid, h - h13, 0).astype(np.float32)
    dist, (ri, ci) = ndi.distance_transform_edt(~valid, return_indices=True)
    off = ndi.uniform_filter(diff[ri, ci], 41)     # the nearest edge's offset, smoothed along it
    fade = np.clip(1.0 - dist / 300.0, 0, 1)
    print("1/3 vs 1 m at the edge: median %.2f m, p5 %.2f p95 %.2f" % tuple(np.percentile(diff[valid & (ndi.binary_dilation(~valid, iterations=3))], [50, 5, 95])))
    h = np.where(gapland, h13 + off * fade, h).astype(np.float32)
    del dist, ri, ci, off, fade, diff, h13

# --- THE SEA
s2water = (ndwi > 0.0) & (N < 0.08)
cand = gapsea | (valid & (h < 0.3)) | (s2water & (h < 1.5))
lab, n = ndi.label(cand, np.ones((3, 3), bool))
edge = np.unique(np.concatenate([lab[:, -1], lab[gapsea]])); edge = edge[edge > 0]
sea = np.isin(lab, edge)
# fill specks of land inside the sea (reef heads, buoys): any land blob < 400 m2 fully in the sea
landlab, nl = ndi.label(~sea)
sizes = ndi.sum(np.ones_like(h), landlab, np.arange(1, nl + 1))
small = np.zeros(nl + 1, bool); small[1:] = sizes < 400
sea |= small[landlab]
print("sea %.1f%%" % (100 * sea.mean()))

dsea = ndi.distance_transform_edt(~sea)          # metres to the sea, on land
# THE RIM: rocky2vb resampled the 1 m DEM's last valid posting against its no-data
# sea, so the coast carries a one-cell wall of 10-35 m spikes (Mokoli'i wore a
# palisade of them). Every land cell within 4 m of the sea is held to no higher
# than the nearest cell 5-8 m in.
inner = (~sea) & (dsea >= 5) & (dsea <= 8)
_, (ri, ci) = ndi.distance_transform_edt(~inner, return_indices=True)
rim = (~sea) & (dsea < 5)
before = h[rim].copy()
h[rim] = np.minimum(h[rim], h[ri[rim], ci[rim]] + 0.3)
print("rim: %d cells, %d lowered (max drop %.1f m)" % (rim.sum(), (before - h[rim] > 0.01).sum(), (before - h[rim]).max()))
del ri, ci
cls = np.full((H, W), 1, np.uint8)
idx = np.zeros((H, W), np.uint8)

# --- LAND: forest / pasture by NDVI and brightness (forest is dark), the naip2cov rule
veg = ndvi > 0.35
dark = vis < np.percentile(vis[veg & ~sea], 45)
cls[:] = np.where(veg & dark, 1, 2)
bare = ~veg
cls[bare] = 2                                    # roads, roofs, dry grass: pasture-ish ground
idx[cls == 1] = 4 + (ndvi[cls == 1] < 0.6)       # forest floor, darker under the densest
idx[cls == 2] = 6 + (ndvi[cls == 2] < 0.55)      # green / yellow-green pasture ground
# red earth: bare and red (Kualoa's ranch tracks, slips on the valley walls)
red = bare & (R > G * 1.15) & (R > B * 1.3)
idx[red] = 3

# --- THE LIDAR KNOWS WHERE THE FOREST IS (2026-10-01, user at 13853 1195: "the land is
# bare. no trees at all. it looks completely wrong"). Two failures, one cure:
#  * Sentinel-2's dark/bright split called SUNLIT forest "meadow": next to the gap the
#    lidar finds 220 crowns a hectare on "meadow" against 214 on "forest" -- the camo
#    blotches over the Ko'olau were classification, not pasture.
#  * The coastal lidar never flew the Ko'olau interior (the DEM gap, 3.9 km2): 23
#    crowns there, and the engine invents none (the scan's extent covers the world).
# So the cover is reclassified by the crowns themselves, and the gap gets crowns
# grown from the measured forest: its density, and its heights and crown radii from
# the same elevation band.
import struct as _st
_d = open(SRC + "lpc/kualoa.vbtrees", "rb").read()
_n = _st.unpack_from("<i", _d, 8)[0]
T = np.frombuffer(_d, np.float32, offset=12, count=_n * 4).reshape(_n, 4)
ti = np.clip(T[:, 0].astype(int), 0, W - 1)
tj = np.clip(T[:, 1].astype(int), 0, H - 1)
# crowns >= 4 m per 10 m cell, smoothed over 30 m: trees a hectare
cnt = np.zeros((H // 10, W // 10), np.float32)
tall = T[:, 2] >= 4.0
np.add.at(cnt, (np.minimum(tj[tall] // 10, H // 10 - 1), np.minimum(ti[tall] // 10, W // 10 - 1)), 1.0)
dens = ndi.uniform_filter(cnt, 3) * 100.0
dens1 = np.repeat(np.repeat(dens, 10, 0), 10, 1)[:H, :W]
wooded = valid & (dens1 >= 90.0)
moved = (cls == 2) & wooded
cls[moved] = 1
idx[moved] = 4 + (ndvi[moved] < 0.6)
print("lidar reclass: %.2f km2 of 'meadow' is measured forest" % (moved.sum() / 1e6))
# the gap: the photograph's vegetation there is forest, its bare and steep stays as it was
gapveg = gapland & (ndvi > 0.45)
cls[gapveg] = 1
idx[gapveg] = 4 + (ndvi[gapveg] < 0.6)
# THE MEASURED FOREST, per 100 m elevation band: density over wooded land, heights, h -> r
band = lambda z: np.clip((z // 100.0).astype(int), 0, 6)
tb = band(h[tj, ti])
wb = band(h)
r_of_h = {}
for h2 in range(0, 60, 2):
    m = (T[:, 2] >= h2) & (T[:, 2] < h2 + 2)
    if m.sum() > 50:
        r_of_h[h2] = float(np.median(T[m, 3]))
rng = np.random.default_rng(0x6A9F11)
gx, gz, gh, gr = [], [], [], []
for b in range(7):
    land = wooded & (wb == b)
    inb = tall & wooded[tj, ti] & (tb == b)
    if land.sum() < 20000 or inb.sum() < 200:   # thin band: borrow the nearest band below
        bb = b
        while bb > 0 and ((wooded & (wb == bb)).sum() < 20000 or (tall & wooded[tj, ti] & (tb == bb)).sum() < 200):
            bb -= 1
        land = wooded & (wb == bb)
        inb = tall & wooded[tj, ti] & (tb == bb)
    per_m2 = inb.sum() / max(1.0, land.sum())
    hs = T[inb, 2]
    tgt = gapveg & (wb == b)
    if not tgt.any():
        continue
    # a jittered grid at the band's own spacing: one crown per cell, never two together
    sp = 1.0 / np.sqrt(per_m2)
    ys, xs = np.nonzero(tgt[::2, ::2])
    keep = rng.random(len(xs)) < per_m2 * 4.0
    xs, ys = xs[keep] * 2.0 + rng.random(keep.sum()) * 2.0, ys[keep] * 2.0 + rng.random(keep.sum()) * 2.0
    hh = rng.choice(hs, size=len(xs))
    rr = np.array([r_of_h.get(int(v // 2) * 2, 0.3 * v + 1.0) for v in hh], np.float32) * rng.uniform(0.85, 1.15, len(xs))
    gx.append(xs); gz.append(ys); gh.append(hh); gr.append(rr)
    print("band %d00 m: %.0f crowns/ha measured (sp %.1f m), %d grown, h median %.1f" % (b, per_m2 * 1e4, sp, len(xs), np.median(hh)))
gap_trees = np.stack([np.concatenate(gx), np.concatenate(gz), np.concatenate(gh), np.concatenate(gr)], 1).astype(np.float32) if gx else np.zeros((0, 4), np.float32)
print("gap: %d crowns grown over %.2f km2" % (len(gap_trees), gapveg.sum() / 1e6))

# --- CLIFFS: steep is rock unless it is plainly green-carpeted
cliff = (slope > 52) & ~((ndvi > 0.62) & (slope < 62))
cls[cliff] = 3
idx[cliff] = np.where(red[cliff] | (ndvi[cliff] < 0.3), 2, 1)

# --- THE BEACH: bright and bare near the sea, and low
sand = (~sea) & (dsea < 110) & (h < 6.0) & (ndvi < 0.32) & (vis > 0.075)
sand |= (~sea) & (dsea < 18) & (h < 2.2) & (ndvi < 0.45) & (vis > 0.05)
# --- SHORE BASALT: dark and bare at the water's edge
basalt = (~sea) & (dsea < 30) & (h < 4.0) & (ndvi < 0.35) & (vis < 0.06) & ~sand
cls[sand] = 3; idx[sand] = np.where(dsea[sand] < 6, 9, 8)
cls[basalt] = 3; idx[basalt] = np.where(dsea[basalt] < 8, 0, 1)
print("sand %.2f%%  basalt %.2f%%  cliff %.2f%%" % (100 * sand.mean(), 100 * basalt.mean(), 100 * (cliff & ~sand & ~basalt).mean()))

# --- the sea itself
cls[sea] = 5; idx[sea] = 0
h[sea] = SEA
# land never at or under the sea's line beside it (a step of sand up out of the water)
low = (~sea) & (h < SEA + 0.15) & (dsea < 4)
h[low] = SEA + 0.15

# --- THE RAMP, hand-set against the reference photographs (Kualoa's gold sand, the dark
# vesicular basalt of a windward tide pool, Oahu's red laterite, wet leaf litter, kikuyu
# pasture) -- Sentinel-2's TCI is too dark and too coarse to give ground colours.
ramp = [(46, 44, 42), (74, 70, 66), (110, 74, 54), (138, 90, 58), (59, 86, 41), (79, 109, 51), (98, 137, 60), (127, 154, 72), (201, 165, 113), (160, 128, 85)]   # greens lightened, dirt browner (2026-10-02)
for i, c in enumerate(ramp): print("ramp %d #%02x%02x%02x" % (i, *c))

if not dry:
    for i, c in enumerate(ramp):
        struct.pack_into("3B", cov_hdr, 8 + 8 + 48 + 4 + 3 * i, *c)
    shore = np.clip(np.where(sea, ndi.distance_transform_edt(sea), 0), 0, 255).astype(np.uint8)
    np.save(SRC + "kualoa_preclass_h.npy", np.frombuffer(hb[104:], np.float32).reshape(H, W))
    open(D + "kualoa.vbdem", "wb").write(dem_hdr + h.astype(np.float32).tobytes())
    open(D + "kualoa.vbcov", "wb").write(bytes(cov_hdr) + ((cls << 4) | idx).astype(np.uint8).tobytes() + shore.tobytes())
    rgb.tofile(D + "kualoa_rgb.raw")
    with open(SRC + "lpc/kualoa_gap.vbtrees", "wb") as f:   # x east, z south of the block's NW corner
        f.write(b"VBTREE1\0" + _st.pack("<i", len(gap_trees)) + gap_trees.tobytes())
    print("written")

# preview: classes, 1/8 scale
pal = {1: (30, 70, 30), 2: (120, 170, 70), 3: (150, 150, 150), 5: (40, 90, 160)}
pv = np.zeros((H // 8, W // 8, 3), np.uint8)
c8, i8 = cls[::8, ::8], idx[::8, ::8]
for k, col in pal.items(): pv[c8 == k] = col
pv[(c8 == 3) & (i8 >= 8)] = (230, 200, 120)
pv[(c8 == 3) & (i8 <= 1)] = (40, 40, 40)
pv[(c8 == 3) & (i8 == 2)] = (150, 90, 60)
pv[(c8 == 2) & (i8 == 3)] = (190, 80, 40)
from PIL import Image
Image.fromarray(np.concatenate([rgb[::8, ::8], pv], 1)).save(
    "C:/Users/mrwbh/AppData/Local/Temp/claude/c--Users-mrwbh-pbrt-v4/204b885e-9046-44fc-8d80-0ead44e9acff/scratchpad/kualoa_cls.png")
