"""OpenStreetMap's roads -> a baked map's <map>.vbroads, its cover and its plants (user 2026-11-12: "can you make the
roads look better. use actual roads.... darker grey concrete, with yellow doted street lines. like a road should look
like").

    py -3 tools/osm_roads.py --place diablo [--km 10] [--cover] [--plants] [--refetch]

1. the roads: every OSM `highway` way in the square (Overpass; cached as <place dir>/osm_roads.json), the PAVED drivable
   ones (primary .. service, not a surface OSM calls unpaved), not a tunnel or a bridge (the ground under those is the
   mountain or the lake). Width and paint by class: a highway 9 m with a yellow dashed middle line and white edge lines,
   a tertiary or unclassified road 6-6.5 m with the middle line, a street 6 m and a service road 4 m plain asphalt; a
   one-way way no middle line; `lanes` widens it (3.6 m a lane + shoulders).
   -> <bake>.vbroads: "VBROADS1", int32 n, n x {x0 z0 x1 z1 half flags dash0 pad} float32, WORLD metres (x = E - ce,
   z = cn - N: the map's own frame); the dash's phase carried along each way. The ground tracer draws them
   (TraceGround.slang roadPaint, ClipGround::loadRoads).
2. --cover: the 1 m cells within a road's half width + 0.5 m become cover class 12 (PAVED: level, no blade or stone),
   their colour nibble kept; then vbtiles.exe rebuilds the .vbtile (the old one kept as .vbtile.before-roads).
3. --plants: trees and shrubs whose foot stands on a road (half width + 0.5 m) taken out of <bake>.vbtrees / .vbshrubs
   (each kept as .before-roads once).
"""
import json, math, os, shutil, struct, subprocess, sys, time, urllib.parse, urllib.request
import numpy as np

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from places import P, NAME

KM = int(sys.argv[sys.argv.index('--km') + 1]) if '--km' in sys.argv else P['km']
W = KM * 1000
BAKE = P['dir'] + '/bake/%s%d' % (P['prefix'], KM)
TOOLS = os.path.dirname(os.path.abspath(__file__))
CACHE = P['dir'] + '/osm_roads.json'
MIRRORS = ('https://overpass-api.de/api/interpreter', 'https://overpass.private.coffee/api/interpreter',
           'https://overpass.kumi.systems/api/interpreter', 'https://lz4.overpass-api.de/api/interpreter')
UNPAVED = {'unpaved', 'dirt', 'ground', 'earth', 'gravel', 'fine_gravel', 'compacted', 'grass', 'sand', 'mud', 'pebblestone',
           'rock', 'wood', 'woodchips'}
# class -> (half width m, flags): 1 the yellow middle line, 2 white edge lines
KIND = {'motorway': (5.5, 2), 'trunk': (5.0, 3), 'primary': (4.5, 3), 'secondary': (4.0, 3), 'tertiary': (3.25, 1),
        'unclassified': (3.0, 1), 'residential': (3.0, 0), 'living_street': (2.5, 0), 'service': (2.0, 0),
        'motorway_link': (3.0, 2), 'trunk_link': (3.0, 2), 'primary_link': (3.0, 2), 'secondary_link': (3.0, 0),
        'tertiary_link': (3.0, 0)}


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
        return json.load(open(CACHE))
    s, w, n, e = lonlat_box()
    q = '[out:json][timeout:120];way["highway"](%.5f,%.5f,%.5f,%.5f);out geom tags;' % (s, w, n, e)
    for attempt in range(6):
        for url in MIRRORS:
            try:
                req = urllib.request.Request(url, data=urllib.parse.urlencode({'data': q}).encode(),
                                             headers={'User-Agent': 'voxelbit-map-tools/1.0'})
                body = urllib.request.urlopen(req, timeout=180).read()
                if body[:1] == b'{':
                    open(CACHE, 'wb').write(body)
                    log('osm: %d bytes from %s' % (len(body), url))
                    return json.loads(body)
                log('osm: %s busy' % url)
            except Exception as ex:
                log('osm: %s %s' % (url, ex))
        time.sleep(15 * (attempt + 1))
    sys.exit('osm: every Overpass mirror refused')


def segments(osm):
    from pyproj import Transformer
    t = Transformer.from_crs('EPSG:4326', 'EPSG:%d' % (26900 + P['zone']), always_xy=True)
    out, kept, km, groups = [], {}, {}, {}
    for wy in osm.get('elements', []):
        tg = wy.get('tags', {})
        h = tg.get('highway')
        if h not in KIND or tg.get('surface') in UNPAVED or tg.get('tunnel') not in (None, 'no') or \
           tg.get('bridge') not in (None, 'no') or tg.get('covered') == 'yes' or tg.get('area') == 'yes':
            continue
        g = wy.get('geometry') or []
        if len(g) < 2:
            continue
        half, flags = KIND[h]
        try:
            lanes = int(str(tg.get('lanes', '0')).split(';')[0])
        except ValueError:
            lanes = 0
        if lanes >= 3:
            half = max(half, 1.8 * lanes + 0.9)
        if tg.get('oneway') in ('yes', '1', '-1'):
            flags &= ~1
        E, N = t.transform([p['lon'] for p in g], [p['lat'] for p in g])
        x = np.asarray(E) - P['ce']
        z = P['cn'] - np.asarray(N)
        # ITS ROAD (the user's shot, 11-12: a highway's white edge ran straight across a side road's mouth): one id a ROAD
        # -- the class and its ref or name, so WA 20's many OSM ways are one road -- in the segment's last float; the
        # shader breaks a road's edge line where another road's asphalt is
        key = (h, tg.get('ref') or tg.get('name') or 'way %d' % wy.get('id', 0))
        rid = groups.setdefault(key, len(groups))
        along = 0.0
        for k in range(len(x) - 1):
            L = math.hypot(x[k + 1] - x[k], z[k + 1] - z[k])
            if L > 0.01:
                out.append([x[k], z[k], x[k + 1], z[k + 1], half, float(flags), along, float(rid)])
            along += L
        kept[h] = kept.get(h, 0) + 1
        km[h] = km.get(h, 0.0) + along / 1000.0
    for h in sorted(kept, key=lambda k: -km[k]):
        log('  %-14s %3d ways %6.1f km' % (h, kept[h], km[h]))
    # ...AND WHICH ENDS GO ON (the same shot: a white half circle at every way's end -- the distance to a segment rounds
    # off past its end): flags 4 = its start, 8 = its end meets another segment of the SAME road (a bend, WA 20's next
    # way); an end that does not (a dead end, a side road's mouth on the highway) draws no line -- the asphalt only
    ends = {}
    for i, s in enumerate(out):
        for e, (ex, ez) in enumerate(((s[0], s[1]), (s[2], s[3]))):
            ends.setdefault((round(ex * 20), round(ez * 20)), []).append((i, e))
    for i, s in enumerate(out):
        for e, (ex, ez) in enumerate(((s[0], s[1]), (s[2], s[3]))):
            if any(j != i and out[j][7] == s[7] for j, _ in ends.get((round(ex * 20), round(ez * 20)), [])):
                s[5] = float(int(s[5]) | (4 if e == 0 else 8))
    return np.asarray(out, np.float32).reshape(-1, 8)


def near_mask(seg, shape, cell, x0, z0, pad):
    """bool mask (rows z, cols x) of the cells whose middle is within half + pad of a segment"""
    m = np.zeros(shape, bool)
    for x1, z1, x2, z2, half, _, _, _ in seg:
        r = half + pad
        i0 = max(0, int((min(x1, x2) - r - x0) / cell)); i1 = min(shape[1] - 1, int((max(x1, x2) + r - x0) / cell) + 1)
        j0 = max(0, int((min(z1, z2) - r - z0) / cell)); j1 = min(shape[0] - 1, int((max(z1, z2) + r - z0) / cell) + 1)
        if i1 < i0 or j1 < j0:
            continue
        cx = x0 + (np.arange(i0, i1 + 1) + 0.5) * cell
        cz = z0 + (np.arange(j0, j1 + 1) + 0.5) * cell
        CX, CZ = np.meshgrid(cx, cz)
        dx, dz = x2 - x1, z2 - z1
        l2 = max(dx * dx + dz * dz, 1e-6)
        tt = np.clip(((CX - x1) * dx + (CZ - z1) * dz) / l2, 0, 1)
        d2 = (CX - (x1 + dx * tt)) ** 2 + (CZ - (z1 + dz * tt)) ** 2
        m[j0:j1 + 1, i0:i1 + 1] |= d2 <= r * r
    return m


def grade(seg, road, cov):
    """THE ROADBED LEVEL ACROSS (the first shot, 11-12: the lidar ground kept its cross-slope, so the asphalt read as
    10 cm steps across the lanes). On the road: the mean of the road's own heights round it (13 m, twice) -- level across,
    the long profile kept; a 4 m shoulder eased back to the ground (smoothstep). Water never moved. From the ORIGINAL
    ground (.vbdem.before-roads, made once), so a second run grades the same."""
    import cv2
    from scipy import ndimage
    if not os.path.exists(BAKE + '.vbdem.before-roads'):
        shutil.copyfile(BAKE + '.vbdem', BAKE + '.vbdem.before-roads')
    src = np.array(np.memmap(BAKE + '.vbdem.before-roads', np.float32, 'r', 104, (W, W)))
    water = (np.asarray(cov[0]) >> 4) == 5
    rd = road & ~water
    m = rd.astype(np.float32)
    tgt = src.copy()
    for _ in range(2):
        num = ndimage.uniform_filter(tgt * m, 13)
        den = ndimage.uniform_filter(m, 13)
        tgt = np.where(rd & (den > 0), num / np.maximum(den, 1e-6), tgt)
    numW = ndimage.uniform_filter(tgt * m, 21)
    denW = ndimage.uniform_filter(m, 21)
    tgtW = np.where(denW > 0, numW / np.maximum(denW, 1e-6), src)
    d = cv2.distanceTransform((~rd).astype(np.uint8), cv2.DIST_L2, 5)
    s = np.clip(d / 4.0, 0.0, 1.0)
    s = s * s * (3.0 - 2.0 * s)
    shoulder = (~rd) & (d <= 4.0) & (denW > 0) & ~water
    # ...AND TRULY LEVEL ACROSS (the third shot, 11-12: the 13 m mean still left a cross-slope -- zigzag 10 cm steps along
    # the lanes): each road cell takes the mean's height AT ITS NEAREST CENTRELINE POINT, so every cell across the road
    # shares one height and the only steps left are the grade's, straight across
    px = np.full((W, W), np.nan, np.float32)
    pz = np.full((W, W), np.nan, np.float32)
    best = np.full((W, W), np.inf, np.float32)
    for x1, z1, x2, z2, half, _, _, _ in seg:
        r = half + 0.5
        i0 = max(0, int((min(x1, x2) - r + W / 2))); i1 = min(W - 1, int((max(x1, x2) + r + W / 2)) + 1)
        j0 = max(0, int((min(z1, z2) - r + W / 2))); j1 = min(W - 1, int((max(z1, z2) + r + W / 2)) + 1)
        if i1 < i0 or j1 < j0:
            continue
        CX, CZ = np.meshgrid(np.arange(i0, i1 + 1) + 0.5 - W / 2, np.arange(j0, j1 + 1) + 0.5 - W / 2)
        dx, dz = x2 - x1, z2 - z1
        l2 = max(dx * dx + dz * dz, 1e-6)
        tt = np.clip(((CX - x1) * dx + (CZ - z1) * dz) / l2, 0, 1)
        qx, qz = x1 + dx * tt, z1 + dz * tt
        dd = np.hypot(CX - qx, CZ - qz).astype(np.float32)
        b = best[j0:j1 + 1, i0:i1 + 1]
        take = (dd < b) & (dd <= r)
        b[take] = dd[take]
        px[j0:j1 + 1, i0:i1 + 1][take] = qx[take]
        pz[j0:j1 + 1, i0:i1 + 1][take] = qz[take]
    ok = rd & np.isfinite(px)
    level = tgt.copy()
    level[ok] = ndimage.map_coordinates(tgt, [pz[ok] + W / 2 - 0.5, px[ok] + W / 2 - 0.5], order=1, mode='nearest')
    del px, pz, best
    out = src.copy()
    out[rd] = level[rd]
    out[shoulder] = tgtW[shoulder] * (1.0 - s[shoulder]) + src[shoulder] * s[shoulder]
    # NOT WHERE THE MEAN IS NOT A ROADBED (11-12, Diablo: the dams' crests -- Diablo Dam 57 m, Ross Dam 18 m -- where the
    # crest road's 13 m mean took in the dam's own face; a cliff edge the same): a cell that would move over 1.5 m keeps
    # its ground (a real roadbed here moved 0.08 m median, 0.59 m p95)
    far = np.abs(out - src) > 1.5
    out[far] = src[far]
    log('grade: %d cells left as they are (a move over 1.5 m: dam crests, cliff edges)' % int(far.sum()))
    moved = np.abs(out - src)
    dem = np.memmap(BAKE + '.vbdem', np.float32, 'r+', 104, (W, W))
    dem[:] = out
    dem.flush()
    del dem
    log('grade: %d road + %d shoulder cells; moved median %.2f m, p95 %.2f m, max %.2f m' % (
        int(rd.sum()), int(shoulder.sum()), float(np.median(moved[rd | shoulder])), float(np.percentile(moved[rd | shoulder], 95)),
        float(moved.max())))


def asphalt_water(seg, c0):
    """THE PHOTO'S 'WATER' ON THE ROADS IS ASPHALT (user 11-12, screenshot: turquoise water lying along WA 20). The
    cover classifier reads dark asphalt as water: Diablo had 42,533 water cells under its roads, in 1,231 blobs, the
    biggest 0.67 ha -- and NOT ONE of them part of the lake (the lake never reaches a road: the bridges are left out).
    So a water blob that touches a road and is under 2 ha is not water: if half of it lies within 6 m of the road it
    goes whole, else only its part in that corridor (a creek under a culvert keeps its banks). Its cells take the class
    and colour of the nearest land cell."""
    from scipy import ndimage
    water = (c0 >> 4) == 5
    corridor = near_mask(seg, (W, W), 1.0, -W / 2, -W / 2, 6.0)
    lab, n = ndimage.label(water, np.ones((3, 3), bool))
    area = np.bincount(lab.ravel(), minlength=n + 1)
    on = np.bincount(lab[corridor & water], minlength=n + 1)
    hit = (on > 0) & (area < 20000)
    hit[0] = False
    whole = hit & (on * 2 >= area)
    gone = 0
    for t, sl in enumerate(ndimage.find_objects(lab), 1):
        if sl is None or not hit[t]:
            continue
        j0, j1 = max(0, sl[0].start - 24), min(W, sl[0].stop + 24)
        i0, i1 = max(0, sl[1].start - 24), min(W, sl[1].stop + 24)
        box = c0[j0:j1, i0:i1]
        mine = lab[j0:j1, i0:i1] == t
        if not whole[t]:
            mine &= corridor[j0:j1, i0:i1]
        land = (box >> 4) != 5
        if not mine.any() or not land.any():
            continue
        jj, ii = ndimage.distance_transform_edt(~land, return_distances=False, return_indices=True)
        box[mine] = box[jj[mine], ii[mine]]
        gone += int(mine.sum())
    log('cover: %d asphalt-as-water cells made land again (%d blobs touching a road, %d whole)' % (
        gone, int(hit.sum()), int(whole.sum())))
    return c0


def cover(seg):
    # FROM THE ORIGINAL COVER (.vbcov.before-roads, made once): a second run starts where the first did. WATER STAYS
    # WATER (11-12: the first run made 42,533 lake / dam-crest cells bare under the roads; the original was put back
    # together from the windows' own ground.vbcov sections, exact) -- EXCEPT the asphalt the photo called water
    # (asphalt_water: none of those 42,533 was the lake)
    if not os.path.exists(BAKE + '.vbcov.before-roads'):
        shutil.copyfile(BAKE + '.vbcov', BAKE + '.vbcov.before-roads')
    orig = np.memmap(BAKE + '.vbcov.before-roads', np.uint8, 'r', 210, (2, W, W))
    cov = np.memmap(BAKE + '.vbcov', np.uint8, 'r+', 210, (2, W, W))
    cov[:] = orig
    cov[0] = asphalt_water(seg, np.array(orig[0]))
    road = near_mask(seg, (W, W), 1.0, -W / 2, -W / 2, 0.5)
    grade(seg, road, cov)
    c0 = np.asarray(cov[0])
    road &= (c0 >> 4) != 5
    was = int((((c0 >> 4) == 6) & road).sum())
    c0[road] = np.uint8(12 << 4) | (c0[road] & 15)   # (class 12: PAVED -- ClipGround: level, no clump, stone, moss or blade)
    cov[0] = c0
    cov.flush()
    del cov
    log("cover: %d cells paved (class 12) under the roads" % int(road.sum()))
    if not os.path.exists(BAKE + '.vbtile.before-roads'):
        shutil.copyfile(BAKE + '.vbtile', BAKE + '.vbtile.before-roads')
    r = subprocess.run([os.path.join(TOOLS, 'vbtiles.exe'), BAKE + '.vbdem', BAKE + '.vbcov', BAKE + '.vbtile'],
                       capture_output=True, text=True)
    log('vbtiles exit %d %s' % (r.returncode, (r.stdout.strip().splitlines() or [''])[-1]))
    if r.returncode:
        sys.exit(r.stderr[-2000:])


def plants(seg):
    for ext in ('.vbtrees', '.vbshrubs'):
        p = BAKE + ext
        b = open(p, 'rb').read()
        n = struct.unpack('<i', b[8:12])[0]
        a = np.frombuffer(b[12:12 + 16 * n], np.float32).reshape(n, 4)
        x, z = a[:, 0] - W / 2, a[:, 1] - W / 2   # (block metres -> the map's frame)
        cell = 1.0
        m = near_mask(seg, (W, W), cell, -W / 2, -W / 2, 0.5)
        i = np.clip(((x + W / 2) / cell).astype(int), 0, W - 1)
        j = np.clip(((z + W / 2) / cell).astype(int), 0, W - 1)
        on = m[j, i]
        if not os.path.exists(p + '.before-roads'):
            shutil.copyfile(p, p + '.before-roads')
        k = a[~on]
        with open(p + '.part', 'wb') as f:
            f.write(b'VBTREE1\0' + struct.pack('<i', len(k)) + k.tobytes())
        os.replace(p + '.part', p)
        log('plants: %s -- %d of %d off the roads' % (ext, int(on.sum()), n))


def main():
    osm = fetch()
    seg = segments(osm)
    log('%s: %d road segments' % (NAME, len(seg)))
    with open(BAKE + '.vbroads.part', 'wb') as f:
        f.write(b'VBROADS1' + struct.pack('<i', len(seg)) + seg.astype('<f4').tobytes())
    os.replace(BAKE + '.vbroads.part', BAKE + '.vbroads')
    log('wrote %s' % (BAKE + '.vbroads'))
    if '--cover' in sys.argv:
        cover(seg)
    if '--plants' in sys.argv:
        plants(seg)


if __name__ == '__main__':
    main()
