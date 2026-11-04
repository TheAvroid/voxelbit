"""
tree1cm.py -- REAL TREES AT 1 CM, FROM PUBLIC SCANS (user 2026-11-03: "create me a new .bat file. call it 1cm.bat. the
voxels in this program are 1cm, not 10cm. I want you to revoxelize one of the pine trees at the 1cm voxel resolution.
dont revoxelize from the game, get the public data and revoxelize it from there" -> "get me a handful of different
trees. I'm most interested in the pine trees").

THE DATA: Demol, Gielen & Verbeeck (2021), "QSMs, point cloud and harvest data from a destructive forest biomass
experiment in Belgium using terrestrial laser scanning", Zenodo 10.5281/zenodo.4557401, CC BY 4.0 -- 65 trees scanned
with RIEGL VZ-400/VZ-1000 lasers and cut out of the forest scene one by one (pointclouds_clean.7z: x y z per line,
metres, z up), and each tree's TreeQSM cylinder model fitted to its own points (optimal_QSMs.zip: qsm.cylinder radius /
length / start / axis / BranchOrder). Downloaded into C:/voxelbit/source/pine-tls (download/, clouds/, qsm/).

HOW A TREE IS MADE, at VOX = 1 cm:
  * THE WOOD from the cylinders -- every cell whose centre lies within a cylinder's radius of its axis segment, solid
    (a twig thinner than a cell still gets its one-cell line). Coloured by kind and height: a Scots pine's grey-brown
    plated foot and its orange upper trunk and limbs, beech's smooth grey, ash's ridged grey, larch's red-brown.
  * THE CROWN from the scan -- each point that is not on the wood (more than 3 cm off every cylinder): a pine's a tuft
    of needles (the point and a few cells round it, some drawn out into a short needle), greens shaded by height; a
    leafless tree's (the broadleaves and the larch were scanned bare) one twig cell in its bark colour.
  * CUT INTO BLOCKS of at most 256 cells a side (a .vox model's limit), each trimmed to what it holds: <out>/<NAME>/
    bNNN.vox + tree.txt ("block bNNN.vox ox oy oz" offsets in cells from the trunk's foot, z up).

  py -I C:/voxelbit/engine/tools/tree1cm.py PSYLA1 PSYLB3 ... [--src C:/voxelbit/source/pine-tls]
                                                            [--out C:/voxelbit/game/assets/trees1cm]
"""
import argparse
import os
import struct
import sys

import numpy as np
import scipy.io as sio

VOX = 0.01        # metres a cell
BLOCK = 256       # cells a block side (.vox)
WOOD_NEAR = 0.03  # a scan point this close to a cylinder is the wood's, not the crown's

# kind of each dataset prefix
KINDS = {'PSYL': 'pine', 'FSYL': 'beech', 'FEXC': 'ash', 'LXDC': 'larch'}
NAMES = {'pine': 'Scots pine', 'beech': 'European beech', 'ash': 'European ash', 'larch': 'European larch'}

# THE PALETTE (1-based .vox entries): r, g, b
PAL = [
    (88, 72, 58), (101, 82, 64), (76, 62, 51),        # 1-3   a pine's foot: grey-brown plates
    (186, 104, 52), (201, 124, 64), (166, 90, 46),    # 4-6   its upper trunk and limbs: orange
    (112, 86, 66), (128, 100, 76),                    # 7-8   its fine branches: brown
    (38, 66, 34), (46, 80, 38), (56, 94, 44),         # 9-11  needles: dark to mid green
    (72, 112, 52), (88, 126, 60),                     # 12-13 needles in the light: yellow-green
    (142, 138, 128), (156, 150, 140), (126, 122, 114),  # 14-16 beech: smooth grey
    (118, 112, 100), (100, 95, 86), (134, 127, 114),  # 17-19 ash: ridged grey
    (110, 74, 54), (124, 86, 62), (94, 64, 48),       # 20-22 larch: red-brown
]


def hash01(k, salt):
    """a repeatable 0..1 per cell key (int64 array)"""
    with np.errstate(over='ignore'):   # (uint64 wraps: that is the hash)
        x = k.astype(np.uint64) * np.uint64(0x9E3779B97F4A7C15) + np.uint64((salt * 0x632BE59BD9B4E019) & 0xFFFFFFFFFFFFFFFF)
        x ^= x >> np.uint64(31)
        x = x * np.uint64(0xBF58476D1CE4E5B9)
    x ^= x >> np.uint64(29)
    return (x & np.uint64(0xFFFFFF)).astype(np.float64) / float(0x1000000)


# cells as one int64 key: 21 bits an axis, offset so negatives fit
OFF = 1 << 20


def key(i, j, k):
    return ((i.astype(np.int64) + OFF) << 42) | ((j.astype(np.int64) + OFF) << 21) | (k.astype(np.int64) + OFF)


def unkey(kk):
    return ((kk >> 42) & 0x1FFFFF) - OFF, ((kk >> 21) & 0x1FFFFF) - OFF, (kk & 0x1FFFFF) - OFF


def cylinder_cells(s, a, L, r, extra=0.0):
    """the cells whose centres are within r + extra of the segment s..s+a*L (local metres) -- int arrays i, j, k"""
    rr = max(r + extra, 0.71 * VOX)   # (a twig thinner than a cell: still its one-cell line)
    e = s + a * L
    lo = np.floor((np.minimum(s, e) - rr) / VOX).astype(int)
    hi = np.floor((np.maximum(s, e) + rr) / VOX).astype(int)
    ii, jj, kk = np.meshgrid(np.arange(lo[0], hi[0] + 1), np.arange(lo[1], hi[1] + 1), np.arange(lo[2], hi[2] + 1),
                             indexing='ij')
    p = np.stack([ii.ravel(), jj.ravel(), kk.ravel()], 1).astype(np.float64)
    c = (p + 0.5) * VOX - s
    t = np.clip(c @ a, 0.0, L)
    d = c - np.outer(t, a)
    m = np.einsum('ij,ij->i', d, d) <= rr * rr
    return p[m, 0].astype(np.int64), p[m, 1].astype(np.int64), p[m, 2].astype(np.int64)


def wood_colour(kind, kk, order, hz, height):
    """palette entry per wood cell: kind, branch order, height over the foot (m), the tree's height"""
    n = len(kk)
    h = hash01(kk, 1)
    pick3 = np.minimum((h * 3).astype(int), 2)
    if kind == 'pine':
        foot = (order == 0) & (hz < 0.42 * height + 0.6 * (hash01(kk >> 9, 2) - 0.5))   # (the plates give way up the bole)
        fine = order >= 3
        col = np.where(foot, 1 + pick3, np.where(fine, 7 + np.minimum((h * 2).astype(int), 1), 4 + pick3))
    elif kind == 'beech':
        col = 14 + pick3
    elif kind == 'ash':
        col = 17 + pick3
    else:
        col = 20 + pick3
    return col.astype(np.uint8)


def write_vox(path, sx, sy, sz, x, y, z, c):
    """one MagicaVoxel model (z up): SIZE, XYZI, RGBA"""
    size = struct.pack('<4sii3i', b'SIZE', 12, 0, sx, sy, sz)
    xyzi = np.stack([x, y, z, c], 1).astype(np.uint8).tobytes()
    xyzi_chunk = struct.pack('<4siii', b'XYZI', 4 + len(xyzi), 0, len(x)) + xyzi
    rgba = bytearray()
    for i in range(256):
        if i < len(PAL):
            rgba += bytes((*PAL[i], 255))
        else:
            rgba += bytes((0, 0, 0, 255))
    rgba_chunk = struct.pack('<4sii', b'RGBA', 1024, 0) + bytes(rgba)
    body = size + xyzi_chunk + rgba_chunk
    with open(path, 'wb') as f:
        f.write(b'VOX ' + struct.pack('<i', 150) + struct.pack('<4sii', b'MAIN', 0, len(body)) + body)


def make_tree(name, src, out):
    kind = next(v for k, v in KINDS.items() if name.startswith(k))
    pts = np.loadtxt(os.path.join(src, 'clouds', 'pointclouds_clean', name + '.txt'))
    q = sio.loadmat(os.path.join(src, 'qsm', name + '.mat'), squeeze_me=True, struct_as_record=False)['qsm']
    cyl = q.cylinder
    S = np.atleast_2d(cyl.start).astype(np.float64)
    A = np.atleast_2d(cyl.axis).astype(np.float64)
    L = np.atleast_1d(cyl.length).astype(np.float64)
    R = np.atleast_1d(cyl.radius).astype(np.float64)
    O = np.atleast_1d(cyl.BranchOrder).astype(int)
    foot = S[0].copy()            # the trunk's first cylinder: the tree's foot, the origin
    height = float(q.treedata.TreeHeight)
    S -= foot
    P = pts - foot

    # -- THE WOOD --
    wk, wo, near = [], [], []
    for s, a, l, r, o in zip(S, A, L, R, O):
        an = np.linalg.norm(a)
        if not np.isfinite(an) or an < 1e-6 or l <= 0:
            continue
        a = a / an
        i, j, k = cylinder_cells(s, a, l, r)
        kk = key(i, j, k)
        wk.append(kk), wo.append(np.full(len(kk), o, np.int16))
        i2, j2, k2 = cylinder_cells(s, a, l, r, WOOD_NEAR)
        near.append(key(i2, j2, k2))
    wk = np.concatenate(wk)
    wo = np.concatenate(wo)
    order_ix = np.argsort(wk, kind='stable')
    wk, wo = wk[order_ix], wo[order_ix]
    first = np.ones(len(wk), bool)
    first[1:] = wk[1:] != wk[:-1]
    # (a cell two cylinders share takes the lower order: the trunk's colour where a limb meets it)
    wo = np.minimum.reduceat(wo, np.flatnonzero(first))
    wk = wk[first]
    near = np.unique(np.concatenate(near))
    _, _, wz = unkey(wk)
    wc = wood_colour(kind, wk, wo, (wz + 0.5) * VOX, height)

    # -- THE CROWN: the scan's points off the wood --
    pi = np.floor(P / VOX).astype(np.int64)
    pk = key(pi[:, 0], pi[:, 1], pi[:, 2])
    pk = np.unique(pk)
    crown = pk[~np.isin(pk, near, assume_unique=True)]
    ci, cj, ck = unkey(crown)
    if kind == 'pine':
        # a tuft round each point: the cell, then 3 more within 1-2 cells, and on a third of them a needle -- 3 cells
        # straight out along one of the 26 ways
        cells = [(ci, cj, ck)]
        for n in range(3):
            h = hash01(crown, 10 + n)
            d = (np.floor(hash01(crown, 20 + n) * 5) - 2).astype(np.int64), (np.floor(hash01(crown, 30 + n) * 5) - 2).astype(np.int64), \
                (np.floor(h * 5) - 2).astype(np.int64)
            cells.append((ci + d[0], cj + d[1], ck + d[2]))
        nd = hash01(crown, 40) < 0.33
        dirs = np.array([(x, y, z) for x in (-1, 0, 1) for y in (-1, 0, 1) for z in (-1, 0, 1) if (x, y, z) != (0, 0, 0)])
        w = dirs[np.minimum((hash01(crown, 41) * 26).astype(int), 25)]
        for s in (1, 2, 3):
            cells.append((ci[nd] + s * w[nd, 0], cj[nd] + s * w[nd, 1], ck[nd] + s * w[nd, 2]))
        fk = np.unique(np.concatenate([key(*c) for c in cells]))
        fk = fk[~np.isin(fk, wk, assume_unique=True)]   # (the wood keeps its own cells)
        _, _, fz = unkey(fk)
        hz = (fz + 0.5) * VOX / max(height, 1.0)          # 0 at the foot .. 1 at the top
        hh = hash01(fk, 50)
        light = hh < (0.15 + 0.45 * np.clip(hz - 0.5, 0, 1))   # (more of the yellow-green toward the sunlit top)
        fc = np.where(light, 12 + (hash01(fk, 51) < 0.5), 9 + np.minimum((hash01(fk, 52) * 3).astype(int), 2)).astype(np.uint8)
    else:
        # bare: each point one twig cell, the bark's colour
        fk = crown[~np.isin(crown, wk, assume_unique=True)]
        _, _, fz = unkey(fk)
        fc = wood_colour(kind, fk, np.full(len(fk), 4), (fz + 0.5) * VOX, height)

    allk = np.concatenate([wk, fk])
    allc = np.concatenate([wc, fc])
    oi = np.argsort(allk)
    allk, allc = allk[oi], allc[oi]

    # -- ITS SURFACE: cells with an open face (what the game would mesh) --
    I, J, K = unkey(allk)
    open_faces = 0
    for di, dj, dk in ((1, 0, 0), (-1, 0, 0), (0, 1, 0), (0, -1, 0), (0, 0, 1), (0, 0, -1)):
        nb = key(I + di, J + dj, K + dk)
        open_faces += int((~np.isin(nb, allk, assume_unique=False)).sum())

    # -- THE BLOCKS --
    d = os.path.join(out, name)
    os.makedirs(d, exist_ok=True)
    for f in os.listdir(d):
        if f.startswith('b') and f.endswith('.vox'):
            os.remove(os.path.join(d, f))
    bi, bj, bk = I // BLOCK, J // BLOCK, K // BLOCK
    bkey = key(bi, bj, bk)
    order_b = np.argsort(bkey, kind='stable')
    bkey_s = bkey[order_b]
    starts = np.flatnonzero(np.r_[True, bkey_s[1:] != bkey_s[:-1]])
    ends = np.r_[starts[1:], len(bkey_s)]
    lines = []
    for n, (a0, a1) in enumerate(zip(starts, ends)):
        sel = order_b[a0:a1]
        x, y, z = I[sel], J[sel], K[sel]
        x0, y0, z0 = x.min(), y.min(), z.min()
        sx, sy, sz = x.max() - x0 + 1, y.max() - y0 + 1, z.max() - z0 + 1
        fn = 'b%03d.vox' % n
        write_vox(os.path.join(d, fn), int(sx), int(sy), int(sz), x - x0, y - y0, z - z0, allc[sel])
        lines.append('block %s %d %d %d' % (fn, x0, y0, z0))
    with open(os.path.join(d, 'tree.txt'), 'w') as f:
        f.write('# %s -- a real tree at 1 cm, from Demol, Gielen & Verbeeck (2021), Zenodo 10.5281/zenodo.4557401, '
                'CC BY 4.0 (tools/tree1cm.py)\n' % name)
        f.write('name %s %s\n' % (name, NAMES[kind]))
        f.write('height %.2f\n' % height)
        f.write('voxel %.3f\n' % VOX)
        f.write('cells %d wood %d crown %d faces %d\n' % (len(allk), len(wk), len(fk), open_faces))
        f.write('\n'.join(lines) + '\n')
    print('%-7s %-15s %5.1f m: %8d cells (%7d wood, %7d crown), %8d open faces (~%5.1f M triangles), %3d blocks' %
          (name, NAMES[kind], height, len(allk), len(wk), len(fk), open_faces, 2e-6 * open_faces, len(lines)))
    sys.stdout.flush()


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument('names', nargs='+')
    ap.add_argument('--src', default='C:/voxelbit/source/pine-tls')
    ap.add_argument('--out', default='C:/voxelbit/game/assets/trees1cm')
    a = ap.parse_args()
    for n in a.names:
        make_tree(n, a.src, a.out)


if __name__ == '__main__':
    main()
