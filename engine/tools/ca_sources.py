"""CANADA'S SIDE OF A BORDER MAP (user 2026-11-19, the 80 km North Cascades: "I dont want to move the map.. lets just do
canda" -- the square reaches ~8 km past the 49th parallel, where none of the US sources reach: no 1 m 3DEP, the 10 m
3DEP tiles n50w12x are nodata north of the line, no NAIP). This writes Canada's own, in the forms geobake already reads,
masked to north of the border so the US data is never touched:

  <dir>/dem/CA_HRDEM_<e>_<n>.tif   1 m ground, NAD83 UTM 10, 5 km tiles: NRCan's HRDEM mosaic (1 m lidar DTM, Open
                                   Government Licence - Canada) where flown, MRDEM-30 (its 30 m national DEM) elsewhere
  <dir>/naip/zz_CA_S2_<yr>.tif     the photograph: a cloud-free Sentinel-2 L2A summer median (B04 B03 B02 B08 = R G B NIR,
                                   10 m, Copernicus open licence) from Microsoft Planetary Computer -- QUANTILE-MATCHED band
                                   by band to the NAIP just south of the border, so geobake classes and shades it by the
                                   one rule (its world luminance and ramp) as the US photos

    python tools/ca_sources.py --place diablo --km 80 [--dem-only | --photo-only]
"""
import json, math, os, sys, time, urllib.request
import numpy as np
import rasterio
from rasterio.transform import from_origin
from rasterio.warp import reproject, Resampling
from rasterio.windows import from_bounds
from pyproj import Transformer

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from places import P

KM = int(sys.argv[sys.argv.index('--km') + 1]) if '--km' in sys.argv else P['km']
W = KM * 1000
CE, CN, ZONE = P['ce'], P['cn'], P['zone']
E0, E1, N0, N1 = CE - W // 2 - 1000, CE + W // 2 + 1000, CN - W // 2, CN + W // 2 + 1000   # (a km past the edges: margins)
UTM = 'EPSG:%d' % (26900 + ZONE)   # NAD83 UTM -- the 1 m 3DEP's
UTMW = 'EPSG:%d' % (32600 + ZONE)  # WGS84 UTM -- Sentinel-2's
HRDEM = '/vsicurl/https://canelevation-dem.s3.ca-central-1.amazonaws.com/hrdem-mosaic-1m/%s-mosaic-1m-dtm.tif'
MRDEM = '/vsicurl/https://canelevation-dem.s3.ca-central-1.amazonaws.com/mrdem-30/mrdem-30-dtm.tif'
IDX = 'https://canelevation-dem.s3.ca-central-1.amazonaws.com/mosaic_tile_index.geojson'
STAC = 'https://planetarycomputer.microsoft.com/api/stac/v1/search'
TOKEN = 'https://planetarycomputer.microsoft.com/api/sas/v1/token/sentinel-2-l2a'
ND = -32767.0
os.environ.setdefault('GDAL_HTTP_MAX_RETRY', '8')
os.environ.setdefault('GDAL_HTTP_RETRY_DELAY', '5')
os.environ.setdefault('GDAL_DISABLE_READDIR_ON_OPEN', 'EMPTY_DIR')
os.environ.setdefault('CPL_VSIL_CURL_ALLOWED_EXTENSIONS', '.tif')


def log(s):
    print('[%s] %s' % (time.strftime('%H:%M:%S'), s), flush=True)


def border_n(e):
    """the 49th parallel's northing (NAD83 UTM) at easting e"""
    t = Transformer.from_crs(UTM, 'EPSG:4269', always_xy=True)
    ti = Transformer.from_crs('EPSG:4269', UTM, always_xy=True)
    lon, _ = t.transform(e, 5430000.0)
    return ti.transform(lon, 49.0)[1]


def border_fn():
    es = np.arange(E0 - 2000, E1 + 2001, 500.0)
    ns = np.array([border_n(e) for e in es])
    return lambda e: np.interp(e, es, ns)


def hrdem_tile():
    idx = json.load(urllib.request.urlopen(IDX, timeout=120))
    t = Transformer.from_crs(UTM, 'EPSG:3979', always_xy=True)
    x, y = t.transform(CE, N1 - 4000)
    for f in idx['features']:
        xs = [p[0] for p in f['geometry']['coordinates'][0]]
        ys = [p[1] for p in f['geometry']['coordinates'][0]]
        if min(xs) <= x <= max(xs) and min(ys) <= y <= max(ys):
            return f['properties']['id']
    return None


def dem():
    bfn = border_fn()
    nb = float(min(bfn(np.array([E0, E1]))))   # (the border's lowest northing in the box)
    if nb >= N1:
        log('dem: the box does not reach Canada'); return
    tid = hrdem_tile()
    log('dem: HRDEM mosaic tile %s, the border at N %.0f..%.0f' % (tid, nb, float(max(bfn(np.array([E0, E1]))))))
    out = P['dir'] + '/dem'
    hr = rasterio.open(HRDEM % tid) if tid else None
    mr = rasterio.open(MRDEM)
    T = 5000
    n_lo = int(math.floor((nb - 200) / T) * T)
    for n0 in range(n_lo, N1, T):
        for e0 in range(int(E0 // T * T), E1, T):
            dst = os.path.join(out, 'CA_HRDEM_%d_%d.tif' % (e0 // 1000, n0 // 1000))
            if os.path.exists(dst):
                continue
            tr = from_origin(e0, n0 + T, 1.0, 1.0)
            a = np.full((T, T), np.nan, np.float32)
            if hr is not None:
                reproject(rasterio.band(hr, 1), a, src_nodata=hr.nodata, dst_transform=tr, dst_crs=UTM, dst_nodata=np.nan,
                          resampling=Resampling.bilinear)
            hr_got = np.isfinite(a).mean()
            b = np.full((T, T), np.nan, np.float32)
            reproject(rasterio.band(mr, 1), b, src_nodata=mr.nodata, dst_transform=tr, dst_crs=UTM, dst_nodata=np.nan,
                      resampling=Resampling.bilinear)
            hole = ~np.isfinite(a)
            a[hole] = b[hole]
            # south of the 49th parallel: nodata (the US's own ground there)
            ee = e0 + np.arange(T) + 0.5
            nn = n0 + T - np.arange(T) - 0.5
            south = nn[:, None] < bfn(ee)[None, :]
            a[south] = ND
            a[~np.isfinite(a)] = ND
            if (a != ND).sum() == 0:
                continue
            with rasterio.open(dst + '.part', 'w', driver='GTiff', width=T, height=T, count=1, dtype='float32', crs=UTM,
                               transform=tr, nodata=ND, compress='deflate', predictor=3, tiled=True) as d:
                d.write(a, 1)
            os.replace(dst + '.part', dst)
            log('dem: %s -- %.0f%% Canada, HRDEM 1 m %.0f%% of it' % (os.path.basename(dst), 100 * (~south).mean(),
                                                                       100 * hr_got / max((~south).mean(), 1e-6)))


def stac_scenes():
    t = Transformer.from_crs(UTM, 'EPSG:4326', always_xy=True)
    lo0, la0 = t.transform(E0, border_n(CE) - 12000)
    lo1, la1 = t.transform(E1, N1)
    body = json.dumps({'collections': ['sentinel-2-l2a'], 'bbox': [lo0, la0, lo1, la1],
                       'datetime': '2024-07-01/2024-09-10', 'query': {'eo:cloud_cover': {'lt': 5}}, 'limit': 100}).encode()
    req = urllib.request.Request(STAC, data=body, headers={'Content-Type': 'application/json'})
    fs = json.load(urllib.request.urlopen(req, timeout=180))['features']
    fs = [f for f in fs if f['properties'].get('s2:mgrs_tile', '').startswith(str(ZONE))]
    return sorted(fs, key=lambda f: f['properties']['eo:cloud_cover'])


def photo():
    out = P['dir'] + '/naip/zz_CA_S2_2024.tif'
    if os.path.exists(out):
        log('photo: %s already made' % out); return
    bfn = border_fn()
    S = 10.0
    ns0 = int(border_n(CE) - 12000) // 10 * 10   # (12 km south of the line: NAIP to match it against)
    w, h = int((E1 - E0) / S), int((N1 - ns0) / S)
    tr = from_origin(E0, N1, S, S)
    tok = json.load(urllib.request.urlopen(TOKEN, timeout=60))['token']
    scenes = stac_scenes()
    log('photo: %d summer 2024 scenes under 5%% cloud' % len(scenes))
    # per tile, the clearest 6
    per, pick = {}, []
    for f in scenes:
        m = f['properties']['s2:mgrs_tile']
        if per.get(m, 0) < 6:
            per[m] = per.get(m, 0) + 1
            pick.append(f)
    log('photo: using %s' % ', '.join('%s %s' % (f['properties']['s2:mgrs_tile'], f['properties']['datetime'][:10]) for f in pick))
    bands = ('B04', 'B03', 'B02', 'B08')
    stack = {b: [] for b in bands}
    for f in pick:
        scl = np.zeros((h, w), np.uint8)
        with rasterio.open('/vsicurl/' + f['assets']['SCL']['href'] + '?' + tok) as r:
            reproject(rasterio.band(r, 1), scl, dst_transform=tr, dst_crs=UTMW, resampling=Resampling.nearest)
        ok = np.isin(scl, (4, 5, 6, 7, 11))
        for b in bands:
            a = np.zeros((h, w), np.float32)
            with rasterio.open('/vsicurl/' + f['assets'][b]['href'] + '?' + tok) as r:
                reproject(rasterio.band(r, 1), a, src_nodata=0, dst_transform=tr, dst_crs=UTMW, dst_nodata=0,
                          resampling=Resampling.bilinear)
            a[~ok | (a <= 0)] = np.nan
            stack[b].append(a)
        log('photo: scene %s read (%.0f%% clear in the box)' % (f['id'], 100 * ok.mean()))
    med = {b: np.nanmedian(np.stack(stack[b]), axis=0) for b in bands}
    del stack
    # NAIP on the same 10 m grid (average), only the files near the border
    naip = np.zeros((4, h, w), np.float32)
    have = np.zeros((h, w), bool)
    nd = P['dir'] + '/naip'
    t4 = Transformer.from_crs(UTMW, 'EPSG:4326', always_xy=True)
    lo0, la0 = t4.transform(E0, ns0)
    lo1, la1 = t4.transform(E1, N1)
    for fn in sorted(os.listdir(nd)):
        if not fn.endswith('.tif') or fn.startswith('zz_CA'):
            continue
        with rasterio.open(os.path.join(nd, fn)) as r:
            tb = rasterio.warp.transform_bounds(r.crs, 'EPSG:4326', *r.bounds)
            if tb[3] < la0 or tb[1] > la1 or tb[2] < lo0 or tb[0] > lo1:
                continue
            for k in range(4):
                a = np.zeros((h, w), np.float32)
                reproject(rasterio.band(r, k + 1), a, src_nodata=0, dst_transform=tr, dst_crs=UTMW, dst_nodata=0,
                          resampling=Resampling.average)
                got = a > 0
                naip[k][got] = a[got]
                if k == 0:
                    have |= got
    ee = E0 + (np.arange(w) + 0.5) * S
    nn = N1 - (np.arange(h) + 0.5) * S
    north = nn[:, None] >= bfn(ee)[None, :]
    # (EVERY band seen, not two -- 2026-11-20: a cell clear in B04/B08 but not B03 put a NaN in B03's percentiles, and
    #  the whole green band came out 0: the strip read as meadow, not forest)
    seen = np.ones((h, w), bool)
    for b in bands:
        seen &= np.isfinite(med[b])
    both = have & ~north & seen
    log('photo: %d cells to match NAIP on (south of the line)' % both.sum())
    if both.sum() < 20000:
        sys.exit('photo: too little NAIP beside the border to match against')
    outb = np.zeros((4, h, w), np.uint8)
    q = np.linspace(0.5, 99.5, 199)
    for k, b in enumerate(bands):
        sv = np.percentile(med[b][both], q)
        nv = np.percentile(naip[k][both], q)
        sv = np.maximum.accumulate(sv + np.arange(len(sv)) * 1e-6)
        if not (np.all(np.isfinite(sv)) and np.all(np.isfinite(nv))):
            sys.exit('photo: %s did not match (NaN percentiles)' % b)
        v = np.interp(np.nan_to_num(med[b], nan=0.0), sv, nv)
        v[~np.isfinite(med[b])] = 0
        outb[k] = np.clip(np.round(v), 1, 255).astype(np.uint8)
        log('photo: %s -> NAIP band %d: S2 p5/50/95 %.0f/%.0f/%.0f -> %.0f/%.0f/%.0f' % (
            b, k + 1, sv[9], sv[99], sv[189], nv[9], nv[99], nv[189]))
    outb[:, ~north] = 0   # (the US keeps its NAIP)
    outb[:, ~seen] = 0
    with rasterio.open(out + '.part', 'w', driver='GTiff', width=w, height=h, count=4, dtype='uint8', crs=UTMW, transform=tr,
                       nodata=0, compress='deflate', tiled=True) as d:
        d.write(outb)
    os.replace(out + '.part', out)
    log('photo: wrote %s (%d x %d at 10 m), Canada %.1f%% of it, %.1f%% of that cloud-free' % (
        out, w, h, 100 * north.mean(), 100 * (outb[0][north] > 0).mean()))


if __name__ == '__main__':
    if '--photo-only' not in sys.argv:
        dem()
    if '--dem-only' not in sys.argv:
        photo()
