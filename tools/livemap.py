"""livemap.py -- THE LIVE CONVERTER (user 2026-11-11: "I thought we could just take the public data and convert it into
voxels in real time to the players pc so we dont have to store the data in our cloud?" -> "make the live converter. put
it on earth.bat").

A map server ON THE PLAYER'S PC that holds nothing baked: the game streams a map from it exactly as from a published one
(engine world/mapstream.h -- a manifest, the ground's .vbtile by byte range, the trees by square), and every piece is
MADE WHEN ASKED from the public data, then kept in %LOCALAPPDATA%/voxelbit/livecache/<map>/ so a second visit is the
disk's. Nothing is stored in our cloud; the sources are the public ones:

  the ground   USGS 3DEP 1 m DEM (The National Map's product API -> cloud-optimised GeoTIFFs on Amazon, only the window
               read), the 1/3 arc-second (10 m) DEM for the coarse levels and any gap
  the cover    NAIP 0.6 m R G B NIR (Microsoft Planetary Computer, the window read) -> forest / meadow / rock / water /
               bare / dry by tools' geobake.cpp's own rules, the eight ground colours and the open ground's luminance
               measured once round the middle (geobake's k-means, its brightest-fifth rule)
  the trees    USGS 3DEP lidar (Amazon's EPT), a 1 km square at a time, coarse levels first until ~3 returns a m2: the
               canopy over the 1 m ground, each crown top a tree, the crowns split between them (watershed) -- its
               height and radius; a "crown" the photo calls bare rock dropped. Species: the engine's, off LANDFIRE
  the species  LANDFIRE LF2023 EVT, 30 m, the whole map in one request (the engine's treestream speciesAt)

    py -3 tools/livemap.py serve --place wapass [--km 40] [--port 8766]   (earth.bat starts it, hidden)
    py -3 tools/livemap.py tile D TX TY --place wapass       one ground tile, timed, + a preview PNG (a test)
    py -3 tools/livemap.py square I J --place wapass         one tree square, timed (a test)

The ground is a VBTILE1 (raw: every 256 x 256 tile a FIXED record, so its byte range is known before it exists -- the
manifest gives the whole file's size, the engine asks for one record at a time; demtiles.cpp recRange). Tree squares are
listed with 0 bytes ("live": any size, mapstream onDemand). The engine fetches squares only within V2_LIVE_REACH_M of
the eye (treestream liveReachM) -- or it would convert the whole map.
"""
import hashlib
import http.server
import io
import json
import math
import os
import socketserver
import struct
import sys
import threading
import time
import urllib.parse
import urllib.request

import numpy as np

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
sys.path.insert(0, os.path.join(ROOT, 'engine', 'tools'))
VER = 'live2'                       # (bump when what is made changes: the engine's cache keys on it)
KTILE, KLEVELS = 256, 6
KREC = KTILE * KTILE * 3
SECT = 1000                         # a tree square, m
REACH_M = float(os.environ.get('V2_LIVE_REACH_M', '5200'))   # (squares made ahead: run.bat's tree distance, 5125 m)
FINE_M = float(os.environ.get('V2_LIVE_FINE_M', '1500'))     # (within it the fine squares; beyond, the COARSE copies)
COARSE_PTS = 0.25                                            # (a coarse square's lidar: ~6x less to download)
TARGET_PTS = 1.5                    # lidar returns a m2 the trees are found from (coarse levels first, stopped here)
UA = {'User-Agent': 'voxelbit-livemap'}
arg = lambda k, d=None: sys.argv[sys.argv.index(k) + 1] if k in sys.argv else d

TNM = ('https://tnmaccess.nationalmap.gov/api/v1/products?datasets='
       + urllib.parse.quote('Digital Elevation Model (DEM) 1 meter') + '&bbox={bbox}&outputFormat=JSON&max=500')
DEM13 = 'https://prd-tnm.s3.amazonaws.com/StagedProducts/Elevation/13/TIFF/current/{t}/USGS_13_{t}.tif'
PC_SEARCH = 'https://planetarycomputer.microsoft.com/api/stac/v1/search'
PC_TOKEN = 'https://planetarycomputer.microsoft.com/api/sas/v1/token/naip'
EPT = 'https://s3-us-west-2.amazonaws.com/usgs-lidar-public/%s/'
RESOURCES = 'https://raw.githubusercontent.com/hobuinc/usgs-lidar/master/boundaries/resources.geojson'
LFPS = 'https://lfps.usgs.gov/arcgis/rest/services/Landfire_LF2023/LF2023_EVT_CONUS/ImageServer/exportImage'
GDAL_ENV = dict(GDAL_DISABLE_READDIR_ON_OPEN='EMPTY_DIR', CPL_VSIL_CURL_ALLOWED_EXTENSIONS='.tif,.TIF,.tiff',
                GDAL_HTTP_MAX_RETRY=5, GDAL_HTTP_RETRY_DELAY=1, VSI_CACHE=True, VSI_CACHE_SIZE=100000000,
                GDAL_CACHEMAX=512, GDAL_HTTP_MULTIRANGE='YES', GDAL_HTTP_MERGE_CONSECUTIVE_RANGES='YES',
                GDAL_HTTP_USERAGENT='voxelbit-livemap')
UNKNOWN, FOREST, MEADOW, ROCK, SNOW, WATER, BARE, DRY = range(8)


def log(s):
    print('[%s] %s' % (time.strftime('%H:%M:%S'), s), flush=True)


def get(url, data=None, headers=None, tries=5, timeout=120):
    for a in range(tries):
        try:
            req = urllib.request.Request(url, data=data, headers=dict(UA, **(headers or {})))
            return urllib.request.urlopen(req, timeout=timeout).read()
        except Exception:
            if a == tries - 1:
                raise
            time.sleep(1.5 * (a + 1))


# ======================================================================================================= THE MAP
class Map:
    """One live map: a W x W metre square round (ce, cn) in UTM `zone` (NAD83), named `name` (the URL's and the files'),
    its place's .vbplace lines. Everything measured once is kept in meta.json."""

    def __init__(self, place, km):
        import places
        P = places.PLACES[place]
        self.place = P['place']['name']
        self.name = '%sl%d' % (P['prefix'], km)          # (wap + l + 40: "wapl40")
        self.zone, self.ce, self.cn = P['zone'], float(P['ce']), float(P['cn'])
        self.W = km * 1000
        self.pl = P['place']
        # (THE TALLEST REAL TREE HERE -- 2026-11-11: coarse squares at Washington Pass reported 72-75 m "trees", returns
        #  off cliff faces; the east slope's tallest Douglas-fir is ~60 m. A place sets its own: the Sierra's sugar
        #  pines, the redwoods, are taller)
        self.maxTree = float(P['place'].get('max_tree', 60.0 if place == 'wapass' else 70.0))
        self.crs = 'EPSG:269%02d' % self.zone
        la = os.environ.get('LOCALAPPDATA', os.path.expanduser('~'))
        self.dir = os.path.join(la, 'voxelbit', 'livecache', self.name)
        os.makedirs(os.path.join(self.dir, 'tiles'), exist_ok=True)
        os.makedirs(os.path.join(self.dir, 'trees'), exist_ok=True)
        os.makedirs(os.path.join(self.dir, 'shrubs'), exist_ok=True)
        os.makedirs(os.path.join(self.dir, 'lod'), exist_ok=True)
        self.tl = threading.local()
        self.locks = {}
        self.lockMu = threading.Lock()
        self.tokenMu = threading.Lock()
        self.token, self.tokenT = None, 0.0
        self.eptMu = threading.Lock()
        self.ept = {}                                      # survey -> (info, hierarchy dict)
        from pyproj import Transformer
        self.toLL = Transformer.from_crs(self.crs, 'EPSG:4326', always_xy=True)
        self.fromMerc = Transformer.from_crs('EPSG:3857', self.crs, always_xy=True)
        self.toMerc = Transformer.from_crs(self.crs, 'EPSG:3857', always_xy=True)
        self.kMerc = math.cos(math.radians(self.toLL.transform(self.ce, self.cn)[1]))
        self.levelFirst, self.levelBase = [], []
        r, at = 0, 128
        for d in range(KLEVELS):
            self.levelFirst.append(r)
            self.levelBase.append(at)
            n = self.tilesX(d) ** 2
            r += n
            at += n * KREC
        self.nrec, self.fileBytes = r, at

    # -- the layout (demtiles.h): level d's samples, tiles; a sample's middle in world metres = (a + 0.5) * 2^d - W / 2
    def levelW(self, d):
        return (self.W + (1 << d) - 1) >> d

    def tilesX(self, d):
        return (self.levelW(d) + KTILE - 1) // KTILE

    def bboxLL(self, pad=0.0):
        h = self.W / 2 + pad
        xs, ys = self.toLL.transform([self.ce - h, self.ce + h, self.ce - h, self.ce + h], [self.cn - h, self.cn - h, self.cn + h, self.cn + h])
        return min(xs), min(ys), max(xs), max(ys)

    # ------------------------------------------------------------------------------------------- set up, once
    def setup(self):
        # (tiles and squares made by another version of this file: gone -- the engine's own cache keys on VER too)
        vf = os.path.join(self.dir, 'made_by.txt')
        if not os.path.exists(vf) or open(vf).read().strip() != VER:
            import shutil
            for sd in ('tiles', 'trees', 'shrubs', 'lod'):
                shutil.rmtree(os.path.join(self.dir, sd), ignore_errors=True)
                os.makedirs(os.path.join(self.dir, sd), exist_ok=True)
            open(vf, 'w').write(VER)
        mp = os.path.join(self.dir, 'meta.json')
        if os.path.exists(mp):
            self.meta = json.load(open(mp))
            if self.meta.get('ver', '').startswith('live'):   # (what setup measures is the same in every version)
                log('%s: set up from the cache (%d 1 m DEM tiles, %d photos, datum %.1f m)' % (
                    self.name, len(self.meta['dem1']), len(self.meta['naip']), self.meta['datum']))
                return
        t0 = time.time()
        w, s, e, n = self.bboxLL(300)
        meta = {'ver': VER}
        # the 1 m DEM's tiles (the newest of each, as tools/usfetch.py)
        items = json.loads(get(TNM.replace('{bbox}', '%f,%f,%f,%f' % (w, s, e, n))))['items']
        best = {}
        for it in items:
            url = it['downloadURL']
            fn = os.path.basename(url)
            tile = next((p for p in fn.split('_') if p.startswith('x') and 'y' in p), None)
            if not tile or not fn.lower().endswith('.tif'):
                continue
            key = (fn.split('_')[2] if fn.startswith('USGS_1M_') else '?') + tile
            bb = it.get('boundingBox') or {}
            rank = it.get('publicationDate', '')
            if key not in best or rank > best[key]['date']:
                best[key] = dict(url=url, date=rank, bb=[bb.get('minX'), bb.get('minY'), bb.get('maxX'), bb.get('maxY')])
        meta['dem1'] = list(best.values())
        # the 10 m DEM's 1-degree tiles
        t13 = []
        for la in range(int(math.floor(s)), int(math.floor(n)) + 1):
            for lo in range(int(math.floor(w)), int(math.floor(e)) + 1):
                t = 'n%02dw%03d' % (la + 1, -lo)
                t13.append(dict(url=DEM13.format(t=t), bb=[lo, la, lo + 1, la + 1]))
        meta['dem13'] = t13
        # NAIP: the newest year a state, every quarter-quad of it in the map
        body = {'collections': ['naip'], 'bbox': [w, s, e, n], 'limit': 250}
        feats = []
        while True:
            page = json.loads(get(PC_SEARCH, json.dumps(body).encode(), {'Content-Type': 'application/json'}))
            feats += page['features']
            nxt = next((l for l in page.get('links', []) if l.get('rel') == 'next'), None)
            if not nxt or not page['features']:
                break
            body = nxt.get('body', body)
        newest = {}
        for f in feats:
            st = f['properties'].get('naip:state', '?')
            newest[st] = max(newest.get(st, 0), int(f['properties']['naip:year']))
        meta['naip'] = [dict(url=f['assets']['image']['href'], bb=f['bbox'], year=int(f['properties']['naip:year']))
                        for f in feats if int(f['properties']['naip:year']) == newest.get(f['properties'].get('naip:state', '?'))]
        self.meta = meta
        # THE DATUM: the map's lowest ground (the 10 m DEM at 64 m) less 20 m -- heights are 10 cm steps over it
        g = self.heights(64.0, self.ce - self.W / 2, self.cn + self.W / 2, int(self.W / 64), coarse_only=True)
        meta['datum'] = float(math.floor(np.nanmin(g)) - 20.0)
        meta['lowest'], meta['highest'] = float(np.nanmin(g)), float(np.nanmax(g))
        # THE PHOTO'S NUMBERS (geobake's, measured the whole-block way round the middle -- 8 km at 4 m): the open
        # ground's luminance (the brightest fifth of the ~9 m blur) and the eight ground colours (its k-means)
        from scipy import ndimage
        rgbn = self.photo(4.0, self.ce - 4000, self.cn + 4000, 2000)
        ok = np.isfinite(rgbn[..., 0])
        blur = np.stack([ndimage.uniform_filter(np.nan_to_num(rgbn[..., c]), 3) for c in range(3)], -1)
        lum = (0.3 * blur[..., 0] + 0.55 * blur[..., 1] + 0.15 * blur[..., 2])[ok]
        meta['lum'] = float(np.percentile(lum, 80)) if lum.size else 113.4
        samp = rgbn[..., :3][ok][::131]
        meta['ramp'] = kmeans8(samp) if len(samp) >= 8 else [[128, 120, 100]] * 8
        json.dump(meta, open(mp, 'w'))
        log('%s: set up in %.0f s -- %d 1 m DEM tiles, %d photos (%s), ground %.0f..%.0f m, datum %.0f, open-ground lum %.1f'
            % (self.name, time.time() - t0, len(meta['dem1']), len(meta['naip']), ', '.join('%s %d' % kv for kv in newest.items()),
               meta['lowest'], meta['highest'], meta['datum'], meta['lum']))

    # ------------------------------------------------------------------------------------------- reading rasters
    def ds(self, url):
        """this thread's open dataset (rasterio datasets are not shared between threads)"""
        import rasterio
        c = getattr(self.tl, 'open', None)
        if c is None:
            c = self.tl.open = {}
        if url not in c:
            c[url] = rasterio.open(url)
        return c[url]

    def naip_token(self):
        with self.tokenMu:
            if self.token is None or time.time() - self.tokenT > 1500:
                self.token = json.loads(get(PC_TOKEN))['token']
                self.tokenT = time.time()
                self.tl.open = {}
            return self.token

    def warp_into(self, url, dst, transform, step, bands, resampling, kmin=1.0):
        """the source's window under dst (n x n [x bands]) read (decimated through its overviews where it is finer than
        step) and reprojected into dst where dst is still empty (NaN)"""
        import rasterio
        from rasterio.warp import reproject, transform_bounds, Resampling
        from rasterio.windows import from_bounds, Window
        from affine import Affine
        try:
            ds = self.ds(url)
        except Exception as e:
            log('  (cannot open %s: %s)' % (url.split('?')[0][-60:], e))
            return
        nr, nc = dst.shape[0], dst.shape[1]
        x0, y1 = transform.c, transform.f
        x1, y0 = x0 + nc * step, y1 - nr * step
        try:
            sb = transform_bounds(self.crs, ds.crs, x0 - 2 * step, y0 - 2 * step, x1 + 2 * step, y1 + 2 * step)
        except Exception:
            return
        try:
            win = from_bounds(*sb, transform=ds.transform).intersection(Window(0, 0, ds.width, ds.height))
        except Exception:
            return                                           # (no overlap)
        try:
            win = win.round_offsets('floor').round_lengths('ceil')
        except TypeError:
            win = win.round_offsets().round_lengths()
        if win.width < 1 or win.height < 1:
            return
        # the source's own metres a pixel (a geographic one: degrees -> m)
        res = abs(ds.transform.a)
        if ds.crs and ds.crs.is_geographic:
            res *= 111000.0 * math.cos(math.radians(0.5 * (sb[1] + sb[3])))
        k = max(1.0, (step / res) / 1.5, kmin)
        ow, oh = max(1, int(math.ceil(win.width / k))), max(1, int(math.ceil(win.height / k)))
        try:
            arr = ds.read(bands, window=win, out_shape=(len(bands), oh, ow), resampling=Resampling.average if k > 1.01 else Resampling.nearest,
                          masked=True)
        except Exception as e:
            log('  (read failed %s: %s)' % (url.split('?')[0][-60:], e))
            return
        st = ds.window_transform(win) * Affine.scale(win.width / ow, win.height / oh)
        src = np.ma.filled(arr.astype(np.float32), np.nan)
        out = np.full((len(bands), nr, nc), np.nan, np.float32)
        for b in range(len(bands)):
            reproject(src[b], out[b], src_transform=st, src_crs=ds.crs, dst_transform=transform, dst_crs=self.crs,
                      resampling=resampling, src_nodata=np.nan, dst_nodata=np.nan)
        if dst.ndim == 2:
            m = np.isnan(dst) & np.isfinite(out[0])
            dst[m] = out[0][m]
        else:
            m = np.isnan(dst[..., 0]) & np.isfinite(out[0])
            for b in range(len(bands)):
                dst[..., b][m] = out[b][m]

    def heights(self, step, e0, n1, n, coarse_only=False):
        """ASL heights on an n x n grid of `step` m cells, NW corner (e0, n1) in the map's UTM: the 1 m DEM where it
        is (and the grid is no coarser than 4 m), the 10 m DEM under it"""
        from affine import Affine
        from rasterio.warp import Resampling
        T = Affine(step, 0, e0, 0, -step, n1)
        g = np.full((n, n), np.nan, np.float32)
        lon, lat = self.toLL.transform([e0, e0 + n * step], [n1 - n * step, n1])
        box = (min(lon), min(lat), max(lon), max(lat))
        hit = lambda bb: bb[0] is not None and not (bb[2] < box[0] or bb[0] > box[2] or bb[3] < box[1] or bb[1] > box[3])
        if not coarse_only and step <= 4.0:
            for t in self.meta['dem1']:
                if hit(t['bb']):
                    self.warp_into(t['url'], g, T, step, [1], Resampling.bilinear)
        if np.isnan(g).any():
            for t in self.meta['dem13']:
                if hit(t['bb']):
                    self.warp_into(t['url'], g, T, step, [1], Resampling.bilinear)
        g[g < -500] = np.nan
        if np.isnan(g).any() and np.isfinite(g).any():   # (a gap: the nearest known)
            from scipy import ndimage
            idx = ndimage.distance_transform_edt(np.isnan(g), return_distances=False, return_indices=True)
            g = g[tuple(idx)]
        return g

    def photo(self, step, e0, n1, n):
        """NAIP R G B NIR (0..255, NaN where none) on the grid"""
        from affine import Affine
        from rasterio.warp import Resampling
        T = Affine(step, 0, e0, 0, -step, n1)
        out = np.full((n, n, 4), np.nan, np.float32)
        lon, lat = self.toLL.transform([e0, e0 + n * step], [n1 - n * step, n1])
        box = (min(lon), min(lat), max(lon), max(lat))
        for f in self.meta['naip']:
            bb = f['bb']
            if bb[2] < box[0] or bb[0] > box[2] or bb[3] < box[1] or bb[1] > box[3]:
                continue
            tok = self.naip_token()
            self.warp_into(f['url'] + '?' + tok, out, T, step, [1, 2, 3, 4], Resampling.bilinear)
            if np.isfinite(out[..., 0]).all():
                break
        out[out <= 0] = np.nan                               # (NAIP's nodata is 0)
        return out

    # ------------------------------------------------------------------------------------------- THE GROUND
    def lock(self, key):
        with self.lockMu:
            if key not in self.locks:
                self.locks[key] = threading.Lock()
            return self.locks[key]

    def header(self):
        ramp = bytes(np.array(self.meta['ramp'], np.uint8).reshape(-1)[:24]) + bytes(6)
        return (b'VBTILE1\0' + struct.pack('<iiiifi', KLEVELS, KTILE, self.W, self.W, self.meta['datum'], 8) + ramp + bytes(66))

    def record_of(self, r):
        for d in range(KLEVELS - 1, -1, -1):
            if r >= self.levelFirst[d]:
                k = r - self.levelFirst[d]
                return d, k % self.tilesX(d), k // self.tilesX(d)
        return 0, 0, 0

    def record(self, r):
        """record r's 196608 bytes -- made, or from the disk"""
        p = os.path.join(self.dir, 'tiles', '%d.bin' % r)
        if os.path.exists(p) and os.path.getsize(p) == KREC:
            return open(p, 'rb').read()
        with self.lock(('t', r)):
            if os.path.exists(p) and os.path.getsize(p) == KREC:
                return open(p, 'rb').read()
            d, tx, ty = self.record_of(r)
            t0 = time.time()
            b = self.make_tile(d, tx, ty)
            open(p + '.part', 'wb').write(b)
            os.replace(p + '.part', p)
            if d < 3:
                log('tile L%d %d,%d made in %.1f s' % (d, tx, ty, time.time() - t0))
            return b

    # THE ROADS (user 2026-11-11: "also this time add in the roads" / "we really are aiming to match the earth this time, no
    # naturalization"): every OpenStreetMap road, track, path and car park in the map, fetched ONCE (Overpass, kept as
    # roads.json) -- each a polyline in the map's UTM with its width by its kind; tunnels and bridges left out (the ground
    # under a bridge is the river's, a tunnel's is the mountain's)
    ROAD_W = {'motorway': 14.0, 'trunk': 11.0, 'primary': 9.0, 'secondary': 8.0, 'tertiary': 7.0, 'unclassified': 5.5,
              'residential': 6.0, 'service': 4.5, 'living_street': 5.0, 'road': 5.0, 'motorway_link': 7.0, 'trunk_link': 7.0,
              'primary_link': 7.0, 'secondary_link': 6.0, 'track': 3.2, 'path': 1.2, 'footway': 1.5, 'bridleway': 1.5,
              'cycleway': 2.0, 'steps': 1.5, 'pedestrian': 4.0}
    PAVED = {'motorway', 'trunk', 'primary', 'secondary', 'tertiary', 'unclassified', 'residential', 'service', 'living_street',
             'road', 'motorway_link', 'trunk_link', 'primary_link', 'secondary_link', 'pedestrian'}

    def roads(self):
        if getattr(self, '_roads', None) is not None:
            return self._roads
        p = os.path.join(self.dir, 'roads.json')
        if not os.path.exists(p):
            w, s_, e, n = self.bboxLL(600)
            q = ('[out:json][timeout:180];(way["highway"](%.6f,%.6f,%.6f,%.6f);way["amenity"="parking"](%.6f,%.6f,%.6f,%.6f););out geom tags;'
                 % ((s_, w, n, e) * 2))
            d = None
            for url in ['https://overpass-api.de/api/interpreter', 'https://overpass.kumi.systems/api/interpreter',
                        'https://maps.mail.ru/osm/tools/overpass/api/interpreter', 'https://overpass-api.de/api/interpreter']:
                try:
                    d = json.loads(get(url, urllib.parse.urlencode({'data': q}).encode(), tries=2, timeout=200))
                    break
                except Exception as ex:
                    log('roads: %s busy (%s)' % (url.split('/')[2], ex))
                    time.sleep(4)
            if d is None:
                log('roads: NO OVERPASS SERVER ANSWERED -- the map is made without them this time')
                self._roads = []
                return self._roads
            from pyproj import Transformer
            fromLL = Transformer.from_crs('EPSG:4326', self.crs, always_xy=True)
            out = []
            for el in d.get('elements', []):
                t = el.get('tags') or {}
                g = el.get('geometry') or []
                if len(g) < 2 or t.get('tunnel') in ('yes', 'building_passage') or t.get('bridge') == 'yes':
                    continue
                xs, ys = fromLL.transform([q_['lon'] for q_ in g], [q_['lat'] for q_ in g])
                if t.get('amenity') == 'parking' and t.get('parking', 'surface') == 'surface':
                    out.append(dict(kind='parking', area=True, paved=t.get('surface', 'asphalt') not in ('gravel', 'dirt', 'ground', 'grass'),
                                    xy=[[float(a), float(b)] for a, b in zip(xs, ys)], w=0.0))
                    continue
                hw = t.get('highway')
                if hw not in self.ROAD_W:
                    continue
                wdt = self.ROAD_W[hw]
                try:
                    wdt = float(t.get('width', wdt))
                except ValueError:
                    pass
                paved = hw in self.PAVED and t.get('surface', 'paved') not in ('gravel', 'dirt', 'ground', 'unpaved', 'compacted', 'grass', 'fine_gravel')
                out.append(dict(kind=hw, area=False, paved=paved, xy=[[float(a), float(b)] for a, b in zip(xs, ys)], w=wdt))
            json.dump(out, open(p, 'w'))
        self._roads = json.load(open(p))
        for r in self._roads:
            a = np.array(r['xy'])
            r['bb'] = (a[:, 0].min() - 20, a[:, 1].min() - 20, a[:, 0].max() + 20, a[:, 1].max() + 20)
        log('roads: %d (%d paved roads, %d trails and tracks, %d car parks)' % (
            len(self._roads), sum(1 for r in self._roads if r['paved'] and not r['area']),
            sum(1 for r in self._roads if not r['paved'] and not r['area']), sum(1 for r in self._roads if r['area'])))
        return self._roads

    def burn_roads(self, h, cov, s, e0, n1, n):
        """the roads on a tile's grid (n x n, s m a sample, NW corner e0 n1), IN PLACE: paved ones and car parks the
        asphalt (stone, the darkest grey of the ground's colours), tracks and trails bare earth; every road's surface
        LEVEL ACROSS -- each cell of it at the height of the nearest point of its centre line, that line smoothed along"""
        from PIL import Image, ImageDraw
        from scipy import ndimage
        x1, y0 = e0 + n * s, n1 - n * s
        mine = [r for r in self.roads() if not (r['bb'][2] < e0 or r['bb'][0] > x1 or r['bb'][3] < y0 or r['bb'][1] > n1)]
        if not mine:
            return
        pav = Image.new('L', (n, n), 0)
        dirt = Image.new('L', (n, n), 0)
        mid = Image.new('L', (n, n), 0)
        dp, dd, dm = ImageDraw.Draw(pav), ImageDraw.Draw(dirt), ImageDraw.Draw(mid)
        for r in mine:
            pts = [((x - e0) / s, (n1 - y) / s) for x, y in r['xy']]
            if r['area']:
                (dp if r['paved'] else dd).polygon(pts, fill=255)
                continue
            wpx = max(1, int(round(r['w'] / s)))
            (dp if r['paved'] else dd).line(pts, fill=255, width=wpx, joint='curve')
            if r['w'] >= 3.0 and s <= 2.0:
                dm.line(pts, fill=255, width=1)
        P = np.array(pav) > 0
        D = (np.array(dirt) > 0) & ~P
        Mline = np.array(mid) > 0
        # LEVEL ACROSS: the centre line's heights smoothed along it (a 5 m mean of its own cells), every paved cell
        # taking its nearest centre cell's
        if Mline.any() and s <= 2.0:
            k = max(3, int(round(5.0 / s)) | 1)
            num = ndimage.uniform_filter(np.where(Mline, h, 0.0), k)
            den = ndimage.uniform_filter(Mline.astype(np.float32), k)
            hm = np.where(Mline, num / np.maximum(den, 1e-6), h)
            idx = ndimage.distance_transform_edt(~Mline, return_distances=False, return_indices=True)
            near = hm[tuple(idx)]
            dist = ndimage.distance_transform_edt(~Mline) * s
            lv = (P | D) & (dist <= 8.0)
            h[lv] = near[lv]
        ramp = np.array(self.meta['ramp'], np.float32)[:8]
        dark = int(np.argmin(np.abs(ramp - ramp.mean(1, keepdims=True)).sum(1) * 0.5 + ramp.mean(1)))   # (the darkest, greyest)
        cov[P] = (ROCK << 4) | dark
        cls = cov >> 4
        cov[D & (cls != WATER)] = (BARE << 4) | (cov[D & (cls != WATER)] & 15)

    # THE COARSE LEVELS FROM ONE MOSAIC (2026-11-11, the first live run: the engine reads the whole map's 16 and 32 m
    # ground at the start, one tile after another -- each made from scratch opened a few remote photos, ~10 s a tile,
    # 17 minutes before a frame): the whole map at 8 m ONCE -- the 10 m DEM, every photo read through its own overviews
    # into its own part of the grid -- kept on disk; the 8 / 16 / 32 m tiles are cut from it (2 x 2 and 4 x 4 means)
    CS, CPAD = 8.0, 1400.0                                   # (the pad: the last tiles of a level run ~1 km past the map)

    def coarse(self):
        if getattr(self, '_coarse', None) is not None:
            return self._coarse
        with self.lock('coarse'):
            if getattr(self, '_coarse', None) is not None:
                return self._coarse
            p = os.path.join(self.dir, 'coarse8d.npz')
            if os.path.exists(p):
                z = np.load(p)
                self._coarse = (z['h'], z['c'])
                return self._coarse
            t0 = time.time()
            from affine import Affine
            from rasterio.warp import Resampling
            S = self.CS
            n = int(math.ceil((self.W + 2 * self.CPAD) / S))
            e0, n1 = self.ce - self.W / 2.0 - self.CPAD, self.cn + self.W / 2.0 + self.CPAD
            from scipy import ndimage
            n32 = int(math.ceil(n / 4.0))
            h32 = self.heights(4 * S, e0, n1, n32, coarse_only=True)
            h = ndimage.zoom(h32, 4, order=1)[:n, :n].astype(np.float32)
            if h.shape[0] < n:
                h = np.pad(h, ((0, n - h.shape[0]), (0, n - h.shape[1])), mode='edge')
            c = np.zeros((n, n, 4), np.uint8)
            from pyproj import Transformer
            fromLL = Transformer.from_crs('EPSG:4326', self.crs, always_xy=True)
            # (THE PHOTOS 8 AT ONCE: 76 remote opens one after another were most of the time -- each a few round trips
            #  to Azure before a pixel; the pixels themselves, at the 19.2 m overview, are ~25 MB in all)
            import concurrent.futures
            import rasterio

            def one(f):
                bb = f['bb']
                xs, ys = fromLL.transform([bb[0], bb[2], bb[0], bb[2]], [bb[1], bb[1], bb[3], bb[3]])
                c0, c1 = max(0, int((min(xs) - e0) / S) - 2), min(n, int((max(xs) - e0) / S) + 3)
                r0, r1 = max(0, int((n1 - max(ys)) / S) - 2), min(n, int((n1 - min(ys)) / S) + 3)
                if c1 <= c0 or r1 <= r0:
                    return None
                sub = np.full((r1 - r0, c1 - c0, 4), np.nan, np.float32)
                with rasterio.Env(**GDAL_ENV):
                    self.warp_into(f['url'] + '?' + self.naip_token(), sub, Affine(S, 0, e0 + c0 * S, 0, -S, n1 - r0 * S), S,
                                   [1, 2, 3, 4], Resampling.bilinear, kmin=32.0)
                return r0, r1, c0, c1, sub
            with concurrent.futures.ThreadPoolExecutor(8) as ex:
                for got in ex.map(one, self.meta['naip']):
                    if got is None:
                        continue
                    r0, r1, c0, c1, sub = got
                    ok = np.isfinite(sub[..., 0]) & (sub[..., 0] > 0) & (c[r0:r1, c0:c1, 0] == 0)
                    c[r0:r1, c0:c1][ok] = np.clip(sub[ok], 1, 255).astype(np.uint8)
            np.savez(p, h=h, c=c)
            for d in range(3, KLEVELS):
                for k in range(self.tilesX(d) ** 2):
                    try:
                        os.remove(os.path.join(self.dir, 'tiles', '%d.bin' % (self.levelFirst[d] + k)))
                    except OSError:
                        pass
            log('the coarse mosaic: %d x %d at %.0f m, %.0f%% under a photo, in %.0f s' % (n, n, S, 100.0 * (c[..., 0] > 0).mean(), time.time() - t0))
            self._coarse = (h, c)
            return self._coarse

    def coarse_grid(self, s, e0, n1, n):
        """heights and R G B NIR (NaN: none) on an n x n grid of s m (8, 16, 32) cut from the mosaic"""
        H, Cm = self.coarse()
        S, k = self.CS, int(round(s / self.CS))
        me0, mn1 = self.ce - self.W / 2.0 - self.CPAD, self.cn + self.W / 2.0 + self.CPAD
        c0, r0 = int(round((e0 - me0) / S)), int(round((mn1 - n1) / S))
        N = H.shape[0]
        ci = np.clip(np.arange(c0, c0 + n * k), 0, N - 1)
        ri = np.clip(np.arange(r0, r0 + n * k), 0, N - 1)
        h = H[np.ix_(ri, ci)].reshape(n, k, n, k).mean(axis=(1, 3))
        c = Cm[np.ix_(ri, ci)].astype(np.float32)
        c[c[..., 0] == 0] = np.nan
        with np.errstate(all='ignore'):
            c = np.nanmean(c.reshape(n, k, n, k, 4), axis=(1, 3))
        return h.astype(np.float32), c.astype(np.float32)

    def make_tile(self, d, tx, ty, want_preview=False):
        from scipy import ndimage
        s = float(1 << d)
        M = 6                                                # (a margin: the blur, the slope, the flat test)
        n = KTILE + 2 * M
        a0, b0 = tx * KTILE - M, ty * KTILE - M
        e0 = self.ce + a0 * s - self.W / 2.0
        n1 = self.cn - (b0 * s - self.W / 2.0)
        if s >= self.CS:
            h, rgbn = self.coarse_grid(s, e0, n1, n)
        else:
            h = self.heights(s, e0, n1, n)
            rgbn = self.photo(s, e0, n1, n)
        cov = classify(h, rgbn, s, self.meta['lum'], self.meta['ramp'])
        self.burn_roads(h, cov, s, e0, n1, n)
        h, cov = h[M:-M, M:-M], cov[M:-M, M:-M]
        hq = np.clip(np.round((h - self.meta['datum']) * 10.0), 0, 65535).astype('<u2')
        if want_preview:
            return hq, cov, rgbn[M:-M, M:-M]
        return hq.tobytes() + cov.astype(np.uint8).tobytes()

    # ------------------------------------------------------------------------------------------- THE TREES
    def surveys(self):
        if getattr(self, '_surveys', None) is not None:
            return self._surveys
        rp = os.path.join(os.path.dirname(self.dir), 'resources.geojson')
        local = os.path.join(ROOT, 'source', 'twin', 'resources.geojson')
        if not os.path.exists(rp):
            if os.path.exists(local):
                import shutil
                shutil.copy(local, rp)
            else:
                open(rp, 'wb').write(get(RESOURCES))
        from shapely.geometry import shape, box
        w, s, e, n = self.bboxLL(500)
        mb = box(w, s, e, n)
        out = []
        for f in json.load(open(rp))['features']:
            g = shape(f['geometry'])
            if g.intersects(mb):
                dens = float(f['properties'].get('count', 0)) / max(g.area, 1e-9)
                out.append((f['properties']['name'], g, dens))
        out.sort(key=lambda t: -t[2])                      # (the densest first)
        self._surveys = out
        log('lidar: %d surveys meet the map (%s)' % (len(out), ', '.join(t[0] for t in out[:4])))
        return out

    # THE SURVEY'S INDEX ON DISK (2026-11-11: a square's first lidar was 60 s for 15 MB -- its EPT hierarchy pages
    # fetched one after another, and again every run): kept in livecache/ept/<survey>.json, the pages fetched 8 at once
    def ept_info(self, name):
        with self.eptMu:
            if name not in self.ept:
                d = os.path.join(os.path.dirname(self.dir), 'ept')
                os.makedirs(d, exist_ok=True)
                fp = os.path.join(d, name + '.json')
                if os.path.exists(fp):
                    z = json.load(open(fp))
                    self.ept[name] = (z['info'], z['H'])
                else:
                    self.ept[name] = (json.loads(get(EPT % name + 'ept.json')), dict(json.loads(get(EPT % name + 'ept-hierarchy/0-0-0-0.json'))))
            return self.ept[name]

    def ept_save(self, name):
        with self.eptMu:
            info, H = self.ept[name]
            fp = os.path.join(os.path.dirname(self.dir), 'ept', name + '.json')
            json.dump({'info': info, 'H': H}, open(fp + '.part', 'w'))
            os.replace(fp + '.part', fp)

    def lidar(self, name, mbox, target=None):
        """the survey's returns in a Mercator box, coarse levels first, until TARGET_PTS a m2 (in the box's ground area)"""
        import concurrent.futures
        import laspy
        info, H = self.ept_info(name)
        b = info['bounds']
        span = b[3] - b[0]
        nodes, frontier = [], ['0-0-0-0']
        newPages = False
        while frontier:
            need = [k for k in frontier if H.get(k) == -1]
            if need:
                with concurrent.futures.ThreadPoolExecutor(8) as ex:
                    pages = list(ex.map(lambda k: json.loads(get(EPT % name + 'ept-hierarchy/' + k + '.json')), need))
                with self.eptMu:
                    for k, page in zip(need, pages):
                        H.update(page)
                newPages = True
            nxt = []
            for k in frontier:
                dd, x, y, z = map(int, k.split('-'))
                sz = span / (1 << dd)
                nx0, ny0 = b[0] + x * sz, b[1] + y * sz
                if nx0 > mbox[2] or nx0 + sz < mbox[0] or ny0 > mbox[3] or ny0 + sz < mbox[1]:
                    continue
                if H.get(k, 0) > 0:
                    nodes.append((dd, k))
                for dx in (0, 1):
                    for dy in (0, 1):
                        for dz in (0, 1):
                            ck = '%d-%d-%d-%d' % (dd + 1, 2 * x + dx, 2 * y + dy, 2 * z + dz)
                            if ck in H:
                                nxt.append(ck)
            frontier = nxt
        if newPages:
            self.ept_save(name)
        area = (mbox[2] - mbox[0]) * (mbox[3] - mbox[1]) * self.kMerc ** 2   # (Mercator m2 -> ground m2)
        X, Y, Z, C = [], [], [], []
        got = 0

        def dec(k):
            data = get(EPT % name + 'ept-data/' + k + '.laz')
            with laspy.open(io.BytesIO(data), laz_backend=laspy.LazBackend.Lazrs) as r:
                p = r.read()
            x, y = np.asarray(p.x), np.asarray(p.y)
            m = (x >= mbox[0]) & (x <= mbox[2]) & (y >= mbox[1]) & (y <= mbox[3])
            return x[m], y[m], np.asarray(p.z, np.float32)[m], np.asarray(p.classification, np.uint8)[m]
        with concurrent.futures.ThreadPoolExecutor(8) as ex:
            for lv in sorted(set(dd for dd, _ in nodes)):
                for x, y, z, c in ex.map(dec, [k for dd, k in nodes if dd == lv]):
                    X.append(x), Y.append(y), Z.append(z), C.append(c)
                    got += len(x)
                if got / max(area, 1.0) >= (target or TARGET_PTS):
                    break
        if not X:
            return None
        return np.concatenate(X), np.concatenate(Y), np.concatenate(Z), np.concatenate(C)

    def square_coarse(self, i, j):
        p = os.path.join(self.dir, 'lod', '%d_%d.vbtrees' % (i, j))
        if os.path.exists(p):
            return open(p, 'rb').read()
        fine = os.path.join(self.dir, 'trees', '%d_%d.vbtrees' % (i, j))
        if os.path.exists(fine):                             # (the fine one is here already: it will do)
            return open(fine, 'rb').read()
        with self.lock(('c', i, j)):
            if os.path.exists(p):
                return open(p, 'rb').read()
            t0 = time.time()
            recs = self.make_square(i, j, coarse=True)
            b = b'VBTREE1\0' + struct.pack('<i', len(recs)) + np.asarray(recs, np.float32).reshape(-1).tobytes()
            open(p + '.part', 'wb').write(b)
            os.replace(p + '.part', p)
            log('square %d,%d COARSE: %d trees in %.1f s' % (i, j, len(recs), time.time() - t0))
            return b

    def square(self, i, j, shrubs=False):
        """the 1 km square (i, j)'s VBTREE1 bytes, its trees or its shrubs -- made (both at once, off one read of the
        lidar), or from the disk"""
        sub = 'shrubs' if shrubs else 'trees'
        p = os.path.join(self.dir, sub, '%d_%d.vbtrees' % (i, j))
        if os.path.exists(p):
            return open(p, 'rb').read()
        with self.lock(('s', i, j)):
            if os.path.exists(p):
                return open(p, 'rb').read()
            t0 = time.time()
            trees, shr = self.make_square(i, j)[:2]
            for sd, recs in (('trees', trees), ('shrubs', shr)):
                q = os.path.join(self.dir, sd, '%d_%d.vbtrees' % (i, j))
                b = b'VBTREE1\0' + struct.pack('<i', len(recs)) + np.asarray(recs, np.float32).reshape(-1).tobytes()
                open(q + '.part', 'wb').write(b)
                os.replace(q + '.part', q)
            log('square %d,%d: %d trees, %d shrubs made in %.1f s' % (i, j, len(trees), len(shr), time.time() - t0))
            return open(p, 'rb').read()

    # KEEPING AHEAD (user 2026-11-11: "Im seeing trees are missing here" -- the engine asks for one square at a time and
    # waits on each): every square asked for puts the squares round it, within the reach, in a queue that three workers
    # make nearest-first (the queue made again round the newest ask), so the engine's next asks are the disk's
    def ahead(self, i, j):
        import heapq
        if not hasattr(self, 'aheadQ'):
            self.aheadQ, self.aheadMu = [], threading.Condition()
            for _ in range(3):
                threading.Thread(target=self.ahead_work, daemon=True).start()
        R = int(math.ceil(REACH_M / SECT))
        nsq = int(math.ceil(self.W / SECT))
        want = []
        for dj in range(-R, R + 1):
            for di in range(-R, R + 1):
                a, b = i + di, j + dj
                d = math.hypot(di, dj) * SECT
                if not (0 <= a < nsq and 0 <= b < nsq and d <= REACH_M + SECT):
                    continue
                fine = d <= FINE_M
                if os.path.exists(os.path.join(self.dir, 'trees', '%d_%d.vbtrees' % (a, b))):
                    continue
                if not fine and os.path.exists(os.path.join(self.dir, 'lod', '%d_%d.vbtrees' % (a, b))):
                    continue
                want.append((d, a, b, fine))
        with self.aheadMu:
            self.aheadQ = want
            heapq.heapify(self.aheadQ)
            self.aheadMu.notify_all()

    def ahead_work(self):
        import heapq
        import rasterio
        while True:
            with self.aheadMu:
                while not self.aheadQ:
                    self.aheadMu.wait()
                _, a, b, fine = heapq.heappop(self.aheadQ)
            try:
                with rasterio.Env(**GDAL_ENV):
                    self.square(a, b) if fine else self.square_coarse(a, b)
            except Exception as e:
                log('ahead %d,%d failed: %s' % (a, b, e))

    def make_square(self, i, j, coarse=False):
        """(coarse: the LIDAR LOD -- the trees of a square further than FINE_M, found off COARSE_PTS returns a m2 on a
        2 m canopy grid; no shrubs, they are drawn to 446 m only)"""
        from scipy import ndimage
        half = (self.W - 1) / 2.0                           # (records are in the DEM's sample grid: world + (w - 1) / 2)
        MG = 12
        n = SECT + 2 * MG
        # the square's NW corner (with its margin) in UTM: x_rec = E - ce + half, z_rec = cn - N + half
        e0 = i * SECT - half + self.ce - MG
        n1 = self.cn - (j * SECT - half) + MG
        lon, lat = self.toLL.transform(e0 + n / 2, n1 - n / 2)
        from shapely.geometry import Point
        pt = Point(lon, lat)
        surv = [s for s in self.surveys() if s[1].contains(pt)]
        if not surv:
            return [], []
        g = self.heights(1.0, e0, n1, n)
        # (the photo only says "bare rock, not a crown" here: at 4 m, through its overviews -- at 1 m it was 33 s of a
        #  square's 100 on a 1 MB/s line)
        ph = self.photo(4.0, e0, n1, int(math.ceil(n / 4.0)))
        ndvi = (ph[..., 3] - ph[..., 0]) / (ph[..., 3] + ph[..., 0] + 1e-3)
        mx_, my_ = self.toMerc.transform([e0, e0 + n], [n1 - n, n1])
        pts = self.lidar(surv[0][0], (min(mx_), min(my_), max(mx_), max(my_)), COARSE_PTS if coarse else None)
        if pts is None:
            return [], []
        if coarse:
            return self.coarse_trees(pts, g, ndvi, e0, n1, n, MG, half), []
        X, Y, Z, C = pts
        E, N = self.fromMerc.transform(X, Y)
        E, N = np.asarray(E), np.asarray(N)
        ci = np.clip(((E - e0)).astype(int), 0, n - 1)        # column (east)
        rj = np.clip(((n1 - N)).astype(int), 0, n - 1)        # row (south)
        hag = Z - g[rj, ci]
        labelled = np.isin(C, [3, 4, 5]).any()
        veg = np.isin(C, [3, 4, 5]) if labelled else (~np.isin(C, [2, 7, 9, 17, 18])) & (hag > 1.0)
        veg &= (hag > 0.5) & (hag < 80.0)
        chm = np.zeros((n, n), np.float32)
        np.maximum.at(chm, (rj[veg], ci[veg]), hag[veg])
        chs = ndimage.gaussian_filter(chm, 1.0)
        can = chs > 2.0
        isp = can & (chs > 3.5) & (((chs >= ndimage.maximum_filter(chs, 3)) & (chs < 15)) | ((chs >= ndimage.maximum_filter(chs, 5)) & (chs >= 15)))
        shrubs = self.shrubs_of(rj, ci, hag, veg, chm, ndvi, e0, n1, MG, half)
        mk, nt = ndimage.label(isp)
        if not nt:
            return [], shrubs
        mk = mk.astype(np.int32)
        mk[~can] = -1
        seg = ndimage.watershed_ift((np.clip(70.0 - chs, 0, 70) * 900).astype(np.uint16), mk)
        seg[~can] = 0
        seg[seg < 0] = 0
        idx = np.arange(1, nt + 1)
        area = ndimage.sum(np.ones_like(chs), seg, idx)
        hmax = ndimage.maximum(chm, seg, idx)
        tops = ndimage.center_of_mass(isp, mk.clip(0), idx)
        recs = []
        for t in range(nt):
            h = float(hmax[t])
            if not np.isfinite(h) or h < 3.0 or h > 75.0 or area[t] < 1.0:
                continue
            r0, c0 = tops[t]
            if not (MG <= c0 < MG + SECT and MG <= r0 < MG + SECT):
                continue                                     # (the margin's: its own square has it)
            nd = ndvi[min(int(r0) // 4, ndvi.shape[0] - 1), min(int(c0) // 4, ndvi.shape[1] - 1)]
            if np.isfinite(nd) and nd < 0.05:
                continue                                     # (the photo says bare: a rock face, a roof)
            if h > self.maxTree:
                continue
            if h > 35.0:   # (a tall crown on ground steeper than 45 deg: a cliff's returns)
                rr_, cc_ = min(max(int(r0), 1), g.shape[0] - 2), min(max(int(c0), 1), g.shape[1] - 2)
                gr_ = math.hypot(g[rr_, cc_ + 1] - g[rr_, cc_ - 1], g[rr_ + 1, cc_] - g[rr_ - 1, cc_]) / 2.0
                if gr_ > 1.0:
                    continue
            rad = float(np.clip(math.sqrt(area[t] / math.pi), 0.6, 12.0))
            E_ = e0 + c0 + 0.5
            N_ = n1 - r0 - 0.5
            recs.append((E_ - self.ce + half, self.cn - N_ + half, h, rad))
        return recs, shrubs

    def coarse_trees(self, pts, g, ndvi, e0, n1, n, MG, half):
        """a far square's trees: the canopy's top on a 2 m grid (the thin lidar's returns), its crown tops and crowns as
        make_square's, in 2 m cells"""
        from scipy import ndimage
        X, Y, Z, C = pts
        E, N = self.fromMerc.transform(X, Y)
        E, N = np.asarray(E), np.asarray(N)
        c1 = np.clip((E - e0).astype(int), 0, n - 1)
        r1 = np.clip((n1 - N).astype(int), 0, n - 1)
        hag = Z - g[r1, c1]
        labelled = np.isin(C, [3, 4, 5]).any()
        veg = np.isin(C, [3, 4, 5]) if labelled else (~np.isin(C, [2, 7, 9, 17, 18])) & (hag > 1.0)
        veg &= (hag > 0.5) & (hag < 80.0)
        m2 = (n + 1) // 2
        chm = np.zeros((m2, m2), np.float32)
        np.maximum.at(chm, (r1[veg] // 2, c1[veg] // 2), hag[veg])
        chs = ndimage.gaussian_filter(chm, 0.7)
        can = chs > 2.0
        isp = can & (chs > 3.5) & (chs >= ndimage.maximum_filter(chs, 3))
        mk, nt = ndimage.label(isp)
        if not nt:
            return []
        mk = mk.astype(np.int32)
        mk[~can] = -1
        seg = ndimage.watershed_ift((np.clip(70.0 - chs, 0, 70) * 900).astype(np.uint16), mk)
        seg[~can] = 0
        seg[seg < 0] = 0
        idx = np.arange(1, nt + 1)
        area = ndimage.sum(np.ones_like(chs), seg, idx) * 4.0
        hmax = ndimage.maximum(chm, seg, idx)
        tops = ndimage.center_of_mass(isp, mk.clip(0), idx)
        out = []
        for t in range(nt):
            h = float(hmax[t])
            if not np.isfinite(h) or h < 3.0 or h > 75.0:
                continue
            r0, c0 = tops[t][0] * 2 + 1, tops[t][1] * 2 + 1
            if not (MG <= c0 < MG + SECT and MG <= r0 < MG + SECT):
                continue
            nd = ndvi[min(int(r0) // 4, ndvi.shape[0] - 1), min(int(c0) // 4, ndvi.shape[1] - 1)]
            if np.isfinite(nd) and nd < 0.05:
                continue
            if h > self.maxTree:
                continue
            if h > 35.0:   # (a tall crown on ground steeper than 45 deg: a cliff's returns)
                rr_, cc_ = min(max(int(r0), 1), g.shape[0] - 2), min(max(int(c0), 1), g.shape[1] - 2)
                gr_ = math.hypot(g[rr_, cc_ + 1] - g[rr_, cc_ - 1], g[rr_ + 1, cc_] - g[rr_ - 1, cc_]) / 2.0
                if gr_ > 1.0:
                    continue
            rad = float(np.clip(math.sqrt(area[t] / math.pi), 0.8, 12.0))
            E_, N_ = e0 + c0 + 0.5, n1 - r0 - 0.5
            out.append((E_ - self.ce + half, self.cn - N_ + half, h, rad))
        return out

    def shrubs_of(self, rj, ci, hag, veg, chm, ndvi, e0, n1, MG, half):
        """THE SHRUBS (run.bat's lidar shrubs, drawn to 446 m): low vegetation, 0.3-3 m, on a 1 m grid, where no crown
        over 3 m stands within a metre -- each patch of it a shrub at its highest point, its height and radius"""
        from scipy import ndimage
        n = chm.shape[0]
        low = veg & (hag >= 0.3) & (hag <= 3.0)
        sh = np.zeros((n, n), np.float32)
        np.maximum.at(sh, (rj[low], ci[low]), hag[low])
        under = ndimage.maximum_filter(chm, 3) > 3.0
        m = (sh > 0.3) & ~under
        lab, k = ndimage.label(m)
        if not k:
            return []
        idx = np.arange(1, k + 1)
        area = ndimage.sum(np.ones_like(sh), lab, idx)
        hmx = ndimage.maximum(sh, lab, idx)
        pos = ndimage.maximum_position(sh, lab, idx)
        out = []
        for t in range(k):
            r0, c0 = pos[t]
            if not (MG <= c0 < n - MG and MG <= r0 < n - MG) or area[t] < 1:
                continue
            nd = ndvi[min(int(r0) // 4, ndvi.shape[0] - 1), min(int(c0) // 4, ndvi.shape[1] - 1)]
            if np.isfinite(nd) and nd < 0.05:
                continue
            E_, N_ = e0 + c0 + 0.5, n1 - r0 - 0.5
            out.append((E_ - self.ce + half, self.cn - N_ + half, float(hmx[t]), float(np.clip(math.sqrt(area[t] / math.pi), 0.3, 3.0))))
        return out

    # ------------------------------------------------------------------------------------------- THE SMALL FILES
    def evt(self):
        p = os.path.join(self.dir, self.name + '.vbevt')
        if os.path.exists(p):
            return open(p, 'rb').read()
        CELL = 30.0
        px = int(round(self.W / CELL))
        x0 = -self.W / 2.0
        e0, n1 = self.ce + x0, self.cn - x0
        grid = np.zeros((px, px), np.int16)
        parts = (px + 1999) // 2000
        step = (px + parts - 1) // parts
        import rasterio
        for qy in range(parts):
            for qx in range(parts):
                c0, c1 = qx * step, min(px, (qx + 1) * step)
                r0, r1 = qy * step, min(px, (qy + 1) * step)
                q = {'bbox': '%.3f,%.3f,%.3f,%.3f' % (e0 + c0 * CELL, n1 - r1 * CELL, e0 + c1 * CELL, n1 - r0 * CELL),
                     'bboxSR': 26900 + self.zone, 'imageSR': 26900 + self.zone, 'size': '%d,%d' % (c1 - c0, r1 - r0),
                     'format': 'tiff', 'pixelType': 'S16', 'noData': -9999, 'interpolation': 'RSP_NearestNeighbor', 'f': 'image'}
                data = get(LFPS + '?' + urllib.parse.urlencode(q), timeout=300)
                with rasterio.MemoryFile(data) as mf, mf.open() as ds:
                    grid[r0:r1, c0:c1] = ds.read(1)[:r1 - r0, :c1 - c0]
        b = b'VBEVT1\0\0' + struct.pack('<ii3f', px, px, x0, x0, CELL) + grid.astype('<i2').tobytes()
        open(p, 'wb').write(b)
        log('species: LANDFIRE %d x %d at 30 m' % (px, px))
        return b

    def vbplace(self):
        pl = self.pl
        lines = ['# a LIVE map (tools/livemap.py %s): made from the public data on this PC as it is walked' % VER,
                 'name      %s' % pl['name'], 'snowline  %s' % pl.get('snowline', 3000), 'desert    %d' % pl.get('desert', 0),
                 'lake      %d' % pl.get('lake', 0)]
        if pl.get('home'):
            lines.append('home      %s %s %s' % tuple(pl['home']))
        if pl.get('rock'):
            lines.append('rock      %s' % pl['rock'])
        return ('\n'.join(lines) + '\n').encode()

    def idx(self, shrubs=False):
        """(densest: run.bat's own regions' -- tahoe80CC: 559 crowns a hectare, 838 shrubs -- as a 256 m region's, so the
        engine sizes the same draw distances: trees 5125 m, shrubs 446 m)"""
        nsq = int(math.ceil(self.W / SECT))
        rows = ''.join('%d %d 0\n' % (i, j) for j in range(nsq) for i in range(nsq))
        dens = int(round((838 if shrubs else 559) * 6.5536))
        return ('VBSECT1\nsection %d\ndensest %d\n' % (SECT, dens) + rows).encode()

    def manifest(self):
        files = {self.name + '.vbplace': self.vbplace(), self.name + '.vbevt': self.evt(), self.name + '.vbtrees.idx': self.idx(),
                 self.name + '.vbshrubs.idx': self.idx(shrubs=True)}
        lines = ['%s %d %s\n' % (k, len(v), hashlib.sha1(v).hexdigest()) for k, v in sorted(files.items())]
        lid = hashlib.sha1(('%s %s %s %d %.1f' % (VER, self.name, self.ce, self.W, self.meta['datum'])).encode()).hexdigest()
        lines.append('%s.vbtile %d %s\n' % (self.name, self.fileBytes, lid))
        nsq = int(math.ceil(self.W / SECT))
        for j in range(nsq):
            for i in range(nsq):
                lines.append('%s.vbtrees.sec/%d_%d.vbtrees 0 %s-%s\n' % (self.name, i, j, VER, lid[:10]))
                lines.append('%s.vbshrubs.sec/%d_%d.vbtrees 0 %s-%s\n' % (self.name, i, j, VER, lid[:10]))
                lines.append('%s.vbtrees.lod/%d_%d.vbtrees 0 %s-c%s\n' % (self.name, i, j, VER, lid[:9]))
        self.small = files
        return ''.join(lines).encode()


# ======================================================================================================= the rules
def kmeans8(samp):
    """geobake's ramp: 8 colours, seeded at brightness quantiles, 12 rounds, ordered by membership"""
    s = np.asarray(samp, np.float32)
    s = s[np.argsort(s.sum(1))]
    cen = np.stack([s[min(len(s) - 1, (2 * c + 1) * len(s) // 16)] for c in range(8)])
    for _ in range(12):
        lab = np.argmin(((s[:, None, :] - cen[None]) ** 2).sum(-1), 1)
        for c in range(8):
            if (lab == c).any():
                cen[c] = s[lab == c].mean(0)
    cnt = np.bincount(lab, minlength=8)
    return [[int(round(v)) for v in cen[c]] for c in np.argsort(-cnt)]


def classify(h, rgbn, step, lumThr, ramp):
    """geobake.cpp's cover rules, a tile at a time: class << 4 | the nearest of the eight ground colours"""
    from scipy import ndimage
    n = h.shape[0]
    got = np.isfinite(rgbn[..., 0])
    gotN = got & np.isfinite(rgbn[..., 3])
    r, g, b, q = [np.nan_to_num(rgbn[..., c]) for c in range(4)]
    mx, mn = np.maximum(np.maximum(r, g), b), np.minimum(np.minimum(r, g), b)
    k = max(1, int(round(9.0 / step)) | 1)
    br, bg, bb = [ndimage.uniform_filter(c, k) for c in (r, g, b)]
    lumb = 0.3 * br + 0.55 * bg + 0.15 * bb
    gy, gx = np.gradient(h, step)
    grade = np.hypot(gx, gy)
    rng = ndimage.maximum_filter(h, 5) - ndimage.minimum_filter(h, 5)
    flat, flatW = rng < 0.02, rng < 0.10
    nd = np.where(q + r > 0, (q - r) / (q + r + 1e-6), 0.0)
    ndb = ndimage.uniform_filter(nd, k)
    green = (g > r + 3) & (g >= b)
    # (TWO RULES TIGHTENED FOR THE MOUNTAINS, 2026-11-11, Washington Pass's first tile: the "brightest fifth is open ground"
    #  luminance came out 176 where a third of the map is bare granite, and the visitor centre's car park went FOREST --
    #  a forest is also GREEN IN THE INFRARED (its blurred NDVI), and the threshold no brighter than 135; and the car
    #  park's shaded asphalt went WATER on "flat and dark" -- water is black in the near infrared too, asphalt is not)
    lumThr = min(lumThr, 135.0)
    forestNd = np.where(gotN, ndb > 0.15, True)
    darkNir = np.where(gotN, q < 60, True)
    conds = [flat & (mx < 110) & darkNir,
             flatW & gotN & (nd < 0.05),
             (b > r + 12) & (b >= g) & (mx < 150) & (grade < 0.02),
             (mn > 210) & (mx - mn < 25) & (h > 3500),
             (bg + 1 >= br) & (lumb < lumThr) & forestNd,
             grade > 1.19,
             mx < 40,
             (nd < 0.06) & (mx - mn < 22) & ~green,
             nd < 0.06,
             nd < 0.20]
    c = np.select(conds, [WATER, WATER, WATER, SNOW, FOREST, ROCK, DRY, ROCK, BARE, DRY], default=MEADOW).astype(np.uint8)
    c = np.where(got, c, np.where(flat, WATER, np.where(grade > 1.19, ROCK, MEADOW))).astype(np.uint8)
    # a speck of "land" on the water is water (5+ of 8 neighbours water within 5 cm), four passes
    for _ in range(4):
        wet = np.zeros((n, n), np.int32)
        W_ = c == WATER
        for dj in (-1, 0, 1):
            for di in (-1, 0, 1):
                if di or dj:
                    sh = np.roll(np.roll(W_, dj, 0), di, 1) & (np.abs(np.roll(np.roll(h, dj, 0), di, 1) - h) < 0.05)
                    wet += sh
        c = np.where(~W_ & (wet >= 5), WATER, c).astype(np.uint8)
    rp = np.array(ramp, np.float32)[:8]
    rgb = np.stack([r, g, b], -1)
    best = np.argmin(((rgb[:, :, None, :] - rp[None, None]) ** 2).sum(-1), -1).astype(np.uint8)
    return (c << 4) | np.where(got, best, 0).astype(np.uint8)


# ======================================================================================================= THE SERVER
def serve(M, port):
    import rasterio
    with rasterio.Env(**GDAL_ENV):
        M.coarse()
        M.roads()
    # ...AND EVERY COARSE TILE (8 / 16 / 32 m) MADE BEFORE THE FIRST REQUEST: the engine reads those levels whole at the
    # start, one at a time -- from the mosaic they are ~0.2 s each, made here 8 at once (kept: a second launch has them)
    import concurrent.futures
    todo = [M.levelFirst[d] + k for d in range(3, KLEVELS) for k in range(M.tilesX(d) ** 2)
            if not os.path.exists(os.path.join(M.dir, 'tiles', '%d.bin' % (M.levelFirst[d] + k)))]
    if todo:
        t0 = time.time()

        def one(r):
            with rasterio.Env(**GDAL_ENV):
                M.record(r)
        with concurrent.futures.ThreadPoolExecutor(8) as ex:
            list(ex.map(one, todo))
        log('%d coarse tiles made in %.0f s' % (len(todo), time.time() - t0))
    man = M.manifest()
    hdr = M.header()
    log('serving %s at http://127.0.0.1:%d/maps/%s/ -- %.1f GB of ground (made as asked), %d tree squares' % (
        M.name, port, M.name, M.fileBytes / 1e9, int(math.ceil(M.W / SECT)) ** 2))

    class H(http.server.BaseHTTPRequestHandler):
        protocol_version = 'HTTP/1.1'

        def log_message(self, *a):
            pass

        def send(self, code, body, extra=None):
            self.send_response(code)
            self.send_header('Content-Type', 'application/octet-stream')
            self.send_header('Content-Length', str(len(body)))
            for k, v in (extra or {}).items():
                self.send_header(k, v)
            self.end_headers()
            self.wfile.write(body)

        def do_GET(self):
            try:
                with rasterio.Env(**GDAL_ENV):
                    self.route()
            except Exception as e:
                import traceback
                log('ERROR %s: %s' % (self.path, e))
                traceback.print_exc()
                try:
                    self.send(500, str(e).encode())
                except Exception:
                    pass

        def route(self):
            p = urllib.parse.unquote(self.path.split('?', 1)[0])
            pre = '/maps/%s/' % M.name
            if not p.startswith(pre):
                return self.send(404, b'not this map')
            f = p[len(pre):]
            if f == 'manifest.txt':
                return self.send(200, man)
            if f in M.small:
                return self.send(200, M.small[f])
            if f.startswith(M.name + '.vbtrees.lod/'):
                i, j = map(int, os.path.basename(f).split('.')[0].split('_'))
                M.ahead(i, j)
                return self.send(200, M.square_coarse(i, j))
            if f.startswith(M.name + '.vbtrees.sec/') or f.startswith(M.name + '.vbshrubs.sec/'):
                i, j = map(int, os.path.basename(f).split('.')[0].split('_'))
                M.ahead(i, j)
                return self.send(200, M.square(i, j, shrubs=f.startswith(M.name + '.vbshrubs.sec/')))
            if f == M.name + '.vbtile':
                rg = self.headers.get('Range', '')
                if not rg.startswith('bytes='):
                    return self.send(416, b'ranges only')
                a, b = [int(v) for v in rg[6:].split('-')]
                out = bytearray()
                at = a
                while at <= b:
                    if at < 128:
                        chunk, base = hdr, 0
                    else:
                        r = None
                        for d in range(KLEVELS - 1, -1, -1):
                            if at >= M.levelBase[d]:
                                k = (at - M.levelBase[d]) // KREC
                                r = M.levelFirst[d] + k
                                base = M.levelBase[d] + k * KREC
                                break
                        chunk = M.record(r)
                    take = chunk[at - base:min(len(chunk), b + 1 - base)]
                    out += take
                    at += len(take)
                    if not take:
                        break
                return self.send(206, bytes(out), {'Content-Range': 'bytes %d-%d/%d' % (a, b, M.fileBytes)})
            return self.send(404, b'no such file')

    class S(socketserver.ThreadingMixIn, http.server.HTTPServer):
        daemon_threads = True
        allow_reuse_address = False
    S(('127.0.0.1', port), H).serve_forever()


def main():
    place = arg('--place', 'wapass')
    km = int(arg('--km', '40'))
    import rasterio
    M = Map(place, km)
    with rasterio.Env(**GDAL_ENV):
        M.setup()
    cmd = sys.argv[1] if len(sys.argv) > 1 else 'serve'
    if cmd == 'serve':
        serve(M, int(arg('--port', '8766')))
    elif cmd == 'tile':
        d, tx, ty = map(int, sys.argv[2:5])
        with rasterio.Env(**GDAL_ENV):
            t0 = time.time()
            hq, cov, rgb = M.make_tile(d, tx, ty, want_preview=True)
            log('tile L%d %d,%d in %.1f s: heights %.1f..%.1f m ASL, classes %s' % (
                d, tx, ty, time.time() - t0, hq.min() / 10 + M.meta['datum'], hq.max() / 10 + M.meta['datum'],
                dict(zip(*[v.tolist() for v in np.unique(cov >> 4, return_counts=True)]))))
            from PIL import Image
            pal = np.array([[0, 0, 0], [40, 90, 40], [150, 190, 90], [150, 150, 150], [255, 255, 255], [40, 80, 200], [170, 130, 90], [200, 180, 110]], np.uint8)
            hs = ((hq.astype(np.float32) - hq.min()) / max(1, hq.max() - hq.min()) * 255).astype(np.uint8)
            img = np.concatenate([np.nan_to_num(rgb[..., :3]).clip(0, 255).astype(np.uint8), pal[cov >> 4], np.stack([hs] * 3, -1)], 1)
            out = arg('--png')
            if out:
                Image.fromarray(img).save(out)
    elif cmd == 'square':
        i, j = map(int, sys.argv[2:4])
        with rasterio.Env(**GDAL_ENV):
            t0 = time.time()
            recs, shr = M.make_square(i, j, coarse='--coarse' in sys.argv)
            log('  and %d shrubs' % len(shr))
            hs = [r[2] for r in recs]
            log('square %d,%d: %d trees in %.1f s, height p50 %.1f max %.1f m' % (i, j, len(recs), time.time() - t0,
                                                                              np.median(hs) if hs else 0, max(hs) if hs else 0))


if __name__ == '__main__':
    main()
