"""
tahoe1cm.py -- REAL LAKE TAHOE TREES AT 1 CM, SHAPED BY THEIR LIDAR (user 2026-11-03: "can you find the lidar data for
the lake tahoe trees, and revoxelize the data to 1cm inside the 1cm.bat file" -> picked "Lidar-shaped").

THE DATA: USGS 3DEP, CA_SierraNevada_5_2022 (the B22 survey the Tahoe maps use), read from USGS's public Entwine copy
(s3 usgs-lidar-public, EPSG:3857), public domain. A 300 m box at the Tallac Historic Site on the south shore (38.9354 N,
120.0710 W) -- old-growth Jeffrey pine / white fir / sugar pine woodland: 26 points a m2 (6 on the ground).
Species: LANDFIRE 2025 EVT (C:/voxelbit/source/landfire/tahoe_LF2025_EVT.tif, 30 m) at each tree, with its crown's form
to split the mixed-conifer classes.

WHY "SHAPED": an aircraft's laser gives one of these trees ~1,000-6,000 returns, each a ~25 cm footprint -- the tree's
real place, height, lean, crown base and crown outline, but nothing at 1 cm (a 1 cm voxel a return would be a cloud of
specks). So each tree here is MEASURED from its own returns and GROWN inside that measurement:
  * measured: the trunk's foot and its top (the lean), the height, the crown base, the crown's outline (its radius in 16
    directions every 0.5 m up), and every return in the crown (as the places the foliage is).
  * grown (no laser saw it): the trunk's girth (an allometry from the height), its bark, the limbs (a spiral up the
    crown, each reaching the measured outline), a twig from a limb to every return, and the needles there.

  py -I tahoe1cm.py fetch                -- the 300 m box's points from USGS's EPT (every octree depth: full density)
  py -I tahoe1cm.py pick [--png f.png]   -- segment the box's trees (watershed on the canopy height), list them
  py -I tahoe1cm.py view T0205 --dir D   -- side views of a tree's returns, to choose by
  py -I tahoe1cm.py build T0205 ...      -- grow those at 1 cm into --out (default C:/voxelbit/library/trees1cm),
                                            [--preview D] a side view + bole + crown close-up png each
The six on the deck (11-03): T0205 T0141 T0373 T0202 T0423 T0620 -- open-grown, 39-43 m, 2,800-6,000 returns each.
"""
import argparse
import json
import math
import os
import sys

import numpy as np
from scipy import ndimage

SRC = 'C:/voxelbit/source/tahoe1cm'
SURVEY = 'CA_SierraNevada_5_2022'
OUT = 'C:/voxelbit/library/trees1cm'
LAT, LON = 38.9354, -120.0710

HALF = 150.0   # the box's half side, m


def cmd_fetch(a):
    """every EPT node of the survey that meets the box, at every depth; the box's points -> <SRC>/<SURVEY>/pts.npz
    (local metres east/north of the box's middle, absolute z, class)"""
    import concurrent.futures
    import time
    import urllib.request
    import laspy
    R = 6378137.0
    url = 'https://s3-us-west-2.amazonaws.com/usgs-lidar-public/%s/' % SURVEY
    k = 1 / math.cos(math.radians(LAT))   # (EPSG:3857 metres are 1/cos(lat) of the ground's)
    cx, cy = math.radians(LON) * R, math.log(math.tan(math.pi / 4 + math.radians(LAT) / 2)) * R
    box = (cx - HALF * k, cx + HALF * k, cy - HALF * k, cy + HALF * k)
    d = os.path.join(SRC, SURVEY)
    os.makedirs(os.path.join(d, 'h'), exist_ok=True)

    def get(u, p):
        if os.path.exists(p) and os.path.getsize(p) > 0:
            return open(p, 'rb').read()
        for at in range(6):
            try:
                b = urllib.request.urlopen(u, timeout=120).read()
                open(p + '.part', 'wb').write(b)
                os.replace(p + '.part', p)
                return b
            except Exception:
                time.sleep(2 * (at + 1))
        raise RuntimeError(u)

    info = json.loads(get(url + 'ept.json', os.path.join(d, 'ept.json')))
    b = info['bounds']
    root = b[3] - b[0]
    Hh = dict(json.loads(get(url + 'ept-hierarchy/0-0-0-0.json', os.path.join(d, 'h', '0-0-0-0.json'))))
    found, fr = [], ['0-0-0-0']
    while fr:
        for kk in [q for q in fr if Hh.get(q) == -1]:   # (a sub-page of the hierarchy)
            Hh.update(json.loads(get(url + 'ept-hierarchy/%s.json' % kk, os.path.join(d, 'h', kk + '.json'))))
        nx = []
        for kk in fr:
            dd, x, y, z = map(int, kk.split('-'))
            s = root / (1 << dd)
            x0, y0 = b[0] + x * s, b[1] + y * s
            if x0 > box[1] or x0 + s < box[0] or y0 > box[3] or y0 + s < box[2]:
                continue
            if Hh.get(kk, 0) > 0:
                found.append(kk)
            nx += ['%d-%d-%d-%d' % (dd + 1, 2 * x + i, 2 * y + j, 2 * z + l) for i in (0, 1) for j in (0, 1) for l in (0, 1)
                   if '%d-%d-%d-%d' % (dd + 1, 2 * x + i, 2 * y + j, 2 * z + l) in Hh]
        fr = nx
    nd = os.path.join(d, 'nodes')
    os.makedirs(nd, exist_ok=True)
    with concurrent.futures.ThreadPoolExecutor(32) as ex:
        list(ex.map(lambda q: get(url + 'ept-data/%s.laz' % q, os.path.join(nd, q + '.laz')), found))
    xs, ys, zs, cs, it = [], [], [], [], []
    for q in found:
        with laspy.open(os.path.join(nd, q + '.laz')) as r:
            p = r.read()
        m = (p.x > box[0]) & (p.x < box[1]) & (p.y > box[2]) & (p.y < box[3])
        xs.append(np.asarray(p.x)[m]), ys.append(np.asarray(p.y)[m]), zs.append(np.asarray(p.z)[m])
        cs.append(np.asarray(p.classification)[m]), it.append(np.asarray(p.intensity)[m])
    x, y, z, c, it = map(np.concatenate, (xs, ys, zs, cs, it))
    X, Y = (x - cx) / k, (y - cy) / k
    np.savez(os.path.join(d, 'pts.npz'), X=X.astype(np.float32), Y=Y.astype(np.float32), z=z.astype(np.float32), c=c, i=it,
             lat=LAT, lon=LON)
    print('%s: %d nodes, %d points, %.1f a m2 (%.1f ground)' % (SURVEY, len(found), len(x), len(x) / (2 * HALF) ** 2,
                                                               (c == 2).sum() / (2 * HALF) ** 2))


# ---------------------------------------------------------------------------------------------------------------------
# PICK: ground, canopy height model, watershed crowns
# ---------------------------------------------------------------------------------------------------------------------
G = 0.5   # CHM cell, m


def load_points():
    d = np.load(os.path.join(SRC, SURVEY, 'pts.npz'))
    X, Y, z, c = d['X'].astype(np.float64), d['Y'].astype(np.float64), d['z'].astype(np.float64), d['c']
    keep = (c != 7) & (c != 18)   # (noise)
    return X[keep], Y[keep], z[keep], c[keep]


def ground_grid(X, Y, z, c, half):
    """the ground at 1 m: the mean of each cell's ground returns, holes from the nearest, a 3x3 median"""
    N = int(2 * half)
    i = np.clip(((X + half) // 1).astype(int), 0, N - 1)
    j = np.clip(((Y + half) // 1).astype(int), 0, N - 1)
    g = c == 2
    s = np.zeros(N * N)
    n = np.zeros(N * N)
    np.add.at(s, j[g] * N + i[g], z[g])
    np.add.at(n, j[g] * N + i[g], 1)
    ok = (n > 0).reshape(N, N)
    gr = (s / np.maximum(n, 1)).reshape(N, N)
    idx = ndimage.distance_transform_edt(~ok, return_distances=False, return_indices=True)
    gr = ndimage.median_filter(gr[idx[0], idx[1]], 3)
    return gr


def ground_at(gr, half, x, y):
    """bilinear ground height at local x, y"""
    N = gr.shape[0]
    fx = np.clip(x + half - 0.5, 0, N - 1.001)
    fy = np.clip(y + half - 0.5, 0, N - 1.001)
    i0, j0 = np.floor(fx).astype(int), np.floor(fy).astype(int)
    tx, ty = fx - i0, fy - j0
    return (gr[j0, i0] * (1 - tx) * (1 - ty) + gr[j0, i0 + 1] * tx * (1 - ty) + gr[j0 + 1, i0] * (1 - tx) * ty +
            gr[j0 + 1, i0 + 1] * tx * ty)


def segment(half=150.0):
    X, Y, z, c = load_points()
    gr = ground_grid(X, Y, z, c, half)
    h = z - ground_at(gr, half, X, Y)
    veg = (c != 2) & (h > 1.0) & (h < 80)
    N = int(2 * half / G)
    i = np.clip(((X + half) / G).astype(int), 0, N - 1)
    j = np.clip(((Y + half) / G).astype(int), 0, N - 1)
    chm = np.zeros(N * N)
    np.maximum.at(chm, j[veg] * N + i[veg], h[veg])
    chm = chm.reshape(N, N)
    # (empty cells inside a crown: the max of their neighbours, then a light smoothing)
    chm = np.maximum(chm, ndimage.grey_closing(chm, size=3) * (ndimage.maximum_filter(chm, 3) > 0))
    sm = ndimage.gaussian_filter(chm, 1.0)
    # treetops: the highest in a window that widens with the height (a tall crown is wide)
    tops = np.zeros_like(sm, bool)
    for hmin, win in ((8, 5), (20, 9), (32, 13)):
        tops |= (sm == ndimage.maximum_filter(sm, size=win)) & (sm >= hmin)
    tops &= sm >= 8
    mk, nt = ndimage.label(tops)
    markers = np.zeros(sm.shape, np.int32)
    markers[mk > 0] = mk[mk > 0] + 1
    markers[sm < 2.0] = 1   # the open ground: background
    inv = (np.clip(80 - sm, 0, 80) * 800).astype(np.uint16)
    lab = ndimage.watershed_ift(inv, markers)
    lab[sm < 2.0] = 1
    return X, Y, z, c, h, gr, chm, lab, nt


def crown_stats(X, Y, h, c, lab, half):
    N = lab.shape[0]
    i = np.clip(((X + half) / G).astype(int), 0, N - 1)
    j = np.clip(((Y + half) / G).astype(int), 0, N - 1)
    pl = lab[j, i]
    veg = (c != 2) & (h > 1.0) & (h < 80)
    out = []
    ids = np.unique(lab)
    # neighbours: what share of a crown's rim touches the open ground (an open-grown tree, every side sampled)
    for t in ids:
        if t <= 1:
            continue
        m = lab == t
        cells = int(m.sum())
        if cells < 8:
            continue
        rim = ndimage.binary_dilation(m) & ~m
        open_frac = float((lab[rim] == 1).mean()) if rim.any() else 0.0
        sel = veg & (pl == t)
        if sel.sum() < 50:
            continue
        hh = h[sel]
        top = np.argmax(hh)
        jj, ii = np.nonzero(m)
        cx, cy = (ii.mean() + 0.5) * G - half, (jj.mean() + 0.5) * G - half
        if abs(cx) > half - 15 or abs(cy) > half - 15:
            continue   # (a crown cut by the box)
        out.append(dict(id=int(t), x=float(X[sel][top]), y=float(Y[sel][top]), cx=float(cx), cy=float(cy),
                        height=float(hh[top]), area=cells * G * G, diam=2 * math.sqrt(cells * G * G / math.pi),
                        points=int(sel.sum()), open=open_frac))
    return out


def species_at(lat, lon):
    import rasterio
    from rasterio.warp import transform
    import csv
    # (the Tahoe 100 km map's four LANDFIRE 2024 quarters, UTM 10)
    names = {}
    for r in csv.DictReader(open('C:/voxelbit/source/landfire/LF2024_EVT.csv', encoding='latin-1')):
        names[int(r['VALUE'])] = r['EVT_NAME']
    v = [-9999] * len(lat)
    for q in ('00', '01', '10', '11'):
        with rasterio.open('C:/voxelbit/source/places/tahoe100/landfire/tahoe100_q%s_LF2024_EVT.tif' % q) as r:
            xs, ys = transform('EPSG:4326', r.crs, list(lon), list(lat))
            b = r.bounds
            for n, (x, y) in enumerate(zip(xs, ys)):
                if b.left <= x < b.right and b.bottom <= y < b.top:
                    v[n] = int(next(r.sample([(x, y)]))[0])
    return [(x, names.get(x, '?')) for x in v]


def local_to_ll(x, y):
    k = 1 / math.cos(math.radians(LAT))
    R = 6378137.0
    cx = math.radians(LON) * R
    cy = math.log(math.tan(math.pi / 4 + math.radians(LAT) / 2)) * R
    mx, my = cx + x * k, cy + y * k
    lon = math.degrees(mx / R)
    lat = math.degrees(2 * math.atan(math.exp(my / R)) - math.pi / 2)
    return lat, lon


def cmd_pick(a):
    X, Y, z, c, h, gr, chm, lab, nt = segment()
    st = crown_stats(X, Y, h, c, lab, 150.0)
    ll = [local_to_ll(s['x'], s['y']) for s in st]
    sp = species_at([q[0] for q in ll], [q[1] for q in ll])
    for s, q, (code, nm) in zip(st, ll, sp):
        s['lat'], s['lon'], s['evt'], s['evt_name'] = q[0], q[1], code, nm
    st.sort(key=lambda s: -s['height'])
    print('%d tops, %d whole crowns' % (nt, len(st)))
    for s in st[:a.top]:
        print('T%04d h %5.1f m  crown %4.1f m  %5d pts  open %3.0f%%  %8.2f %8.2f  %s' % (
            s['id'], s['height'], s['diam'], s['points'], 100 * s['open'], s['x'], s['y'], s['evt_name']))
    json.dump(st, open(os.path.join(SRC, 'crowns.json'), 'w'), indent=1)
    if a.png:
        from PIL import Image
        im = (np.clip(chm / 50.0, 0, 1) * 255).astype(np.uint8)
        rgb = np.stack([im, im, im], -1)
        edge = (lab != ndimage.maximum_filter(lab, 3))
        rgb[edge] = (200, 60, 40)
        Image.fromarray(rgb[::-1]).resize((1200, 1200), Image.NEAREST).save(a.png)
        print('map', a.png)


def tree_points(seg, tid, half=150.0):
    """one crown's returns (its watershed cells, a 1 m pad that is no other tree's), local metres, z over the ground
    at the treetop"""
    X, Y, z, c, h, gr, chm, lab, nt = seg
    N = lab.shape[0]
    m = lab == tid
    pad = ndimage.binary_dilation(m, iterations=2) & ((lab == 1) | m)
    i = np.clip(((X + half) / G).astype(int), 0, N - 1)
    j = np.clip(((Y + half) / G).astype(int), 0, N - 1)
    sel = pad[j, i] & (c != 2) & (h > 0.5) & (h < 80)
    return X[sel], Y[sel], h[sel], z[sel], sel


def cmd_view(a):
    from PIL import Image
    seg = segment()
    for t in a.ids:
        tid = int(t.lstrip('T'))
        x, y, h, _, _ = tree_points(seg, tid)
        S = 20   # px a m
        H = int(h.max() * S) + 20
        ims = []
        for u in (x, y):
            u = u - np.median(u[h > h.max() * 0.6])
            W = 30 * S
            im = np.full((H, W), 255, np.uint8)
            px = np.clip((u * S + W / 2).astype(int), 0, W - 1)
            py = np.clip((H - 10 - h * S).astype(int), 0, H - 1)
            im[py, px] = 0
            ims.append(im)
        Image.fromarray(np.hstack(ims)).save(os.path.join(a.dir, 'T%04d.png' % tid))
        print('T%04d %d pts' % (tid, len(x)))


# ---------------------------------------------------------------------------------------------------------------------
# BUILD: measure a tree from its returns, grow it at 1 cm inside the measurement
# ---------------------------------------------------------------------------------------------------------------------
VOX = 0.01
BLOCK = 256
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from tree1cm import hash01, key, unkey, cylinder_cells   # noqa: E402  (the Belgian trees' cell helpers)

# THE PALETTE (1-based .vox entries)
PAL = [
    (176, 104, 62), (158, 90, 54), (190, 122, 76),     # 1-3   Jeffrey pine plates: cinnamon-orange
    (62, 44, 34), (48, 36, 30),                        # 4-5   its fissures: near black
    (128, 122, 112), (112, 106, 98), (140, 134, 122),  # 6-8   white fir bark: grey
    (72, 66, 60), (60, 56, 52),                        # 9-10  its furrows
    (128, 78, 62), (112, 68, 56), (140, 90, 70),       # 11-13 red fir bark: red-brown
    (66, 44, 38), (54, 38, 34),                        # 14-15 its furrows
    (118, 96, 80), (104, 84, 70),                      # 16-17 limbs: grey-brown
    (92, 74, 62), (82, 66, 56),                        # 18-19 twigs
    (62, 98, 78), (74, 110, 86), (86, 122, 92), (104, 136, 98),   # 20-23 Jeffrey pine needles: grey-green, light last
    (92, 122, 110), (104, 134, 120), (118, 146, 128), (132, 156, 136),  # 24-27 white fir: silvery blue-green
    (56, 88, 76), (66, 100, 84), (80, 112, 92), (94, 124, 100),   # 28-31 red fir: dark blue-green
    (150, 118, 84),                                    # 32    a pine's bud at a tuft's heart
]

SPECIES = {
    # bark: plates (3), fissures (2); needles (4); dbh a metre of height; plate w/h (m) and fissure depth (cells);
    # limbs: spacing (m), per whorl, base elevation lower/upper crown (deg), upturn (deg)
    'jeffrey': dict(label='Jeffrey pine', bark=(1, 2, 3), fis=(4, 5), ndl=(20, 21, 22, 23), dbh=0.026, plate=(0.30, 0.55),
                    depth=4, sp=0.5, whorl=3, e0=(-12.0, 30.0), up=22.0, tuft='pine', nlen=(13, 23), cone=0.48),
    'whitefir': dict(label='white fir', bark=(6, 7, 8), fis=(9, 10), ndl=(24, 25, 26, 27), dbh=0.022, plate=(0.12, 0.9),
                     depth=3, sp=0.55, whorl=4, e0=(-8.0, 18.0), up=6.0, tuft='fir', nlen=(3, 5), cone=0.32),
    'redfir': dict(label='red fir', bark=(11, 12, 13), fis=(14, 15), ndl=(28, 29, 30, 31), dbh=0.024, plate=(0.14, 0.7),
                   depth=3, sp=0.55, whorl=4, e0=(-10.0, 16.0), up=8.0, tuft='fir', nlen=(2, 4), cone=0.32),
}

FOLIAGE_BUDGET = 2.4e6   # foliage cells a tree (~4 open faces each: the needles are most of a tree's triangles)


def rng_for(tid):
    return np.random.default_rng(1000 + tid)


def measure(x, y, h, rng):
    """the tree from its returns (x, y local m, h m over the foot): foot, top, lean axis, crown base, outline"""
    top = int(np.argmax(h))
    H = float(h[top])
    tx, ty = float(x[top]), float(y[top])
    # the stem: returns near the top's plumb line below the crown -- the bole the laser glanced
    near = np.hypot(x - tx, y - ty) < 1.6
    low = near & (h < 0.35 * H) & (h > 0.8)
    if low.sum() >= 6:
        fx, fy = float(np.median(x[low])), float(np.median(y[low]))
    else:
        fx, fy = tx, ty
    lean = math.hypot(tx - fx, ty - fy)
    if lean > 0.06 * H:   # (a stray return, not the bole: a straight tree)
        s = 0.06 * H / lean
        fx, fy = tx - (tx - fx) * s, ty - (ty - fy) * s

    def axis(hh):
        t = np.clip(hh / H, 0, 1)
        return fx + (tx - fx) * t, fy + (ty - fy) * t

    ax, ay = axis(h)
    dx, dy = x - ax, y - ay
    d = np.hypot(dx, dy)
    th = np.arctan2(dy, dx)
    # the crown base: down from the top in 1 m slabs, while the slabs still hold limbs (gaps up to 3 m allowed)
    # (a slab counts when it holds a fair share of the crown's busiest slabs -- not the odd understory return)
    off = d > 0.9
    slab = np.bincount(np.clip(h[off].astype(int), 0, 200), minlength=201)
    thr = max(6.0, 0.10 * float(np.percentile(slab[slab > 0], 90)))
    base = H
    gap = 0
    started = False   # (the very top is a spire of few returns: the gaps count from the first full slab)
    for s in range(int(H), -1, -1):
        if slab[s] >= thr:
            base, gap, started = float(s), 0, True
        elif started:
            gap += 1
            if gap > 2:
                break
    # the outline: radius per 0.5 m slab and 16 directions (the 92nd percentile), holes from the slab, smoothed
    NS, NA = int(H / 0.5) + 2, 16
    R = np.zeros((NS, NA))
    si = np.clip((h / 0.5).astype(int), 0, NS - 1)
    ai = ((th + math.pi) / (2 * math.pi) * NA).astype(int) % NA
    for s in range(NS):
        ms = si == s
        if ms.sum() == 0:
            continue
        for a_ in range(NA):
            m = ms & (ai == a_)
            if m.sum() >= 2:
                R[s, a_] = np.percentile(d[m], 92)
        row = R[s]
        if (row > 0).any():
            row[row == 0] = 0.7 * np.median(row[row > 0])
    R = ndimage.uniform_filter(R, size=(3, 3), mode=('nearest', 'wrap'))
    return dict(H=H, foot=(fx, fy), top=(tx, ty), axis=axis, base=base, R=R, d=d, th=th)


def outline(m, hh, ang):
    NS, NA = m['R'].shape
    s = np.clip((np.asarray(hh) / 0.5).astype(int), 0, NS - 1)
    a_ = (((np.asarray(ang) + math.pi) / (2 * math.pi) * NA).astype(int)) % NA
    return m['R'][s, a_]


def trunk_radius(sp, H, hh):
    """the bole's radius (m) at heights hh: the species' allometric dbh, tapering to the top, flared at the foot"""
    rb = 0.5 * sp['dbh'] * H
    t = np.clip((H - hh) / max(H - 1.37, 1.0), 0.0, 1.2)
    r = rb * t ** 0.8 + 0.012
    return r * (1.0 + 0.45 * np.exp(-np.maximum(hh, 0) / 0.45))


def line_cells(a, b, step=0.5):
    """1-cell lines from a[i] to b[i] (cells, float), every cell they cross -- int64 keys"""
    L = np.linalg.norm(b - a, axis=1)
    n = np.maximum(np.ceil(L / step).astype(int), 1)
    out = []
    CH = 200000
    for c0 in range(0, len(a), CH):
        aa, bb, nn = a[c0:c0 + CH], b[c0:c0 + CH], n[c0:c0 + CH]
        rep = np.repeat(np.arange(len(aa)), nn + 1)
        start = np.r_[0, np.cumsum(nn + 1)[:-1]]
        t = (np.arange(len(rep)) - start[rep]) / nn[rep]
        p = aa[rep] + (bb[rep] - aa[rep]) * t[:, None]
        f = np.floor(p).astype(np.int64)
        out.append(key(f[:, 0], f[:, 1], f[:, 2]))
    return np.unique(np.concatenate(out)) if out else np.zeros(0, np.int64)


def grow(tid, kind, x, y, h, rng):
    sp = SPECIES[kind]
    m = measure(x, y, h, rng)
    H, base = m['H'], m['base']
    fx, fy = m['foot']
    tx, ty = m['top']
    lx, ly = (tx - fx) / H, (ty - fy) / H   # the lean a metre up

    # -- THE SITES: every crown return, a few times over its ~25 cm footprint --
    crown = (h > base - 1.0) & (m['d'] > 0.25) & (m['d'] < 1.25 * outline(m, h, m['th']) + 0.6)
    P = np.stack([x[crown] - fx, y[crown] - fy, h[crown]], 1)
    reps = 2
    S = np.repeat(P, reps, 0) + rng.normal(0, 1, (len(P) * reps, 3)) * np.array([0.11, 0.11, 0.07])
    S[:, 2] = np.clip(S[:, 2], base - 1.0, H)

    # -- THE LIMBS: a spiral (pine) or whorls (fir) up the crown, each AIMED AT ITS RETURNS -- the ones its way and
    #    height -- out to the farthest of them; where the laser found nothing that way, no limb (the crown's real gaps)
    from scipy.spatial import cKDTree
    pr = np.hypot(P[:, 0] - lx * P[:, 2], P[:, 1] - ly * P[:, 2])
    pth = np.arctan2(P[:, 1] - ly * P[:, 2], P[:, 0] - lx * P[:, 2])
    limbs = []
    golden = math.radians(137.5)
    hh = base
    n = 0
    while hh < H - 0.4:
        for w in range(sp['whorl']):
            ang = n * golden if sp['whorl'] == 1 else (w * 2 * math.pi / sp['whorl'] + n * 0.9)
            ang += rng.normal(0, 0.25)
            dth = np.angle(np.exp(1j * (pth - ang)))
            sel = (np.abs(dth) < sp['cone']) & (P[:, 2] > hh - 1.2) & (P[:, 2] < hh + 1.8) & (pr > 0.4)
            if sel.sum() < 3:
                continue
            r90 = float(np.percentile(pr[sel], 90))
            far = sel & (pr >= 0.6 * r90)
            L = r90 * (0.92 + 0.13 * rng.random())
            if L < 0.4:
                continue
            tipz = float(np.median(P[far, 2]))
            ang = ang + 0.5 * float(np.angle(np.mean(np.exp(1j * dth[far]))))
            t = (hh - base) / max(H - base, 1.0)
            ec = math.atan2(tipz - hh, L)
            ec = min(max(ec, math.radians(-35)), math.radians(50))
            up = math.radians(sp['up'])
            sag = math.radians(10) * (1 - t)
            pts = [np.array([lx * hh, ly * hh, hh])]
            seg = 0.25
            nseg = max(int(L / seg), 2)
            cur = pts[0].copy()
            for k in range(nseg):
                s = (k + 0.5) / nseg
                e = ec + up * (s * s - 1.0 / 3) - sag * (s * (1 - s) - 1.0 / 6)   # (the bend keeps the chord the returns gave)
                a2 = ang + rng.normal(0, 0.05)
                cur = cur + np.array([math.cos(a2) * math.cos(e), math.sin(a2) * math.cos(e), math.sin(e)]) * (L / nseg)
                pts.append(cur.copy())
            rt = float(trunk_radius(sp, H, np.array([hh]))[0])
            limbs.append(dict(p=np.array(pts), r0=min(0.012 + 0.008 * L, 0.3 * rt), L=L))
        n += 1
        hh += sp['sp'] * (0.8 + 0.4 * rng.random())
    sites = cKDTree(S)

    # -- THE WOOD --
    wood = {}   # key -> palette entry

    def put(keys, col):
        for k_, c_ in zip(keys.tolist(), np.broadcast_to(col, keys.shape).tolist()):
            wood.setdefault(k_, c_)

    # the bole: a shell 3 cells thick (its inside never seen) with the bark's plates and fissures
    pw, ph = sp['plate']
    rb = 0.5 * sp['dbh'] * H
    kz = np.arange(0, int(H / VOX) + 1)
    trunk_k, trunk_c = [], []
    for z0 in range(0, len(kz), 64):
        zz = kz[z0:z0 + 64]
        hz = (zz + 0.5) * VOX
        rz = trunk_radius(sp, H, np.maximum(hz, 0))
        rmax = float(rz.max()) + 0.02
        n_ = int(math.ceil(rmax / VOX)) + 1
        gi, gj = np.meshgrid(np.arange(-n_, n_ + 1), np.arange(-n_, n_ + 1), indexing='ij')
        gi, gj = gi.ravel(), gj.ravel()
        for q, zc in enumerate(zz):
            cx, cy = lx * hz[q], ly * hz[q]
            px = (gi + 0.5) * VOX - cx
            py = (gj + 0.5) * VOX - cy
            r = np.hypot(px, py)
            band = (r <= rz[q] + 0.005) & (r > rz[q] - 0.06)
            if not band.any():
                continue
            ii, jj, rr = gi[band], gj[band], r[band]
            phi = np.arctan2(py[band], px[band])
            # plates: a jittered grid on the bark (arc length round a dbh-sized bole x height), the fissure where two
            # plates' nearest points tie
            u = (phi + math.pi) * rb / pw
            v = np.full_like(u, hz[q] / ph)
            iu, iv = np.floor(u).astype(np.int64), np.floor(v).astype(np.int64)
            best1 = np.full(len(u), 9.0)
            best2 = np.full(len(u), 9.0)
            nU = max(int(round(2 * math.pi * rb / pw)), 3)
            for du in (-1, 0, 1):
                for dv in (-1, 0, 1):
                    cu, cv = iu + du, iv + dv
                    kk = ((cu % nU) * 100003 + cv * 7919 + tid * 31).astype(np.int64)
                    ju = cu + hash01(kk, 1)
                    jv = cv + hash01(kk, 2)
                    dd = np.hypot(u - ju, (v - jv) * 0.8)
                    b1 = np.minimum(best1, dd)
                    best2 = np.where(dd < best1, best1, np.minimum(best2, dd))
                    best1 = b1
            edge = best2 - best1
            fade = max(0.0, 1.0 - hz[q] / (0.75 * H))
            depth = np.where(edge < 0.16, sp['depth'] * VOX * (0.35 + 0.65 * fade) * (1 - edge / 0.16), 0.0)
            rl = rz[q] - depth
            sh = (rr <= rl + 0.005) & (rr > rl - 2.5 * VOX)
            if hz[q] < 0.02:
                sh = rr <= rl + 0.005   # (the foot's cut: closed)
            kk = key(ii[sh], jj[sh], np.full(sh.sum(), zc))
            ce = hash01(kk, 3)
            fis = depth[sh] > 0.3 * VOX
            col = np.where(fis, sp['fis'][0] + (ce < 0.35), np.array(sp['bark'])[np.minimum((ce * 3).astype(int), 2)])
            trunk_k.append(kk), trunk_c.append(col)
    tk = np.concatenate(trunk_k)
    tc = np.concatenate(trunk_c)

    # the limbs: tapered cylinders, 25 cm a piece
    lk, lc = [], []
    for lb in limbs:
        q = lb['p'] / VOX
        nq = len(q)
        for k in range(nq - 1):
            s = k / max(nq - 1, 1)
            r = (lb['r0'] * (1 - 0.85 * s) + 0.006) / VOX
            a = q[k + 1] - q[k]
            L = np.linalg.norm(a)
            if L < 1e-6:
                continue
            i, j, kz_ = cylinder_cells(q[k] * VOX, a / L, L * VOX, r * VOX)
            kk = key(i, j, kz_)
            lk.append(kk), lc.append(np.where(hash01(kk, 4) < 0.5, 16, 17))
    # THE SHOOTS off each limb: a fir's flat side shoots both ways, a pine's fewer, tipped up -- each its full length where
    # returns are near it, a stub where none are
    upv = np.array([0, 0, 1.0])
    LA, LB = [], []
    for lb in limbs:
        q = lb['p']
        segs = np.diff(q, axis=0)
        sl_ = np.linalg.norm(segs, axis=1)
        cum = np.r_[0, np.cumsum(sl_)]
        Ltot = cum[-1]
        step = 0.09 if sp['tuft'] == 'fir' else 0.13
        s0 = 0.12 if sp['tuft'] == 'fir' else 0.3
        for u in np.arange(s0 * Ltot, Ltot, step):
            k = min(int(np.searchsorted(cum, u, 'right') - 1), len(segs) - 1)
            td = segs[k] / max(sl_[k], 1e-6)
            p0 = q[k] + td * (u - cum[k])
            side = np.cross(td, upv)
            side /= max(np.linalg.norm(side), 1e-6)
            sf = u / Ltot
            if sp['tuft'] == 'fir':
                ln0 = min(0.22 * Ltot + 0.12, 1.0) * (1 - sf) ** 0.6 + 0.08
                ways = [td * 0.7 + side * 0.7 + upv * 0.08, td * 0.7 - side * 0.7 + upv * 0.08]
            else:
                ln0 = (0.25 + 0.45 * rng.random()) * (1 - 0.5 * sf)
                ways = [td * 0.6 + side * 0.6 + upv * 0.55, td * 0.6 - side * 0.6 + upv * 0.55]
            for wv in ways:
                wv = wv / np.linalg.norm(wv)
                ln = ln0 * (0.75 + 0.35 * rng.random())
                if not sites.query_ball_point(p0 + wv * ln * 0.6, 0.5, return_length=True):
                    ln *= 0.35   # (no return near: a stub)
                if ln < 0.05:
                    continue
                LA.append(p0), LB.append(p0 + wv * ln)
                if ln > 0.3:   # (a long side shoot forks again, twice, the forks half as long)
                    sd2 = np.cross(wv, upv)
                    sd2 /= max(np.linalg.norm(sd2), 1e-6)
                    for f_, sg in ((0.4, 1), (0.7, -1)):
                        q0 = p0 + wv * ln * f_
                        w2 = wv * 0.7 + sd2 * 0.7 * sg
                        LA.append(q0), LB.append(q0 + w2 / np.linalg.norm(w2) * ln * 0.45 * (1 - f_ + 0.3))
        # the limb's own leader past its tip
        td = segs[-1] / max(sl_[-1], 1e-6)
        LA.append(q[-1]), LB.append(q[-1] + (td + upv * (0.1 if sp['tuft'] == 'fir' else 0.6)) * 0.3)
    LA, LB = np.array(LA), np.array(LB)
    # (to the foliage budget: a share of the shoots, if there are more than it holds)
    lo, hi = sp['nlen']
    seglen = np.linalg.norm(LB - LA, axis=1) / VOX
    est = float(seglen.sum()) * (lo + hi + 1) if sp['tuft'] == 'fir' else len(LA) * 18 * 0.5 * (lo + hi)
    print('  %d shoots grown, %.0f m of them, ~%.1f M needle cells before the budget' % (len(LA), seglen.sum() * VOX, est * 1e-6))
    keep = rng.random(len(LA)) < min(1.0, FOLIAGE_BUDGET / max(est, 1.0))
    keep[-len(limbs):] = True
    LA, LB = LA[keep], LB[keep]
    sk_ = line_cells(LA / VOX, LB / VOX)
    lk.append(sk_), lc.append(np.where(hash01(sk_, 5) < 0.5, 18, 19))
    print('  bole %d cells, limbs+shoots %d (%d shoots)' % (len(tk), sum(len(q) for q in lk), len(LA)))
    wk = np.concatenate([tk] + lk)
    wc = np.concatenate([tc] + lc).astype(np.uint8)
    o = np.argsort(wk, kind='stable')
    wk, wc = wk[o], wc[o]
    first = np.r_[True, wk[1:] != wk[:-1]]
    wk, wc = wk[first], wc[first]
    tw = np.zeros(0, np.int64)

    # -- THE NEEDLES along the shoots --
    D = LB - LA
    Ls = np.linalg.norm(D, axis=1)
    D = D / np.maximum(Ls, 1e-6)[:, None]
    if sp['tuft'] == 'pine':
        # a bottlebrush at the end of each shoot: 9 points over its last 40%, needles out of each in a cone round the
        # shoot's way, tipped up
        fr = np.linspace(0.6, 1.0, 9)
        A = (LA[:, None, :] + (LB - LA)[:, None, :] * fr[None, :, None]).reshape(-1, 3) / VOX
        dA = np.repeat(D, len(fr), 0)
        per = 2
        A = np.repeat(A, per, 0)
        dd = np.repeat(dA, per, 0) * 0.8 + upv * 0.25 + rng.normal(0, 0.55, (len(A), 3))
        dd /= np.linalg.norm(dd, axis=1, keepdims=True)
        ln = rng.uniform(lo, hi, len(A))[:, None]
        B = A + dd * ln
        B[:, 2] -= 0.004 * ln[:, 0] ** 2   # (they bow a little)
        fk = line_cells(A, B, 0.7)
    else:
        # a fir's spray: a flat plate of needles a cell thick all along the shoot (at 1 cm a fir's needles touch), its
        # edge ragged, curling up a little at the sides
        n_ = np.maximum((Ls / VOX).astype(int), 1)
        rep = np.repeat(np.arange(len(LA)), n_)
        st_ = np.r_[0, np.cumsum(n_)[:-1]]
        tt = (np.arange(len(rep)) - st_[rep] + 0.5) * VOX
        A = (LA[rep] + D[rep] * tt[:, None]) / VOX
        side = np.cross(D, upv)
        side /= np.maximum(np.linalg.norm(side, axis=1, keepdims=True), 1e-6)
        # (each spray rolled a little about its shoot -- they lie in layers, not one flat sheet)
        roll = rng.normal(0, 0.45, len(D))[:, None]
        nrm = np.cross(side, D)
        side = side * np.cos(roll) + nrm * np.sin(roll)
        sd = side[rep]
        nl = rng.integers(lo, hi + 1, len(A))[:, None]
        ends = [A + sd * nl + upv * (nl * 0.3), A - sd * nl + upv * (nl * 0.3)]
        fk = np.unique(np.concatenate([line_cells(A, e, 0.7) for e in ends]))
    fk = fk[~np.isin(fk, wk, assume_unique=True)]
    _, _, fz = unkey(fk)
    hz = (fz * VOX) / H
    hh_ = hash01(fk, 6)
    ndl = np.array(sp['ndl'])
    light = hh_ < (0.12 + 0.5 * np.clip(hz - 0.45, 0, 1))
    fc = np.where(light, ndl[3], ndl[np.minimum((hash01(fk, 7) * 3).astype(int), 2)]).astype(np.uint8)
    twc = np.where(hash01(tw, 8) < 0.5, 18, 19).astype(np.uint8)
    allk = np.concatenate([wk, tw, fk])
    allc = np.concatenate([wc, twc, fc])
    o = np.argsort(allk, kind='stable')
    allk, allc = allk[o], allc[o]
    first = np.r_[True, allk[1:] != allk[:-1]]
    allk, allc = allk[first], allc[first]
    info = dict(H=H, base=base, foot=m['foot'], lean=math.hypot(tx - fx, ty - fy), limbs=len(limbs), sites=len(S),
                returns=int(crown.sum()), wood=len(wk) + len(tw), crown=len(fk), dbh=2 * rb,
                width=float(2 * m['R'].max()))
    return allk, allc, info


def species_of(s, m_ratio):
    """LANDFIRE's class at the tree, split by the crown: a long crown is a fir's, a short one a pine's"""
    evt = s.get('evt_name', '')
    if 'Jeffrey' in evt:
        return 'jeffrey'
    if m_ratio < 0.55:
        return 'jeffrey'
    return 'redfir' if 'Red Fir' in evt else 'whitefir'


def write_blocks(d, allk, allc):
    import struct
    os.makedirs(d, exist_ok=True)
    for f in os.listdir(d):
        if f.startswith('b') and f.endswith('.vox'):
            os.remove(os.path.join(d, f))
    I, J, K = unkey(allk)
    rgba = bytearray()
    for i in range(256):
        rgba += bytes((*PAL[i], 255)) if i < len(PAL) else bytes((0, 0, 0, 255))
    rgba_chunk = struct.pack('<4sii', b'RGBA', 1024, 0) + bytes(rgba)
    bkey = key(I // BLOCK, J // BLOCK, K // BLOCK)
    ob = np.argsort(bkey, kind='stable')
    bs = bkey[ob]
    st = np.flatnonzero(np.r_[True, bs[1:] != bs[:-1]])
    en = np.r_[st[1:], len(bs)]
    lines = []
    for n, (a0, a1) in enumerate(zip(st, en)):
        sel = ob[a0:a1]
        x, y, z = I[sel], J[sel], K[sel]
        x0, y0, z0 = x.min(), y.min(), z.min()
        sx, sy, sz = x.max() - x0 + 1, y.max() - y0 + 1, z.max() - z0 + 1
        xyzi = np.stack([x - x0, y - y0, z - z0, allc[sel]], 1).astype(np.uint8).tobytes()
        size = struct.pack('<4sii3i', b'SIZE', 12, 0, int(sx), int(sy), int(sz))
        xc = struct.pack('<4siii', b'XYZI', 4 + len(xyzi), 0, len(x)) + xyzi
        body = size + xc + rgba_chunk
        fn = 'b%03d.vox' % n
        with open(os.path.join(d, fn), 'wb') as f:
            f.write(b'VOX ' + struct.pack('<i', 150) + struct.pack('<4sii', b'MAIN', 0, len(body)) + body)
        lines.append('block %s %d %d %d' % (fn, x0, y0, z0))
    return lines, I, J, K


def open_faces(allk, I, J, K):
    n = 0
    for di, dj, dk in ((1, 0, 0), (-1, 0, 0), (0, 1, 0), (0, -1, 0), (0, 0, 1), (0, 0, -1)):
        n += int((~np.isin(key(I + di, J + dj, K + dk), allk)).sum())
    return n


def cmd_build(a):
    seg = segment()
    st = {s['id']: s for s in json.load(open(os.path.join(SRC, 'crowns.json')))}
    for t in a.ids:
        tid = int(t.lstrip('T'))
        x, y, h, z, _ = tree_points(seg, tid)
        s = st[tid]
        # heights over the ground at the foot, not under each return (the stand is on a slope)
        X, Y, zz, c, hh, gr, chm, lab, nt = seg
        m0 = measure(x, y, h, rng_for(tid))
        g0 = float(ground_at(gr, 150.0, np.array([m0['foot'][0]]), np.array([m0['foot'][1]]))[0])
        h = z - g0
        rng = rng_for(tid)
        m1 = measure(x, y, h, rng)
        kind = species_of(s, (m1['H'] - m1['base']) / m1['H'])
        allk, allc, info = grow(tid, kind, x, y, h, rng)
        name = 'T%04d' % tid
        d = os.path.join(a.out, name)
        lines, I, J, K = write_blocks(d, allk, allc)
        of = open_faces(allk, I, J, K)
        lat, lon = local_to_ll(*info['foot'])
        with open(os.path.join(d, 'tree.txt'), 'w') as f:
            f.write('# %s -- a real Lake Tahoe tree (Tallac, south shore) at 1 cm: measured from its own airborne lidar '
                    'returns (USGS 3DEP %s, public domain), grown inside that measurement (tools/tahoe1cm.py)\n' % (name, SURVEY))
            f.write('# at %.6f N %.6f W; %d returns; species from LANDFIRE EVT (%s) + crown form -- likely, not surveyed\n'
                    % (lat, -lon, info['returns'], s.get('evt_name', '?')))
            f.write('# measured: height %.1f m, crown base %.1f m, crown %.1f m wide, lean %.2f m; grown: dbh %.2f m '
                    '(allometry), %d limbs, bark, shoots, needles\n' % (info['H'], info['base'], info['width'],
                                                                         info['lean'], info['dbh'], info['limbs']))
            f.write('name %s %s\n' % (name, SPECIES[kind]['label']))
            f.write('height %.2f\n' % info['H'])
            f.write('voxel %.3f\n' % VOX)
            f.write('cells %d wood %d crown %d faces %d\n' % (len(allk), info['wood'], info['crown'], of))
            f.write('\n'.join(lines) + '\n')
        print('%s %-12s %5.1f m (base %4.1f, %4.1f m wide, lean %.2f): %d returns -> %d limbs, %8d cells '
              '(%7d wood, %7d needles), %8d faces (~%4.1f M tri), %3d blocks' % (
                  name, SPECIES[kind]['label'], info['H'], info['base'], info['width'], info['lean'], info['returns'],
                  info['limbs'], len(allk), info['wood'], info['crown'], of, 2e-6 * of, len(lines)))
        sys.stdout.flush()
        if a.preview:
            preview(allk, allc, os.path.join(a.preview, name + '.png'))


def preview(allk, allc, path):
    """a side view from the south (the nearest cell of each column, shaded by depth), and a close-up of the bole"""
    from PIL import Image
    I, J, K = unkey(allk)
    pal = np.array([(0, 0, 0)] + PAL, np.float64)
    ims = []
    # (and a 3 m square of the crown's edge, the widest limb two thirds up)
    kc = int(np.percentile(K, 80))
    band = (K > kc - 150) & (K < kc + 150)
    ie = int(I[band].max())
    for sc, box in ((10, None), (1, (-60, 60, 0, 300)), (1, (ie - 300, ie + 1, kc - 150, kc + 150))):
        i, j, k = I // sc, J // sc, K // sc
        sel = np.ones(len(i), bool) if box is None else (I > box[0]) & (I < box[1]) & (K >= box[2]) & (K < box[3])
        i, j, k, c = i[sel], j[sel], k[sel], allc[sel]
        i0, k0 = i.min(), k.min()
        w, hgt = int(i.max() - i0 + 1), int(k.max() - k0 + 1)
        o = np.lexsort((j, i - i0 + (k - k0) * w))
        cid = (i - i0 + (k - k0) * w)[o]
        f = np.r_[True, cid[1:] != cid[:-1]]
        im = np.full((hgt * w, 3), 235.0)
        jd = j[o][f]
        shade = 1.0 - 0.5 * (jd - jd.min()) / max(jd.max() - jd.min(), 1)
        im[cid[f]] = pal[c[o][f]] * shade[:, None]
        ims.append(Image.fromarray(im.reshape(hgt, w, 3)[::-1].astype(np.uint8)))
    a_, b_, c_ = ims
    b_ = b_.resize((b_.width * 3, b_.height * 3), Image.NEAREST)
    c_ = c_.resize((c_.width * 3, c_.height * 3), Image.NEAREST)
    out = Image.new('RGB', (a_.width + b_.width + c_.width + 40, max(a_.height, b_.height, c_.height)), (235, 235, 235))
    out.paste(a_, (0, out.height - a_.height))
    out.paste(b_, (a_.width + 20, out.height - b_.height))
    out.paste(c_, (a_.width + b_.width + 40, 0))
    out.save(path)


# ---------------------------------------------------------------------------------------------------------------------
# RAW (user 2026-11-03, after the grown ones: "the trees look terrible. try again with just raw lidar data"): every return
# of the tree is one 1 cm cell where the laser put it -- nothing added, nothing grown. Coloured by the return's own
# intensity (the laser's 1064 nm echo strength, as a rank) on a green ramp; the bole's returns (within 0.6 m of the
# top's plumb line, below 45% of the height) on a brown one. A tree is its 1,500-5,000 returns: a cloud of specks.
# ---------------------------------------------------------------------------------------------------------------------
RAW_PAL = [(40 + 8 * k, 70 + 9 * k, 40 + 6 * k) for k in range(8)] + [(80 + 8 * k, 58 + 6 * k, 44 + 4 * k) for k in range(4)]


def cmd_raw(a):
    global PAL
    PAL = RAW_PAL
    seg = segment()
    X, Y, zz, c, hh, gr, chm, lab, nt = seg
    d0 = np.load(os.path.join(SRC, SURVEY, 'pts.npz'))
    keep = (d0['c'] != 7) & (d0['c'] != 18)
    inten = d0['i'][keep].astype(np.float64)
    st = {s['id']: s for s in json.load(open(os.path.join(SRC, 'crowns.json')))}
    for t in a.ids:
        tid = int(t.lstrip('T'))
        x, y, h, z, sel = tree_points(seg, tid)
        it = inten[sel]
        top = int(np.argmax(h))
        fx, fy = float(x[top]), float(y[top])   # (the foot: under the highest return)
        g0 = float(ground_at(gr, 150.0, np.array([fx]), np.array([fy]))[0])
        hz = z - g0
        H = float(hz.max())
        q = np.argsort(np.argsort(it)) / max(len(it) - 1, 1)   # (the intensity as a rank, 0..1)
        bole = (np.hypot(x - fx, y - fy) < 0.6) & (hz < 0.45 * H)
        col = np.where(bole, 9 + np.minimum((q * 4).astype(int), 3), 1 + np.minimum((q * 8).astype(int), 7)).astype(np.uint8)
        ci = np.floor((x - fx) / VOX).astype(np.int64)
        cj = np.floor((y - fy) / VOX).astype(np.int64)
        ck = np.floor(np.maximum(hz, 0) / VOX).astype(np.int64)
        # (each return drawn as a --size cm cube round where it hit: one 1 cm cell is under a pixel at 20 m and the
        #  denoiser wipes it -- user 11-03 "I dont see anything in game". An airborne return's spot is ~25 cm across.)
        n_ = max(int(a.size), 1)
        o_ = np.arange(n_) - n_ // 2
        ox, oy, oz = [g.ravel() for g in np.meshgrid(o_, o_, o_, indexing='ij')]
        kk = key((ci[:, None] + ox).ravel(), (cj[:, None] + oy).ravel(), np.maximum(ck[:, None] + oz, 0).ravel())
        col = np.repeat(col, len(ox))
        o = np.argsort(kk, kind='stable')
        kk, col = kk[o], col[o]
        f = np.r_[True, kk[1:] != kk[:-1]]
        kk, col = kk[f], col[f]
        name = 'T%04d' % tid
        d = os.path.join(a.out, name)
        lines, I, J, K = write_blocks(d, kk, col)
        lat, lon = local_to_ll(fx, fy)
        s = st[tid]
        with open(os.path.join(d, 'tree.txt'), 'w') as fh:
            fh.write('# %s -- a real Lake Tahoe tree (Tallac, south shore), its RAW lidar returns at 1 cm: one cell a return, '
                     'nothing added (USGS 3DEP %s, public domain; tools/tahoe1cm.py raw)\n' % (name, SURVEY))
            fh.write('# at %.6f N %.6f W; %d returns; LANDFIRE: %s\n' % (lat, -lon, len(x), s.get('evt_name', '?')))
            fh.write('name %s raw lidar, %d returns\n' % (name, len(x)))
            fh.write('height %.2f\n' % H)
            fh.write('voxel %.3f\n' % VOX)
            fh.write('cells %d wood 0 crown %d faces %d\n' % (len(kk), len(kk), 6 * len(kk)))
            fh.write('\n'.join(lines) + '\n')
        print('%s %5.1f m: %d returns -> %d cells, %d blocks' % (name, H, len(x), len(kk), len(lines)))


def main():
    ap = argparse.ArgumentParser()
    sub = ap.add_subparsers(dest='cmd')
    sub.add_parser('fetch')
    p = sub.add_parser('pick')
    p.add_argument('--top', type=int, default=40)
    p.add_argument('--png')
    v = sub.add_parser('view')
    v.add_argument('ids', nargs='+')
    v.add_argument('--dir', required=True)
    r = sub.add_parser('raw')
    r.add_argument('ids', nargs='+')
    r.add_argument('--out', default=OUT)
    r.add_argument('--size', type=int, default=8, help='cm a return is drawn as (a cube)')
    b = sub.add_parser('build')
    b.add_argument('ids', nargs='+')
    b.add_argument('--out', default=OUT)
    b.add_argument('--preview')
    a = ap.parse_args()
    if a.cmd == 'fetch':
        cmd_fetch(a)
    elif a.cmd == 'pick':
        cmd_pick(a)
    elif a.cmd == 'view':
        cmd_view(a)
    elif a.cmd == 'raw':
        cmd_raw(a)
    elif a.cmd == 'build':
        cmd_build(a)


if __name__ == '__main__':
    main()
