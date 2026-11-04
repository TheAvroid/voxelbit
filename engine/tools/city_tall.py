"""A CITY'S TALL BUILDINGS AT THEIR REAL HEIGHT (user 2026-11-04, New York -- the first nyc10's tallest roof came out 120 m:
tahoe100_lidar's keep_buildings drops every return more than 120 m over the ground as "air the survey left unclassed --
birds, haze", right in a forest and wrong in Midtown, where the towers stand 300-540 m).

    python tools/city_tall.py --place nyc --km 10

After city_buildings: every roof that stopped at that ceiling (the ground raised 118 m or more over bake/pre_city's
street) is fetched again from the survey's EPT -- only the nodes over those roofs (+20 m) -- and each of its 1 m cells
takes the highest return that is not ground, water or noise, up to 600 m over the street (One WTC's 541 m spire), a
3 x 3 median on the roof. The node files stay in <place>/tall/ (fetched once). The tiles are packed again.
"""
import concurrent.futures, os, struct, subprocess, sys, time
import numpy as np
from scipy import ndimage

TOOLS = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, TOOLS)
from places import P
import tahoe100_lidar as L

KM = int(sys.argv[sys.argv.index('--km') + 1]) if '--km' in sys.argv else P['km']
W = KM * 1000
E0, N1 = float(P['ce']) - W / 2, float(P['cn']) + W / 2
BAKE = P['dir'] + '/bake/%s%d' % (P['prefix'], KM)
PRE = P['dir'] + '/bake/pre_city/%s%d.vbdem' % (P['prefix'], KM)
CACHE = P['dir'] + '/tall'
SEED = 100.0          # m: a building at least this tall (keep_buildings cut at 120 m) is read again whole
GREEN = 128 + 19      # NDVI byte over this: a crown, not a roof (city_buildings' rule)
MAXH = 600.0


def log(m):
    print('[%s] %s' % (time.strftime('%H:%M'), m), flush=True)


def main():
    os.makedirs(CACHE, exist_ok=True)
    dem = np.memmap(BAKE + '.vbdem', np.float32, 'r+', 104, (W, W))
    pre = np.memmap(PRE, np.float32, 'r', 104, (W, W))
    # THE TOWERS' GROUND, NOT JUST THEIR CEILING CELLS (the first run: the Empire State Building came out 262 m, 30 Rock
    # 118 m -- the 120 m cut dropped EVERY return off a tall roof, so a tower's middle read as empty air and only its
    # edge's low returns stood up): every building over SEED m, and 60 m round it (at 4 m), is read again whole
    seed = np.zeros((W // 4, W // 4), bool)
    for j0 in range(0, W, 2000):
        h = np.asarray(dem[j0:j0 + 2000]) - np.asarray(pre[j0:j0 + 2000])
        seed[j0 // 4:(j0 + 2000) // 4] = (h >= SEED).reshape(500, 4, W // 4, 4).any(axis=(1, 3))
    log('buildings over %.0f m: %.3f km2 (at 4 m)' % (SEED, seed.sum() * 16 / 1e6))
    if not seed.any():
        log('none -- nothing to do')
        return
    seed = ndimage.binary_dilation(seed, iterations=15)
    tall = np.repeat(np.repeat(seed, 4, axis=0), 4, axis=1)
    del seed
    lab, n = ndimage.label(tall)
    boxes = []
    for sl in ndimage.find_objects(lab):
        j0, j1, i0, i1 = sl[0].start - 20, sl[0].stop + 20, sl[1].start - 20, sl[1].stop + 20
        ll = [L.utm2ll(E0 + i, N1 - j) for i in (i0, i1) for j in (j0, j1)]
        mm = [L.merc(la, lo) for la, lo in ll]
        boxes.append((min(m[0] for m in mm), max(m[0] for m in mm), min(m[1] for m in mm), max(m[1] for m in mm)))
    del lab
    name = P['main'][0]
    url = L.ept_resources()[name][0]
    nodes = {}
    for b in boxes:
        for k, c in L.ept_nodes(name, url, b):
            nodes[k] = c
    log('%d towers -> %d EPT nodes (%.0f M points)' % (len(boxes), len(nodes), sum(nodes.values()) / 1e6))
    files = [os.path.join(CACHE, k + '.laz') for k in nodes]
    with concurrent.futures.ThreadPoolExecutor(32) as ex:
        got = list(ex.map(lambda k: L.ept_fetch_node(url, k, os.path.join(CACHE, k + '.laz')), nodes))
    log('fetched %.0f MB (%d failed)' % (sum(g for g in got if g > 0) / 1e6, sum(1 for g in got if g < 0)))
    import laspy
    top = np.full((W, W), -1e9, np.float32)
    kept = 0
    for f in files:
        if not os.path.exists(f):
            continue
        with laspy.open(f, laz_backend=laspy.LazBackend.Lazrs) as r:
            for pts in r.chunk_iterator(4_000_000):
                cl = np.asarray(pts.classification)
                k = ~np.isin(cl, (2, 7, 9, 17, 18))   # (not ground, noise, water, a bridge deck)
                if not k.any():
                    continue
                x, y, z = np.asarray(pts.x)[k], np.asarray(pts.y)[k], np.asarray(pts.z)[k].astype(np.float32)
                lon = np.degrees(x / L.MERC_R)
                lat = np.degrees(2 * np.arctan(np.exp(y / L.MERC_R)) - np.pi / 2)
                E, N = L.ll2utm_np(lat, lon)
                i = np.floor(E - E0).astype(np.int64)
                j = np.floor(N1 - N).astype(np.int64)
                ok = (i >= 0) & (j >= 0) & (i < W) & (j < W)
                i, j, z = i[ok], j[ok], z[ok]
                ok = tall[j, i]
                i, j, z = i[ok], j[ok], z[ok]
                ok = z < pre[j, i] + MAXH
                np.maximum.at(top, (j[ok], i[ok]), z[ok])
                kept += int(ok.sum())
    log('%d returns over the towers' % kept)
    raised = 0
    tallest = 0.0
    cov = np.memmap(BAKE + '.vbcov', np.uint8, 'r+', 210, (2, W, W))
    ndv = np.memmap(BAKE + '.vbndvi', np.uint8, 'r', 16, (W, W))
    for sl in ndimage.find_objects(ndimage.label(tall)[0]):
        t = np.array(top[sl])
        p = np.asarray(pre[sl])
        has = t > -1e8
        # a ROOF: a return 3 m or more over the street, not on the water, not a green crown -- the whole tower, its
        # gaps closed (a roof's dark glass, a setback's shadow) and its inside filled
        roof = has & (t - p >= 3.0) & ((np.asarray(cov[0][sl]) >> 4) != 5) & (np.asarray(ndv[sl]) <= GREEN)
        roof = ndimage.binary_fill_holes(ndimage.binary_closing(roof, structure=np.ones((5, 5), bool)))
        roof = ndimage.binary_opening(roof, structure=np.ones((3, 3), bool)) & tall[sl]
        if not roof.any():
            continue
        tf = np.where(has, t, -1e9).astype(np.float32)
        fill = ndimage.grey_dilation(tf, size=(7, 7))   # (a closed gap: its neighbours' highest)
        tf = np.where(has, tf, fill)
        med = ndimage.median_filter(tf, size=3)
        d = np.array(dem[sl])
        up = roof & (med > d + 1.0) & (med < p + MAXH)
        if up.any():
            d[up] = med[up]
            dem[sl] = d
            c0 = np.array(cov[0][sl])
            c0[up] = np.uint8(3 << 4) | (c0[up] & 15)
            cov[0][sl] = c0
            raised += int(up.sum())
            tallest = max(tallest, float((d - p)[up].max()))
    dem.flush(), cov.flush()
    log('raised %.3f km2 of roof to its real height (the tallest %.0f m over its street)' % (raised / 1e6, tallest))
    log('the ground now %.1f .. %.1f m' % dem_range(BAKE + '.vbdem', W))
    if os.path.exists(BAKE + '.vbtile'):
        os.remove(BAKE + '.vbtile')
    r = subprocess.run([os.path.join(TOOLS, 'vbtiles.exe'), BAKE + '.vbdem', BAKE + '.vbcov', BAKE + '.vbtile'],
                       capture_output=True, text=True)
    log('vbtiles exit %d %s' % (r.returncode, (r.stdout.strip().splitlines() or [''])[-1]))
    if r.returncode:
        sys.exit(1)
    log('done')


def dem_range(path, W):
    d = np.memmap(path, np.float32, 'r', 104, (W, W))
    lo, hi = 1e9, -1e9
    for j0 in range(0, W, 2000):
        a = np.asarray(d[j0:j0 + 2000])
        lo, hi = min(lo, float(a.min())), max(hi, float(a.max()))
    del d
    with open(path, 'r+b') as f:
        f.seek(64)
        f.write(struct.pack('<2f', lo, hi))
    return lo, hi


if __name__ == '__main__':
    main()
