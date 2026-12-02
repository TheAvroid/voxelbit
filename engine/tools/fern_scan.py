"""fern_scan.py -- REAL FERNS AT 10 CM (user 2026-12-01: "find me some high quality ferns and voxelize them on asset.bat").

Source: Poly Haven "Fern 02" (https://polyhaven.com/a/fern_02 -- Rob Tuytel's scan, Rico Cilliers' model, CC0), four ferns
(nodes fern_02_a..d) of alpha-masked frond cards: C:/voxelbit/storage/scans/fern_polyhaven/ (fern_02_2k.gltf + .bin +
textures/fern_02_diff_2k.jpg + fern_02_alpha_2k.png).

How: every frond triangle is sampled densely (~kStepM apart) in its own UVs; a sample whose alpha passes the material's
cutoff (0.5) is LEAF, adding its little area and its diffuse colour to the 10 cm cell it falls in. A cell is filled when it
holds at least --cover of a cell face (0.01 m^2) of leaf; then only the voxels 26-connected to the fern's crown (its
biggest piece) are kept -- nothing floats. Colours: the cell's mean of the scan's own diffuse (sRGB), cut to --colours
shades (PIL median cut). Z up, the crown's foot at z 0, centred. 10 cm voxels -- the game's rule -- at the fern's REAL size.

Out: C:/voxelbit/library/ferns/fern_scan_<a..d>_<w>m.vox (+ a contact sheet with --sheet).
Run: py -3.13 fern_scan.py [--cover 0.12] [--colours 12] [--sheet out.png]
"""
import argparse
import base64
import json
import os
import sys

import numpy as np
from PIL import Image

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import voxio  # noqa: E402

SRC = 'C:/voxelbit/storage/scans/fern_polyhaven'
OUT = 'C:/voxelbit/library/ferns'
V = 0.1          # the 10 cm voxel
kStepM = 0.004   # sample spacing on the cards


def load_gltf(path):
    g = json.load(open(path))
    base = os.path.dirname(path)
    bufs = []
    for b in g['buffers']:
        u = b['uri']
        bufs.append(base64.b64decode(u.split(',', 1)[1]) if u.startswith('data:') else open(os.path.join(base, u), 'rb').read())

    def acc(i):
        a = g['accessors'][i]
        bv = g['bufferViews'][a['bufferView']]
        comp = {5126: np.float32, 5125: np.uint32, 5123: np.uint16, 5121: np.uint8}[a['componentType']]
        n = {'SCALAR': 1, 'VEC2': 2, 'VEC3': 3, 'VEC4': 4}[a['type']]
        off = bv.get('byteOffset', 0) + a.get('byteOffset', 0)
        stride = bv.get('byteStride', 0)
        item = np.dtype(comp).itemsize * n
        raw = bufs[bv['buffer']]
        if stride and stride != item:
            out = np.empty((a['count'], n), comp)
            for k in range(a['count']):
                out[k] = np.frombuffer(raw, comp, n, off + k * stride)
            return out
        return np.frombuffer(raw, comp, a['count'] * n, off).reshape(a['count'], n)

    ferns = []
    for node in g['nodes']:
        if 'mesh' not in node: continue
        P, UV, I = [], [], []
        for prim in g['meshes'][node['mesh']]['primitives']:
            p = acc(prim['attributes']['POSITION']).astype(np.float64)
            uv = acc(prim['attributes']['TEXCOORD_0']).astype(np.float64)
            idx = acc(prim['indices']).reshape(-1).astype(np.int64)
            I.append(idx.reshape(-1, 3) + sum(len(q) for q in P))
            P.append(p), UV.append(uv)
        ferns.append((node.get('name', 'fern'), np.concatenate(P), np.concatenate(UV), np.concatenate(I)))
    return ferns


def voxelize(P, UV, I, diff, alpha, cover, colours, scale=1.0):
    # glTF Y up -> the game's Z up: (x, y, z) -> (x, -z, y); grown by scale (more 10 cm voxels, never finer ones)
    Q = np.stack([P[:, 0], -P[:, 2], P[:, 1]], 1) * scale
    H, W = alpha.shape
    pts, cols = [], []
    for t in I:
        a, b, c = Q[t[0]], Q[t[1]], Q[t[2]]
        ua, ub, uc = UV[t[0]], UV[t[1]], UV[t[2]]
        area = 0.5 * np.linalg.norm(np.cross(b - a, c - a))
        if area <= 0: continue
        n = max(1, int(np.ceil(np.sqrt(2.0 * area) / kStepM)))
        i, j = np.meshgrid(np.arange(n + 1), np.arange(n + 1), indexing='ij')
        m = (i + j) <= n
        s, r = (i[m] + 1.0 / 3.0) / (n + 1.0), (j[m] + 1.0 / 3.0) / (n + 1.0)   # (inside, off the edges)
        w0 = 1.0 - s - r
        uv = w0[:, None] * ua + s[:, None] * ub + r[:, None] * uc
        px = np.clip((uv[:, 0] % 1.0) * W, 0, W - 1).astype(int)
        py = np.clip((uv[:, 1] % 1.0) * H, 0, H - 1).astype(int)   # (glTF UV: v down the image)
        leaf = alpha[py, px] >= 128
        if not leaf.any(): continue
        xyz = w0[leaf, None] * a + s[leaf, None] * b + r[leaf, None] * c
        pts.append(np.concatenate([xyz, np.full((len(xyz), 1), area / len(s))], 1))
        cols.append(diff[py[leaf], px[leaf]].astype(np.float64))
    pts = np.concatenate(pts)
    cols = np.concatenate(cols)
    lo = pts[:, :3].min(0)
    cell = np.floor((pts[:, :3] - lo) / V).astype(int)
    S = cell.max(0) + 1
    key = cell[:, 0] + S[0] * (cell[:, 1] + S[1] * cell[:, 2])
    areaSum = np.bincount(key, pts[:, 3], minlength=S.prod())
    rgb = np.stack([np.bincount(key, pts[:, 3] * cols[:, k], minlength=S.prod()) for k in range(3)], 1)
    filled = areaSum >= cover * V * V
    rgb[filled] /= areaSum[filled, None]
    occ = filled.reshape(S[2], S[1], S[0])
    # (only the crown's piece -- 26-connected flood from its biggest component)
    lab = np.zeros(occ.shape, np.int32)
    sizes = []
    nl = 0
    for z0, y0, x0 in zip(*np.nonzero(occ)):
        if lab[z0, y0, x0]: continue
        nl += 1
        st = [(z0, y0, x0)]
        lab[z0, y0, x0] = nl
        cnt = 0
        while st:
            z, y, x = st.pop()
            cnt += 1
            for dz in (-1, 0, 1):
                for dy in (-1, 0, 1):
                    for dx in (-1, 0, 1):
                        zz, yy, xx = z + dz, y + dy, x + dx
                        if 0 <= zz < occ.shape[0] and 0 <= yy < occ.shape[1] and 0 <= xx < occ.shape[2] and occ[zz, yy, xx] and not lab[zz, yy, xx]:
                            lab[zz, yy, xx] = nl
                            st.append((zz, yy, xx))
        sizes.append(cnt)
    keep = lab == (1 + int(np.argmax(sizes)))
    dropped = int(occ.sum() - keep.sum())
    # (cropped to the kept voxels, the foot at z 0)
    zz, yy, xx = np.nonzero(keep)
    keep = keep[zz.min():zz.max() + 1, yy.min():yy.max() + 1, xx.min():xx.max() + 1]
    rgbG = rgb.reshape(S[2], S[1], S[0], 3)[zz.min():zz.max() + 1, yy.min():yy.max() + 1, xx.min():xx.max() + 1]
    vals = np.clip(rgbG[keep], 0, 255).astype(np.uint8)
    img = Image.fromarray(vals.reshape(1, -1, 3), 'RGB').quantize(colors=colours, method=Image.Quantize.MEDIANCUT)
    idx = np.asarray(img).reshape(-1).astype(np.uint8) + 1
    palRGB = np.array(img.getpalette()[:3 * colours], np.uint8).reshape(-1, 3)
    pal = np.concatenate([palRGB, np.full((len(palRGB), 1), 255, np.uint8)], 1)
    g = np.zeros(keep.shape, np.uint8)
    g[keep] = idx
    return g, pal, dropped


def sheet_img(models, path, px=14):
    """side (x-z) and top (x-y) views of each, nearest voxel's colour, side by side"""
    tiles = []
    for name, g, pal in models:
        sz, sy, sx = g.shape
        side = np.full((sz, sx, 3), 235, np.uint8)
        for x in range(sx):
            for z in range(sz):
                col = g[z, :, x]
                nz = np.nonzero(col)[0]
                if len(nz): side[sz - 1 - z, x] = pal[col[nz[0]] - 1][:3]
        top = np.full((sy, sx, 3), 235, np.uint8)
        for x in range(sx):
            for y in range(sy):
                col = g[:, y, x]
                nz = np.nonzero(col)[0]
                if len(nz): top[y, x] = pal[col[nz[-1]] - 1][:3]
        t = np.full((sz + sy + 3, sx + 2, 3), 255, np.uint8)
        t[1:1 + sz, 1:1 + sx] = side
        t[2 + sz:2 + sz + sy, 1:1 + sx] = top
        tiles.append(t)
    Hh = max(t.shape[0] for t in tiles)
    row = np.concatenate([np.pad(t, ((0, Hh - t.shape[0]), (0, 1), (0, 0)), constant_values=255) for t in tiles], 1)
    Image.fromarray(row).resize((row.shape[1] * px, row.shape[0] * px), Image.NEAREST).save(path)


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument('--cover', type=float, default=0.12)
    ap.add_argument('--colours', type=int, default=12)
    ap.add_argument('--scale', type=float, nargs='+', default=[1.0])
    ap.add_argument('--out', default=OUT)
    ap.add_argument('--sheet')
    ap.add_argument('--dry', action='store_true')
    a = ap.parse_args()
    diff = np.asarray(Image.open(SRC + '/textures/fern_02_diff_2k.jpg').convert('RGB'))
    alpha = np.asarray(Image.open(SRC + '/textures/fern_02_alpha_2k.png').convert('L'))
    models = []
    for sc in a.scale:
      for name, P, UV, I in sorted(load_gltf(SRC + '/fern_02_2k.gltf'), key=lambda f: f[0]):
        g, pal, dropped = voxelize(P, UV, I, diff, alpha, a.cover, a.colours, sc)
        sz, sy, sx = g.shape
        tag = name.split('_')[-1] + ('' if sc == 1.0 else '_x%g' % sc)
        wM = max(sx, sy) * V
        print('%s: %d x %d x %d voxels (%.1f x %.1f m, %.1f m tall), %d filled, %d loose dropped' %
              (name, sx, sy, sz, sx * V, sy * V, sz * V, int((g > 0).sum()), dropped))
        models.append((tag, g, pal))
        if not a.dry:
            os.makedirs(a.out, exist_ok=True)
            voxio.write('%s/fern_scan_%s_%.1fm.vox' % (a.out, tag, wM), g, pal)
    if a.sheet: sheet_img(models, a.sheet)


if __name__ == '__main__':
    main()
