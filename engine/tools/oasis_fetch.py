# THE OASIS'S POINTS (user 2026-10-25: "add a custom oasis to the desert ... a small lush tropical island spot in the
# desert ... gather the lidar data from the old v1.7 build to build all the assets. the rocks too"): v1.7's tropics was
# Kualoa, windward Oahu -- 3DEP HI_NOAAMauiOahu_2_B20 off USGS's public Entwine set (the old .laz were deleted 10-12).
# Only a 1.6 km square of it this time, round Kualoa Regional Park, its coconut groves and the ranch's ponds: every
# node that meets it, decoded to one numpy file of the points (EPSG:3857 x y, z, class, return, returns).
#   py -3 tools/oasis_fetch.py            -> C:/voxelbit/source/places/oasis/kualoa_pts.npz
import concurrent.futures, math, os, sys
import numpy as np
import laspy

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import tahoe100_lidar as tl   # (its EPT helpers: the resource list, the node walk, the node fetch)

OUT = 'C:/voxelbit/source/places/oasis'
LAT, LON, HALF_M = 21.5200, -157.8400, 800.0
# (--at LAT LON NAME: another square -- the first one's south edge cut a pond in half)
if '--at' in sys.argv:
    k_ = sys.argv.index('--at')
    LAT, LON, NAME = float(sys.argv[k_ + 1]), float(sys.argv[k_ + 2]), sys.argv[k_ + 3]
else:
    NAME = 'kualoa_pts'
SURVEY = 'HI_NOAAMauiOahu_2_B20'


def merc(lat, lon):
    R = 6378137.0
    return R * math.radians(lon), R * math.log(math.tan(math.pi / 4 + math.radians(lat) / 2))


def main():
    os.makedirs(OUT + '/nodes_' + NAME, exist_ok=True)
    k = 1.0 / math.cos(math.radians(LAT))   # (Mercator metres per ground metre here)
    cx, cy = merc(LAT, LON)
    box = (cx - HALF_M * k, cx + HALF_M * k, cy - HALF_M * k, cy + HALF_M * k)
    res = tl.ept_resources()
    url = res[SURVEY][0]
    nodes = tl.ept_nodes(SURVEY, url, box)
    print('%s: %d nodes meet the %.0f m square' % (SURVEY, len(nodes), 2 * HALF_M), flush=True)
    with concurrent.futures.ThreadPoolExecutor(32) as ex:
        got = list(ex.map(lambda kc: tl.ept_fetch_node(url, kc[0], OUT + '/nodes_' + NAME + '/' + kc[0] + '.laz'), nodes))
    if any(g < 0 for g in got):
        print('%d nodes did not come -- run again' % sum(g < 0 for g in got))
        return 1
    cols = {n: [] for n in ('x', 'y', 'z', 'c', 'r', 'n')}
    for key, _ in nodes:
        with laspy.open(OUT + '/nodes_' + NAME + '/' + key + '.laz', laz_backend=laspy.LazBackend.Lazrs) as r:
            p = r.read()
        x, y = np.asarray(p.x), np.asarray(p.y)
        m = (x >= box[0]) & (x < box[1]) & (y >= box[2]) & (y < box[3])
        if not m.any():
            continue
        cols['x'].append(x[m]), cols['y'].append(y[m]), cols['z'].append(np.asarray(p.z, np.float32)[m])
        cols['c'].append(np.asarray(p.classification, np.uint8)[m])
        cols['r'].append(np.asarray(p.return_number, np.uint8)[m]), cols['n'].append(np.asarray(p.number_of_returns, np.uint8)[m])
    a = {n: np.concatenate(v) for n, v in cols.items()}
    # (ground metres from the square's middle: east +x, NORTH +y)
    a['x'] = ((a['x'] - cx) / k).astype(np.float32)
    a['y'] = ((a['y'] - cy) / k).astype(np.float32)
    np.savez(OUT + '/' + NAME + '.npz', lat=LAT, lon=LON, half=HALF_M, **a)
    cls, cnt = np.unique(a['c'], return_counts=True)
    print('%d points; classes %s' % (a['x'].size, dict(zip(cls.tolist(), cnt.tolist()))), flush=True)
    return 0


if __name__ == '__main__':
    sys.exit(main())
