"""
fortrees.py -- GROUND-SCANNED TREES FROM FOR-species20K, AT 1 CM (user 2026-11-03: "what are all the tree types we can
get from ground based laser scans. we want a classic pine tree" -> "Christmas-tree shape (spruce or fir)" -> "give me a
handful on the asset editor inside the 1cm.bat").

THE DATA: Puliti et al. (2025), FOR-species20K, Zenodo 10.5281/zenodo.13255198 (GPL-3.0-or-later / AGPL-3.0-or-later --
check before anything from it ships). ~17,700 single-tree point clouds, 33 species; the conifers with the "Christmas
tree" shape scanned from the ground (TLS): Norway spruce (Picea abies), Douglas fir (Pseudotsuga menziesii), silver fir
(Abies alba). dev.zip is 25 GB: this reads its index over HTTP range requests and takes out only the trees asked for.

  py -I fortrees.py list [--species Picea_abies ...]   -- the candidates: TLS, tallest first, with point counts
  py -I fortrees.py get 00123 ...                      -- those trees' .las into C:/voxelbit/source/fortrees
  py -I fortrees.py build 00123 ... [--preview D]      -- each at 1 cm into C:/voxelbit/library/trees1cm/<NAME>
"""
import argparse
import math
import csv
import io
import os
import struct
import sys
import urllib.request
import zipfile

import numpy as np

REC = 'https://zenodo.org/records/13255198/files/'
SRC = 'C:/voxelbit/source/fortrees'
OUT = 'C:/voxelbit/library/trees1cm'
META = os.path.join(SRC, 'tree_metadata_dev.csv')


class HttpFile(io.RawIOBase):
    """a seekable read-only file over HTTP range requests (zipfile reads only the index and the members it is asked for)"""

    def __init__(self, url):
        self.url, self.pos = url, 0
        r = urllib.request.urlopen(urllib.request.Request(url, method='HEAD'), timeout=60)
        self.size = int(r.headers['Content-Length'])
        self.url = r.geturl()

    def seekable(self):
        return True

    def readable(self):
        return True

    def tell(self):
        return self.pos

    def seek(self, off, whence=0):
        self.pos = off if whence == 0 else self.pos + off if whence == 1 else self.size + off
        return self.pos

    def readinto(self, b):
        n = min(len(b), self.size - self.pos)
        if n <= 0:
            return 0
        for at in range(6):
            try:
                rq = urllib.request.Request(self.url, headers={'Range': 'bytes=%d-%d' % (self.pos, self.pos + n - 1)})
                data = urllib.request.urlopen(rq, timeout=120).read()
                break
            except Exception:
                if at == 5:
                    raise
        b[:len(data)] = data
        self.pos += len(data)
        return len(data)


def meta():
    if not os.path.exists(META):
        os.makedirs(SRC, exist_ok=True)
        urllib.request.urlretrieve(REC + 'tree_metadata_dev.csv?download=1', META)
    return list(csv.DictReader(open(META, encoding='utf-8')))


def open_zip():
    f = io.BufferedReader(HttpFile(REC + 'dev.zip?download=1'), buffer_size=1 << 20)
    return zipfile.ZipFile(f)


def cmd_list(a):
    rows = [r for r in meta() if r['data_type'] == 'TLS' and r['species'] in a.species]
    z = open_zip()
    info = {os.path.splitext(i.filename.split('/')[-1])[0]: i for i in z.infolist()}
    rows.sort(key=lambda r: -float(r['tree_H']))
    for r in rows[:a.top]:
        fn = os.path.splitext(r['filename'].split('/')[-1])[0]
        zi = info.get(fn)
        print('%s %-22s %-14s H %5.1f m  %s' % (fn, r['species'], r['dataset'], float(r['tree_H']),
                                               '%.1f MB' % (zi.file_size / 1e6) if zi else 'not in dev.zip'))


def cmd_get(a):
    z = open_zip()
    info = {os.path.splitext(i.filename.split('/')[-1])[0]: i for i in z.infolist()}
    os.makedirs(SRC, exist_ok=True)
    for t in a.ids:
        fn = '%s.laz' % t
        dst = os.path.join(SRC, fn)
        if os.path.exists(dst):
            continue
        with z.open(info[t]) as s, open(dst + '.part', 'wb') as d:
            d.write(s.read())
        os.replace(dst + '.part', dst)
        print('got', fn, os.path.getsize(dst))


# ---------------------------------------------------------------------------------------------------------------------
# BUILD: the scan at 1 cm -- every 1 cm cell a point falls in is a voxel, nothing grown or added. The only judgement is
# the colour: the bole (cells within its own measured radius of the stem's line) bark-brown, the rest needle-green,
# shaded by height (lighter toward the sunlit top) and the return's intensity.
# ---------------------------------------------------------------------------------------------------------------------
VOX = 0.01
SPECIES = {'Picea_abies': ('SPRUCE', 'Norway spruce'), 'Pseudotsuga_menziesii': ('DOUGFIR', 'Douglas fir'),
           'Abies_alba': ('SILVERFIR', 'silver fir')}
PAL = [
    (98, 70, 52), (84, 60, 46), (112, 82, 60), (70, 52, 42),          # 1-4  bark: red-brown spruce plates, dark cracks
    (30, 54, 34), (36, 62, 38), (42, 70, 42), (48, 78, 46),          # 5-8  needles: deep to mid green (shade)
    (56, 88, 50), (66, 98, 56), (78, 108, 60), (92, 120, 66),        # 9-12 needles toward the light
]


OFF26 = [(a, b, c) for a in (-1, 0, 1) for b in (-1, 0, 1) for c in (-1, 0, 1) if (a, b, c) != (0, 0, 0)]
FACE6 = ((1, 0, 0), (-1, 0, 0), (0, 1, 0), (0, -1, 0), (0, 0, 1), (0, 0, -1))


def has(sorted_keys, q):
    """q's keys that are in sorted_keys (a sorted unique int64 array) -- searchsorted, not np.isin's sort a call"""
    i = np.searchsorted(sorted_keys, q)
    i = np.minimum(i, len(sorted_keys) - 1)
    return sorted_keys[i] == q


def faces_of(T, kk):
    I, J, K = T.unkey(kk)
    return sum(int((~has(kk, T.key(I + a, J + b, K + c))).sum()) for a, b, c in FACE6)


def neighbours(T, kk):
    I, J, K = T.unkey(kk)
    n = np.zeros(len(kk), np.int16)
    for a, b, c in OFF26:
        n += has(kk, T.key(I + a, J + b, K + c))
    return n


def close_gaps(T, kk, ch=200):
    """a 1-cell closing (grow by one cell, shrink by one): a 1 cm gap inside a needle mass fills; no point moves and
    nothing is added past the scan's own edge"""
    I, J, K = T.unkey(kk)
    out = [kk]
    for zs in range(int(K.min()), int(K.max()) + 1, ch):
        m = (K >= zs - 2) & (K < zs + ch + 2)
        i, j, k = I[m], J[m], K[m]
        dil = np.unique(np.concatenate([T.key(i + a, j + b, k + c) for a, b, c in OFF26 + [(0, 0, 0)]]))
        di, dj, dk = T.unkey(dil)
        s = (dk >= zs) & (dk < zs + ch)
        di, dj, dk = di[s], dj[s], dk[s]
        full = np.ones(len(di), bool)
        for a, b, c in OFF26:
            full &= has(dil, T.key(di + a, dj + b, dk + c))
        out.append(T.key(di[full], dj[full], dk[full]))
    return np.unique(np.concatenate(out))


def circle_fit(x, y, m, cx, cy):
    """the bole's middle and radius from its bark points near (cx, cy) in the band m"""
    sel = m & (np.hypot(x - cx, y - cy) < 0.45)
    px, py = x[sel], y[sel]
    r = 0.1
    for _ in range(6):
        if len(px) < 30:
            break
        A = np.stack([px, py, np.ones(len(px))], 1)
        b = px * px + py * py
        sol, *_ = np.linalg.lstsq(A, b, rcond=None)
        cx, cy = sol[0] / 2, sol[1] / 2
        r = math.sqrt(max(sol[2] + cx * cx + cy * cy, 1e-6))
        d = np.hypot(x[sel] - cx, y[sel] - cy)
        k = np.abs(d - r) < 0.03
        px, py = x[sel][k], y[sel][k]
    return float(cx), float(cy), float(r)


def ndimage_box(a, n=3):
    from scipy import ndimage
    return ndimage.uniform_filter(a, n)


def cmd_build(a):
    import laspy
    sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
    import tahoe1cm as T   # (its cell keys, block writer and preview)
    T.PAL = PAL
    rows = {os.path.splitext(r['filename'].split('/')[-1])[0]: r for r in meta()}
    names_used = {}
    for t in a.ids:
        r = rows[t]
        sp = r['species']
        short, label = SPECIES.get(sp, (sp.split('_')[0].upper(), sp.replace('_', ' ')))
        p = laspy.read(os.path.join(SRC, '%s.laz' % t))
        x, y, z = np.asarray(p.x, np.float64), np.asarray(p.y, np.float64), np.asarray(p.z, np.float64)
        it = np.asarray(p.intensity, np.float64)
        z0 = float(np.percentile(z, 0.05))
        h = z - z0
        H = float(np.percentile(h, 99.995))
        keep = (h >= -0.05) & (h <= H + 0.2)
        x, y, h, it = x[keep], y[keep], h[keep], it[keep]
        # the stem's line: the middle of the bole's points at the foot (0.3-1.3 m) to the top's
        # (not the low points' median: a young tree's branches sweep the ground on one side and pull it off the bole.
        #  The bole is where a ground scan's points are thickest -- the 2 cm column holding the most at 0.1-1.3 m --
        #  then the median of what is within 25 cm of it)
        lo = (h > 0.1) & (h < 1.3)
        mx, my = np.median(x[lo]), np.median(y[lo])
        Hd, xe, ye = np.histogram2d(x[lo], y[lo], bins=200, range=[[mx - 2, mx + 2], [my - 2, my + 2]])
        Hd = ndimage_box(Hd)
        bi, bj = np.unravel_index(int(Hd.argmax()), Hd.shape)
        px_, py_ = xe[bi] + 0.01, ye[bj] + 0.01
        # ...which is the bark FACING THE SCANNER, not the bole's middle: a circle fitted to the points round it (least
        # squares, refitted to those within 3 cm of the circle) gives the middle and the bole's own radius
        fx, fy, rfit = circle_fit(x, y, (h > 0.6) & (h < 1.6), px_, py_)
        hi = h > H - 0.4
        tx, ty = np.median(x[hi]), np.median(y[hi])
        ax = fx + (tx - fx) * h / H
        ay = fy + (ty - fy) * h / H
        d = np.hypot(x - ax, y - ay)
        # the bole's radius at the foot: where the points at 1.0-1.3 m (under the crown) thin out
        # (a young fir's branches sweep the ground, so the ring is mostly needles: the nearest points to the line, and
        #  never wider than a tree of this height's bole -- ~1 cm of radius a metre)
        rb = min(max(rfit, 0.03), 0.02 * H + 0.05)
        # cells (the trunk's foot at the origin), each with its points' mean intensity rank
        ci = np.floor((x - fx) / VOX).astype(np.int64)
        cj = np.floor((y - fy) / VOX).astype(np.int64)
        ck = np.floor(np.maximum(h, 0) / VOX).astype(np.int64)
        pk = T.key(ci, cj, ck)
        q = np.argsort(np.argsort(it)) / max(len(it) - 1, 1)
        kk, inv = np.unique(pk, return_inverse=True)
        qc = np.bincount(inv, q) / np.bincount(inv)
        raw_cells = len(kk)
        raw_faces = faces_of(T, kk)
        if a.close:
            kk2 = close_gaps(T, kk)
            qn = np.full(len(kk2), 0.5)
            qn[np.searchsorted(kk2, kk)] = qc
            kk, qc = kk2, qn
        # the specks: a cell with no neighbour is under a pixel past a few metres and the denoiser wipes it -- drop
        # those (then the ones with one, two...) only while the tree is over the face budget
        dropped = 0
        for lone in range(0, 4):
            fc = faces_of(T, kk)
            if fc <= a.faces:
                break
            nb = neighbours(T, kk)
            k_ = nb > lone
            dropped += int((~k_).sum())
            kk, qc = kk[k_], qc[k_]
        # the colour, a cell's: the bole's bark where the stem's line and radius put it, else needles
        I_, J_, K_ = T.unkey(kk)
        hc = (K_ + 0.5) * VOX
        dc = np.hypot((I_ + 0.5) * VOX - (tx - fx) * hc / H, (J_ + 0.5) * VOX - (ty - fy) * hc / H)
        rh = rb * np.clip(1 - hc / H, 0, 1) ** 0.9 + 0.015
        bole = dc < rh * 1.15 + 0.01
        jit = T.hash01(kk, 9)
        hz = np.clip(hc / H, 0, 1)
        g = np.clip(hz * 0.55 + qc * 0.3 + jit * 0.3, 0, 0.999)
        col = np.where(bole, 1 + np.minimum((jit * 3).astype(int), 2) + 2 * (qc < 0.15), 5 + (g * 8).astype(int))
        col = np.minimum(col, 12).astype(np.uint8)
        print('  %s: %d points -> %d cells, %d faces raw%s; %d specks dropped' % (
            t, len(x), raw_cells, raw_faces, ' -> %d cells closed' % len(kk) if a.close else '', dropped))
        n = names_used.get(short, 0) + 1
        names_used[short] = n
        name = '%s%d' % (short, n)
        d_ = os.path.join(a.out, name)
        lines, I, J, K = T.write_blocks(d_, kk, col)
        of = T.open_faces(kk, I, J, K)
        with open(os.path.join(d_, 'tree.txt'), 'w') as fh:
            fh.write('# %s -- FOR-species20K tree %s (%s, %s, ground laser scan), every 1 cm cell its points fall in; '
                     'Puliti et al. 2025, Zenodo 10.5281/zenodo.13255198, GPL-3.0+/AGPL-3.0+ (tools/fortrees.py)\n'
                     % (name, t, sp, r['dataset']))
            fh.write('name %s %s\n' % (name, label))
            fh.write('height %.2f\n' % H)
            fh.write('voxel %.3f\n' % VOX)
            fh.write('cells %d wood %d crown %d faces %d\n' % (len(kk), int((col < 5).sum()), int((col >= 5).sum()), of))
            fh.write('\n'.join(lines) + '\n')
        print('%-10s %-14s %s %5.1f m, dbh %.2f m: %d points -> %d cells (%d bole), %d faces (~%.1f M tri), %d blocks' % (
            name, label, t, H, 2 * rb, len(x), len(kk), int((col < 5).sum()), of, 2e-6 * of, len(lines)))
        sys.stdout.flush()
        if a.preview:
            T.preview(kk, col, os.path.join(a.preview, name + '.png'))


def main():
    ap = argparse.ArgumentParser()
    sub = ap.add_subparsers(dest='cmd')
    l_ = sub.add_parser('list')
    l_.add_argument('--species', nargs='+', default=['Picea_abies', 'Pseudotsuga_menziesii', 'Abies_alba'])
    l_.add_argument('--top', type=int, default=60)
    g = sub.add_parser('get')
    g.add_argument('ids', nargs='+')
    b = sub.add_parser('build')
    b.add_argument('ids', nargs='+')
    b.add_argument('--out', default=OUT)
    b.add_argument('--preview')
    b.add_argument('--close', action='store_true', help='fill 1 cm gaps inside needle masses (fewer faces)')
    b.add_argument('--faces', type=float, default=10e6, help='open-face budget a tree (2 triangles each)')
    a = ap.parse_args()
    {'list': cmd_list, 'get': cmd_get, 'build': lambda a: cmd_build(a)}[a.cmd](a)


if __name__ == '__main__':
    main()
