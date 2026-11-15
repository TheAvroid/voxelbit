"""THE FLOOR'S SATELLITE TINT (user 2026-11-15: "could we improve the terrain colors? im not a fan of the green and brown
patches on the terrain" -> "do the satellite tint").

The ground's colour is a FAMILY (grass, soil, litter, rock...) leaning a little toward one of 8 palette colours -- nothing
continuous, so a hillside is a patchwork of a few flat colours. This adds the real colour of the place at the scale of tens
of metres: Sentinel-2 L2A's surface reflectance (B04 B03 B02 -- red, green, blue), the per-pixel MEDIAN of the clear
summer views (Jul 1 - Sep 10, 2023 and 2024; SCL 4/5 only: vegetation, bare -- no cloud, shadow, snow or water), 20 m.
Surface reflectance IS albedo (a Lambertian ground's), so the colour goes in as it is -- not display-stretched as the NAIP
photograph's palette is.

UNDER THE CANOPY the satellite sees the crowns, not the floor: RAP's tree cover says how open each cell is, and a cell's
colour is its own where open, the open ground's round it (a normalized convolution, ~80 m) where shut, the place's median
where the forest is wide.

    python tools/floor_tint.py --place rmnp --km 50        -> <bake>.vbtint (+ a preview PNG in the layers folder)

<bake>.vbtint: b'VBTINT01', int32 n, float32 cell (m), float32 x0, z0 (the grid's NW corner, WORLD m: x east, z south,
the map's middle 0), then n x n RGBA8, row 0 north -- RGB the colour (sRGB-encoded linear reflectance), A how open the
ground is (255: no crowns). place.h loads it; TraceGround.slang's floorTint reads it.
"""
import json
import os
import struct
import sys

import numpy as np
from scipy import ndimage

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import ground_layers as G

CELL = 20.0
log = G.log


def fetch_rgb():
    out = os.path.join(G.LAY, 's2rgb20.npy')
    if os.path.exists(out):
        return np.load(out)
    import rasterio
    from rasterio.vrt import WarpedVRT
    from rasterio.enums import Resampling
    os.makedirs(G.LAY, exist_ok=True)
    tf, n = G.dst_profile(CELL)
    bb = G.grid_lonlat()
    tok = json.loads(G.http('https://planetarycomputer.microsoft.com/api/sas/v1/token/sentinel-2-l2a'))['token']
    feats = []
    for yr in (2023, 2024):
        body = json.dumps({'collections': ['sentinel-2-l2a'], 'bbox': list(bb),
                           'datetime': '%d-07-01T00:00:00Z/%d-09-10T00:00:00Z' % (yr, yr),
                           'query': {'eo:cloud_cover': {'lt': 20}}, 'limit': 100}).encode()
        j = json.loads(G.http('https://planetarycomputer.microsoft.com/api/stac/v1/search', body, {'Content-Type': 'application/json'}))
        feats += j['features']
    by = {}
    for f in sorted(feats, key=lambda f: f['properties']['eo:cloud_cover']):
        t = f['properties'].get('s2:mgrs_tile', '?')
        by.setdefault(t, [])
        if len(by[t]) < 12:
            by[t].append(f)
    scenes = [f for t in sorted(by) for f in by[t]]
    log('s2 rgb: %d scenes over %d tiles, %dx%d at %.0f m' % (len(scenes), len(by), n, n, CELL))
    tmp = out + '.stack.npy'
    stack = np.lib.format.open_memmap(tmp, 'w+', np.uint16, (len(scenes), 3, n, n))
    for s, f in enumerate(scenes):
        a = f['assets']
        pb = f['properties'].get('s2:processing_baseline', '05.00')
        off = 1000 if float(pb) >= 4.0 else 0   # (baseline 04.00+: BOA_ADD_OFFSET -1000)
        try:
            bands = {}
            for k, rs in (('B04', Resampling.average), ('B03', Resampling.average), ('B02', Resampling.average),
                          ('SCL', Resampling.nearest)):
                href = a[k]['href'] + ('&' if '?' in a[k]['href'] else '?') + tok
                with rasterio.open('/vsicurl/' + href) as src:
                    with WarpedVRT(src, crs='EPSG:%d' % G.EPSG, transform=tf, width=n, height=n, resampling=rs,
                                   src_nodata=0, nodata=0) as v:
                        bands[k] = v.read(1)
            ok = np.isin(bands['SCL'], (4, 5)) & (bands['B04'] > off) & (bands['B03'] > off) & (bands['B02'] > off)
            for b, k in enumerate(('B04', 'B03', 'B02')):
                stack[s, b] = np.where(ok, np.clip(bands[k].astype(np.int32) - off, 1, 65535), 0).astype(np.uint16)
            log('  %d/%d %s %s cloud %.1f%%: %.0f%% clear' % (s + 1, len(scenes), f['properties'].get('s2:mgrs_tile', '?'),
                                                         f['properties']['datetime'][:10], f['properties']['eo:cloud_cover'],
                                                         100.0 * ok.mean()))
        except Exception as e:
            stack[s] = 0
            log('  %d/%d %s failed: %s' % (s + 1, len(scenes), f['id'], str(e)[:120]))
    stack.flush()
    rgb = np.full((3, n, n), np.nan, np.float32)
    for r0 in range(0, n, 128):
        r1 = min(n, r0 + 128)
        for b in range(3):
            a = stack[:, b, r0:r1].astype(np.float32)
            a[a == 0] = np.nan
            with np.errstate(all='ignore'):
                import warnings
                with warnings.catch_warnings():
                    warnings.simplefilter('ignore')
                    rgb[b, r0:r1] = np.nanmedian(a, axis=0) / 10000.0
    del stack
    os.remove(tmp)
    np.save(out, rgb)
    log('s2 rgb median: %.1f%% never clear, median reflectance r %.3f g %.3f b %.3f' % (
        100.0 * np.isnan(rgb[0]).mean(), *[float(np.nanmedian(rgb[b])) for b in range(3)]))
    return rgb


def sun_angles():
    """the summer scenes' median sun (zenith, azimuth -- degrees, azimuth clockwise from north), from their own metadata"""
    out = os.path.join(G.LAY, 's2rgb20.sun.json')
    if os.path.exists(out):
        return tuple(json.load(open(out)))
    bb = G.grid_lonlat()
    zs, az = [], []
    for yr in (2023, 2024):
        body = json.dumps({'collections': ['sentinel-2-l2a'], 'bbox': list(bb),
                           'datetime': '%d-07-01T00:00:00Z/%d-09-10T00:00:00Z' % (yr, yr),
                           'query': {'eo:cloud_cover': {'lt': 20}}, 'limit': 100}).encode()
        for f in json.loads(G.http('https://planetarycomputer.microsoft.com/api/stac/v1/search', body,
                                   {'Content-Type': 'application/json'}))['features']:
            p = f['properties']
            if 's2:mean_solar_zenith' in p:
                zs.append(float(p['s2:mean_solar_zenith']))
                az.append(float(p['s2:mean_solar_azimuth']))
    r = (float(np.median(zs)), float(np.median(az))) if zs else (35.0, 145.0)
    json.dump(r, open(out, 'w'))
    return r


def illumination(n):
    """THE SATELLITE'S OWN SHADING, per cell (cos of the sun's incidence over cos of its zenith): a sunny slope is brighter in
    the picture and a shaded one darker, and the game lights its slopes itself -- left in, every ridge would be shaded twice.
    The map's own 1 m heights (<bake>.vbdem, every 20th row, 20 m column means), slopes at 20 m"""
    sz, sa = sun_angles()
    W = G.W
    dem = np.memmap(G.BAKE + '.vbdem', np.float32, 'r', 104, (W, W))
    step = int(CELL)
    m = W // step
    z = np.empty((m, m), np.float32)
    for r in range(m):
        z[r] = dem[r * step + step // 2, :m * step].reshape(m, step).mean(axis=1)
    del dem
    pad = (n - m) // 2
    z = np.pad(z, ((pad, n - m - pad), (pad, n - m - pad)), mode='edge')
    z = ndimage.gaussian_filter(z, 0.7)
    dzdx = np.gradient(z, axis=1) / CELL          # east
    dzdn = -np.gradient(z, axis=0) / CELL         # north (row 0 is north)
    nl = np.sqrt(dzdx ** 2 + dzdn ** 2 + 1.0)
    szr, sar = np.radians(sz), np.radians(sa)
    s = np.array([np.sin(szr) * np.sin(sar), np.sin(szr) * np.cos(sar), np.cos(szr)])
    cosi = (-dzdx * s[0] - dzdn * s[1] + s[2]) / nl
    log('sun at the overpass: zenith %.1f, azimuth %.1f; incidence cos %.2f..%.2f (flat %.2f)' % (
        sz, sa, float(np.percentile(cosi, 1)), float(np.percentile(cosi, 99)), float(s[2])))
    return cosi.astype(np.float32), float(s[2])


def main():
    rgb = fetch_rgb()
    n = rgb.shape[1]
    have = ~np.isnan(rgb[0])
    # THE SUN TAKEN OUT (the C-correction, c 0.4: a shaded slope brightened, a sunny one dimmed, by the share of the light its
    # tilt took -- the c keeps the sky's light, which no tilt changes much)
    cosi, cosz = illumination(n)
    c = 0.4
    corr = np.clip((cosz + c) / (np.maximum(cosi, 0.0) + c), 0.6, 1.8)
    rgb = rgb * corr[None]
    # HOW OPEN: RAP's tree cover (30 m, the same padded box) on this grid
    rap = G.fetch_rap()
    tree = np.nan_to_num(rap[5], nan=0.0)
    tree = ndimage.zoom(tree, n / tree.shape[0], order=1)[:n, :n]
    if tree.shape != (n, n):
        tree = np.pad(tree, ((0, n - tree.shape[0]), (0, n - tree.shape[1])), mode='edge')
    openness = np.clip(1.0 - tree / 50.0, 0.0, 1.0) * have
    # a touch of smoothing: one 20 m cell's speckle, not the place's pattern
    col = np.where(have, rgb, 0.0)
    col = np.stack([ndimage.gaussian_filter(col[b] * have, 0.7) / np.maximum(ndimage.gaussian_filter(have.astype(np.float32), 0.7), 1e-4)
                    for b in range(3)])
    # UNDER THE CROWNS: the open ground's colour round it (weights openness^2 -- the clearest cells count most)
    wgt = openness ** 2
    ws = ndimage.gaussian_filter(wgt, 4.0)
    fill = np.stack([ndimage.gaussian_filter(col[b] * wgt, 4.0) for b in range(3)]) / np.maximum(ws, 1e-6)
    med = np.array([float(np.median(col[b][openness > 0.8])) if (openness > 0.8).any() else float(np.nanmedian(rgb[b]))
                    for b in range(3)], np.float32)
    far = np.clip(ws / 0.05, 0.0, 1.0)   # (deep in a wide forest no open ground near: the place's median)
    fill = fill * far + med[:, None, None] * (1.0 - far)
    out = col * openness + fill * (1.0 - openness)
    out = np.where(have, out, fill)
    out = np.clip(out, 0.0, 1.0)
    enc = np.where(out <= 0.0031308, 12.92 * out, 1.055 * np.power(out, 1.0 / 2.4) - 0.055)
    img = np.empty((n, n, 4), np.uint8)
    img[..., :3] = np.clip(np.round(enc.transpose(1, 2, 0) * 255.0), 0, 255).astype(np.uint8)
    # A: HOW MUCH THE COLOUR IS THIS GROUND'S -- its own where open, the open ground's beside it under crowns at a meadow's
    # edge, NONE deep in a wide forest (there the floor keeps its own colours: the place's average is no one's colour)
    conf = openness + (1.0 - openness) * np.clip(ws / 0.05, 0.0, 1.0) * np.clip(ndimage.gaussian_filter(openness, 2.0) * 3.0, 0.0, 1.0)
    img[..., 3] = np.clip(np.round(np.clip(conf, 0.0, 1.0) * 255.0), 0, 255).astype(np.uint8)
    x0 = -(G.W / 2.0 + G.PAD)
    z0 = -(G.W / 2.0 + G.PAD)
    path = G.BAKE + '.vbtint'
    with open(path + '.tmp', 'wb') as f:
        f.write(b'VBTINT01')
        f.write(struct.pack('<ifff', n, CELL, x0, z0))
        f.write(img.tobytes())
    os.replace(path + '.tmp', path)
    try:
        from PIL import Image
        Image.fromarray(img[..., :3]).resize((1024, 1024), Image.BILINEAR).save(os.path.join(G.LAY, 'floor_tint_preview.png'))
    except Exception as e:
        log('preview: %s' % e)
    try:
        from PIL import Image
        pv = img[..., :3].astype(np.float32) * (img[..., 3:4].astype(np.float32) / 255.0)
        Image.fromarray(pv.astype(np.uint8)).resize((1024, 1024), Image.BILINEAR).save(os.path.join(G.LAY, 'floor_tint_weighted.png'))
    except Exception as e:
        log('preview: %s' % e)
    log('wrote %s: %dx%d at %.0f m, corner world (%.0f, %.0f); open ground %.0f%%, tinted (A > 0.5) %.0f%%, median colour '
        '(linear) %.3f %.3f %.3f' % (path, n, n, CELL, x0, z0, 100.0 * (openness > 0.5).mean(),
                                    100.0 * (img[..., 3] > 127).mean(), *med))
    return 0


if __name__ == '__main__':
    sys.exit(main())
