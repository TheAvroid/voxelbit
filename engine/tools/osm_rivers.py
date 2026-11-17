"""OpenStreetMap's rivers and creeks -> a baked map's flowing water (user 2026-11-15: "finish the shore surf... then
floating and a boat with a wake.... bring rivers").

    py -3 tools/osm_rivers.py --place diablo [--km 50] [--refetch] [--no-cover] [--undo]

THE PHOTO MISSES THE CREEKS: a baked map's water is cover class 5 where NAIP's photo read water, so a creek under its
trees, in a shaded gully or white with rapids is a dotted line of puddles (Thunder Creek above Diablo Lake: a dry valley).
This lays OSM's waterways back in.

1. the waterways: every OSM `waterway` river / stream / canal LINE in the square and every river AREA (natural=water +
   water=river, waterway=riverbank; ways and multipolygon relations), cached as <place dir>/osm_rivers.json. Not a
   tunnel or culvert (piped under a road), not an intermittent stream (dry most of the year -- the Cascades' mountains
   are combed with them).
   Width: OSM's `width` where it has one, else river 14 m, canal 8 m, stream 3 m.
2. THE FLOW (-> <bake>.vbrivers): each line's segments, drawn DOWNSTREAM (OSM's own rule for waterways; a line whose
   end stands 3 m over its start is turned round), "VBRIVER1", int32 n, n x {x0 z0 x1 z1 half speed flags along}
   float32 WORLD metres (x = E - ce, z = cn - N). speed: Manning's v = R^(2/3) S^(1/2) / n (n 0.045 for a mountain
   stream, R from the width), S the water's slope along it over ~60 m -- the DEM under the line made to fall only
   downstream first (a running minimum: a lidar bump in the bed is not the river going uphill). 0.25..4.5 m/s.
   flags: 1 STILL (the line runs through a lake the photo already had: a reservoir is not a river), 2 RAPIDS (S over
   4%: white water). The engine (ClipGround::loadRivers, TraceGround riverFlow) carries the ripples and foam along it
   and the current pushes what floats.
3. --cover (default; --no-cover skips): the 1 m cells under each line's width (and each river area) become cover class
   5, their colour nibble kept. The engine then does the rest as for any creek the photo did see: the water flush with
   the lower bank within 6 m (ClipGround::shoreOf) and a bed dug under it by the shore rule. No DEM change. The cells it
   changed are kept in <bake>.vbcov.rivers-undo (int64 index, uint8 old byte -- a 5 GB copy of the cover is not), then
   vbtiles.exe rebuilds the .vbtile. Trees and shrubs whose foot is in the new water go (each file kept once as
   .before-rivers).
   --undo: the cover put back from the undo file, the trees and shrubs from .before-rivers, the .vbtile rebuilt.
"""
import json, math, os, shutil, struct, subprocess, sys, time, urllib.parse, urllib.request
import numpy as np

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from places import P, NAME

KM = int(sys.argv[sys.argv.index('--km') + 1]) if '--km' in sys.argv else P['km']
W = KM * 1000
BAKE = P['dir'] + '/bake/%s%d' % (P['prefix'], KM)
TOOLS = os.path.dirname(os.path.abspath(__file__))
CACHE = P['dir'] + '/osm_rivers.json'
MIRRORS = ('https://overpass-api.de/api/interpreter', 'https://overpass.private.coffee/api/interpreter',
           'https://overpass.kumi.systems/api/interpreter', 'https://lz4.overpass-api.de/api/interpreter')
WIDTH = {'river': 14.0, 'canal': 8.0, 'stream': 3.0}
TILE = 2000
MAX_SLOPE = 0.12
UNDO = BAKE + '.vbcov.rivers-undo'


def log(s):
    print(s, flush=True)


def lonlat_box():
    from pyproj import Transformer
    t = Transformer.from_crs('EPSG:%d' % (26900 + P['zone']), 'EPSG:4326', always_xy=True)
    xs, ys = t.transform([P['ce'] - W / 2, P['ce'] + W / 2, P['ce'] - W / 2, P['ce'] + W / 2],
                         [P['cn'] - W / 2, P['cn'] - W / 2, P['cn'] + W / 2, P['cn'] + W / 2])
    return min(ys), min(xs), max(ys), max(xs)


def fetch():
    if os.path.exists(CACHE) and '--refetch' not in sys.argv:
        return json.load(open(CACHE, encoding='utf-8'))
    s, w, n, e = lonlat_box()
    bb = '(%.5f,%.5f,%.5f,%.5f)' % (s, w, n, e)
    q = ('[out:json][timeout:180];(way["waterway"~"^(river|stream|canal|riverbank)$"]%s;'
         'way["natural"="water"]["water"="river"]%s;rel["natural"="water"]["water"="river"]%s;'
         'rel["waterway"="riverbank"]%s;);out geom tags;' % (bb, bb, bb, bb))
    for attempt in range(6):
        for url in MIRRORS:
            try:
                req = urllib.request.Request(url, data=urllib.parse.urlencode({'data': q}).encode(),
                                             headers={'User-Agent': 'voxelbit-map-tools/1.0'})
                body = urllib.request.urlopen(req, timeout=240).read()
                if body[:1] == b'{':
                    open(CACHE, 'wb').write(body)
                    log('osm: %d bytes from %s' % (len(body), url))
                    return json.loads(body)
                log('osm: %s busy' % url)
            except Exception as ex:
                log('osm: %s %s' % (url, ex))
        time.sleep(15 * (attempt + 1))
    sys.exit('osm: every Overpass mirror refused')


def parse_width(v, dflt):
    try:
        x = float(str(v).replace('m', '').split(';')[0].strip())
        return x if 0.5 <= x <= 400 else dflt
    except (ValueError, TypeError):
        return dflt


def lines_and_areas(osm):
    """lines: [(x array, z array, width, kind)], areas: [list of (x, z) rings] in the map's frame"""
    from pyproj import Transformer
    t = Transformer.from_crs('EPSG:4326', 'EPSG:%d' % (26900 + P['zone']), always_xy=True)

    def xz(g):
        E, N = t.transform([p['lon'] for p in g], [p['lat'] for p in g])
        return np.asarray(E) - P['ce'], P['cn'] - np.asarray(N)

    lines, areas, cnt = [], [], {}
    for el in osm.get('elements', []):
        tg = el.get('tags', {})
        if el['type'] == 'relation':
            for m in el.get('members', []):
                if m.get('role') == 'outer' and m.get('geometry'):
                    areas.append(xz(m['geometry']))
            cnt['area rel'] = cnt.get('area rel', 0) + 1
            continue
        g = el.get('geometry') or []
        if len(g) < 2:
            continue
        ww = tg.get('waterway')
        if ww == 'riverbank' or tg.get('natural') == 'water':
            if len(g) >= 4:
                areas.append(xz(g))
                cnt['area way'] = cnt.get('area way', 0) + 1
            continue
        if ww not in WIDTH or tg.get('tunnel') not in (None, 'no') or tg.get('intermittent') == 'yes' or \
           tg.get('seasonal') == 'yes' or tg.get('location') == 'underground':
            continue
        x, z = xz(g)
        lines.append((x, z, parse_width(tg.get('width'), WIDTH[ww]), ww, tg.get('name', '')))
        cnt[ww] = cnt.get(ww, 0) + 1
    log('  ' + '  '.join('%s %d' % kv for kv in sorted(cnt.items())))
    return lines, areas


class Dem:
    """the map's 1 m heights (float32, row z, col x; the map's frame + W/2)"""
    def __init__(self):
        self.a = np.memmap(BAKE + '.vbdem', np.float32, 'r', 104, (W, W))

    def at(self, x, z):
        i = np.clip(np.round(x + W / 2).astype(int), 0, W - 1)
        j = np.clip(np.round(z + W / 2).astype(int), 0, W - 1)
        o = np.argsort(j * W + i)   # (in file order: a memmap's random reads are slow)
        out = np.empty(len(x), np.float32)
        out[o] = self.a[j[o], i[o]]
        return out


def densify(x, z, step=5.0):
    px, pz = [x[0]], [z[0]]
    for k in range(len(x) - 1):
        L = math.hypot(x[k + 1] - x[k], z[k + 1] - z[k])
        n = max(1, int(math.ceil(L / step)))
        for s in range(1, n + 1):
            px.append(x[k] + (x[k + 1] - x[k]) * s / n)
            pz.append(z[k] + (z[k + 1] - z[k]) * s / n)
    return np.asarray(px), np.asarray(pz)


def upstream(lines, dem):
    """THE STREAM'S SIZE FROM ITS NETWORK (OSM tags Thunder Creek -- 20 m across where it meets Diablo Lake -- a plain
    `stream` with no width): every line turned to run downhill, the vertices joined where two lines share one (a
    tributary meets its main stem at a shared node), and each vertex's UPSTREAM LENGTH -- the network that drains through
    it, km -- summed down the graph in topological order. Returns the lines (turned) and per-line arrays of it."""
    turned, flip = [], 0
    for x, z, width, kind, name in lines:
        h = dem.at(np.asarray([x[0], x[-1]]), np.asarray([z[0], z[-1]]))
        if h[1] - h[0] > 3.0:   # (drawn upstream: OSM's rule broken -- turn it round)
            x, z = x[::-1], z[::-1]
            flip += 1
        turned.append((x, z, width, kind, name))
    key = lambda a, b: (int(round(a * 10)), int(round(b * 10)))
    ids, nxt, edges = {}, [], []
    lv = []
    for x, z, *_ in turned:
        v = [ids.setdefault(key(a, b), len(ids)) for a, b in zip(x.tolist(), z.tolist())]
        lv.append(v)
        for k in range(len(v) - 1):
            if v[k] != v[k + 1]:
                edges.append((v[k], v[k + 1], math.hypot(x[k + 1] - x[k], z[k + 1] - z[k])))
    n = len(ids)
    indeg = np.zeros(n, np.int64)
    out_e = [[] for _ in range(n)]
    for a, b, L in edges:
        out_e[a].append((b, L))
        indeg[b] += 1
    acc = np.zeros(n)
    q = [i for i in range(n) if indeg[i] == 0]
    seen, forced = 0, 0
    done = np.zeros(n, bool)
    # (A LOOP -- a delta's braids, a way drawn against the others -- would stop the sum dead: every vertex in it and all
    #  downstream of it left at 0 km, Thunder Creek's last 3 km a 3 m trickle. Stuck, the loop's HIGHEST vertex not yet
    #  summed is let go, and the sum runs on through it)
    hv = None
    while True:
        while q:
            a = q.pop()
            if done[a]:
                continue
            done[a] = True
            seen += 1
            for b, L in out_e[a]:   # (a braid's split shares what drains through it, or every rejoin counts it twice)
                acc[b] += acc[a] / len(out_e[a]) + L
                indeg[b] -= 1
                if indeg[b] <= 0 and not done[b]:
                    q.append(b)
        if seen >= n:
            break
        if hv is None:
            kx = np.zeros(n)
            kz = np.zeros(n)
            for (ix, iz), i in ids.items():
                kx[i], kz[i] = ix / 10.0, iz / 10.0
            hv = dem.at(kx, kz)
        left = np.nonzero(~done & (indeg > 0))[0]
        if not len(left):
            break
        q.append(int(left[np.argmax(hv[left])]))
        forced += 1
    log('network: %d vertices, %d edges, %d lines turned round to run downhill, %d loops (braids) opened at their top' %
        (n, len(edges), flip, forced))
    # (a tributary's LAST vertex is its confluence, on the main stem: it takes its own last reach, not the river's size)
    res = []
    for (x, z, *_), v in zip(turned, lv):
        a = acc[np.asarray(v)].copy()
        if len(v) > 1:
            a[-1] = a[-2] + math.hypot(x[-1] - x[-2], z[-1] - z[-2])
        res.append(a / 1000.0)
    return turned, res


def flow(lines, dem, cov0):
    """the segments: x0 z0 x1 z1 half speed flags along (downstream)"""
    out, flip, still, rapid, steep = [], 0, 0, 0, [0]  # (flip: counted in upstream)
    inside = lambda x, z: (np.abs(x) < W / 2 - 1) & (np.abs(z) < W / 2 - 1)
    lines, ups = upstream(lines, dem)
    named = {}
    for (x0_, z0_, width, kind, name), up in zip(lines, ups):
        x, z = densify(x0_, z0_)
        # each densified point's upstream km: the vertices' own, carried along each edge by its length
        s0 = np.concatenate([[0.0], np.cumsum(np.hypot(np.diff(x0_), np.diff(z0_)))])
        s1 = np.concatenate([[0.0], np.cumsum(np.hypot(np.diff(x), np.diff(z)))])
        upk = np.interp(s1, s0, up) if len(s0) > 1 and s0[-1] > 0 else np.full(len(x), up[0])
        # ITS WIDTH: OSM's own where tagged (WIDTH holds only the class's default), else by the network: 2 m + 1.6 L^0.55
        # (L km upstream of OSM's dense network -- 1 km 3.6 m, 150 km 27 m (Thunder Creek), 900 km 69 m (the Skagit); hydraulic geometry's w ~ Q^0.5 with Q ~ area ~ L^1.1),
        # never narrower than the class's default
        wd = np.maximum(width, np.minimum(2.0 + 1.6 * upk ** 0.55, 40.0 if kind == 'stream' else 120.0)) \
            if width == WIDTH[kind] else np.full(len(x), width)
        if name:
            named[name] = max(named.get(name, (0, 0)), (float(upk.max()), float(wd.max())))
        ok = inside(x, z)
        if ok.sum() < 2:
            continue
        x, z, wd = x[ok], z[ok], wd[ok]
        h = dem.at(x, z)
        hw = np.minimum.accumulate(h)   # the water only falls downstream
        s = np.concatenate([[0.0], np.cumsum(np.hypot(np.diff(x), np.diff(z)))])
        # the slope over ~60 m round each point
        S = np.zeros(len(x))
        for k in range(len(x)):
            a = np.searchsorted(s, s[k] - 30.0)
            b = min(len(x) - 1, np.searchsorted(s, s[k] + 30.0))
            S[k] = max(0.0, (hw[a] - hw[b]) / max(s[b] - s[a], 1.0))
        # STILL: the photo's water all round (a lake or reservoir the line runs through) -- 85% of a disc 3 widths + 15 m
        lake = np.zeros(len(x), bool)
        for k in range(0, len(x), 4):
            R = int(1.5 * wd[k] + 15)
            i, j = int(round(x[k] + W / 2)), int(round(z[k] + W / 2))
            blk = cov0[max(0, j - R):j + R + 1:3, max(0, i - R):i + R + 1:3]
            lake[k:k + 4] = blk.size and ((blk >> 4) == 5).mean() > 0.85
        d = 0.35 + 0.035 * wd   # (a mountain stream's depth by its width: 3 m -> 0.45, 14 m -> 0.84, 40 m -> 1.75)
        # JARRETT'S n FOR A STEEP BED (1984: n = 0.39 S^0.38 R^-0.16 -- boulders and step pools hold a mountain stream back;
        # Manning's 0.045 put every Cascades creek at the 4.5 m/s cap): ~1..2.5 m/s on any slope, as they run
        n = np.maximum(0.03, 0.39 * np.maximum(S, 1e-4) ** 0.38 * d ** -0.16)
        v = np.clip((1.0 / n) * d ** (2.0 / 3.0) * np.sqrt(S), 0.3, 4.0)
        for k in range(len(x) - 1):
            if math.hypot(x[k + 1] - x[k], z[k + 1] - z[k]) < 0.05:
                continue
            # TOO STEEP TO LIE AS WATER (over 12%: a cascade down rock): left dry -- the water's level is the lowest bank
            # within 6 m (ClipGround::shoreOf), so on a 30 degree gully it would cut a trench 3 m deep down the mountain
            if max(S[k], S[k + 1]) > MAX_SLOPE:
                steep[0] += 1
                continue
            fl = 1 if (lake[k] and lake[k + 1]) else (2 if max(S[k], S[k + 1]) > 0.04 else 0)
            still += fl == 1
            rapid += fl == 2
            out.append([x[k], z[k], x[k + 1], z[k + 1], 0.25 * (wd[k] + wd[k + 1]), 0.0 if fl == 1 else 0.5 * (v[k] + v[k + 1]),
                        float(fl), s[k]])
    a = np.asarray(out, np.float32).reshape(-1, 8)
    for nm, (L, w) in sorted(named.items(), key=lambda kv: -kv[1][0])[:12]:
        log('  %-28s %6.1f km upstream, %5.1f m wide' % (nm, L, w))
    log('flow: %d segments (%d too steep, left dry); %d still (in a lake), %d '
        'rapids; speed median %.2f p90 %.2f m/s' % (len(a), steep[0], still, rapid,
                         float(np.median(a[:, 5])) if len(a) else 0,
                         float(np.percentile(a[:, 5], 90)) if len(a) else 0))
    return a


def rasterize_tile(seg, areas_t, x0, z0, w, h):
    """bool (h, w) of 1 m cells under the lines' widths and the areas, tile corner (x0, z0) in the map's frame"""
    from PIL import Image, ImageDraw
    im = Image.new('L', (w, h), 0)
    dr = ImageDraw.Draw(im)
    for sx0, sz0, sx1, sz1, half in seg:
        a = (sx0 - x0, sz0 - z0)
        b = (sx1 - x0, sz1 - z0)
        wd = max(1, int(round(2 * half)))
        dr.line([a, b], fill=1, width=wd)
        r = half
        dr.ellipse([b[0] - r, b[1] - r, b[0] + r, b[1] + r], fill=1)   # (the joint round, no notch at a bend)
    for ax, az in areas_t:
        dr.polygon(list(zip((ax - x0).tolist(), (az - z0).tolist())), fill=1)
    return np.asarray(im, np.uint8).astype(bool)


def plant_cut(mask_tiles):
    """trees + shrubs standing in the new water out (each file kept as .before-rivers once)"""
    for ext in ('.vbtrees', '.vbshrubs'):
        p = BAKE + ext
        if not os.path.exists(p):
            continue
        if not os.path.exists(p + '.before-rivers'):
            shutil.copyfile(p, p + '.before-rivers')
        b = open(p + '.before-rivers', 'rb').read()
        n = struct.unpack('<i', b[8:12])[0]
        a = np.frombuffer(b[12:12 + 16 * n], np.float32).reshape(n, 4)
        i = np.clip(a[:, 0].astype(np.int64), 0, W - 1)   # (block metres, 0..W)
        j = np.clip(a[:, 1].astype(np.int64), 0, W - 1)
        gone = np.zeros(n, bool)
        for (tz, tx), m in mask_tiles.items():
            k = (i >= tx) & (i < tx + m.shape[1]) & (j >= tz) & (j < tz + m.shape[0])
            if k.any():
                gone[k] = m[j[k] - tz, i[k] - tx]
        keep = a[~gone]
        with open(p + '.part', 'wb') as f:
            f.write(b[:8] + struct.pack('<i', len(keep)) + keep.tobytes())
        os.replace(p + '.part', p)
        log('plants: %s -- %d of %d out of the new water' % (ext, int(gone.sum()), n))


def vbtiles():
    t0 = time.time()
    r = subprocess.run([os.path.join(TOOLS, 'vbtiles.exe'), BAKE + '.vbdem', BAKE + '.vbcov', BAKE + '.vbtile'],
                       capture_output=True, text=True)
    log('vbtiles exit %d in %.0f s: %s' % (r.returncode, time.time() - t0, (r.stdout.strip().splitlines() or [''])[-1]))
    if r.returncode:
        sys.exit(r.stderr[-2000:])


def undo_cover(cov):
    if not os.path.exists(UNDO):
        return 0
    u = np.fromfile(UNDO, np.uint8)
    n = len(u) // 9
    idx = u[:8 * n].view(np.int64)
    old = u[8 * n:9 * n]
    flat = cov[0].reshape(-1)
    o = np.argsort(idx)
    flat[idx[o]] = old[o]
    return n


def cover(seg, areas):
    cov = np.memmap(BAKE + '.vbcov', np.uint8, 'r+', 210, (2, W, W))
    # each area's box, for the tiles
    abox = [(ax.min(), az.min(), ax.max(), az.max()) for ax, az in areas]
    sb = np.stack([np.minimum(seg[:, 0], seg[:, 2]) - seg[:, 4], np.minimum(seg[:, 1], seg[:, 3]) - seg[:, 4],
                   np.maximum(seg[:, 0], seg[:, 2]) + seg[:, 4], np.maximum(seg[:, 1], seg[:, 3]) + seg[:, 4]], 1) \
        if len(seg) else np.zeros((0, 4))
    undo_i, undo_b, masks, wet = [], [], {}, 0
    for tz in range(0, W, TILE):
        for tx in range(0, W, TILE):
            x0, z0 = tx - W / 2, tz - W / 2
            x1, z1 = x0 + TILE, z0 + TILE
            k = (sb[:, 2] > x0) & (sb[:, 0] < x1) & (sb[:, 3] > z0) & (sb[:, 1] < z1)
            at = [areas[q] for q, b in enumerate(abox) if b[2] > x0 and b[0] < x1 and b[3] > z0 and b[1] < z1]
            if not k.any() and not at:
                continue
            m = rasterize_tile(seg[k][:, :5].tolist(), at, x0, z0, TILE, TILE)
            c0 = np.array(cov[0, tz:tz + TILE, tx:tx + TILE])
            # (water already, or a PAVED road -- class 12: a ford's road stays the road)
            new = m & ((c0 >> 4) != 5) & ((c0 >> 4) != 12)
            if not new.any():
                continue
            jj, ii = np.nonzero(new)
            undo_i.append((jj.astype(np.int64) + tz) * W + ii + tx)
            undo_b.append(c0[new].copy())
            c0[new] = np.uint8(5 << 4) | (c0[new] & 15)
            cov[0, tz:tz + TILE, tx:tx + TILE] = c0
            masks[(tz, tx)] = new
            wet += int(new.sum())
    cov.flush()
    del cov
    if undo_i:
        idx = np.concatenate(undo_i)
        old = np.concatenate(undo_b)
        with open(UNDO + '.part', 'wb') as f:
            f.write(idx.tobytes())
            f.write(old.tobytes())
        os.replace(UNDO + '.part', UNDO)
    log('cover: %d cells (%.2f km2) made water under the rivers; undo in %s' % (wet, wet / 1e6, UNDO))
    plant_cut(masks)
    vbtiles()


def main():
    if '--undo' in sys.argv:
        cov = np.memmap(BAKE + '.vbcov', np.uint8, 'r+', 210, (2, W, W))
        n = undo_cover(cov)
        cov.flush()
        del cov
        os.remove(UNDO) if os.path.exists(UNDO) else None
        for ext in ('.vbtrees', '.vbshrubs'):
            if os.path.exists(BAKE + ext + '.before-rivers'):
                os.replace(BAKE + ext + '.before-rivers', BAKE + ext)
        if os.path.exists(BAKE + '.vbrivers'):
            os.remove(BAKE + '.vbrivers')
        log('undo: %d cover cells back, plants back' % n)
        vbtiles()
        return
    osm = fetch()
    lines, areas = lines_and_areas(osm)
    log('%s: %d waterway lines, %d river areas' % (NAME, len(lines), len(areas)))
    dem = Dem()
    undone = False
    if os.path.exists(UNDO):   # (the lakes as the photo had them, not with last run's rivers in: the last run undone first)
        cov = np.memmap(BAKE + '.vbcov', np.uint8, 'r+', 210, (2, W, W))
        log('cover: %d cells put back from the last run first' % undo_cover(cov))
        cov.flush()
        del cov
        os.remove(UNDO)
        undone = True
    cov0 = np.memmap(BAKE + '.vbcov', np.uint8, 'r', 210, (2, W, W))[0]
    seg = flow(lines, dem, cov0)
    with open(BAKE + '.vbrivers.part', 'wb') as f:
        f.write(b'VBRIVER1' + struct.pack('<i', len(seg)) + seg.astype('<f4').tobytes())
    os.replace(BAKE + '.vbrivers.part', BAKE + '.vbrivers')
    log('wrote %s' % (BAKE + '.vbrivers'))
    del cov0
    if '--no-cover' not in sys.argv:
        cover(seg, areas)
    elif undone:
        vbtiles()


if __name__ == '__main__':
    main()
