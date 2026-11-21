"""OpenStreetMap's BUILDINGS -> a baked map's <map>.vbhouses (user 2026-11-17, on dia50: "are we missing buildings and houses?
I see what looks like streets" -> chose "OSM footprints + voxel houses").

    py -3 tools/osm_buildings.py --place diablo --km 50 [--refetch]

Every `building` way (and multipolygon relation's outer ring) in the square, cached as <place dir>/osm_buildings.json.
Each footprint goes out in WORLD metres (x = E - ce, z = cn - N, as osm_roads), with what the engine needs to build a
10 cm voxel house on it (world/app_house.cpp):
  * its kind (house, garage, shed, cabin, industrial, church, ...) -> the wall's material and colour family;
  * its height: OSM's `height`, else `building:levels` x 3 m (+ a roof), else by kind;
  * its roof: OSM's `roof:shape` (flat, gabled, hipped) else by kind (a house gabled, industrial flat);
  * its foot: the LOWEST bare-earth DEM height under it (the walls go down to the ground everywhere -- a house on a
    slope stands on a foundation, never floating), and the HIGHEST (where the floor is laid).
-> <bake>.vbhouses: b'VBHOUSE1', int32 n; each: int32 npts, int32 kind, int32 roof, float32 height, float32 footLo,
   float32 footHi, int32 seed, int32 levels; then npts x (x, z) float32 (outer ring, closed ring's repeat dropped).
"""
import json, math, os, struct, sys, time, urllib.parse, urllib.request
import numpy as np

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from places import P, NAME

KM = int(sys.argv[sys.argv.index('--km') + 1]) if '--km' in sys.argv else P['km']
W = KM * 1000
BAKE = P['dir'] + '/bake/%s%d' % (P['prefix'], KM)
CACHE = P['dir'] + '/osm_buildings.json'
MIRRORS = ['https://overpass-api.de/api/interpreter', 'https://overpass.kumi.systems/api/interpreter',
           'https://overpass.private.coffee/api/interpreter']
# kinds: 0 house, 1 garage/shed, 2 cabin/hut, 3 industrial/warehouse/utility, 4 church, 5 commercial/office/school/civic,
#        6 barn/farm, 7 apartments
KIND = {'house': 0, 'detached': 0, 'residential': 0, 'semidetached_house': 0, 'bungalow': 0, 'yes': 0, 'terrace': 0,
        'garage': 1, 'garages': 1, 'shed': 1, 'carport': 1, 'roof': 1,
        'cabin': 2, 'hut': 2,
        'industrial': 3, 'warehouse': 3, 'service': 3, 'transformer_tower': 3, 'power': 3, 'water_tower': 3, 'hangar': 3,
        'church': 4, 'chapel': 4,
        'commercial': 5, 'retail': 5, 'office': 5, 'school': 5, 'civic': 5, 'public': 5, 'government': 5, 'hotel': 5,
        'fire_station': 5, 'hospital': 5, 'museum': 5, 'train_station': 5,
        'barn': 6, 'farm_auxiliary': 6, 'stable': 6, 'farm': 6,
        'apartments': 7, 'dormitory': 7}
HEIGHT = {0: 6.5, 1: 3.6, 2: 4.5, 3: 8.0, 4: 10.0, 5: 8.0, 6: 8.0, 7: 10.0}
ROOF = {'flat': 0, 'gabled': 1, 'hipped': 2, 'pyramidal': 2, 'skillion': 1, 'gambrel': 1, 'half-hipped': 2}
ROOF_BY_KIND = {0: 1, 1: 1, 2: 1, 3: 0, 4: 1, 5: 0, 6: 1, 7: 2}


def log(s):
    print(s, flush=True)


def lonlat_box():
    from pyproj import Transformer
    t = Transformer.from_crs('EPSG:%d' % (26900 + P['zone']), 'EPSG:4326', always_xy=True)
    xs = [P['ce'] - W / 2, P['ce'] + W / 2]
    ys = [P['cn'] - W / 2, P['cn'] + W / 2]
    lo, la = t.transform([xs[0], xs[1], xs[0], xs[1]], [ys[0], ys[0], ys[1], ys[1]])
    return min(la), min(lo), max(la), max(lo)


def fetch():
    if os.path.exists(CACHE) and '--refetch' not in sys.argv:
        return json.load(open(CACHE, encoding='utf-8'))
    s, w, n, e = lonlat_box()
    q = ('[out:json][timeout:180];(way["building"](%.5f,%.5f,%.5f,%.5f);relation["building"](%.5f,%.5f,%.5f,%.5f););'
         'out geom tags;' % (s, w, n, e, s, w, n, e))
    for attempt in range(6):
        for url in MIRRORS:
            try:
                req = urllib.request.Request(url, data=urllib.parse.urlencode({'data': q}).encode(),
                                             headers={'User-Agent': 'map-tools/1.0'})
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


def num(v):
    try:
        return float(str(v).split(';')[0].replace('m', '').strip())
    except (TypeError, ValueError):
        return None


def game_running():
    """The map's .vbtile in use -- a game streaming THIS map (another map's game, a shader warm-up, a test: not). Windows
    will not rename a file another process has open, so a rename there and back is the test (user 2026-11-20: "so I cant
    open ui.bat while you keep working?" -- any v1.exe used to stop every pass)"""
    t = BAKE + '.vbtile'
    if not os.path.exists(t):
        return False
    try:
        os.rename(t, t + '.chk')
        os.rename(t + '.chk', t)
        return False
    except PermissionError:
        return True


def main():
    from pyproj import Transformer
    osm = fetch()
    if '--fetch-only' in sys.argv:   # (chain100, 2026-11-20: the cache fetched while the lidar runs -- the bake is not touched)
        log('fetch only: %s cached' % CACHE)
        return
    t = Transformer.from_crs('EPSG:4326', 'EPSG:%d' % (26900 + P['zone']), always_xy=True)
    dem = np.memmap(BAKE + '.vbdem', np.float32, 'r', 104, (W, W))
    out, kinds = [], {}
    for el in osm.get('elements', []):
        tg = el.get('tags', {})
        b = tg.get('building')
        if not b or b == 'no' or tg.get('building:part'):
            continue
        rings = []
        if el['type'] == 'way':
            rings = [el.get('geometry') or []]
        else:
            rings = [m.get('geometry') or [] for m in el.get('members', []) if m.get('role') == 'outer']
        for g in rings:
            if len(g) < 4:
                continue
            E, N = t.transform([p['lon'] for p in g], [p['lat'] for p in g])
            x = np.asarray(E) - P['ce']
            z = P['cn'] - np.asarray(N)
            if abs(x[0] - x[-1]) < 0.05 and abs(z[0] - z[-1]) < 0.05:
                x, z = x[:-1], z[:-1]
            if len(x) < 3 or np.abs(x).max() > W / 2 - 50 or np.abs(z).max() > W / 2 - 50:
                continue
            area = 0.5 * abs(np.dot(x, np.roll(z, 1)) - np.dot(z, np.roll(x, 1)))
            if area < 6.0 or area > 20000.0:
                continue
            kind = KIND.get(b, 0)
            if b == 'yes' and area < 25.0:
                kind = 1
            if b == 'yes' and area > 600.0:
                kind = 3
            h = num(tg.get('height'))
            lv = num(tg.get('building:levels'))
            if h is None:
                h = (3.0 * lv + 1.5) if lv else HEIGHT[kind]
            h = float(np.clip(h, 2.5, 40.0))
            levels = int(lv) if lv else max(1, int(round((h - 1.5) / 3.0)))
            roof = ROOF.get(tg.get('roof:shape', ''), ROOF_BY_KIND[kind])
            # the foot: the DEM under the outline (its points and middle), lowest and highest
            cx, cz = float(x.mean()), float(z.mean())
            sx = np.concatenate([x, [cx]])
            sz = np.concatenate([z, [cz]])
            hs = [float(dem[int(np.clip(zz + W / 2, 0, W - 1)), int(np.clip(xx + W / 2, 0, W - 1))]) for xx, zz in zip(sx, sz)]
            seed = int(el.get('id', 0)) & 0x7FFFFFFF
            out.append((x.astype(np.float32), z.astype(np.float32), kind, roof, h, min(hs), max(hs), seed, levels))
            kinds[kind] = kinds.get(kind, 0) + 1
    with open(BAKE + '.vbhouses.part', 'wb') as f:
        f.write(b'VBHOUSE1' + struct.pack('<i', len(out)))
        for x, z, kind, roof, h, lo, hi, seed, levels in out:
            f.write(struct.pack('<iiifffii', len(x), kind, roof, h, lo, hi, seed, levels))
            f.write(np.stack([x, z], 1).astype('<f4').tobytes())
    os.replace(BAKE + '.vbhouses.part', BAKE + '.vbhouses')
    log('%s: %d buildings -> %s (kinds %s)' % (NAME, len(out), BAKE + '.vbhouses', kinds))


def town_water(houses):
    """NO PONDS IN THE TOWNS (user 2026-11-17: "can you get the water out of the towns? it doesnt look like its supposed to
    be there"): the photograph's 'water' class is also every dark roof, shadow and wet patch -- specks the lake rule keeps
    (a body under 4000 m2 is not a lake). Every such small body within kTownM of a building goes back to meadow (class 2,
    its photo tint kept); a lake or a river (>= 4000 m2) is left. Undo: <bake>.townwater-undo.npz; the .vbtile rebuilt."""
    import subprocess
    from scipy import ndimage
    kTownM, kLakeM2 = 60, 4000
    undo = BAKE + '.townwater-undo.npz'
    cov = np.memmap(BAKE + '.vbcov', np.uint8, 'r+', 210, (2, W, W))
    if os.path.exists(undo):   # (a second run: from the cover as it was)
        with np.load(undo) as u:
            cov[0].reshape(-1)[u['cells']] = u['old']
        os.remove(undo)
    cells, olds = [], []
    done = set()
    for x, z, *_ in houses:
        i, j = int(np.mean(x) + W / 2), int(np.mean(z) + W / 2)
        key = (i // 400, j // 400)
        if key in done:
            continue
        done.add(key)
        # the 400 m block round it, with the town reach and a margin for the bodies' sizes
        i0, j0 = max(0, key[0] * 400 - 300), max(0, key[1] * 400 - 300)
        i1, j1 = min(W, key[0] * 400 + 700), min(W, key[1] * 400 + 700)
        c = np.asarray(cov[0, j0:j1, i0:i1])
        water = (c >> 4) == 5
        if not water.any():
            continue
        lab, nl = ndimage.label(water)
        sizes = np.bincount(lab.ravel())
        small = sizes < kLakeM2
        small[0] = False
        # near a building: within kTownM of any footprint middle in this block
        near = np.zeros(c.shape, bool)
        for hx, hz, *_ in houses:
            hi, hj = int(np.mean(hx) + W / 2) - i0, int(np.mean(hz) + W / 2) - j0
            if -kTownM <= hi < c.shape[1] + kTownM and -kTownM <= hj < c.shape[0] + kTownM:
                near[max(0, hj - kTownM):max(0, hj + kTownM), max(0, hi - kTownM):max(0, hi + kTownM)] = True
        m = small[lab] & near & water
        if not m.any():
            continue
        jj, ii = np.nonzero(m)
        flat = (jj.astype(np.int64) + j0) * W + (ii.astype(np.int64) + i0)
        old = c[jj, ii]
        keep = ~np.isin(flat, np.concatenate(cells)) if cells else np.ones(len(flat), bool)
        cells.append(flat[keep]); olds.append(old[keep])
        c2 = c.copy()
        c2[jj, ii] = np.uint8(2 << 4) | (c[jj, ii] & 15)
        cov[0, j0:j1, i0:i1] = c2
    cov.flush()
    del cov
    if cells:
        np.savez(undo, cells=np.concatenate(cells), old=np.concatenate(olds))
    log('town water: %d cells of photo "water" round the buildings back to meadow' % (sum(len(c) for c in cells)))
    r = subprocess.run([os.path.join(os.path.dirname(os.path.abspath(__file__)), 'vbtiles.exe'), BAKE + '.vbdem', BAKE + '.vbcov',
                        BAKE + '.vbtile.part'], capture_output=True, text=True)
    log('vbtiles exit %d %s' % (r.returncode, (r.stdout.strip().splitlines() or [''])[-1]))
    if r.returncode == 0:
        os.replace(BAKE + '.vbtile.part', BAKE + '.vbtile')


def clear_plants(houses):
    """NOTHING GROWS THROUGH A HOUSE (the engine used to mask each one at runtime -- 15,000 masks on the Rockies): every tree,
    bush and loose boulder whose foot is inside a footprint or within kClearM of its walls goes, each file kept once as
    .before-houses (a second run starts from it)."""
    import shutil
    kClearM, kCell = 2.0, 32.0
    polys = [(np.asarray(x, np.float64), np.asarray(z, np.float64)) for x, z, *_ in houses]
    for ext, stride, off in (('.vbtrees', 4, W / 2), ('.vbshrubs', 4, W / 2), ('.vbboulders', 8, 0.0)):
        pth = BAKE + ext
        if not os.path.exists(pth):
            continue
        src = pth + '.before-houses' if os.path.exists(pth + '.before-houses') else pth
        b = open(src, 'rb').read()
        n = struct.unpack('<i', b[8:12])[0]
        a = np.frombuffer(b[12:12 + 4 * stride * n], np.float32).reshape(n, stride)
        px = a[:, 0].astype(np.float64) - off   # WORLD x, z
        pz = a[:, 1].astype(np.float64) - off
        key = (np.floor(px / kCell).astype(np.int64) + 100000) * 1000003 + (np.floor(pz / kCell).astype(np.int64) + 100000)
        order = np.argsort(key, kind='stable')
        ks = key[order]
        gone = np.zeros(n, bool)
        for x, z in polys:
            x0, x1 = x.min() - kClearM, x.max() + kClearM
            z0, z1 = z.min() - kClearM, z.max() + kClearM
            cand = []
            for ci in range(int(np.floor(x0 / kCell)), int(np.floor(x1 / kCell)) + 1):
                for cj in range(int(np.floor(z0 / kCell)), int(np.floor(z1 / kCell)) + 1):
                    k = (ci + 100000) * 1000003 + (cj + 100000)
                    lo, hi = np.searchsorted(ks, k), np.searchsorted(ks, k, 'right')
                    if hi > lo:
                        cand.append(order[lo:hi])
            if not cand:
                continue
            c = np.concatenate(cand)
            cx, cz = px[c], pz[c]
            inb = (cx >= x0) & (cx <= x1) & (cz >= z0) & (cz <= z1)
            c, cx, cz = c[inb], cx[inb], cz[inb]
            if not len(c):
                continue
            inside = np.zeros(len(c), bool)
            dmin = np.full(len(c), 1e30)
            m = len(x)
            for k in range(m):
                ax, az, bx, bz = x[k], z[k], x[(k + 1) % m], z[(k + 1) % m]
                cross = ((az > cz) != (bz > cz)) & (cx < (bx - ax) * (cz - az) / ((bz - az) if bz != az else 1e-12) + ax)
                inside ^= cross
                dx, dz = bx - ax, bz - az
                L2 = max(dx * dx + dz * dz, 1e-12)
                t = np.clip(((cx - ax) * dx + (cz - az) * dz) / L2, 0.0, 1.0)
                dmin = np.minimum(dmin, np.hypot(cx - (ax + dx * t), cz - (az + dz * t)))
            gone[c[inside | (dmin <= kClearM)]] = True
        if not gone.any():
            continue
        if not os.path.exists(pth + '.before-houses'):
            shutil.copyfile(pth, pth + '.before-houses')
        k = a[~gone]
        with open(pth + '.part', 'wb') as f:
            f.write(b[:8] + struct.pack('<i', len(k)) + k.tobytes())
        os.replace(pth + '.part', pth)
        log('  %s: %d of %d off the houses' % (ext, int(gone.sum()), n))


if __name__ == '__main__':
    if '--town-water' in sys.argv:
        b = open(BAKE + '.vbhouses', 'rb').read()
        n = struct.unpack('<i', b[8:12])[0]
        o, hs = 12, []
        for _ in range(n):
            npt = struct.unpack('<i', b[o:o + 4])[0]
            o += 32
            p = np.frombuffer(b[o:o + 8 * npt], np.float32).reshape(-1, 2)
            o += 8 * npt
            hs.append((p[:, 0], p[:, 1]))
        if game_running():
            sys.exit('a game has this map open -- close it first')
        clear_plants(hs)
        if '--no-water' not in sys.argv:
            town_water(hs)
    else:
        main()
