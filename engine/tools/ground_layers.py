"""THE GROUND'S COVER FROM FIVE MORE DATASETS (user 2026-11-14: "are there any more datasets we could use to improve our world
and terrain generation. the bare patches of grass and dirt dont look great" -> "could we just do all 5?").

The cover (naip2cov / geobake) decides each metre's class -- forest floor, meadow, bare, dry meadow -- from ONE summer
NAIP photograph's NDVI. That photo sees the canopy, not the floor under it, and a late-summer tan meadow or a shaded one
reads "not green": both became dirt (class 6 bare, class 7 a half-dirt dry meadow, class 1's dirt specks). And the bare
ground's colour ramp is the photograph's own "bare" pixels -- in the Cascades mostly shadow and rock: blue-greys.

Five layers re-decide it, each a vote:

  1 LIDAR UNDERSTORY   the lidar windows' moss.npz (lpc2trees): herb/shrub returns 0.15-1 m over all near-ground ones, and
                       the canopy share, 2 m cells -- the floor UNDER the crowns, which no photograph sees
  2 LANDFIRE FBFM40    the 40 Scott & Burgan fuel models, 30 m: grass (GR), grass-shrub (GS), shrub (SH), timber
                       understory (TU), timber LITTER (TL), barren (NB9) -- what the floor is made of
  3 RAP COVER          the Rangeland Analysis Platform's v3 fractional cover, 30 m, 2023: annual + perennial forbs and
                       grasses, shrub, tree, LITTER and BARE GROUND percent -- how much is really bare
  4 SENTINEL-2 PEAK    the growing season's greenest NDVI (Jun 15 - Sep 20, two summers, cloud-free pixels), 10 m: a
                       meadow that is tan in the NAIP's August was green in July
  5 SSURGO + OSD       the soil survey's map units (SDA) -> their components' series -> each series' first mineral horizon's
                       dry Munsell colour (SoilWeb's Official Series Descriptions): the real dirt's colour

RULES (only the floor classes are touched: 1 forest floor, 2 meadow, 6 bare, 7 dry meadow; water, rock, snow, roads,
beaches, desert keep theirs):
  bare  = RAP bare% x not-green-at-peak x no understory (NB9 barren lifts it)  -- bare only where every source agrees
  green = the most of: peak NDVI, lidar understory, RAP herb + shrub
  6 / 7 -> 6 bare (bare > 0.55) | 2 meadow (green > 0.55) | 1 forest floor (under canopy / timber litter) | 7 dry meadow
  2     -> 7 only where bare > 0.7
  1     -> 1 with the LUSH bit (low-nibble bit 3, unused: rampCount 8 keeps the photo index in bits 0-2) -- ClipGround
           draws no dirt specks on it -- unless bare > 0.6
THE COLOUR: the 8-entry ramp rebuilt -- 4 entries for the vegetation and rock (k-means of the photo's colours they used),
4 for the SOIL (k-means of the SSURGO colours of the bare and dry-meadow metres, display-stretched x2^(1/2.2) in sRGB as
the photo's are: TraceGround takes a ramp colour at 0.5 in linear); every metre re-indexed to its nearest. Then vbtiles.exe re-packs the .vbtile.

    python tools/ground_layers.py --place diablo --km 10 [--fetch-only] [--no-write]
    python tools/ground_layers.py --place rmnp --km 50 --swap      (after: the .layers side files into place, game closed)

Kept once: <bake>.vbcov.before-layers, <bake>.vbtile.before-layers (a re-run starts from the before-layers cover).
Layers cached in <dir>/layers/<km>/.
"""
import json
import math
import os
import shutil
import struct
import subprocess
import sys
import time
import urllib.parse
import urllib.request

import numpy as np
from scipy import ndimage

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from places import P, NAME

TOOLS = os.path.dirname(os.path.abspath(__file__))
KM = int(sys.argv[sys.argv.index('--km') + 1]) if '--km' in sys.argv else P['km']
W = KM * 1000
E0, N1 = float(P['ce']) - W / 2, float(P['cn']) + W / 2   # the grid's UTM NW corner (row 0 = north)
EPSG = 26900 + P['zone']
BAKE = os.path.join(P['dir'], 'bake', '%s%d' % (P['prefix'], KM))
LAY = os.path.join(P['dir'], 'layers', str(KM))
PAD = 300.0   # metres fetched past the edge (the warp reads a little outside)


def log(s):
    print('[%s] %s' % (time.strftime('%H:%M:%S'), s), flush=True)


def http(url, data=None, hdr=None, t=180, tries=4):
    for k in range(tries):
        try:
            return urllib.request.urlopen(urllib.request.Request(url, data=data, headers=hdr or {}), timeout=t).read()
        except Exception as e:
            if k == tries - 1:
                raise
            log('  retry %d: %s' % (k + 1, str(e)[:120]))
            time.sleep(3 * (k + 1))


def smooth(t, a, b):
    x = np.clip((t - a) / (b - a), 0.0, 1.0)
    return x * x * (3.0 - 2.0 * x)


def grid_lonlat():
    from pyproj import Transformer
    tr = Transformer.from_crs(EPSG, 4326, always_xy=True)
    xs = [E0 - PAD, E0 + W + PAD]
    ys = [N1 - W - PAD, N1 + PAD]
    lo, la = tr.transform([xs[0], xs[1], xs[0], xs[1]], [ys[0], ys[0], ys[1], ys[1]])
    return min(lo), min(la), max(lo), max(la)


def dst_profile(cell):
    from rasterio.transform import from_origin
    n = int(round((W + 2 * PAD) / cell))
    return from_origin(E0 - PAD, N1 + PAD, cell, cell), n


# -- 2 LANDFIRE FBFM40 -----------------------------------------------------------------------------------------------
def fetch_fbfm():
    out = os.path.join(LAY, 'fbfm40.npy')
    if os.path.exists(out):
        return np.load(out)
    cell = 30.0
    tf, n = dst_profile(cell)
    import rasterio
    for y in (2024, 2023):
        svc = 'https://lfps.usgs.gov/arcgis/rest/services/Landfire_LF%d/LF%d_FBFM40_CONUS/ImageServer/exportImage' % (y, y)
        q = {'bbox': '%.1f,%.1f,%.1f,%.1f' % (E0 - PAD, N1 - W - PAD, E0 + W + PAD, N1 + PAD), 'bboxSR': EPSG, 'imageSR': EPSG,
             'size': '%d,%d' % (n, n), 'format': 'tiff', 'pixelType': 'S16', 'noData': -9999,
             'interpolation': 'RSP_NearestNeighbor', 'f': 'image'}
        try:
            b = http(svc + '?' + urllib.parse.urlencode(q))
            tmp = out + '.tif'
            open(tmp, 'wb').write(b)
            with rasterio.open(tmp) as d:
                a = d.read(1).astype(np.int16)
            os.remove(tmp)
            if a.shape != (n, n):
                raise RuntimeError('got %s' % (a.shape,))
            np.save(out, a)
            vals, cnt = np.unique(a, return_counts=True)
            top = sorted(zip(cnt, vals), reverse=True)[:8]
            log('fbfm40 LF%d: %dx%d at 30 m -- %s' % (y, n, n, ', '.join('%d %.0f%%' % (v, 100.0 * c / a.size) for c, v in top)))
            return a
        except Exception as e:
            log('fbfm40 LF%d failed: %s' % (y, str(e)[:150]))
    return None


# -- 3 RAP fractional cover ------------------------------------------------------------------------------------------
def fetch_rap():
    out = os.path.join(LAY, 'rap.npy')
    if os.path.exists(out):
        return np.load(out)
    import rasterio
    from rasterio.vrt import WarpedVRT
    from rasterio.enums import Resampling
    cell = 30.0
    tf, n = dst_profile(cell)
    url = '/vsicurl/http://rangeland.ntsg.umt.edu/data/rap/rap-vegetation-cover/v3/vegetation-cover-v3-2023.tif'
    with rasterio.open(url) as src:
        with WarpedVRT(src, crs='EPSG:%d' % EPSG, transform=tf, width=n, height=n, resampling=Resampling.bilinear) as v:
            a = v.read().astype(np.float32)   # 6 bands: AFG BGR LTR PFG SHR TRE (percent; 255/65535 no data)
    a[(a > 100)] = np.nan
    np.save(out, a)
    m = np.nanmean(a.reshape(6, -1), axis=1)
    log('rap 2023: %dx%d at 30 m -- mean annual herb %.0f%%, bare %.0f%%, litter %.0f%%, perennial herb %.0f%%, shrub %.0f%%, '
        'tree %.0f%%' % (n, n, *m))
    return a


# -- 4 SENTINEL-2 growing-season peak NDVI ---------------------------------------------------------------------------
def fetch_s2():
    out = os.path.join(LAY, 's2peak.npy')
    if os.path.exists(out):
        return np.load(out)
    import rasterio
    from rasterio.vrt import WarpedVRT
    from rasterio.enums import Resampling
    cell = 10.0
    tf, n = dst_profile(cell)
    bb = grid_lonlat()
    tok = json.loads(http('https://planetarycomputer.microsoft.com/api/sas/v1/token/sentinel-2-l2a'))['token']
    feats = []
    for yr in (2023, 2024):
        body = json.dumps({'collections': ['sentinel-2-l2a'], 'bbox': list(bb),
                           'datetime': '%d-06-15T00:00:00Z/%d-09-20T00:00:00Z' % (yr, yr),
                           'query': {'eo:cloud_cover': {'lt': 20}}, 'limit': 100}).encode()
        j = json.loads(http('https://planetarycomputer.microsoft.com/api/stac/v1/search', body, {'Content-Type': 'application/json'}))
        feats += j['features']
    # the clearest per (tile, date); at most 14 per MGRS tile
    by = {}
    for f in sorted(feats, key=lambda f: f['properties']['eo:cloud_cover']):
        t = f['properties'].get('s2:mgrs_tile', '?')
        by.setdefault(t, [])
        if len(by[t]) < 14:
            by[t].append(f)
    peak = np.full((n, n), -1.0, np.float32)
    seen = np.zeros((n, n), np.uint8)
    used = 0
    for t, fs in sorted(by.items()):
        for f in fs:
            a = f['assets']
            try:
                bands = {}
                for k, rs in (('B04', Resampling.bilinear), ('B08', Resampling.bilinear), ('SCL', Resampling.nearest)):
                    href = a[k]['href'] + ('&' if '?' in a[k]['href'] else '?') + tok
                    with rasterio.open('/vsicurl/' + href) as src:
                        with WarpedVRT(src, crs='EPSG:%d' % EPSG, transform=tf, width=n, height=n, resampling=rs,
                                       src_nodata=0, nodata=0) as v:
                            bands[k] = v.read(1)
                r, nir, scl = bands['B04'].astype(np.float32), bands['B08'].astype(np.float32), bands['SCL']
                ok = np.isin(scl, (4, 5, 7)) & (r > 0) & (nir > 0)   # vegetation, not vegetated, unclassified -- no cloud/shadow/snow/water
                nd = np.where(ok, (nir - r) / np.maximum(nir + r, 1.0), -1.0)
                np.maximum(peak, nd, out=peak)
                seen += ok.astype(np.uint8)
                used += 1
                log('  s2 %s %s cloud %.1f%%: %.0f%% of the grid clear' % (t, f['properties']['datetime'][:10],
                                                                         f['properties']['eo:cloud_cover'], 100.0 * ok.mean()))
            except Exception as e:
                log('  s2 %s %s failed: %s' % (t, f['id'], str(e)[:120]))
    peak[seen == 0] = np.nan
    np.save(out, peak)
    log('s2 peak NDVI: %d scenes, %dx%d at 10 m, %.1f%% never clear, median %.2f' % (
        used, n, n, 100.0 * (seen == 0).mean(), float(np.nanmedian(peak))))
    return peak


# -- 5 SSURGO map units -> series -> dry Munsell colour --------------------------------------------------------------
def sda(q):
    b = http('https://sdmdataaccess.sc.egov.usda.gov/Tabular/post.rest',
             json.dumps({'query': q, 'format': 'JSON+COLUMNNAME'}).encode(), {'Content-Type': 'application/json'}, t=300)
    t = json.loads(b).get('Table', [])
    return t[1:] if t else []


MUNSELL_HUE = {'5R': 22.0, '7.5R': 28.0, '10R': 35.0, '2.5YR': 43.0, '5YR': 52.0, '7.5YR': 61.0, '10YR': 72.0,
               '2.5Y': 82.0, '5Y': 90.0, '7.5Y': 98.0, '10Y': 105.0}


def munsell_srgb(hue, value, chroma):
    """An approximation good to a few dE for soil colours: Munsell value -> luminance (ASTM D1535), chroma ~5 C* a step,
    hue -> CIELAB hue angle (renotation, the soil page's hues); LCh -> sRGB."""
    v = float(value)
    Y = (1.1914 * v - 0.22533 * v ** 2 + 0.23352 * v ** 3 - 0.020484 * v ** 4 + 0.00081939 * v ** 5) / 100.0
    L = 116.0 * Y ** (1.0 / 3.0) - 16.0 if Y > 0.008856 else 903.3 * Y
    if hue is None or str(hue).upper().startswith('N'):
        C, h = 0.0, 0.0
    else:
        C, h = 5.0 * float(chroma or 0), math.radians(MUNSELL_HUE.get(str(hue).upper().replace(' ', ''), 72.0))
    a, b = C * math.cos(h), C * math.sin(h)
    fy = (L + 16.0) / 116.0
    fx, fz = fy + a / 500.0, fy - b / 200.0
    inv = lambda t: t ** 3 if t ** 3 > 0.008856 else (t - 16.0 / 116.0) / 7.787
    X, Yv, Z = 0.95047 * inv(fx), inv(fy), 1.08883 * inv(fz)
    rl = 3.2406 * X - 1.5372 * Yv - 0.4986 * Z
    gl = -0.9689 * X + 1.8758 * Yv + 0.0415 * Z
    bl = 0.0557 * X - 0.2040 * Yv + 1.0570 * Z
    enc = lambda c: 255.0 * (12.92 * c if c <= 0.0031308 else 1.055 * max(c, 0.0) ** (1 / 2.4) - 0.055)
    return tuple(float(np.clip(enc(c), 0, 255)) for c in (rl, gl, bl))


MUNSELL_RE = None


def osd_colour(name):
    """The series' first mineral horizon's colour from the Official Series Description itself -- NRCS's own parsed copy on
    GitHub (ncss-tech/SoilKnowledgeBase), for when SoilWeb does not answer (2026-11-15: every request timed out). The
    TYPICAL PEDON's horizon lines read 'A--0 to 3 inches; dark grayish brown (10YR 4/2) ..., very dark ... (10YR 3/2) moist':
    the first colour not followed by 'moist' is the dry one."""
    import re
    global MUNSELL_RE
    if MUNSELL_RE is None:
        MUNSELL_RE = re.compile(r'\(((?:\d+(?:\.\d+)?\s*(?:YR|Y|R|GY|G|BG|B))|N)\s*(\d+(?:\.\d+)?)\s*/\s*(\d*(?:\.\d+)?)\s*\)([^;,(]*)')
    up = name.upper().replace(' ', '_')
    j = json.loads(http('https://raw.githubusercontent.com/ncss-tech/SoilKnowledgeBase/main/inst/extdata/OSD/%s/%s.json'
                        % (up[0], urllib.parse.quote(up)), t=30, tries=2))
    tp = (j.get('TYPICAL PEDON') or {}).get('content') or ''
    for line in tp.split('\n'):
        hz = line.split('--')[0].strip()
        if '--' not in line or not hz or hz[0] == 'O':
            continue   # (not a horizon line, or the O's leaf mould)
        dry = wet = None
        for m in MUNSELL_RE.finditer(line):
            hue, val, chroma, tail = m.group(1).replace(' ', ''), float(m.group(2)), m.group(3), m.group(4)
            if 'moist' in tail.lower():
                wet = wet or (hue, val, chroma or 0)
            else:
                dry = dry or (hue, val, chroma or 0)
        if dry:
            return dry
        if wet:
            return (wet[0], wet[1] + 1.5, wet[2])   # (dry a value lighter, as a rule of thumb)
    return None


def series_colour(name, cache):
    key = name.lower()
    if key in cache:
        return cache[key]
    col = None
    try:
        pick = osd_colour(name)
        if pick:
            col = munsell_srgb(*pick) + (pick,)
            cache[key] = col
            return col
    except Exception as e:
        log('  osd %s: %s' % (name, str(e)[:80]))
    try:
        j = json.loads(http('https://casoilresource.lawr.ucdavis.edu/api/soil-series.php?q=site_hz&s=%s' % urllib.parse.quote(key), t=8, tries=1))
        hz = j.get('hz') or []
        # THE FIRST MINERAL HORIZON (not the O's leaf mould): bare ground is soil the duff is off -- trail, scar, slip
        pick = None
        for h in hz:
            nm = str(h.get('hzname') or '')
            if nm.startswith('O') or nm.startswith('Oi') or nm.startswith('Oe') or nm.startswith('Oa'):
                continue
            if h.get('matrix_dry_color_value') is not None:
                pick = (h['matrix_dry_color_hue'], h['matrix_dry_color_value'], h['matrix_dry_color_chroma'])
                break
            if h.get('matrix_wet_color_value') is not None:   # (dry a value lighter, as a rule of thumb)
                pick = (h['matrix_wet_color_hue'], float(h['matrix_wet_color_value']) + 1.5, h['matrix_wet_color_chroma'])
                break
        if pick:
            col = munsell_srgb(*pick) + (pick,)
    except Exception as e:
        log('  soilweb %s: %s' % (name, str(e)[:80]))
    cache[key] = col
    return col


def fetch_soil():
    out = os.path.join(LAY, 'soil.npz')
    # --no-soil: NO SSURGO (Yosemite 50 km, 2026-11-17: USDA's SDA answered HTTP 502 to everything for hours -- user
    # "finish the ground layeres"): an empty soil index, so the bare ground's 4 ramp colours come from the photo's own
    # (the fallback below when no metre has a soil colour); the other four layers decide the classes as ever. Nothing
    # cached, so a later run without the flag fetches the soil
    if '--no-soil' in sys.argv and not os.path.exists(out):
        _, n = dst_profile(10.0)
        log('ssurgo: skipped (--no-soil) -- the bare ground keeps the photo\'s colours')
        return np.zeros((n, n), np.uint16), np.zeros((1, 3), np.float32)
    if os.path.exists(out):
        z = np.load(out, allow_pickle=True)
        return z['idx'], z['cols']
    from pyproj import Transformer
    import shapely.wkt
    from shapely.ops import transform as stransform
    from rasterio.features import rasterize
    cell = 10.0
    tf, n = dst_profile(cell)
    w, s, e, nn = grid_lonlat()
    poly = 'POLYGON((%f %f,%f %f,%f %f,%f %f,%f %f))' % (w, s, e, s, e, nn, w, nn, w, s)
    rows = sda("SELECT mukey, mupolygongeo.STAsText() FROM mupolygon WHERE mupolygongeo.STIntersects("
               "geometry::STGeomFromText('%s', 4326)) = 1" % poly)
    log('ssurgo: %d polygons' % len(rows))
    mukeys = sorted(set(r[0] for r in rows))
    comp = sda("SELECT mukey, compname, comppct_r, compkind FROM component WHERE mukey IN (%s)" % ','.join("'%s'" % m for m in mukeys)) if mukeys else []
    by = {}
    for mk, nm, pct, kind in comp:
        by.setdefault(mk, []).append((nm, float(pct or 0), kind))
    cache_p = os.path.join(LAY, 'soilweb.json')
    cache = json.load(open(cache_p)) if os.path.exists(cache_p) else {}
    cols = [None]
    mkidx = {}
    for mk in mukeys:
        acc, wsum, names = np.zeros(3), 0.0, []
        for nm, pct, kind in sorted(by.get(mk, []), key=lambda t: -t[1]):
            if kind and str(kind).lower().startswith('miscellaneous'):
                continue   # rock outcrop, water, rubble land: no series
            c = series_colour(nm, cache)
            if c and pct > 0:
                lin = np.array([(x / 255.0) ** 2.2 for x in c[:3]])
                acc += pct * lin
                wsum += pct
                names.append('%s %s %s/%s' % (nm, c[3][0], c[3][1], c[3][2]))
        if wsum > 0:
            mkidx[mk] = len(cols)
            cols.append(tuple(255.0 * (acc / wsum) ** (1 / 2.2)))
            log('  %s -> rgb (%.0f %.0f %.0f): %s' % (mk, *cols[-1], '; '.join(names[:3])))
    json.dump(cache, open(cache_p, 'w'))
    tr = Transformer.from_crs(4326, EPSG, always_xy=True)
    shapes = []
    for mk, wkt in rows:
        if mk in mkidx:
            g = stransform(lambda x, y, z=None: tr.transform(x, y), shapely.wkt.loads(wkt))
            shapes.append((g, mkidx[mk]))
    idx = rasterize(shapes, out_shape=(n, n), transform=tf, fill=0, dtype='uint16') if shapes else np.zeros((n, n), np.uint16)
    cols_a = np.array([(0, 0, 0)] + [c for c in cols[1:]], np.float32)
    np.savez(out, idx=idx, cols=cols_a)
    log('ssurgo: %d map units with a colour, %.0f%% of the grid' % (len(mkidx), 100.0 * (idx > 0).mean()))
    return idx, cols_a


# -- 1 LIDAR understory (the windows' moss.npz) -----------------------------------------------------------------------
def lidar_layers():
    out = os.path.join(LAY, 'lidar.npz')
    if os.path.exists(out):
        z = np.load(out)
        return z['und'], z['can'], z['ok']
    # BLOCK-WISE ON DISK (2026-11-15, the Rockies' 50 km: 25000^2 cells -- the in-RAM arrays and their filters were ~12 GB
    # with the game running): three .npy memmaps, filled window by window, smoothed in row bands with a 1-cell halo
    paths = [os.path.join(LAY, 'lidar_%s.npy' % k) for k in ('und', 'can', 'ok')]
    if all(os.path.exists(p) for p in paths):
        return tuple(np.load(p, mmap_mode='r') for p in paths)
    cell = 2.0
    n = int(round(W / cell))
    fmt = np.lib.format.open_memmap
    und = fmt(paths[0] + '.part', 'w+', np.float32, (n, n))
    can = fmt(paths[1] + '.part', 'w+', np.float32, (n, n))
    ok = fmt(paths[2] + '.part', 'w+', np.bool_, (n, n))
    import glob
    wins = sorted(glob.glob(os.path.join(P['dir'], 'trees', 'win_*', 'moss.npz')))
    used = 0
    for f in wins:
        m = np.load(f)
        e0, n1, c = float(m['e0']), float(m['n1']), float(m['cell'])
        if abs(c - cell) > 1e-6:
            continue
        g, low, cn, fi = (m[k].astype(np.float32) for k in ('g', 'low', 'can', 'first'))
        near = g + low
        u = np.where(near > 0, low / np.maximum(near, 1.0), np.nan)
        cv = np.where(fi > 0, cn / np.maximum(fi, 1.0), np.nan)
        gx, gy = int(round((e0 - E0) / cell)), int(round((N1 - n1) / cell))
        h, w = u.shape
        x0, y0, x1, y1 = max(gx, 0), max(gy, 0), min(gx + w, n), min(gy + h, n)
        if x1 <= x0 or y1 <= y0:
            continue
        su, sc = u[y0 - gy:y1 - gy, x0 - gx:x1 - gx], cv[y0 - gy:y1 - gy, x0 - gx:x1 - gx]
        good = np.isfinite(su) & ~ok[y0:y1, x0:x1]
        und[y0:y1, x0:x1][good] = su[good]
        can[y0:y1, x0:x1][good] = np.nan_to_num(sc[good])
        ok[y0:y1, x0:x1] |= good
        used += 1
    # a little smoothing: one 2 m cell's returns are a handful -- in row bands (a 1-row halo each side; the band's
    # results go to a second pair so a later band reads unsmoothed neighbours)
    und2 = fmt(paths[0] + '.sm', 'w+', np.float32, (n, n))
    can2 = fmt(paths[1] + '.sm', 'w+', np.float32, (n, n))
    B = 1000
    for r0 in range(0, n, B):
        a0, a1 = max(r0 - 1, 0), min(r0 + B + 1, n)
        o = np.array(ok[a0:a1])
        w3 = ndimage.uniform_filter(o.astype(np.float32), 3)
        for srcm, dst in ((und, und2), (can, can2)):
            v = np.where(o, ndimage.uniform_filter(np.where(o, np.array(srcm[a0:a1]), 0), 3) / np.maximum(w3, 1e-3), 0)
            dst[r0:min(r0 + B, n)] = v[r0 - a0:r0 - a0 + min(B, n - r0)].astype(np.float32)
    for m_ in (und, can, und2, can2, ok):
        m_.flush()
    # (EVERY name holding a map, the loop's too: Windows will not rename a file still mapped -- 2026-11-15, WinError 32 on
    #  lidar_can.npy.sm, held by the band loop's srcm / dst)
    del und, can, ok, und2, can2, srcm, dst, m_
    import gc
    gc.collect()
    for p in paths[:2]:
        os.replace(p + '.sm', p)
        os.remove(p + '.part')
    os.replace(paths[2] + '.part', paths[2])
    und, can, ok = (np.load(p, mmap_mode='r') for p in paths)
    s = (slice(None, None, 5), slice(None, None, 5))
    ks, us, cs = np.array(ok[s]), np.array(und[s]), np.array(can[s])
    log('lidar: %d windows, %.0f%% of the grid flown, understory median %.2f where flown, canopy median %.2f' % (
        used, 100.0 * ks.mean(), float(np.median(us[ks])) if ks.any() else 0, float(np.median(cs[ks])) if ks.any() else 0))
    return und, can, ok


# -- sampling a layer onto a block of the 1 m grid, through a ~8 m warp (no 30 m squares) ----------------------------
def warp_noise(shape, j0, i0, seed, scale=24.0, amp=8.0):
    rng = np.random.default_rng(seed)
    nc = int(W / scale) + 3
    base = rng.standard_normal((nc, nc)).astype(np.float32)
    jj = (np.arange(shape[0]) + j0) / scale
    ii = (np.arange(shape[1]) + i0) / scale
    J, I = np.meshgrid(jj, ii, indexing='ij')
    return amp * ndimage.map_coordinates(base, [J, I], order=3, mode='nearest') / 1.0


def sample(layer, cell, off, J, I, order):
    """layer on a grid of `cell` m whose (0,0) is `off` m NW of the 1 m grid's; J, I the 1 m rows/cols (float).
    Reads only the window the block covers (+2 cells): a 50 km layer may be a memmap."""
    y, x = (J + 0.5 + off) / cell - 0.5, (I + 0.5 + off) / cell - 0.5
    h, w = layer.shape[-2:]
    y0, x0 = max(int(np.floor(y.min())) - 2, 0), max(int(np.floor(x.min())) - 2, 0)
    y1, x1 = min(int(np.ceil(y.max())) + 3, h), min(int(np.ceil(x.max())) + 3, w)
    if y1 <= y0 or x1 <= x0:   # wholly outside: the edge's value, as mode='nearest'
        y0, x0 = min(max(y0, 0), h - 1), min(max(x0, 0), w - 1)
        y1, x1 = y0 + 1, x0 + 1
    win = np.ascontiguousarray(layer[y0:y1, x0:x1], dtype=np.float32)
    return ndimage.map_coordinates(win, [y - y0, x - x0], order=order, mode='nearest')


def main():
    os.makedirs(LAY, exist_ok=True)
    log('%s %d km: layers in %s' % (NAME, KM, LAY))
    fb = fetch_fbfm()
    rap = fetch_rap()
    s2 = fetch_s2()
    sidx, scols = fetch_soil()
    und, can, lok = lidar_layers()
    if '--fetch-only' in sys.argv:
        return 0
    # THE COVER, from its before-layers copy (or the live one, the first time). BLOCK-WISE (2026-11-15, the Rockies'
    # 50 km: the cover is 2.5 GB a plane): the new cover is written straight into <bake>.vbcov.layers (a memmap), the
    # soil index into a scratch memmap; --swap then moves the live files to .before-layers and these into place -- by
    # rename, when the game is not holding them
    SRC = BAKE + '.vbcov.before-layers' if os.path.exists(BAKE + '.vbcov.before-layers') else BAKE + '.vbcov'
    with open(SRC, 'rb') as f:
        hd = bytearray(f.read(210))
    w_, h_ = struct.unpack_from('<ii', hd, 8)
    if (w_, h_) != (W, W):
        sys.exit('cover %dx%d, want %dx%d' % (w_, h_, W, W))
    rc = struct.unpack_from('<i', hd, 64)[0]
    ramp = np.array(list(hd[68:98]), np.float32).reshape(10, 3)
    orig = np.memmap(SRC, np.uint8, 'r', 210, (W, W))
    OUT = BAKE + '.vbcov.layers'
    with open(OUT + '.part', 'wb') as fo:
        fo.write(bytes(hd))
        fo.truncate(210 + 2 * W * W)
    newc = np.memmap(OUT + '.part', np.uint8, 'r+', 210, (W, W))
    for j0 in range(0, W, 1000):
        newc[j0:j0 + 1000] = orig[j0:j0 + 1000]
    fbf = fb.astype(np.float32) if fb is not None else None
    sidxf = sidx.astype(np.float32)
    # the RAP layers' nans (no data) -> neutral
    rapf = np.nan_to_num(rap, nan=0.0)
    herb = rapf[0] + rapf[3]
    s2f = np.nan_to_num(s2, nan=0.0)
    BLK = 1000
    stats = {k: 0 for k in ('6>6', '6>2', '6>1', '6>7', '7>6', '7>2', '7>1', '7>7', '2>7', '1lush', '1dirt', 'floor')}
    # the SSURGO colour index each metre wears (0 none) -- scratch, on disk
    soil_meta = np.memmap(os.path.join(LAY, 'soil_meta.tmp'), np.uint16, 'w+', 0, (W, W))
    veg_counts = np.zeros(8, np.float64)
    s_counts = np.zeros(len(scols), np.float64)
    t0 = time.time()
    for j0 in range(0, W, BLK):
        for i0 in range(0, W, BLK):
            sl = (slice(j0, j0 + BLK), slice(i0, i0 + BLK))
            blk = np.array(newc[sl])
            cls = blk >> 4
            pho = blk & 7
            J, I = np.meshgrid(np.arange(j0, j0 + BLK, dtype=np.float32), np.arange(i0, i0 + BLK, dtype=np.float32), indexing='ij')
            wj = J + warp_noise(J.shape, j0, i0, 11)
            wi = I + warp_noise(J.shape, j0, i0, 13)
            fbv = sample(fbf, 30.0, PAD, wj, wi, 0).astype(np.int16) if fbf is not None else np.zeros(J.shape, np.int16)
            bare_p = sample(rapf[1], 30.0, PAD, wj, wi, 1)
            ltr_p = sample(rapf[2], 30.0, PAD, wj, wi, 1)
            herb_p = sample(herb + rapf[4], 30.0, PAD, wj, wi, 1)
            tre_p = sample(rapf[5], 30.0, PAD, wj, wi, 1)
            nd = sample(s2f, 10.0, PAD, J + 0.4 * (wj - J), I + 0.4 * (wi - I), 1)
            u = sample(und, 2.0, 0.0, J, I, 1)
            cn = sample(can, 2.0, 0.0, J, I, 1)
            lk = sample(lok.astype(np.float32), 2.0, 0.0, J, I, 0) > 0.5
            si = sample(sidxf, 10.0, PAD, wj, wi, 0).astype(np.int32)
            green = np.maximum(np.maximum(smooth(nd, 0.45, 0.70), np.where(lk, smooth(u, 0.08, 0.30), 0.0)),
                               smooth(herb_p, 15.0, 45.0))
            bare = smooth(bare_p, 20.0, 55.0) * (1.0 - smooth(nd, 0.30, 0.50)) * np.where(lk, 1.0 - smooth(u, 0.04, 0.15), 1.0)
            barren = fbv == 99
            bare = np.where(barren, np.maximum(bare, 0.6 * (1.0 - smooth(nd, 0.30, 0.50))), bare)
            litter = ((fbv >= 161) & (fbv <= 189)) | np.where(lk, cn > 0.40, tre_p > 40.0) | (ltr_p > 45.0)
            out = cls.copy()
            lush = np.zeros(cls.shape, np.bool_)
            for src in (6, 7):
                m = cls == src
                if not m.any():
                    continue
                to = np.full(cls.shape, 7, np.uint8)
                to[litter] = 1
                to[green > 0.55] = 2
                to[bare > 0.55] = 6
                for t in (6, 2, 1, 7):
                    k = m & (to == t)
                    stats['%d>%d' % (src, t)] += int(k.sum())
                    out[k] = t
                    if t == 1:
                        lush |= k
            m2 = (cls == 2) & (bare > 0.70)
            out[m2] = 7
            stats['2>7'] += int(m2.sum())
            m1 = cls == 1
            l1 = m1 & (bare <= 0.60)
            lush |= l1
            stats['1lush'] += int(l1.sum())
            stats['1dirt'] += int((m1 & ~l1).sum())
            stats['floor'] += int(np.isin(cls, (1, 2, 6, 7)).sum())
            # THE SOIL'S COLOUR on the bare and the dry meadow (and the forest floor's dirt specks)
            soily = np.isin(out, (6, 7)) | (m1 & ~l1)
            sm = np.where(soily & (si > 0), si, 0).astype(np.uint16)
            soil_meta[sl] = sm
            newc[sl] = (out.astype(np.uint8) << 4) | pho.astype(np.uint8) | (lush.astype(np.uint8) << 3)
            veg_counts += np.bincount(pho[sm == 0].ravel(), minlength=8)[:8]
            s_counts += np.bincount(sm[sm > 0].ravel(), minlength=len(scols))[:len(scols)]
        el = time.time() - t0
        log('  rows %d-%d (%.0f s, ~%.0f min left)' % (j0, j0 + BLK, el, el / (j0 + BLK) * (W - j0 - BLK) / 60.0))
    f = stats['floor'] or 1
    log('6 bare -> bare %.2f%% meadow %.2f%% forest floor %.2f%% dry meadow %.2f%% (of the floor)' % tuple(
        100.0 * stats['6>%d' % t] / f for t in (6, 2, 1, 7)))
    log('7 dry meadow -> bare %.2f%% meadow %.2f%% forest floor %.2f%% dry meadow %.2f%%' % tuple(
        100.0 * stats['7>%d' % t] / f for t in (6, 2, 1, 7)))
    log('2 meadow -> dry %.2f%%;  1 forest floor: lush (no dirt) %.2f%%, keeps its dirt %.2f%%' % (
        100.0 * stats['2>7'] / f, 100.0 * stats['1lush'] / f, 100.0 * stats['1dirt'] / f))
    # -- THE RAMP: 4 for the vegetation and rock (the photo's colours they wear), 4 for the soil -----------------------
    def kmeans(pts, wts, k, it=40):
        pts, wts = np.asarray(pts, np.float64), np.asarray(wts, np.float64)
        keep = wts > 0
        pts, wts = pts[keep], wts[keep]
        if len(pts) <= k:
            return np.vstack([pts, np.repeat(pts[-1:], k - len(pts), 0)]) if len(pts) else np.zeros((k, 3))
        c = pts[np.argsort(-wts)[:k]].copy()
        for _ in range(it):
            d = ((pts[:, None, :] - c[None]) ** 2).sum(-1)
            a = d.argmin(1)
            for q in range(k):
                if (a == q).any():
                    c[q] = (pts[a == q] * wts[a == q, None]).sum(0) / wts[a == q].sum()
        return c
    veg = kmeans(ramp[:8], veg_counts, 4)
    # (TraceGround takes a ramp colour at x0.5 IN LINEAR -- the photo is display-stretched, the soil's is true: 2^(1/2.2)
    #  in sRGB undoes it. 1.7 was tried first, 11-14: (254 246 222), a chalk-white dirt)
    BRIGHT = 2.0 ** (1.0 / 2.2)
    soil_pts = np.clip(scols * BRIGHT, 0, 255)
    soil = kmeans(soil_pts, s_counts, 4) if s_counts[1:].sum() > 0 else kmeans(ramp[:8], veg_counts, 4)
    new_ramp = np.vstack([veg, soil])
    # re-index: the vegetation's metres to their old colour's nearest veg entry, the soil's to their soil colour's nearest
    old2veg = ((ramp[:8, None, :] - veg[None]) ** 2).sum(-1).argmin(1)
    s2soil = np.zeros(len(scols), np.int64)
    if len(scols) > 1:
        s2soil = ((soil_pts[:, None, :] - soil[None]) ** 2).sum(-1).argmin(1) + 4
    for j0 in range(0, W, 200):
        sl = slice(j0, j0 + 200)
        b = np.array(newc[sl])
        sm = np.array(soil_meta[sl])
        idx = np.where(sm > 0, s2soil[sm], old2veg[(b & 7).astype(np.int64)])
        newc[sl] = (b & 0xF8) | idx.astype(np.uint8)
    hd[68:98] = bytes(np.clip(np.vstack([new_ramp, np.zeros((2, 3))]), 0, 255).astype(np.uint8).ravel())
    struct.pack_into('<i', hd, 64, 8)
    log('ramp: vegetation %s | soil %s' % (' '.join('(%d %d %d)' % tuple(c) for c in veg.astype(int)),
                                           ' '.join('(%d %d %d)' % tuple(c) for c in soil.astype(int))))
    log('soil colour on %.1f%% of the map' % (100.0 * s_counts[1:].sum() / (veg_counts.sum() + s_counts[1:].sum())))
    c = np.bincount((newc[::4, ::4] >> 4).ravel(), minlength=16)
    log('classes after: ' + ', '.join('%d %.1f%%' % (k, 100.0 * c[k] / c.sum()) for k in range(16) if c[k]))
    # the header (the new ramp) and the shore plane, then the tiles from it, all as side files
    newc.flush()
    del newc
    del soil_meta
    os.remove(os.path.join(LAY, 'soil_meta.tmp'))
    if '--no-write' in sys.argv:
        os.remove(OUT + '.part')
        return 0
    shore = np.memmap(SRC, np.uint8, 'r', 210 + W * W, (W, W))
    with open(OUT + '.part', 'r+b') as fo:
        fo.write(bytes(hd))
    sh = np.memmap(OUT + '.part', np.uint8, 'r+', 210 + W * W, (W, W))
    for j0 in range(0, W, 1000):
        sh[j0:j0 + 1000] = shore[j0:j0 + 1000]
    sh.flush()
    del sh, shore, orig
    os.replace(OUT + '.part', OUT)
    log('wrote %s' % OUT)
    r = subprocess.run([os.path.join(TOOLS, 'vbtiles.exe'), BAKE + '.vbdem', OUT, BAKE + '.vbtile.layers'],
                       capture_output=True, text=True)
    log('vbtiles exit %d %s' % (r.returncode, (r.stdout.strip().splitlines() or [''])[-1]))
    if r.returncode == 0:
        log('ready: run with --swap when the game is closed')
    return r.returncode


def swap():
    """the live cover and tiles -> .before-layers (once: a re-run keeps the first), the .layers files into place."""
    for ext in ('.vbcov', '.vbtile'):
        new = BAKE + ext + '.layers'
        if not os.path.exists(new):
            sys.exit('no %s' % new)
    for ext in ('.vbcov', '.vbtile'):
        live, back, new = BAKE + ext, BAKE + ext + '.before-layers', BAKE + ext + '.layers'
        if os.path.exists(back):
            os.remove(live)
        else:
            os.replace(live, back)
        os.replace(new, live)
        log('swapped %s' % live)
    return 0


if __name__ == '__main__':
    sys.exit(swap() if '--swap' in sys.argv else main())
