"""live_lidar_test.py -- THE LIVE-DATA TEST for earth.bat (user 2026-11-10: "we could bake public data to voxels in real
time" -> "could we do a test run?" -> "make sure to put all of this on earth.bat").

    py -3 tools/live_lidar_test.py   -> game/assets/level/live1.vox (+ .maps), source/twin/livetest/report.txt

Answers the two questions the on-demand idea stands on, with the real data and no bake folder in between:
  1. HOW MUCH, HOW FAST: the US lidar (USGS 3DEP, Amazon's open-data copy, EPT -- an octree of small LAZ pieces) for a
     FETCH_M square of Mammoth Lakes, pulled live, coarse levels first, each level's bytes and seconds written down.
  2. WHAT IT MAKES: the middle BUILD_M square turned into 10 cm voxels on the spot -- the ground from the ground returns,
     the buildings from the roof returns, the trees from the vegetation returns (their canopy surface, the returns
     themselves inside it, a trunk under each crown top) -- coloured from the NAIP aerial photo (Microsoft's Planetary
     Computer, only the window read). Loaded by earth.bat as a level to walk round.
Nothing here is kept between runs but the result: the point is to time it from nothing.
"""
import concurrent.futures
import io
import json
import math
import os
import sys
import threading
import time
import urllib.parse
import urllib.request

import numpy as np
from scipy import ndimage
from scipy.cluster.vq import kmeans2, vq

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import vox_to_level as vtl  # noqa: E402

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
# THE PLACES (--place NAME, mammoth by default): where, which survey, how big, and how it is built
#   rot    the grid turned this many degrees (Manhattan's streets run 29 deg off north: turned, its walls are straight)
#   city   towers of stacked floors from each outline's own roof heights (setbacks and all), windows on every face,
#          glowing billboard panels low down; city street trees -- not a mountain town's hip roofs and pines
#   capM   nothing taller than this over the ground (the level's dense grid -- a 340 m tower is 3,400 voxels)
PLACES = {
    'mammoth': dict(name='live1', lat=37.6485, lon=-118.9720, fetch=500.0, build=160.0, rot=0.0, city=False, capM=60.0,
                    ept='CA_SierraNevada_13_B22'),
    # (user 2026-11-10: "can you try doing new york city? times square" -> "a small tall building test if ok" -> "put it
    #  on earth.bat" -> "expand the map by 4x"): round Duffy Square, 200 m (100 m before 2026-11-10)
    'timessquare': dict(name='live2', lat=40.7584, lon=-73.9855, fetch=300.0, build=200.0, rot=29.0, city=True, capM=225.0,
                        ept='NY_NewYorkCity', nycfp=True),
    # A SHOOTER MAP OF A REAL PLACE (user 2026-11-10: "what about somewhere in the pine forest?" -> Tallac Historic Site,
    # South Lake Tahoe -> "yes"; on fps.bat): the Baldwin and Pope estates under their pines, the beach and the lake.
    # 240 m, the grid turned 18.6 deg so the shore runs along it (the lake to +j); fps -> tools/lodge_gen.py: buildings
    # hollow with rooms, doors, windows and stairs, cover, a fence round it; lake -> wadeable water and 300 m more of it
    'tallac': dict(name='tallac', lat=38.9392, lon=-120.0458, fetch=320.0, build=240.0, rot=18.6, city=False, capM=70.0,
                   ept='CA_SierraNevada_5_2022', fps=True, lake=True, lakeExt=3000),
    # WASHINGTON PASS, NORTH CASCADES (user 2026-11-11: "could we do north cascades quickly?" -> "go ahead with washington
    # pass and put it on earth.bat"): 220 m between the Overlook's rim (OSM 48.52585, -120.64719) and the visitor
    # centre (48.52609, -120.64977), the pass at 1669 m. Amazon's survey WA_EasternCascades_6_2019 (the west side --
    # Diablo, Ross, Newhalem -- has none). Liberty Bell is 1.3 km south: outside the square. alpine -> the pass's own
    # conifers (subalpine fir, Engelmann spruce, whitebark pine, mountain hemlock, Douglas-fir) and no lidar "buildings"
    # (a bare granite knob stands like a roof) -- OpenStreetMap's outlines only
    'wapass': dict(name='live3', lat=48.5259, lon=-120.6485, fetch=380.0, build=220.0, rot=0.0, city=False, capM=60.0,
                   ept='WA_EasternCascades_6_2019', alpine=True, arrive=(48.52585, -120.64719)),
}
PLACE = sys.argv[sys.argv.index('--place') + 1] if '--place' in sys.argv else 'mammoth'
PL = PLACES[PLACE]
NAME = PL['name']
LAT, LON = PL['lat'], PL['lon']
FETCH_M = PL['fetch']                  # the square whose lidar is fetched -- the bandwidth numbers
BUILD_M = PL['build']                  # ...and the middle of it made into the level
ROT = math.radians(PL['rot'])
CITY = PL['city']
FPS = bool(PL.get('fps'))
ALPINE = bool(PL.get('alpine'))
V = 0.1
EPT = 'https://s3-us-west-2.amazonaws.com/usgs-lidar-public/%s/' % PL['ept']
PC_SEARCH = 'https://planetarycomputer.microsoft.com/api/stac/v1/search'
PC_TOKEN = 'https://planetarycomputer.microsoft.com/api/sas/v1/token/naip'
R = 6378137.0
OUTDIR = os.path.join(ROOT, 'source', 'twin', 'livetest')
UA = {'User-Agent': 'voxelbit-live-lidar-test'}

_bytes = [0]
_lock = threading.Lock()
T0 = time.time()
REPORT = []


def say(s):
    line = '[%6.1f s] %s' % (time.time() - T0, s)
    print(line, flush=True)
    REPORT.append(line)


def get(url, tries=6):
    for a in range(tries):
        try:
            data = urllib.request.urlopen(urllib.request.Request(url, headers=UA), timeout=120).read()
            with _lock:
                _bytes[0] += len(data)
            return data
        except Exception:
            if a == tries - 1:
                raise
            time.sleep(1.5 * (a + 1))


def merc(lat, lon):
    return math.radians(lon) * R, math.log(math.tan(math.pi / 4 + math.radians(lat) / 2)) * R


XC, YC = merc(LAT, LON)
K = math.cos(math.radians(LAT))        # Mercator metres -> ground metres, here


def to_local(X, Y):
    """Mercator -> the level's metres: east/north from the middle, turned ROT counter-clockwise (the grid's own axes)."""
    e, n = (X - XC) * K, (Y - YC) * K
    c, s = math.cos(ROT), math.sin(ROT)
    return e * c - n * s, e * s + n * c


def from_local(u, v):
    """...and back to Mercator."""
    c, s = math.cos(ROT), math.sin(ROT)
    e, n = u * c + v * s, -u * s + v * c
    return XC + e / K, YC + n / K


# ------------------------------------------------------------------------------------------------ 1. THE LIDAR, LIVE
# (--reuse: the points the last run fetched, from source/twin/livetest/points.npz -- for working on the voxels without
#  timing the download again; a run without it fetches from nothing and saves them)
CACHE = os.path.join(OUTDIR, 'points.npz' if PLACE == 'mammoth' else 'points_%s.npz' % PLACE)
REUSE = '--reuse' in sys.argv and os.path.exists(CACHE)
if REUSE:
    f = np.load(CACHE)
    X, Y, Z, C = f['X'], f['Y'], f['Z'], f['C']
    t_fetch = 0.0
    say('lidar: %d points from the last run (--reuse)' % len(X))
info = None if REUSE else json.loads(get(EPT + 'ept.json'))
if not REUSE:
    b = info['bounds']
    span = b[3] - b[0]
    hf = FETCH_M / 2 / K                   # the fetch square's half side in Mercator metres
    box = (XC - hf, XC + hf, YC - hf, YC + hf)
    H = dict(json.loads(get(EPT + 'ept-hierarchy/0-0-0-0.json')))
    nodes = []                             # (depth, key, points)
    frontier = ['0-0-0-0']
    pages = 1
    with concurrent.futures.ThreadPoolExecutor(16) as ex:
        while frontier:
            need = [k for k in frontier if H.get(k) == -1]
            for k, page in zip(need, ex.map(lambda k: json.loads(get(EPT + 'ept-hierarchy/' + k + '.json')), need)):
                H.update(page)
                pages += 1
            nxt = []
            for k in frontier:
                d, x, y, z = map(int, k.split('-'))
                s = span / (1 << d)
                nx0, ny0 = b[0] + x * s, b[1] + y * s
                if nx0 > box[1] or nx0 + s < box[0] or ny0 > box[3] or ny0 + s < box[2]:
                    continue
                c = H.get(k, 0)
                if c > 0:
                    nodes.append((d, k, c))
                for dx in (0, 1):
                    for dy in (0, 1):
                        for dz in (0, 1):
                            ck = '%d-%d-%d-%d' % (d + 1, 2 * x + dx, 2 * y + dy, 2 * z + dz)
                            if ck in H:
                                nxt.append(ck)
            frontier = nxt
    say('index: %d hierarchy pages, %d lidar pieces meet the %.0f m square (%.1f MB so far)'
        % (pages, len(nodes), FETCH_M, _bytes[0] / 1e6))


    def decode(data):
        import laspy
        with laspy.open(io.BytesIO(data), laz_backend=laspy.LazBackend.Lazrs) as r:
            p = r.read()
        return (np.asarray(p.x, np.float64), np.asarray(p.y, np.float64), np.asarray(p.z, np.float32),
                np.asarray(p.classification, np.uint8))


    PX, PY, PZ, PC = [], [], [], []
    inbox = 0
    levels = sorted(set(d for d, _k, _c in nodes))
    with concurrent.futures.ThreadPoolExecutor(16) as ex:
        for lv in levels:                                   # COARSE FIRST: a level at a time, as a game would show it
            keys = [k for d, k, _c in nodes if d == lv]
            for x, y, z, c in ex.map(lambda k: decode(get(EPT + 'ept-data/' + k + '.laz')), keys):
                m = (x >= box[0]) & (x <= box[1]) & (y >= box[2]) & (y <= box[3])
                inbox += int(m.sum())
                PX.append(x[m]), PY.append(y[m]), PZ.append(z[m]), PC.append(c[m])
            say('level %2d: %4d pieces -- %7.1f MB downloaded, %10d points in the square (%.1f / m2)'
                % (lv, len(keys), _bytes[0] / 1e6, inbox, inbox / (FETCH_M * FETCH_M)))
    X, Y = to_local(np.concatenate(PX), np.concatenate(PY))
    Z = np.concatenate(PZ).astype(np.float64)
    C = np.concatenate(PC)
    t_fetch = time.time() - T0
    mb = _bytes[0] / 1e6
    say('LIDAR DONE: %.1f MB for %.2f km2 = %.0f MB/km2, in %.0f s (%.2f MB/s here)'
        % (mb, FETCH_M * FETCH_M / 1e6, mb / (FETCH_M * FETCH_M / 1e6), t_fetch, mb / max(t_fetch, 1e-3)))
    os.makedirs(OUTDIR, exist_ok=True)
    np.savez(CACHE, X=X, Y=Y, Z=Z, C=C)
cls, cnt = np.unique(C, return_counts=True)
say('point classes: ' + ', '.join('%d: %d' % (int(a), int(b)) for a, b in zip(cls, cnt)))

# ------------------------------------------------------------------------------------------------ 2. THE PHOTO (colour)
N = int(BUILD_M / V)
half = BUILD_M / 2
ce = (np.arange(N) + 0.5) * V - half                    # cell middles, local metres
EE, NN = np.meshgrid(ce, ce, indexing='ij')             # [i = east, j = north]
photo = None
ndvi = None          # the photo's vegetation index, (NIR - red) / (NIR + red), a cell -- leaves high, roofs and road low
t1 = time.time()
try:
    import rasterio
    from rasterio.warp import transform as warp
    lat0, lat1 = LAT - (half * 1.5 + 20) / 111000, LAT + (half * 1.5 + 20) / 111000
    lon0, lon1 = LON - (half * 1.5 + 20) / (111000 * K), LON + (half * 1.5 + 20) / (111000 * K)
    body = json.dumps({'collections': ['naip'], 'bbox': [lon0, lat0, lon1, lat1], 'limit': 50}).encode()
    req = urllib.request.Request(PC_SEARCH, data=body, headers=dict(UA, **{'Content-Type': 'application/json'}))
    feats = json.loads(urllib.request.urlopen(req, timeout=60).read())['features']
    feats.sort(key=lambda f: f['properties'].get('naip:year', '0'), reverse=True)
    token = json.loads(get(PC_TOKEN))['token']
    href = feats[0]['assets']['image']['href'] + '?' + token
    with rasterio.open(href) as ds:
        # every 4th cell's middle (0.4 m, under NAIP's 0.6 m) -> lon/lat -> the photo's own grid
        sub = slice(0, N, 4)
        Xm, Ym = from_local(EE[sub, sub], NN[sub, sub])
        lon = np.degrees(Xm / R)
        lat = np.degrees(2 * np.arctan(np.exp(Ym / R)) - math.pi / 2)
        ux, uy = warp('EPSG:4326', ds.crs, lon.ravel().tolist(), lat.ravel().tolist())
        ux, uy = np.array(ux), np.array(uy)
        win = rasterio.windows.from_bounds(ux.min() - 5, uy.min() - 5, ux.max() + 5, uy.max() + 5, ds.transform)
        win = win.round_offsets().round_lengths()
        # (all four bands: red, green, blue -- and NEAR INFRARED, which leaves reflect and roofs do not: the
        #  vegetation index below tells a crown from a roof, pitched or flat)
        img = ds.read([1, 2, 3, 4] if ds.count >= 4 else [1, 2, 3], window=win).astype(np.float32)
        wt = ds.window_transform(win)
        col, row = ~wt * (ux, uy)
        bands = np.stack([ndimage.map_coordinates(img[c], [row - 0.5, col - 0.5], order=1, mode='nearest')
                          for c in range(img.shape[0])], -1).reshape(Xm.shape + (img.shape[0],))
        full = np.stack([ndimage.zoom(bands[..., c], 4, order=1)[:N, :N] for c in range(img.shape[0])], -1)
        photo = full[..., :3]
        if img.shape[0] >= 4:
            ndvi = (full[..., 3] - full[..., 0]) / (full[..., 3] + full[..., 0] + 1e-3)
    say('photo: NAIP %s (%s), %d x %d px read, %.1f s' % (feats[0]['id'], feats[0]['properties'].get('naip:year'),
                                                          img.shape[2], img.shape[1], time.time() - t1))
except Exception as e:   # (no photo: the classes' own colours)
    say('photo: none (%s) -- plain colours' % e)

# ------------------------------------------------------------------------------------------------ 3. INTO 10 cm VOXELS
t2 = time.time()
inb = (np.abs(X) < half) & (np.abs(Y) < half) & (C != 7) & (C != 18)   # (7, 18: noise)
xi = np.clip(((X[inb] + half) / V).astype(int), 0, N - 1)
yi = np.clip(((Y[inb] + half) / V).astype(int), 0, N - 1)
zz, cc = Z[inb], C[inb]
lin = xi * N + yi


def grid_mean(mask):
    s = np.bincount(lin[mask], weights=zz[mask], minlength=N * N)
    n = np.bincount(lin[mask], minlength=N * N)
    out = np.full(N * N, np.nan)
    out[n > 0] = s[n > 0] / n[n > 0]
    return out.reshape(N, N)


def grid_max(mask):
    out = np.full(N * N, -np.inf)
    np.maximum.at(out, lin[mask], zz[mask])
    return out.reshape(N, N)


def fill_nearest(a):
    hole = ~np.isfinite(a)
    if hole.all():
        return np.zeros_like(a)
    _d, (ii, jj) = ndimage.distance_transform_edt(hole, return_indices=True)
    return a[ii, jj]


# THE GROUND: the ground returns' mean height a cell, the gaps (under roofs, dense crowns) from the nearest, smoothed 0.5 m
G = ndimage.uniform_filter(fill_nearest(grid_mean(cc == 2)), 5)
# WHAT IS NOT GROUND, WHEN THE SURVEY DID NOT SAY (CA_SierraNevada_13_B22 classes only the ground -- the first run found 0
# buildings, 0 trees): every return over 0.5 m above the ground, sorted by SHAPE on a 0.5 m grid -- a roof is a flat top
# with nothing under it (little spread, little roughness, over 2.2 m), a crown is ragged with returns all the way down
labelled = bool(np.isin(cc, [3, 4, 5, 6]).any())
hag = zz - G[xi, yi]
if labelled:
    bpts = cc == 6
    veg = (cc >= 3) & (cc <= 5)
elif ndvi is not None:
    # BY THE PHOTO'S INFRARED (the shape test called a roof's edge a tree): on a 0.5 m grid, something standing over 2 m
    # where the photo is not green is a building (30 m2 and up, closed, filled); green is a crown
    ng = (cc != 2) & (cc != 9) & (hag > 0.5)
    M5 = N // 5
    l5 = (xi // 5) * M5 + (yi // 5)
    top5 = np.full(M5 * M5, -np.inf)
    sel = ng & (hag > 1.0)
    np.maximum.at(top5, l5[sel], zz[sel])
    n5 = np.bincount(l5[sel], minlength=M5 * M5).reshape(M5, M5)
    top5 = top5.reshape(M5, M5)
    G5 = G[2::5, 2::5][:M5, :M5]
    nd5 = ndvi[:M5 * 5, :M5 * 5].reshape(M5, 5, M5, 5).mean(axis=(1, 3))
    # (a city's survey is sparse -- New York's 2014, ~3 returns a m2, under one a 0.5 m cell: one return will do, over
    #  3 m, and the gaps closed 2.5 m wide)
    elev = (n5 >= (1 if CITY else 2)) & (top5 - G5 > (3.0 if CITY else 2.2))
    say('vegetation index over standing cells: 10%% %.2f, 50%% %.2f, 90%% %.2f'
        % tuple(np.percentile(nd5[elev], [10, 50, 90])) if elev.any() else 'nothing standing')
    roofy = elev & (nd5 < (0.12 if CITY else 0.08))
    if CITY:
        roofy = ndimage.binary_closing(roofy, np.ones((5, 5)))
    else:
        roofy = ndimage.binary_closing(ndimage.binary_opening(roofy, np.ones((2, 2))), np.ones((3, 3)))
    roofy = ndimage.binary_fill_holes(roofy)
    lab5, n5l = ndimage.label(roofy)
    if n5l:
        sz = ndimage.sum(roofy, lab5, range(1, n5l + 1))
        roofy &= np.isin(lab5, 1 + np.nonzero(sz >= 120)[0])
    bmask = np.kron(roofy, np.ones((5, 5), bool))[:N, :N]
    near_b = ndimage.binary_dilation(bmask, iterations=10)          # (a metre round a building: not leaves)
    bpts = ng & bmask[xi, yi]
    veg = ng & ~near_b[xi, yi] & (ndvi[xi, yi] > (0.15 if CITY else 0.05))
else:
    ng = (cc != 2) & (cc != 9) & (hag > 0.5)
    M5 = N // 5
    l5 = (xi // 5) * M5 + (yi // 5)
    top5 = np.full(M5 * M5, -np.inf)
    bot5 = np.full(M5 * M5, np.inf)
    sel = ng & (hag > 1.0)
    np.maximum.at(top5, l5[sel], zz[sel])
    np.minimum.at(bot5, l5[sel], zz[sel])
    n5 = np.bincount(l5[sel], minlength=M5 * M5).reshape(M5, M5)
    top5, bot5 = top5.reshape(M5, M5), bot5.reshape(M5, M5)
    G5 = G[2::5, 2::5][:M5, :M5]
    okc = n5 >= 2
    tfill = np.where(okc, top5, G5)
    rough = np.abs(tfill - ndimage.median_filter(tfill, 3))
    flat = okc & (top5 - bot5 < 0.6) & (rough < 0.35) & (top5 - G5 > 2.2)
    flat = ndimage.binary_closing(ndimage.binary_opening(flat, np.ones((2, 2))), np.ones((3, 3)))
    flat = ndimage.binary_fill_holes(flat)
    lab5, n5l = ndimage.label(flat)
    if n5l:
        sz = ndimage.sum(flat, lab5, range(1, n5l + 1))
        flat &= np.isin(lab5, 1 + np.nonzero(sz >= 120)[0])        # (30 m2 and up: a building, not a flat crown)
    bmask = np.kron(flat, np.ones((5, 5), bool))[:N, :N]
    bpts = ng & bmask[xi, yi]
    veg = ng & ~bmask[xi, yi]
say('points: %s -- %d roof, %d vegetation' % ('labelled by the survey' if labelled else 'sorted by the photo' if ndvi is not None
                                               else 'sorted by shape', int(bpts.sum()), int(veg.sum())))
# THE BUILDINGS' OUTLINES (user 2026-11-10: "improve the quality of the buildings. it looks terrible"): OpenStreetMap's
# real footprints for the square -- one small Overpass query -- else the lidar's own roofs, closed and filled
roof = grid_max(bpts)
has = np.isfinite(roof)
foot = ndimage.binary_fill_holes(ndimage.binary_closing(has, structure=np.ones((7, 7)), iterations=1))
lab, nlab = ndimage.label(foot)
if nlab:
    sizes = ndimage.sum(foot, lab, range(1, nlab + 1))
    foot &= np.isin(lab, 1 + np.nonzero(sizes >= 400)[0])
roofH = ndimage.median_filter(fill_nearest(np.where(has, roof, np.nan)), 3)
foot &= roofH > G + 2.0
BLD = []                                    # a mask (N x N) a building
BNAME = []                                  # ...and its OpenStreetMap name ('' for none, or the lidar's own)
try:
    from PIL import Image, ImageDraw
    lat0_, lat1_ = LAT - (half * 1.5 + 30) / 111000, LAT + (half * 1.5 + 30) / 111000
    lon0_, lon1_ = LON - (half * 1.5 + 30) / (111000 * K), LON + (half * 1.5 + 30) / (111000 * K)
    # (ways AND relations: a big building -- most of Manhattan's -- is a multipolygon relation, its outline its "outer"
    #  members; the first Times Square run asked for ways alone and got 5)
    q = ('[out:json][timeout:25];(way["building"](%.6f,%.6f,%.6f,%.6f);relation["building"](%.6f,%.6f,%.6f,%.6f););out geom;'
         % ((lat0_, lon0_, lat1_, lon1_) * 2))
    OSMCACHE = os.path.join(OUTDIR, 'osm_%s.json' % PLACE)
    osm, last_err = None, None
    if REUSE and os.path.exists(OSMCACHE):
        osm = json.load(open(OSMCACHE))
    for attempt, url in enumerate([] if osm else ['https://overpass-api.de/api/interpreter', 'https://overpass.kumi.systems/api/interpreter',
                                                  'https://overpass-api.de/api/interpreter', 'https://maps.mail.ru/osm/tools/overpass/api/interpreter']):
        try:   # (the public Overpass servers are often busy -- 502/504: the next one, a moment later)
            req = urllib.request.Request(url, data=urllib.parse.urlencode({'data': q}).encode(), headers=UA)
            osm = json.loads(urllib.request.urlopen(req, timeout=60).read())
            os.makedirs(OUTDIR, exist_ok=True)
            json.dump(osm, open(OSMCACHE, 'w'))
            break
        except Exception as e:
            last_err = e
            time.sleep(2 + 2 * attempt)
    if osm is None:
        # (every Overpass server busy -- the second Times Square run: OpenStreetMap's own map API, the box's raw data,
        #  its buildings' ways and relations put together here in Overpass's shape)
        import xml.etree.ElementTree as ET
        try:
            url = 'https://api.openstreetmap.org/api/0.6/map?bbox=%.6f,%.6f,%.6f,%.6f' % (lon0_, lat0_, lon1_, lat1_)
            root = ET.fromstring(urllib.request.urlopen(urllib.request.Request(url, headers=UA), timeout=90).read())
            nodes_ = {n.get('id'): (float(n.get('lat')), float(n.get('lon'))) for n in root.iter('node')}
            ways_ = {}
            for w in root.iter('way'):
                ways_[w.get('id')] = ([nodes_[nd.get('ref')] for nd in w.iter('nd') if nd.get('ref') in nodes_],
                                      {t.get('k'): t.get('v') for t in w.iter('tag')})
            els = []
            for wid, (pts_, tags) in ways_.items():
                if 'building' in tags:
                    els.append({'type': 'way', 'geometry': [{'lat': a, 'lon': b} for a, b in pts_], 'tags': tags})
            for r_ in root.iter('relation'):
                tags = {t.get('k'): t.get('v') for t in r_.iter('tag')}
                if 'building' not in tags:
                    continue
                mem = [{'role': m_.get('role'), 'geometry': [{'lat': a, 'lon': b} for a, b in ways_[m_.get('ref')][0]]}
                       for m_ in r_.iter('member') if m_.get('type') == 'way' and m_.get('ref') in ways_]
                els.append({'type': 'relation', 'members': mem})
            osm = {'elements': els}
            os.makedirs(OUTDIR, exist_ok=True)
            json.dump(osm, open(OSMCACHE, 'w'))
            say('buildings: Overpass busy -- read from the OpenStreetMap API instead')
        except Exception as e2:
            raise RuntimeError('%s; then the API: %s' % (last_err, e2))

    def poly_mask(g):
        pts = []
        for pt in g:
            e, n_ = to_local(*merc(pt['lat'], pt['lon']))
            pts.append(((e + half) / V, (n_ + half) / V))
        img = Image.new('1', (N, N), 0)
        ImageDraw.Draw(img).polygon(pts, fill=1)
        return np.array(img, dtype=bool).T                               # (PIL [row = j, col = i] -> [i, j])
    for el in osm.get('elements', []):
        if el.get('type') == 'relation':
            m = np.zeros((N, N), bool)
            for mem in el.get('members', []):
                g = mem.get('geometry')
                if g and len(g) >= 3 and mem.get('role', 'outer') == 'outer':
                    m |= poly_mask(g)
        else:
            g = el.get('geometry')
            if not g or len(g) < 3:
                continue
            m = poly_mask(g)
        if m.sum() >= 200:
            BLD.append(m)
            BNAME.append((el.get('tags') or {}).get('name', ''))
    say('buildings: %d outlines from OpenStreetMap%s' % (len(BLD), (' (' + ', '.join(n for n in BNAME if n) + ')') if any(BNAME) else ''))
except Exception as e:
    say('buildings: OpenStreetMap unreachable (%s)' % e)
# ...AND WHAT THE MAP MISSED: the lidar's own roofs (over 4 m) wherever no outline stands within a metre
osmu = np.zeros((N, N), bool)
for m in BLD:
    osmu |= m
extra = foot & ~ndimage.binary_dilation(osmu, iterations=10)
lab, nlab = ndimage.label(extra)
nx_ = 0
for k in range(1, nlab + 1):
    m = lab == k
    if m.sum() >= 2000 and not ALPINE:
        BLD.append(m)
        BNAME.append('')
        nx_ += 1
say('buildings: %d more from the lidar\'s roofs' % nx_)
foot = np.zeros((N, N), bool)
for m in BLD:
    foot |= m
# ...AND IN NEW YORK, THE CITY'S OWN: its building footprints with their official roof heights (data.cityofnewyork.us
# 5zhs-2jue: feet), the outlines the towers stand on and the heights their setbacks hang from. BREC: a record a building
BREC = []


def poly_mask_ll(ring):
    from PIL import Image, ImageDraw
    pts = []
    for lon_, lat_ in ring:
        e, n_ = to_local(*merc(lat_, lon_))
        pts.append(((e + half) / V, (n_ + half) / V))
    img = Image.new('1', (N, N), 0)
    ImageDraw.Draw(img).polygon(pts, fill=1)
    return np.array(img, dtype=bool).T


if PL.get('nycfp'):
    FPCACHE = os.path.join(OUTDIR, 'fp_%s.json' % PLACE)
    try:
        if REUSE and os.path.exists(FPCACHE):
            fp = json.load(open(FPCACHE))
        else:
            cl = []
            for u, v_ in ((-half, -half), (half, -half), (half, half), (-half, half)):
                Xc, Yc = from_local(u * 1.05, v_ * 1.05)
                cl.append((math.degrees(Xc / R), math.degrees(2 * math.atan(math.exp(Yc / R)) - math.pi / 2)))
            ring = ', '.join('%.7f %.7f' % c_ for c_ in cl + cl[:1])
            qs = urllib.parse.urlencode({'$limit': '2000', '$select': 'bin,height_roof,ground_elevation,construction_year,the_geom',
                                         '$where': "intersects(the_geom, 'POLYGON((%s))')" % ring})
            fp = json.loads(get('https://data.cityofnewyork.us/resource/5zhs-2jue.json?' + qs))
            os.makedirs(OUTDIR, exist_ok=True)
            json.dump(fp, open(FPCACHE, 'w'))
        for r_ in fp:
            Hm = float(r_.get('height_roof') or 0) * 0.3048
            g_ = r_.get('the_geom') or {}
            if Hm < 3.0 or g_.get('type') != 'MultiPolygon':
                continue
            m = np.zeros((N, N), bool)
            for poly in g_['coordinates']:
                m |= poly_mask_ll(poly[0])
            if m.sum() >= 200:
                BREC.append(dict(mask=m, H=Hm, year=int(r_.get('construction_year') or 0) or 1950, bin=int(r_.get('bin') or 0)))
        say('buildings: %d from NYC footprints, tallest %.0f m' % (len(BREC), max([b_['H'] for b_ in BREC] or [0])))
    except Exception as e:
        say('buildings: NYC footprints unreachable (%s)' % e)
if CITY and not BREC:   # (no city record: the outlines, each as tall as its lidar's 98th percentile)
    for k_, m in enumerate(BLD):
        hb_ = hag[m[xi, yi] & ((cc != 2) & (hag > 0.5))]
        BREC.append(dict(mask=m, H=float(np.percentile(hb_, 98)) if len(hb_) > 30 else 12.0, year=1950, bin=k_))
if BREC:
    foot = np.zeros((N, N), bool)
    for b_ in BREC:
        foot |= b_['mask']
# THE LAKE (a place with lake=True -- Tallac's shore): the survey's water returns (class 9) on the 0.1 m grid, spread
# 2.5 m and closed, the part that reaches the grid's +j edge; the lake's level their median. Its bed shelves away from
# the shore (0.12 m, then 6 cm a metre out, to 3 m) and the photo there is sand going dark with the depth
LAKE = np.zeros((N, N), bool)
lakeZ = None
if PL.get('lake'):
    w9 = cc == 9
    if w9.sum() >= 200:
        lakeZ = float(np.median(zz[w9]))
        n9 = np.bincount(lin[w9], minlength=N * N).reshape(N, N)
        wm = ndimage.uniform_filter((n9 > 0).astype(np.float32), 25) > 0.01
        # (the survey's water returns are few -- Tallac's first run found a 2 m strip at the shore and built the rest of
        #  the lake as ground: ALSO where no ground return lands within 1.5 m and the photo is not green)
        n2 = np.bincount(lin[cc == 2], minlength=N * N).reshape(N, N)
        nog = ndimage.uniform_filter((n2 > 0).astype(np.float32), 31) < 0.004
        if ndvi is not None:
            nog &= ndvi < 0.08
        wm |= ndimage.binary_opening(nog, np.ones((9, 9), bool))
        wm = ndimage.binary_fill_holes(ndimage.binary_closing(wm, np.ones((15, 15), bool)))
        # (only at the lake's own level, and no channel under 2 m wide -- the shade under the pines had led it inland)
        wm &= G < lakeZ + 0.5
        wm = ndimage.binary_opening(wm, np.ones((21, 21), bool))
        labw, nw = ndimage.label(wm)
        edge_ids = set(np.unique(labw[:, -1])) - {0}
        LAKE = np.isin(labw, list(edge_ids)) if edge_ids else wm
        dsh = ndimage.distance_transform_edt(LAKE) * V
        bedZ = lakeZ - np.clip(0.12 + 0.06 * dsh, 0.12, 3.0)
        G = np.where(LAKE, np.minimum(G, bedZ), G)
        if photo is not None:
            t_ = np.clip(dsh / 25.0, 0, 1)[..., None]
            photo = np.where(LAKE[..., None], np.array([200, 188, 156], np.float32) * (1 - t_) + np.array([92, 104, 96], np.float32) * t_, photo)
    say('lake: %s' % ('level %.2f m, %.0f m2 of the square (%d water returns)' % (lakeZ, LAKE.sum() * V * V, int(w9.sum()))
                      if lakeZ is not None else 'no water returns (class 9) -- none made'))
# THE TREES, ONE BY ONE (user 2026-11-10: "I want true trees to the area" -> "yes build it that way"): the vegetation
# returns' height over the ground on a 0.5 m grid, smoothed a little; each crown top -- higher than all round it within
# its crown's reach -- a tree, and the crowns split between the tops by flooding down from them (watershed). Each tree's
# own height, crown width, stretch and heading; its species and crown form read off its shape; then GROWN to that
# measure by pinegen (engine/tools/grow_trees.exe) -- no two alike, none a library copy.
M5 = N // 5
chm5 = np.zeros(M5 * M5)
np.maximum.at(chm5, (xi[veg] // 5) * M5 + (yi[veg] // 5), hag[veg])
chm5 = chm5.reshape(M5, M5)
chm5s = ndimage.gaussian_filter(chm5, 1.0)
can5 = (chm5s > 2.0) & ~foot[2::5, 2::5][:M5, :M5] & ~LAKE[2::5, 2::5][:M5, :M5]
isp = can5 & (chm5s > 3.5) & (((chm5s >= ndimage.maximum_filter(chm5s, size=5)) & (chm5s < 15)) |
                               ((chm5s >= ndimage.maximum_filter(chm5s, size=9)) & (chm5s >= 15)))
mk, ntree = ndimage.label(isp)
mk = mk.astype(np.int32)
mk[~can5] = -1                                                           # (the open ground: the flood's background)
seg = ndimage.watershed_ift((np.clip(60.0 - chm5s, 0, 60) * 1000).astype(np.uint16), mk)
seg[~can5] = 0
seg[seg < 0] = 0
TREES = []
if ntree:
    idx = np.arange(1, ntree + 1)
    gi, gj = np.meshgrid(np.arange(M5), np.arange(M5), indexing='ij')
    area = ndimage.sum(np.ones_like(chm5s), seg, idx) * 0.25
    hmax = ndimage.maximum(chm5, seg, idx)
    tops = ndimage.center_of_mass(isp, mk.clip(0), idx)
    mi, mj = ndimage.mean(gi, seg, idx), ndimage.mean(gj, seg, idx)
    vi = ndimage.mean(gi * gi, seg, idx) - mi * mi
    vj = ndimage.mean(gj * gj, seg, idx) - mj * mj
    cij = ndimage.mean(gi * gj, seg, idx) - mi * mj
    for t in range(ntree):
        h = float(hmax[t])
        if not np.isfinite(h) or h < 3.0 or h > 40.0 or area[t] < 1.0:   # (over 40 m: a wall's returns, not a crown)
            continue
        crown = 2.0 * math.sqrt(area[t] / math.pi)
        tr, det = vi[t] + vj[t], vi[t] * vj[t] - cij[t] ** 2
        l1 = tr / 2 + math.sqrt(max(tr * tr / 4 - det, 0.0))
        l2 = max(tr - l1, 1e-6)
        asp = math.sqrt(l2 / l1) if l1 > 1e-6 else 1.0
        along_j = vj[t] > vi[t]                                          # (its crown's long way: across or along)
        r = crown / h
        if FPS:    # (Tallac's wood, ~1900 m on the lake: Jeffrey pine, white fir, incense cedar, lodgepole by the wet ground)
            if r < 0.30:
                kind, form = (28, 0) if h >= 16 else ((29, 0) if t % 2 else (1, 0))
            elif r < 0.50:
                kind, form = (1, 2) if h < 14 else (0, 2)
            else:
                kind, form = 0, (8 if h < 10 else 3 if h > 30 else 2)
        elif ALPINE:   # (Washington Pass, ~1670 m on the east slope: subalpine fir's spire, Engelmann spruce, mountain
            #  hemlock, whitebark pine on the open granite, Douglas-fir coming up from below)
            if r < 0.30:
                kind, form = (23, 0) if h >= 20 else (24, 0)
            elif r < 0.50:
                kind, form = (6, 0) if h < 14 else (25, 0) if t % 3 == 0 else (23, 0)
            else:
                kind, form = (5, 8) if h < 12 else (25, 2)
        elif CITY:   # (New York's street trees -- pinegen's city kinds: London plane broad, honey locust airy, pin oak a pyramid)
            kind, form = (43, 2) if r >= 0.6 else (44, 2) if r >= 0.4 else (45, 0)
        elif r < 0.30:
            kind, form = (3, 0) if h >= 18 else (1, 0)                   # narrow: red fir's spire / a lodgepole pole
        elif r < 0.50:
            kind, form = (1, 2) if h < 18 else (0, 2)                    # middling: lodgepole / an open Jeffrey
        else:
            kind, form = 0, (8 if h < 10 else 3 if h > 30 else 2)        # broad: Jeffrey pine, full / domed / open
        ti, tj = (int(tops[t][0] * 5 + 2), int(tops[t][1] * 5 + 2))
        TREES.append(dict(i=ti, j=tj, h=h, crown=crown, asp=asp, along_j=along_j, kind=kind, form=form,
                          seed=(ti * 73856093) ^ (tj * 19349663) & 0x7FFFFFFF))
canopy = np.kron(seg > 0, np.ones((5, 5), bool))[:N, :N]
zmin = float(G.min()) - 0.8
gv = np.round((G - zmin) / V).astype(np.int32)                          # ground top voxel a column
names = {0: 'Jeffrey pine', 1: 'lodgepole pine', 3: 'red fir', 28: 'white fir', 29: 'incense cedar', 43: 'London plane',
         44: 'honey locust', 45: 'pin oak', 5: 'whitebark pine', 6: 'mountain hemlock', 23: 'Engelmann spruce',
         24: 'subalpine fir', 25: 'Douglas-fir'}
say('grid: ground %.1f..%.1f m, %d building cells, %d trees measured (%s), tallest %.1f m' %
    (G.min(), G.max(), int(foot.sum()), len(TREES),
     ', '.join('%d %s' % (sum(1 for t in TREES if t['kind'] == k), n) for k, n in names.items()),
     max([t['h'] for t in TREES] or [0])))

parts_p, parts_c = [], []          # (voxel coords, colour RGB) in draw order -- the last wins
ii, jj = np.meshgrid(np.arange(N), np.arange(N), indexing='ij')
pho = photo if photo is not None else None


def colour_of(mask, base):
    if pho is None:
        return np.tile(np.array(base, np.float32), (int(mask.sum()), 1))
    return pho[mask]


def column_fill(mask, lo, hi, rgb_top, rgb_side):
    """Every column in mask from lo to hi voxels (inclusive): the top voxel rgb_top, the rest rgb_side."""
    lo, hi = lo[mask], hi[mask]
    n = np.maximum(hi - lo + 1, 0)
    if n.sum() == 0:
        return
    rep = np.repeat(np.arange(len(lo)), n)
    k = np.arange(n.sum()) - np.repeat(np.cumsum(n) - n, n)
    z = lo[rep] + k
    top = z == hi[rep]
    rgb = np.where(top[:, None], rgb_top[rep], rgb_side[rep])
    parts_p.append(np.stack([ii[mask][rep], jj[mask][rep], z], 1).astype(np.int32))
    parts_c.append(rgb.astype(np.float32))


# A SHOOTER MAP'S BUILDINGS, PLANNED BEFORE THE GROUND (tools/lodge_gen.py): each one's eaves and ridge from its own
# roof returns (the survey's class 6 if it has them, else anything standing 2-16 m in its outline -- not the pines over
# it), its slab's height, and the ground inside cut down under the slab
BPLAN = []
if FPS:
    import lodge_gen  # noqa: E402
    ngp0 = (cc != 2) & (cc != 9) & (hag > 0.5)
    for bidx, m in enumerate(BLD):
        nm = BNAME[bidx] if bidx < len(BNAME) else ''
        sel = m[xi, yi] & (bpts if labelled else ngp0) & (hag > 2.0) & (hag < 16.0)
        hb = hag[sel]
        if len(hb) >= 30:
            eave = float(np.clip(np.percentile(hb, 15), 2.8, 10.5))
            ridge = float(np.clip(np.percentile(hb, 95), eave, eave + 7.0))
        else:
            eave, ridge = 3.4, 5.4
        style = 'log' if 'Baldwin' in nm else 'shingle' if 'Pope' in nm else 'board'
        if 'Pope House' in nm or 'Baldwin' in nm:   # (both two storeys under their roofs -- the lidar under the pines reads low)
            eave = max(eave, 6.4)
            ridge = max(ridge, eave + 3.5)
        BPLAN.append(dict(m=m, name=nm, eave=eave, ridge=ridge, style=style, porch=('Pope' in nm or 'Baldwin' in nm or m.sum() >= 12000),
                          floorV=lodge_gen.plan_floor(m, gv)))
allm = np.ones((N, N), bool)
# the ground: from under its lowest neighbour (no gaps on a slope) to its top, photo on top, earth under
low = np.minimum(gv, ndimage.minimum_filter(gv, 3)) - 2
earth = np.tile(np.array([96, 78, 60], np.float32), (N * N, 1))
# (the photo's ground and roofs at 0.65: a summer aerial is bright, and the level's exposure lifted the street to white)
gtop = colour_of(allm, (120, 116, 90)) * (0.9 if CITY else 0.65)
if FPS:
    # (THE FOREST FLOOR UNDER THE CROWNS: the photo there is the trees' own tops, and Tallac's first shot was a floor
    #  dark as the canopy -- under a crown, or wherever the photo is green, it is pine duff: needles, a hash a voxel
    #  between three browns; the beach, the paths and the lake bed keep the photo)
    rng_ = np.random.default_rng(3)
    under = (canopy | ((ndvi > 0.12) if ndvi is not None else False)) & ~LAKE
    duff = np.array([[124, 100, 74], [146, 120, 88], [104, 84, 62]], np.float32)[rng_.integers(0, 3, N * N)]
    duff *= (0.92 + 0.16 * rng_.random((N * N, 1))).astype(np.float32)
    gtop = np.where(under[allm][:, None], duff, gtop)
column_fill(allm, low, gv, gtop, earth)
# THE BUILDINGS, MADE (user 2026-11-10: "improve the quality of the buildings"): each outline's own lidar gives its eaves
# (its low roof returns) and its ridge (its high ones). Pitched: a hip roof over the outline, rising with the distance in
# from the wall -- right for any shape -- and 0.4 m of eave hanging over the walls. Flat: a parapet. Walls one material a
# building (board siding, stucco, stone) on a darker foundation course, framed windows a storey; the roof in the
# photo's own colour, in shingle courses
ngp = (cc != 2) & (cc != 9) & (hag > 0.5)
WALLS = [((150, 108, 72), 'boards'), ((206, 196, 176), 'stucco'), ((150, 146, 138), 'stone'), ((112, 96, 78), 'boards'),
         ((196, 186, 160), 'boards')]
GLASS, TRIM = np.array([40, 52, 66], np.float32), np.array([226, 222, 212], np.float32)
nb = 0
# -- THE CITY (Times Square): tools/city_gen.py -- NYC's own footprints and roof heights, tiered setbacks, facades with
#    depth, billboards, rooftops, sidewalks and street lights, a backdrop round the edge (user 2026-11-10: "do all of them")
TOPALL = grid_max(ngp)
if CITY:
    import city_gen  # noqa: E402
    ctx = city_gen.Ctx(N=N, V=V, gv=gv, G=G, zmin=zmin, TOPALL=TOPALL, capM=PL['capM'], signs=True,
                       parts_p=parts_p, parts_c=parts_c)
    for bidx, rec in enumerate(BREC):
        city_gen.building(ctx, rec, bidx)
    nlights = city_gen.streets(ctx, foot)
    nback = city_gen.backdrop(ctx, foot, 1000)
    say('city: %d buildings, %d street lights, %d backdrop buildings' % (len(BREC), nlights, nback))
if FPS:
    lctx = lodge_gen.Ctx(N=N, V=V, gv=gv, parts_p=parts_p, parts_c=parts_c)
    BULBS = []
    for bidx, b_ in enumerate(BPLAN):
        nv_, nst_, nd_, bl_ = lodge_gen.building(lctx, b_['m'], b_['name'], bidx, b_['eave'], b_['ridge'], b_['floorV'], b_['style'], b_['porch'])
        say('building %2d %-24s %-7s %d storey, eaves %.1f m, ridge %.1f m, %d doors%s' % (bidx, b_['name'] or '(unnamed)', b_['style'], nst_,
                                                                                      b_['eave'], b_['ridge'], nd_, ', porch' if b_['porch'] else ''))
        BULBS += bl_
for bidx, m in enumerate([] if (CITY or FPS) else BLD):
    hb = hag[m[xi, yi] & ngp]
    if len(hb) >= 30:
        eave = float(np.clip(np.percentile(hb, 15), 2.6, 40.0))
        ridge = float(max(np.percentile(hb, 98), eave))
    else:
        eave = ridge = 4.0                                              # (no returns on it: a one-storey guess)
    ix, jx = np.nonzero(m)
    i0, i1, j0, j1 = max(ix.min() - 6, 0), min(ix.max() + 7, N), max(jx.min() - 6, 0), min(jx.max() + 7, N)
    mm = m[i0:i1, j0:j1]
    Gm = float(np.median(G[m]))
    baseV = int(round((Gm - zmin) / V))
    eaveV = baseV + int(round(eave / V))
    rise = ridge - eave
    din = ndimage.distance_transform_edt(mm)                            # cells in from the wall
    pitched = rise > 0.8
    if pitched:
        slope = rise / max(float(din.max()) * V, 0.5)
        roofTop = eaveV + np.round(din * slope).astype(np.int32)
    else:
        roofTop = eaveV + np.where(din <= 2, 6, 0).astype(np.int32)      # (a flat roof's parapet)
    # the columns: from the ground to the roof
    ci_, cj_ = np.nonzero(mm)
    gi_, gj_ = ci_ + i0, cj_ + j0
    lo, hi = gv[gi_, gj_] + 1, roofTop[ci_, cj_]
    n = np.maximum(hi - lo + 1, 0)
    rep = np.repeat(np.arange(len(lo)), n)
    z = lo[rep] + (np.arange(n.sum()) - np.repeat(np.cumsum(n) - n, n))
    # which way each wall faces, and the place along it (the windows' rhythm)
    di, dj = ndimage.sobel(din, 0), ndimage.sobel(din, 1)
    along = np.where(np.abs(di) > np.abs(dj), np.arange(mm.shape[1])[None, :] + j0, np.arange(mm.shape[0])[:, None] + i0)
    edge = (din <= 1.5)[ci_, cj_][rep]
    a = along[ci_, cj_][rep] % 30
    hrel = z - baseV
    f = hrel % 30
    below = z < eaveV - 3
    win = edge & below & (hrel >= 8) & (f >= 9) & (f < 22) & (a >= 8) & (a < 22)
    frame = edge & below & (hrel >= 8) & ~win & (f >= 8) & (f <= 22) & (a >= 7) & (a <= 22)
    wc, kind = WALLS[bidx % len(WALLS)]
    col = np.tile(np.array(wc, np.float32), (len(z), 1))
    if kind == 'boards':
        col *= np.where(z % 3 == 0, 0.84, 1.0)[:, None]
    elif kind == 'stone':
        mortar = (z % 4 == 0) | (((a + 4 * ((z // 4) % 2)) % 8) == 0)
        col = np.where(mortar[:, None], col * 1.18, col * (0.92 + 0.08 * ((a * 7 + z * 3) % 5 == 0))[:, None])
    else:
        col *= (0.96 + 0.04 * (((gi_[rep] * 31 + gj_[rep] * 17 + z * 7) % 5) == 0))[:, None]
    col = np.where((z < baseV + 5)[:, None], np.array([110, 104, 96], np.float32), col)    # the foundation course
    col = np.where(win[:, None], GLASS, col)
    col = np.where(frame[:, None], TRIM, col)
    # the roof: the photo's colour of it (darkened), in shingle courses
    rc = (pho[i0:i1, j0:j1][mm].mean(0) * 0.6) if pho is not None else np.array([74, 68, 64], np.float32)
    rcol = np.tile(rc.astype(np.float32), (len(z), 1)) * np.where(z % 3 == 0, 0.82, 1.0)[:, None]
    isroof = z >= eaveV if pitched else (z >= eaveV - 1)
    col = np.where(isroof[:, None], rcol, col)
    parts_p.append(np.stack([gi_[rep], gj_[rep], z], 1).astype(np.int32))
    parts_c.append(col.astype(np.float32))
    # the eaves: 0.4 m of roof past the walls, sloping on down, two voxels thick
    if pitched:
        dout = ndimage.distance_transform_edt(~mm)
        ring = (dout > 0) & (dout <= 4)
        ri, rj = np.nonzero(ring)
        rt = eaveV - np.round(dout[ri, rj] * slope).astype(np.int32)
        for dz in (0, -1):
            parts_p.append(np.stack([ri + i0, rj + j0, rt + dz], 1).astype(np.int32))
            parts_c.append(np.tile(rc.astype(np.float32) * (0.9 if dz else 1.0), (len(ri), 1)))
    nb += 1
if not FPS:
    say('buildings: %d made' % nb)
# THE TREES, GROWN: every measured tree through pinegen (grow_trees.exe), each at its own crown top, its trunk's foot
# seated 0.3 m into the ground there, its wide way turned along its crown's
t3 = time.time()
GROW = os.path.join(ROOT, 'engine', 'tools', 'grow_trees.exe')
tdir = os.path.join(OUTDIR, 'trees')
if os.path.isdir(tdir):
    for fn in os.listdir(tdir):
        os.remove(os.path.join(tdir, fn))
os.makedirs(tdir, exist_ok=True)
with open(os.path.join(OUTDIR, 'trees.txt'), 'w') as f:
    for k, t in enumerate(TREES):
        f.write('%d %d %.2f %.2f %.2f %d %d\n' % (k, t['kind'], t['h'], t['crown'], t['asp'], t['form'], t['seed']))
import subprocess  # noqa: E402
subprocess.run([GROW, os.path.join(OUTDIR, 'trees.txt'), tdir], check=True, stdout=subprocess.DEVNULL)
placed = 0
bnear = ndimage.binary_dilation(foot, iterations=8) if FPS else None
for k, t in enumerate(TREES):
    p = os.path.join(tdir, '%d.vox' % k)
    if not os.path.exists(p):
        continue
    txyz, tci, tpal = vtl.load_scene(p)
    txyz = txyz - txyz.min(0)
    low = txyz[:, 2] < 5
    cx, cy = (txyz[low, 0].mean(), txyz[low, 1].mean()) if low.any() else (txyz[:, 0].mean(), txyz[:, 1].mean())
    dx, dy = txyz[:, 0] - int(round(cx)), txyz[:, 1] - int(round(cy))
    if t['along_j']:                                                    # (its wide way along the crown's long way)
        dx, dy = -dy, dx
    gi_, gj_ = t['i'] + dx, t['j'] + dy
    ok = (gi_ >= 0) & (gi_ < N) & (gj_ >= 0) & (gj_ < N)
    base = gv[min(max(t['i'], 0), N - 1), min(max(t['j'], 0), N - 1)] + 1 - 3
    if FPS:   # (no bough through a wall or into a room: nothing of a tree over a building's outline under 15 m)
        gc_, hc_ = np.clip(gi_, 0, N - 1), np.clip(gj_, 0, N - 1)
        ok &= ~(bnear[gc_, hc_] & (base + txyz[:, 2] < gv[gc_, hc_] + 150))
    parts_p.append(np.stack([gi_[ok], gj_[ok], base + txyz[ok, 2]], 1).astype(np.int32))
    parts_c.append(tpal[np.maximum(tci[ok].astype(int) - 1, 0)].astype(np.float32))
    placed += 1
say('trees: %d grown and planted in %.0f s' % (placed, time.time() - t3))
# THE COVER, THE FENCE, THE WATER (tools/lodge_gen.py)
if FPS:
    trunks = np.zeros((N, N), bool)
    for t in TREES:
        trunks[min(max(t['i'], 0), N - 1), min(max(t['j'], 0), N - 1)] = True
    trunks = ndimage.binary_dilation(trunks, iterations=14)
    made = lodge_gen.props(lctx, foot, LAKE, trunks)
    say('cover: ' + ', '.join('%d %s' % (v_, k_) for k_, v_ in sorted(made.items())))
    nfence = lodge_gen.fence(lctx, ndimage.binary_dilation(LAKE, iterations=30) | ndimage.binary_dilation(foot, iterations=10))
    say('fence: %.0f m round the map' % (nfence * V))
if LAKE.any():
    if not FPS:
        import lodge_gen  # noqa: E402
        lctx = lodge_gen.Ctx(N=N, V=V, gv=gv, parts_p=parts_p, parts_c=parts_c)
    lakeV = int(round((lakeZ - zmin) / V))
    ext = int(PL.get('lakeExt', 0))
    nw_ = lodge_gen.lake(lctx, LAKE, lakeV, gv, ext, int(round((lakeZ - 3.2 - zmin) / V)))
    say('water: %d voxels (%d m more of open lake past the square)' % (nw_, ext * V))

P = np.concatenate(parts_p)
RGB = np.concatenate(parts_c)
P[:, 2] = np.maximum(P[:, 2], 0)
# THE COLOURS: 84 of them (the level's table has ~100 free), k-means on a sample, every voxel to its nearest
# (...but the SCREEN marker -- city_gen.SCREEN, (1, 1, 254) -- kept out of it: its own entry, exact, no tone curve; the
#  engine animates whatever wears it)
scr = (RGB[:, 0] == 1) & (RGB[:, 1] == 1) & (RGB[:, 2] == 254)
wat = (RGB[:, 0] == 2) & (RGB[:, 1] == 104) & (RGB[:, 2] == 200)      # (lodge_gen.WATER_RGB: the engine's water)
rest = RGB[~scr & ~wat]
samp = rest[np.random.default_rng(1).choice(len(rest), min(300000, len(rest)), replace=False)]
cent, _ = kmeans2(samp, 84, minit='++', seed=1)
cid, _ = vq(RGB, cent)
pal = [vtl.level_colour([int(np.clip(v, 0, 255)) for v in c]) for c in cent]
if scr.any():
    cid[scr] = len(pal)
    pal.append((1, 1, 254))
    say('screens: %d voxels animated' % int(scr.sum()))
if wat.any():
    cid[wat] = len(pal)
    pal.append((2, 104, 200))
pal += [(0, 0, 0)] * (256 - len(pal))
# (later parts win a cell -- the trunk over the leaves, the leaves over the ground's top)
NJ = int(P[:, 1].max()) + 1                       # (past N when a lake runs on beyond the square)
lin3 = (P[:, 2].astype(np.int64) * NJ + P[:, 1]) * N + P[:, 0]
_u, last = np.unique(lin3[::-1], return_index=True)
keep = len(lin3) - 1 - last
say('voxels: %d (%d before overlaps), %d x %d x %d = %.0f x %.0f x %.1f m; built in %.0f s'
    % (len(keep), len(P), N, N, int(P[:, 2].max()) + 1, BUILD_M, BUILD_M, (P[:, 2].max() + 1) * V, time.time() - t2))
# WHERE YOU ARRIVE: open ground (no roof, no crown within 1.5 m) nearest the SOUTH edge's middle, facing the town -- over
# Main Street and its pines to the big building (the north edge's middle stood you against that building's wall)
openg = ~ndimage.binary_dilation(foot | canopy | LAKE, iterations=15)
openg[:70, :] = openg[-70:, :] = False            # (not in the edge's band: a city's backdrop buildings stand there)
openg[:, :70] = openg[:, -70:] = False
cand = np.argwhere(openg)
want = np.array([N // 2, 80])
if PL.get('arrive'):   # (a place's own arrival -- Washington Pass: the Overlook's rim, OpenStreetMap's viewpoint)
    ua, va = to_local(*merc(*PL['arrive']))
    want = np.array([int((ua + half) / V), int((va + half) / V)])
spawn = tuple(int(v) for v in cand[np.argmin(((cand - want) ** 2).sum(1))]) if len(cand) else None
say('arrival: cell %s (%.1f, %.1f m from the south-west corner)' % (spawn, spawn[0] * V, spawn[1] * V) if spawn else 'arrival: none open')
# THE BOT'S ROUTES (a shooter map): <name>.nav as tools/fps_map6.py writes it -- a node every 8 m on open ground (nothing
# standing 0.3-1.8 m over the ground within 0.4 m: no wall, trunk, rock, fence; no water over the knee), an edge between
# neighbours whose straight line is open, the part joined to the arrival; ten spawn points spread over it
if FPS and spawn is not None:
    q = P[keep]
    q = q[q[:, 1] < N]
    rel = q[:, 2] - gv[q[:, 0], q[:, 1]]
    blk = np.zeros((N, N), bool)
    hit = (rel >= 3) & (rel <= 18)
    blk[q[hit, 0], q[hit, 1]] = True
    if LAKE.any():
        blk |= LAKE & (int(round((lakeZ - zmin) / V)) - gv > 5)
    blk = ndimage.binary_dilation(blk, iterations=4)
    free = ~blk
    free[:30, :] = free[-30:, :] = False
    free[:, :30] = free[:, -30:] = False
    fd, (fi_, fj_) = ndimage.distance_transform_edt(~free, return_indices=True)
    STEP = 80
    nodes, at = [], {}
    for a in range(60, N - 59, STEP):
        for b in range(60, N - 59, STEP):
            if fd[a, b] > 30:
                continue
            na, nb_ = int(fi_[a, b]), int(fj_[a, b])
            at[(a, b)] = len(nodes)
            nodes.append((na, nb_))

    def clear_line(p0, p1):
        n_ = int(max(abs(p1[0] - p0[0]), abs(p1[1] - p0[1])) // 2) + 2
        ia = np.round(np.linspace(p0[0], p1[0], n_)).astype(int)
        ja = np.round(np.linspace(p0[1], p1[1], n_)).astype(int)
        if not free[ia, ja].all():
            return False
        hz = gv[ia, ja]
        return int(np.abs(np.diff(hz)).max(initial=0)) <= 4          # (no step over 0.4 m between samples)
    edges = []
    for (a, b), k in at.items():
        for da, db in ((STEP, 0), (0, STEP), (STEP, STEP), (STEP, -STEP)):
            k2 = at.get((a + da, b + db))
            if k2 is not None and clear_line(nodes[k], nodes[k2]):
                edges.append((k, k2))
    # the part joined to the arrival
    par = list(range(len(nodes)))

    def root(x):
        while par[x] != x:
            par[x] = par[par[x]]
            x = par[x]
        return x
    for a, b in edges:
        par[root(a)] = root(b)
    if nodes:
        sp = np.array(spawn)
        k0 = int(np.argmin([((np.array(n_) - sp) ** 2).sum() for n_ in nodes]))
        comp = [k for k in range(len(nodes)) if root(k) == root(k0)]
        remap = {k: i for i, k in enumerate(comp)}
        nodes2 = [nodes[k] for k in comp]
        edges2 = [(remap[a], remap[b]) for a, b in edges if a in remap and b in remap]
        # ten spawns, each the node farthest from those already chosen (the arrival first)
        chosen = [remap[k0]]
        NP = np.array(nodes2, float)
        while len(chosen) < min(10, len(nodes2)):
            dmin = np.min([((NP - NP[c]) ** 2).sum(1) for c in chosen], axis=0)
            chosen.append(int(np.argmax(dmin)))
        g0 = gv[spawn[0], spawn[1]]
        with open(os.path.join(vtl.LEVEL, NAME + '.nav'), 'w', newline='\n') as f:
            f.write("# the bot's routes and the spawn points (m from the map corner, y over its ground) -- tools/live_lidar_test.py\n")
            f.write('# spawn x y z | node x y z (numbered from 0 in order) | edge i j\n')
            f.write('map %s\n' % NAME)
            for c in chosen:
                a, b = nodes2[c]
                f.write('spawn %.2f %.2f %.2f\n' % (a * V + 0.05, (gv[a, b] - g0) * V + 0.1, b * V + 0.05))
            for a, b in nodes2:
                f.write('node %.2f %.2f %.2f\n' % (a * V + 0.05, (gv[a, b] - g0) * V, b * V + 0.05))
            for a, b in edges2:
                f.write('edge %d %d\n' % (a, b))
        say('routes: %d nodes, %d edges (%d nodes cut off), %d spawn points' % (len(nodes2), len(edges2), len(nodes) - len(nodes2), len(chosen)))
# THE ROOMS' LAMPS: <name>.bulbs, "map x y z" -- metres from the map's corner, y over the row World::levelGroundRow
# calls the ground (the commonest column top -- here the lake's surface), worked out the same way
if FPS and BULBS:
    q = P[keep]
    top = np.zeros(int(q[:, 1].max() + 1) * N, np.int32)
    np.maximum.at(top, q[:, 1].astype(np.int64) * N + q[:, 0], q[:, 2].astype(np.int32))
    vals, cnts = np.unique(top[top > 0], return_counts=True)
    grow_ = int(vals[np.argmax(cnts)])
    with open(os.path.join(vtl.LEVEL, NAME + '.bulbs'), 'w', newline='\n') as f:
        f.write("# the rooms' lamps: map x y z (m from the map corner, y over its ground row) -- tools/live_lidar_test.py\n")
        for (a, b, z) in BULBS[:64]:
            f.write('%s %.2f %.2f %.2f\n' % (NAME, a * V + 0.05, (z - grow_) * V, b * V + 0.05))
    say('lamps: %d in the rooms (the engine takes 64), over row %d' % (len(BULBS), grow_))
vtl.write_level(P[keep], (cid[keep] + 1).astype(np.uint8), pal, NAME, 'USGS 3DEP lidar + NAIP, live', spawn=spawn)
say('TOTAL from nothing to a level: %.0f s (lidar %.0f s, photo %.0f s, voxels %.0f s)'
    % (time.time() - T0, t_fetch, (t2 - t1), time.time() - t2))
os.makedirs(OUTDIR, exist_ok=True)
open(os.path.join(OUTDIR, 'report.txt'), 'w').write('\n'.join(REPORT) + '\n')
