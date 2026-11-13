"""OpenStreetMap's road BRIDGES -> a baked map's <map>.vbbridges (user 2026-11-13, earth.bat, a screenshot of WA 20 ending
on two sandy spits across Thunder Arm: "can you create a bridge here: and connect the road").

    py -3 tools/osm_bridges.py --place diablo [--km 50]

osm_roads.py leaves every bridge out (the ground under one is the lake or the gorge), so the road stopped at each one.
This takes the same cached OSM ways (<place dir>/osm_roads.json) that ARE bridges -- the same paved drivable classes and
widths, so a bridge carries the road it belongs to -- and writes their centrelines with a DECK HEIGHT: the graded road's
own height at each end (the .vbdem under the road's last metre on land), straight between, never under the water's
surface + 3 m. The engine builds each one (deck, curbs, railings, a girder, piers to the ground) and drives and walks on
it (world/bridges.h).

    <bake>.vbbridges: "VBBRIDG2", int32 n, then n x { int32 npts, float32 half, float32 flags, float32 rid,
                      npts x (x, z, y) float32, int32 npiers, npiers x (x, z, bottom) float32 } -- WORLD metres
                      (x = E - ce, z = cn - N), y = the DEM's own height; a pier every ~30 m along it (none on a span
                      under 14 m), its foot 4 m into the ground -- 40 m under a water cell's surface (the bed is deeper
                      than the DEM, which lies on the water)
"""
PIER_EVERY = 30.0
import math, os, struct, sys
import numpy as np

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import osm_roads as R   # (its argv: --place, --km -- the same map)

W = R.W


def dem_at(dem, x, z):
    i = int(np.clip(z + W / 2, 0, W - 1))
    j = int(np.clip(x + W / 2, 0, W - 1))
    return float(dem[i, j])


def land_end(dem, cov, x, z, ox, oz, reach=25.0):
    """the road's height just off this end of the bridge, on land: walking outward (ox, oz) from the end, the first cell
    that is not water (cover class 5 -- the .vbcov's high nibble) within `reach` m; else the end's own height"""
    for k in range(0, int(reach) + 1):
        xx, zz = x + ox * k, z + oz * k
        i = int(np.clip(zz + W / 2, 0, W - 1))
        j = int(np.clip(xx + W / 2, 0, W - 1))
        if cov is None or (int(cov[i, j]) >> 4) != 5:
            return float(dem[i, j])
    return dem_at(dem, x, z)


def main():
    from pyproj import Transformer
    osm = R.fetch()
    t = Transformer.from_crs('EPSG:4326', 'EPSG:%d' % (26900 + R.P['zone']), always_xy=True)
    dem = np.memmap(R.BAKE + '.vbdem', np.float32, 'r', 104, (W, W))
    cov = None
    if os.path.exists(R.BAKE + '.vbcov'):   # (210 bytes of header, then two planes of W x W: plane 0 = class << 4 | colour)
        cov = np.memmap(R.BAKE + '.vbcov', np.uint8, 'r', 210, (2, W, W))[0]
    out, groups = [], {}
    for wy in osm.get('elements', []):
        tg = wy.get('tags', {})
        h = tg.get('highway')
        if h not in R.KIND or tg.get('surface') in R.UNPAVED or tg.get('bridge') in (None, 'no') or \
           tg.get('tunnel') not in (None, 'no'):
            continue
        g = wy.get('geometry') or []
        if len(g) < 2:
            continue
        half, flags = R.KIND[h]
        try:
            lanes = int(str(tg.get('lanes', '0')).split(';')[0])
        except ValueError:
            lanes = 0
        if lanes >= 3:
            half = max(half, 1.8 * lanes + 0.9)
        if tg.get('oneway') in ('yes', '1', '-1'):
            flags &= ~1
        E, N = t.transform([p['lon'] for p in g], [p['lat'] for p in g])
        x = np.asarray(E) - R.P['ce']
        z = R.P['cn'] - np.asarray(N)
        if np.any(np.abs(x) > W / 2 - 30) or np.any(np.abs(z) > W / 2 - 30):
            continue   # (not wholly on the map)
        L = float(np.sum(np.hypot(np.diff(x), np.diff(z))))
        if L < 4.0:
            continue
        # THE DECK'S ENDS: the road's height on land just past each end (outward along the bridge's own line)
        d0 = np.array([x[0] - x[1], z[0] - z[1]]); d0 /= max(1e-6, np.hypot(*d0))
        d1 = np.array([x[-1] - x[-2], z[-1] - z[-2]]); d1 /= max(1e-6, np.hypot(*d1))
        y0 = land_end(dem, cov, x[0], z[0], d0[0], d0[1])
        y1 = land_end(dem, cov, x[-1], z[-1], d1[0], d1[1])
        along = np.concatenate([[0.0], np.cumsum(np.hypot(np.diff(x), np.diff(z)))])
        y = y0 + (y1 - y0) * along / max(L, 1e-6)
        # ...nor under the ground it crosses + 1 m (a long span over a rise in the DEM) -- BETWEEN its ends only: an end is
        # the road's own height (user 2026-11-13, a deck standing a metre over its road: "the bridge doesnt blend well
        # with the road" -- the + 1 m had been given to the ends too)
        lo = np.array([dem_at(dem, x[k], z[k]) for k in range(len(x))])
        if len(y) > 2:
            y[1:-1] = np.maximum(y[1:-1], lo[1:-1] + 1.0)
        key = (h, tg.get('ref') or tg.get('name') or 'way %d' % wy.get('id', 0))
        rid = groups.setdefault(key, len(groups))
        # THE PIERS: every PIER_EVERY m, the middle one at the span's middle, none within 6 m of an end
        piers = []
        if L >= 14.0:
            k = max(1, int(math.ceil(L / PIER_EVERY)))   # (k spans, a pier between each two)
            for q in range(1, k):
                s = L * q / k
                if s < 6.0 or s > L - 6.0:
                    continue
                e = int(np.searchsorted(along, s, side='right') - 1)
                e = min(max(e, 0), len(x) - 2)
                u = (s - along[e]) / max(along[e + 1] - along[e], 1e-6)
                px, pz = x[e] + (x[e + 1] - x[e]) * u, z[e] + (z[e + 1] - z[e]) * u
                g = dem_at(dem, px, pz)
                i = int(np.clip(pz + W / 2, 0, W - 1)); j = int(np.clip(px + W / 2, 0, W - 1))
                wet = cov is not None and (int(cov[i, j]) >> 4) == 5
                piers.append((px, pz, g - (40.0 if wet else 4.0)))
        out.append((half, float(flags), float(rid), np.stack([x, z, y], 1).astype(np.float32),
                    np.asarray(piers, np.float32).reshape(-1, 3)))
        R.log('  bridge %-14s %-28s %5.0f m  deck %6.1f -> %6.1f m  (%d points, %d piers)' %
              (h, str(key[1])[:28], L, y[0], y[-1], len(x), len(piers)))
    with open(R.BAKE + '.vbbridges.part', 'wb') as f:
        f.write(b'VBBRIDG2' + struct.pack('<i', len(out)))
        for half, flags, rid, pts, piers in out:
            f.write(struct.pack('<ifff', len(pts), half, flags, rid))
            f.write(pts.astype('<f4').tobytes())
            f.write(struct.pack('<i', len(piers)))
            f.write(piers.astype('<f4').tobytes())
    os.replace(R.BAKE + '.vbbridges.part', R.BAKE + '.vbbridges')
    R.log('%s: %d bridges -> %s' % (R.NAME, len(out), R.BAKE + '.vbbridges'))


if __name__ == '__main__':
    main()
