"""fps_map8.py -- fps.bat's map set INTO DIABLO (user 2026-11-14: "can you put the map inside of diablo. find a flat area and
blend the fps map inside of diablo. but dont mess with earth.bat... put diablo inside of fps.bat" -> chose "A Diablo patch":
a few hundred metres of the real place baked into fps.bat's level, the compound blended into the middle).

    py -3 tools/fps_map7.py --no-rim   (the compound without its berm -> compound_map_norim.npz)
    py -3 tools/fps_map8.py            -> game/assets/level/fpsmaps.vox/.maps/.bulbs/.trees (+ diablo_patch_plan.png)

WHERE: the flattest 100 m of dia10 among those with the gentlest 360 m round them, no water or pavement in reach
(source/levels/compound/flatspot search, 11-14) -- sample (8495, 635), a forested slope at ~869 m: the middle 100 m spans
7 m, the 360 m round it 49 m. Earth.bat's own files are READ only.
THE PATCH: PATCH_M square of the 1 m DEM, bilinear to 10 cm columns, a shell FILL voxels deep (deeper where a column
stands over its neighbours, so a slope has no see-through steps). The compound sits in the middle on the median height of
its square; the mountain eases onto that height over BLEND_M round it.
THE TREES: dia10's LIDAR crowns (x, z, height, crown radius -- "vegetation from lidar", never a scatter), each run.bat's
library conifer of the nearest height (Douglas-fir, mountain hemlock, Engelmann spruce, western white pine, subalpine fir,
lodgepole), boughs under 2.2 m off the trunk, only what is face-joined to the trunk kept (nothing floats). Listed in
fpsmaps.trees, so a cut one falls (World::fellLevelTrees).
THE GROUND'S COLOURS: forest floor in patches (fps_map7's), rock where the slope passes ~40 deg.
COLOURS: the ground's own + one k-means over the compound's and the trees' (the level's table holds ~100).
"""
import csv
import glob
import math
import os
import struct
import sys

import numpy as np
from PIL import Image
from scipy import ndimage

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from fps_map7 import read_vox, tone, value_noise as _vn_unused  # noqa: E402,F401

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
DIA = os.path.join(ROOT, 'source', 'places', 'diablo', 'bake', 'dia10')
SRC = os.path.join(ROOT, 'source', 'levels', 'compound')
LEVEL = os.path.join(ROOT, 'game', 'assets', 'level')
TREES = os.path.join(ROOT, 'library', 'trees')
V = 0.1
DW = 10000
CX, CZ = 8495, 635             # the patch's middle, dia10 samples (1 m)
PATCH_M = 300.0
N = int(PATCH_M / V)
BLEND_M = 25.0
FILL = 3                       # the shell under each column's top, voxels
GROUND = 4                     # the compound's floor rows (fps_map7)
KCLEAR = 2.2
GAP = 1500                     # air to the platform map (150 m)
MAX_AXIS = 256
KCOL = 72
rng = np.random.default_rng(11)


def smooth01(x):
    x = np.clip(x, 0.0, 1.0)
    return x * x * (3 - 2 * x)


def noise2(n, period_vox, seed):
    """smooth value noise on an n x n grid"""
    r = np.random.default_rng(seed)
    k = int(n / period_vox) + 3
    g = r.uniform(-1, 1, (k, k))
    u = np.arange(n) / period_vox
    i0 = np.floor(u).astype(int)
    t = u - i0
    t = t * t * (3 - 2 * t)
    a = g[i0][:, i0] * (1 - t)[:, None] * (1 - t)[None, :] + g[i0 + 1][:, i0] * t[:, None] * (1 - t)[None, :]
    b = g[i0][:, i0 + 1] * (1 - t)[:, None] * t[None, :] + g[i0 + 1][:, i0 + 1] * t[:, None] * t[None, :]
    return (a + b).astype(np.float32)


def main():
    # ---------------------------------------------------------------- the ground
    dem = np.memmap(DIA + '.vbdem', dtype=np.float32, mode='r', offset=104, shape=(DW, DW))
    x0s, z0s = CX - PATCH_M / 2, CZ - PATCH_M / 2
    crop = np.array(dem[int(z0s) - 2:int(z0s) + int(PATCH_M) + 3, int(x0s) - 2:int(x0s) + int(PATCH_M) + 3], np.float64)
    u = (np.arange(N) + 0.5) * V + 2.0            # sample coordinate inside the crop
    # (rows z, columns x) -> H[x, z]
    Zg, Xg = np.meshgrid(u, u, indexing='ij')
    Hzx = ndimage.map_coordinates(crop, [Zg.ravel(), Xg.ravel()], order=1).reshape(N, N)
    H = Hzx.T.astype(np.float64)                   # H[x, z] metres
    del Zg, Xg, Hzx
    # THE COMPOUND'S SQUARE: its floor on the median height there; the mountain eased onto it
    cmp = np.load(os.path.join(SRC, 'compound_map_norim.npz'))
    cg = cmp['g']
    CS = cg.shape[0]
    ox = oz = (N - CS) // 2
    F = float(np.median(H[ox:ox + CS, oz:oz + CS]))
    I = np.arange(N)
    dx = np.maximum(0, np.maximum(ox - I, I - (ox + CS - 1)))[:, None] * V
    dz = np.maximum(0, np.maximum(oz - I, I - (oz + CS - 1)))[None, :] * V
    d = np.hypot(dx, dz)
    w = smooth01(d / BLEND_M)
    H = F + (H - F) * w
    datum = H.min() - 0.6
    top = np.round((H - datum) / V).astype(np.int32)          # the surface's row
    F_row = int(round((F - datum) / V))
    cyo = F_row - (GROUND - 1)                                 # the compound's row 0 sits here
    inside = (d == 0)
    print('patch %d x %d columns, %.0f m relief, the compound floor at %.1f m (row %d)' % (N, N, H.max() - H.min(), F, F_row))
    # the shell: from the top down to under the lowest neighbour (no see-through steps on a slope), FILL at least
    nb = np.minimum.reduce([top, np.roll(top, 1, 0), np.roll(top, -1, 0), np.roll(top, 1, 1), np.roll(top, -1, 1)])
    bot = np.maximum(0, np.minimum(top - FILL, nb - 2))
    # surface colours
    gx_, gz_ = np.gradient(H, V)
    slope = np.hypot(gx_, gz_)
    TERR = {'duff1': (66, 55, 43), 'duff2': (73, 61, 47), 'moss': (76, 78, 54), 'needles': (86, 68, 50),
            'soil': (62, 51, 41), 'rock1': (96, 94, 90), 'rock2': (84, 83, 80), 'rock3': (108, 105, 99),
            'dirt': (92, 80, 64)}
    tn = list(TERR)
    ti = {k: i for i, k in enumerate(tn)}
    hi_n = rng.random((N, N), dtype=np.float32)
    patch = 0.6 * noise2(N, 30, 21) + 0.4 * noise2(N, 12, 22) + 0.35 * (hi_n - 0.5)
    surf = np.where(patch > 0.05, ti['duff2'], ti['duff1']).astype(np.uint8)
    surf[(noise2(N, 50, 23) + 0.3 * (hi_n - 0.5)) > 0.3] = ti['moss']
    surf[((noise2(N, 25, 24) + 0.3 * (hi_n - 0.5)) > 0.35) & (surf != ti['moss'])] = ti['needles']
    rocky = slope > 0.85
    surf[rocky] = np.where(hi_n[rocky] < 0.33, ti['rock1'], np.where(hi_n[rocky] < 0.66, ti['rock2'], ti['rock3']))
    print('  rock on %.1f%% of the ground' % (100 * rocky.mean()))

    # ---------------------------------------------------------------- the trees
    lib = list(csv.DictReader(open(os.path.join(TREES, 'index.csv'))))
    WANT = ('Douglas-fir', 'mountain hemlock', 'Engelmann spruce', 'western white pine', 'subalpine fir', 'lodgepole pine')
    cands = [(float(r['height_m']), r['file']) for r in lib if r['species'] in WANT]
    cands.sort()
    hts = np.array([c[0] for c in cands])
    cache = {}

    def model(path):
        if path in cache:
            return cache[path]
        size, xyzi, pal = read_vox(os.path.join(TREES, path))
        rgb = pal[np.maximum(xyzi[:, 3].astype(np.int32) - 1, 0)]
        xs, ys, zs = xyzi[:, 0].astype(np.int32), xyzi[:, 1].astype(np.int32), xyzi[:, 2].astype(np.int32)
        low = zs < 5
        tcx, tcy = (xs[low].mean(), ys[low].mean()) if low.any() else (size[0] / 2, size[1] / 2)
        keep = ~((zs < int(KCLEAR / V)) & (np.hypot(xs - tcx, ys - tcy) > 3.5))
        xs, ys, zs, rgb = xs[keep], ys[keep], zs[keep], rgb[keep]
        occ = np.zeros((int(xs.max()) + 1, int(ys.max()) + 1, int(zs.max()) + 1), bool)
        occ[xs, ys, zs] = True
        lbl, _n = ndimage.label(occ)
        trunk = lbl[xs[zs == zs.min()], ys[zs == zs.min()], zs[zs == zs.min()]]
        main_ = np.bincount(trunk[trunk > 0]).argmax()
        on = lbl[xs, ys, zs] == main_
        m = (xs[on] - int(round(tcx)), ys[on] - int(round(tcy)), zs[on], rgb[on])
        cache[path] = m
        return m

    n_t = int(np.fromfile(DIA + '.vbtrees', dtype=np.int32, count=1, offset=8)[0])
    T = np.memmap(DIA + '.vbtrees', dtype=np.float32, mode='r', offset=12, shape=(n_t, 4))
    sel = (T[:, 0] >= x0s) & (T[:, 0] < x0s + PATCH_M) & (T[:, 1] >= z0s) & (T[:, 1] < z0s + PATCH_M)
    TT = np.array(T[sel])
    tvx = ((TT[:, 0] - x0s) / V).astype(np.int32)
    tvz = ((TT[:, 1] - z0s) / V).astype(np.int32)
    ok = ~((tvx >= ox - 30) & (tvx < ox + CS + 30) & (tvz >= oz - 30) & (tvz < oz + CS + 30))   # (not on the compound)
    ok &= (tvx > 20) & (tvx < N - 20) & (tvz > 20) & (tvz < N - 20)
    TT, tvx, tvz = TT[ok], tvx[ok], tvz[ok]
    print('  lidar trees on the patch: %d (median %.0f m, tallest %.0f m)' % (len(TT), np.median(TT[:, 2]), TT[:, 2].max()))
    tparts, tcols, tree_list = [], [], []
    for (tx, tz, th, tr), vx, vz in zip(TT, tvx, tvz):
        # the library tree nearest its height (one of the nearest few, at random)
        near = np.argsort(np.abs(hts - th))[:3]
        path = cands[int(near[rng.integers(len(near))])][1]
        mx, my, mz, mrgb = model(path)
        q = rng.integers(4)
        ax_, az_ = (mx, my) if q == 0 else (-my, mx) if q == 1 else (-mx, -my) if q == 2 else (my, -mx)
        r0 = [max(0, vx - 3), min(N, vx + 4), max(0, vz - 3), min(N, vz + 4)]
        base = int(top[r0[0]:r0[1], r0[2]:r0[3]].min()) - 3
        gx = vx + ax_
        gz = vz + az_
        gy = base + mz
        okk = (gx >= 0) & (gx < N) & (gz >= 0) & (gz < N) & (gy >= 0)
        tparts.append(np.stack([gx[okk], gy[okk], gz[okk]], 1).astype(np.int32))
        tcols.append(mrgb[okk].astype(np.uint8))
        tree_list.append((int(vx), int(vz), int(base), int(mz.max()) + 1, int(np.ceil(np.hypot(mx, my).max()))))
    TP = np.concatenate(tparts)
    TC = np.concatenate(tcols)
    print('  tree voxels: %.1f M' % (len(TP) / 1e6))

    # ---------------------------------------------------------------- the compound, in place
    nzc = np.nonzero(cg)
    CP = np.stack([nzc[0] + ox, nzc[1] + cyo, nzc[2] + oz], 1).astype(np.int32)
    CI = cg[nzc]
    ccols = cmp['cols'].astype(np.float32)
    print('  compound voxels: %.1f M' % (len(CP) / 1e6))

    # ---------------------------------------------------------------- the palette
    # the ground's own first; then one k-means over the compound's colours (weighted by use) and the trees'
    gcols = [tone(TERR[k]) for k in tn]
    # (THE COMPOUND'S OWN GROUND COLOURS PINNED -- its first CGROUND entries, fps_map7's TERR: k-means'd with the trees, a
    #  floor colour went to a trunk's red, a pink patch in the yard)
    CGROUND = 11
    gcols += [tuple(int(v) for v in c) for c in ccols[:CGROUND]]
    use = np.bincount(CI, minlength=len(ccols) + 1)[1:].astype(np.float64)
    use[:CGROUND] = 0
    samp_c = np.repeat(ccols, (use / use.sum() * 200000).astype(int), axis=0)
    # (the trees' colours toned as the compound's were -- fps_map7.tone, the level's exposure -- so both live in one space)
    TC = (229.5 * (TC.astype(np.float32) / 255.0) ** 1.35).astype(np.float32)
    samp_t = TC[rng.choice(len(TC), min(300000, len(TC)), replace=False)]
    allc = np.concatenate([samp_c, samp_t])
    cent = allc[rng.choice(len(allc), KCOL, replace=False)].copy()
    for _ in range(14):
        lab = np.concatenate([((allc[i:i + 50000, None, :] - cent[None]) ** 2).sum(2).argmin(1) for i in range(0, len(allc), 50000)])
        for k in range(KCOL):
            m = allc[lab == k]
            if len(m):
                cent[k] = m.mean(0)
    PAL = gcols + [tuple(int(round(v)) for v in c) for c in cent]
    PAL = [p if not (p[1] > p[0] + 20 and p[1] > p[2] + 20) else (p[1] - 20, p[1], p[2]) for p in PAL]   # (off the grass rule)
    nG = len(gcols)
    cmap = (nG + 1 + ((ccols[:, None, :] - cent[None]) ** 2).sum(2).argmin(1)).astype(np.uint8)   # compound index -> .vox index
    cmap[:CGROUND] = np.arange(len(tn) + 1, len(tn) + 1 + CGROUND, dtype=np.uint8)              # (its ground: pinned)
    CV = cmap[CI - 1]
    TV = np.concatenate([(nG + 1 + ((TC[i:i + 200000, None, :] - cent[None]) ** 2).sum(2).argmin(1)).astype(np.uint8)
                         for i in range(0, len(TC), 200000)])
    print('  palette: %d colours (%d ground + %d k-means)' % (len(PAL), nG, KCOL))

    # ---------------------------------------------------------------- the ground's voxels (outside the compound)
    gp, gv = [], []
    for x in range(N):
        t_, b_ = top[x], bot[x]
        keep = ~inside[x]
        # every row b..t of each column of this strip
        zz = np.nonzero(keep)[0]
        n_rows = (t_[zz] - b_[zz] + 1)
        zi = np.repeat(zz, n_rows)
        starts = np.repeat(b_[zz], n_rows)
        offs = np.arange(n_rows.sum()) - np.repeat(np.cumsum(n_rows) - n_rows, n_rows)
        yi = starts + offs
        is_top = yi == np.repeat(t_[zz], n_rows)
        steep = np.repeat(rocky[x, zz], n_rows)
        col = np.where(is_top, np.repeat(surf[x, zz], n_rows) + 1, np.where(steep, ti['rock2'] + 1, ti['soil'] + 1)).astype(np.uint8)
        gp.append(np.stack([np.full(len(zi), x, np.int32), yi.astype(np.int32), zi.astype(np.int32)], 1))
        gv.append(col)
    GP = np.concatenate(gp)
    GV = np.concatenate(gv)
    print('  ground voxels: %.1f M' % (len(GP) / 1e6))

    # ---------------------------------------------------------------- everything, the trees last (they win a cell)
    P = np.concatenate([GP, CP, TP])
    C = np.concatenate([GV, CV, TV])
    del GP, CP, TP, GV, CV, TV
    NY = int(P[:, 1].max()) + 1
    key = (P[:, 0].astype(np.int64) * NY + P[:, 1]) * N + P[:, 2]
    _, last = np.unique(key[::-1], return_index=True)
    keepi = len(key) - 1 - last
    P, C = P[keepi], C[keepi]
    print('  total %.1f M voxels, %d rows tall (%.0f m)' % (len(P) / 1e6, NY, NY * V))
    if len(P) > 160e6:
        sys.exit('too many voxels for a level')

    # the platform map, after a gap (fps_maps.platform: floor + knee rim)
    PW = 640
    px0 = N + GAP
    pz0 = (N - PW) // 2
    pl = np.zeros((PW, GROUND + 9, PW), np.uint8)
    pl[:, 0:GROUND, :] = 1
    for (a, b, c, e) in ((0, PW, 0, 4), (0, PW, PW - 4, PW), (0, 4, 0, PW), (PW - 4, PW, 0, PW)):
        pl[a:b, GROUND:GROUND + 9, c:e] = 2
    PAL += [tone((238, 238, 236)), tone((214, 214, 212))]
    pn = np.nonzero(pl)
    PP = np.stack([pn[0] + px0, pn[1] + F_row - (GROUND - 1), pn[2] + pz0], 1).astype(np.int32)   # (its floor on the same row)
    PC = (len(PAL) - 2 + pl[pn]).astype(np.uint8)
    P = np.concatenate([P, PP])
    C = np.concatenate([C, PC])
    NX = px0 + PW
    NZ = N
    NY = max(NY, int(PP[:, 1].max()) + 1)
    if len(PAL) > 255:
        sys.exit('too many colours')

    # ---------------------------------------------------------------- write the .vox (fps_maps' layout: 256 pieces)
    def chunk(cid, content, children=b''):
        return cid + struct.pack('<II', len(content), len(children)) + content + children

    def s_dict(dct):
        out = struct.pack('<i', len(dct))
        for k, v in dct.items():
            out += struct.pack('<i', len(k)) + k + struct.pack('<i', len(v)) + v
        return out

    def cuts(n):
        k = int(math.ceil(n / float(MAX_AXIS)))
        e = [int(round(i * n / float(k))) for i in range(k + 1)]
        return e

    ex, ey, ez = cuts(NX), cuts(NY), cuts(NZ)
    bx = np.searchsorted(ex, P[:, 0], side='right') - 1
    by = np.searchsorted(ey, P[:, 1], side='right') - 1
    bz = np.searchsorted(ez, P[:, 2], side='right') - 1
    pk = (bx.astype(np.int64) * len(ey) + by) * len(ez) + bz
    order = np.argsort(pk, kind='stable')
    pk, P, C = pk[order], P[order], C[order]
    bnd = np.r_[0, np.nonzero(np.diff(pk))[0] + 1, len(pk)]
    pieces = []
    for i in range(len(bnd) - 1):
        a, b = bnd[i], bnd[i + 1]
        k = pk[a]
        ibz = int(k % len(ez)); iby = int((k // len(ez)) % len(ey)); ibx = int(k // (len(ez) * len(ey)))
        x0_, y0_, z0_ = ex[ibx], ey[iby], ez[ibz]
        sx_, sy_, sz_ = ex[ibx + 1] - x0_, ey[iby + 1] - y0_, ez[ibz + 1] - z0_
        q = P[a:b]
        vox = np.stack([q[:, 0] - x0_, q[:, 2] - z0_, q[:, 1] - y0_, C[a:b]], 1).astype(np.uint8)   # .vox: x, y = grid z, z = up
        pieces.append((x0_, z0_, y0_, sx_, sz_, sy_, vox))
    OUT = os.path.join(LEVEL, 'fpsmaps.vox')
    with open(OUT, 'wb') as f:
        body = []
        for (_x0, _y0, _z0, sx_, sy_, sz_, vox) in pieces:
            body.append(chunk(b'SIZE', struct.pack('<III', sx_, sy_, sz_)))
            body.append(chunk(b'XYZI', struct.pack('<I', len(vox)) + vox.tobytes()))
        body.append(chunk(b'nTRN', struct.pack('<i', 0) + s_dict({}) + struct.pack('<iiii', 1, -1, -1, 1) + s_dict({})))
        kids = [2 + 2 * i for i in range(len(pieces))]
        body.append(chunk(b'nGRP', struct.pack('<i', 1) + s_dict({}) + struct.pack('<i', len(kids)) + b''.join(struct.pack('<i', k) for k in kids)))
        for i, (x0_, y0_, z0_, sx_, sy_, sz_, _v) in enumerate(pieces):
            t = b'%d %d %d' % (x0_ + sx_ // 2, y0_ + sy_ // 2, z0_ + sz_ // 2)
            body.append(chunk(b'nTRN', struct.pack('<i', 2 + 2 * i) + s_dict({}) + struct.pack('<iiii', 3 + 2 * i, -1, 0, 1) + s_dict({b'_t': t})))
            body.append(chunk(b'nSHP', struct.pack('<i', 3 + 2 * i) + s_dict({}) + struct.pack('<i', 1) + struct.pack('<i', i) + s_dict({})))
        for layer in range(8):
            body.append(chunk(b'LAYR', struct.pack('<i', layer) + s_dict({b'_name': b'', b'_hidden': b'0'}) + struct.pack('<i', -1)))
        rgba = b''.join(struct.pack('<BBBB', *(PAL[i] if i < len(PAL) else (0, 0, 0)), 255) for i in range(256))
        body.append(chunk(b'RGBA', rgba))
        content = b''.join(body)
        f.write(b'VOX ' + struct.pack('<I', 150) + b'MAIN' + struct.pack('<II', 0, len(content)) + content)
    print('wrote %s -- %d x %d x %d voxels, %d pieces, %d colours, %.0f MB' % (OUT, NX, NY, NZ, len(pieces), len(PAL), os.path.getsize(OUT) / 1e6))
    # the maps, their arrivals, the lamps and the trees -- named 'diablo' (the compound's own offsets added)
    sp = cmp['spawn']
    with open(os.path.join(LEVEL, 'fpsmaps.maps'), 'w', newline='\n') as f:
        f.write("# fps.bat's maps, in grid VOXELS: name x0 z0 x1 z1 [arrive x z] -- written by tools/fps_map8.py (do not hand-edit)\n")
        f.write('diablo 0 0 %d %d %d %d\n' % (N, N, int(sp[0]) + ox, int(sp[1]) + oz))
        f.write('platform %d %d %d %d %d %d\n' % (px0, pz0, px0 + PW, pz0 + PW, px0 + PW // 2, pz0 + PW - 40))
    with open(os.path.join(LEVEL, 'fpsmaps.bulbs'), 'w', newline='\n') as f:
        f.write('# fps.bat\'s lamps (tools/fps_map8.py): map x y z -- metres from the map corner, y over its ground\n')
        for lx, ly, lz in cmp['bulbs']:
            f.write('diablo %.2f %.2f %.2f\n' % (lx + ox * V, ly, lz + oz * V))
    with open(os.path.join(LEVEL, 'fpsmaps.trees'), 'w', newline='\n') as f:
        f.write('# fps.bat\'s trees (tools/fps_map8.py): map x z foot_row height crown_radius -- grid voxels from the map corner\n')
        for (x, z, b, h, r) in cmp['trees']:
            f.write('diablo %d %d %d %d %d\n' % (x + ox, z + oz, b + cyo, h, r))
        for t in tree_list:
            f.write('diablo %d %d %d %d %d\n' % t)
    # the plan, top-down (the patch only)
    m = P[:, 0] < N
    Q, QC = P[m], C[m]
    topi = np.full((N, N), -1, np.int32)
    tc = np.zeros((N, N), np.uint8)
    o = np.argsort(Q[:, 1])
    topi[Q[o, 0], Q[o, 2]] = Q[o, 1]
    tc[Q[o, 0], Q[o, 2]] = QC[o]
    pal = np.array([(20, 20, 22)] + PAL, np.uint8)
    img = pal[tc] * (0.5 + 0.5 * (topi / float(NY)))[:, :, None]
    Image.fromarray(np.transpose(img.astype(np.uint8), (1, 0, 2))[::-1]).resize((1000, 1000)).save(os.path.join(SRC, 'diablo_patch_plan.png'))
    print('plan written')


if __name__ == '__main__':
    main()
