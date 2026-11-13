"""USFS TreeMap 2023 -> a place's .vbtmap: the REAL tree list under every 30 m cell (user 2026-11-12: "implement the
starred ones" -- TreeMap first: "species and sizes per stand, not one guess per area").

    py -3 tools/treemap_species.py --place diablo [--km 60]

TreeMap (Houtman, Zimmer, Riley et al., USFS RMRS; RDS-2026-0038, public domain) imputes a Forest Inventory and
Analysis plot to every 30 m forest pixel of the lower 48 (TreeMap2023_CONUS.tif, the plot's TM_ID per pixel, in
Conus Albers), and ships every imputed plot's measured trees (TreeMap2023_CONUS_Tree_Table.csv: species SPCD, height,
trees per acre). So a lidar crown 31 m tall over a cell imputed to plot P is drawn as one of P's trees ABOUT 31 m tall,
weighted by how many of them the plot holds -- in place of LANDFIRE's one weight table per vegetation type.

The grid is landfire_evt.py's (one cell 30 m, --km a side, NW corner world (-W/2, -W/2), the place's UTM zone) so the
engine reads both the same way. Written as
    "VBTMAP1\\0", int32 w, h, float32 x0, z0, cell, int32 nplots, int32 ntrees,
    uint16 plot[w*h] (north first; 0 = no forest plot -- the engine falls back to LANDFIRE),
    uint32 first[nplots + 1] (plot k's trees are first[k-1] .. first[k]-1, plot 1 the first),
    { uint16 spcd, uint16 height_dm, float32 weight }[ntrees]
-> <dir>/bake/<prefix>.vbtmap (tahoe_finish.py copies it beside the map as <map>.vbtmap).
Live trees only (STATUSCD 1); weight = TPA_UNADJ (trees per acre the plot's tree stands for). The species -> model
mapping is the ENGINE's (treestream.cpp TreeStream::tmapSpecies), so the bake keeps the survey's own codes.
"""
import os, struct, sys, zipfile
import numpy as np

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from places import P, NAME

TM_DIR = 'C:/voxelbit/source/treemap'
TIF = TM_DIR + '/TreeMap2023_CONUS.tif'
CSV = TM_DIR + '/TreeMap2023_CONUS_Tree_Table.csv'
CELL = 30.0


def log(s):
    print(s, flush=True)


def unpack():
    """The two files out of the archive's Data folder (once)."""
    z = TM_DIR + '/TreeMap2023_CONUS.zip'
    for want in (TIF, CSV):
        if os.path.exists(want):
            continue
        with zipfile.ZipFile(z) as zf:
            name = next(n for n in zf.namelist() if n.replace('\\', '/').endswith('/' + os.path.basename(want)) or n == os.path.basename(want))
            log('unpacking %s' % name)
            with zf.open(name) as src, open(want + '.part', 'wb') as dst:
                while True:
                    b = src.read(1 << 24)
                    if not b:
                        break
                    dst.write(b)
            os.replace(want + '.part', want)


def plot_grid(km):
    """The TM_ID under every 30 m cell's middle of the place's grid (0 where none)."""
    import rasterio
    from pyproj import Transformer
    px = int(round(km * 1000.0 / CELL))
    x0 = -km * 500.0
    epsg = 26900 + P['zone']
    i = np.arange(px)
    e = P['ce'] + x0 + (i + 0.5) * CELL                    # UTM east of each column's middle
    n = P['cn'] - x0 - (i + 0.5) * CELL                    # UTM north of each row's middle (north first)
    E, N = np.meshgrid(e, n)
    with rasterio.open(TIF) as r:
        log('TreeMap raster: %dx%d, %s, nodata %s, dtype %s' % (r.width, r.height, r.crs, r.nodata, r.dtypes[0]))
        t = Transformer.from_crs('EPSG:%d' % epsg, r.crs, always_xy=True)
        X, Y = t.transform(E.ravel(), N.ravel())
        X, Y = np.asarray(X), np.asarray(Y)
        cols, rows = ~r.transform * (X, Y)
        cols, rows = np.floor(cols).astype(np.int64), np.floor(rows).astype(np.int64)
        c0, c1, r0, r1 = cols.min(), cols.max() + 1, rows.min(), rows.max() + 1
        win = rasterio.windows.Window(c0, r0, c1 - c0, r1 - r0)
        a = r.read(1, window=win)
        nod = r.nodata
    v = a[rows - r0, cols - c0].astype(np.int64)
    if nod is not None:
        v[v == nod] = 0
    v[v < 0] = 0
    return px, x0, v.reshape(px, px)


def main():
    km = int(sys.argv[sys.argv.index('--km') + 1]) if '--km' in sys.argv else 60
    unpack()
    px, x0, tm = plot_grid(km)
    ids = np.unique(tm[tm > 0])
    log('%s %d km: %d of %d cells forest, %d distinct plots' % (NAME, km, int((tm > 0).sum()), tm.size, len(ids)))
    if len(ids) >= 65535:
        sys.exit('more than 65534 plots in the grid -- the uint16 index is too small')
    import pandas as pd
    head = pd.read_csv(CSV, nrows=0).columns
    col = {c.upper(): c for c in head}
    need = ['TM_ID', 'SPCD', 'STATUSCD', 'TPA_UNADJ', 'HT']
    miss = [c for c in need if c not in col]
    if miss:
        sys.exit('tree table lacks %s (has %s)' % (miss, list(head)))
    use = [col[c] for c in need] + ([col['ACTUALHT']] if 'ACTUALHT' in col else [])
    keep = set(int(x) for x in ids)
    parts = []
    for ch in pd.read_csv(CSV, usecols=sorted(set(use)), chunksize=2_000_000):
        ch.columns = [c.upper() for c in ch.columns]
        ch = ch[ch['TM_ID'].isin(keep) & (ch['STATUSCD'] == 1)]
        if len(ch):
            parts.append(ch)
    t = pd.concat(parts) if parts else pd.DataFrame(columns=[c.upper() for c in use])
    ht = t['HT'].astype(float)
    if 'ACTUALHT' in t.columns:   # (a broken top: the live crown's real height is what the lidar sees)
        ht = t['ACTUALHT'].where(t['ACTUALHT'] > 0, t['HT']).astype(float)
    t = t.assign(hm=ht * 0.3048, w=t['TPA_UNADJ'].astype(float))
    t = t[(t['hm'] > 0) & (t['w'] > 0) & t['SPCD'].notna()]
    log('%d live trees in those plots, %d species' % (len(t), t['SPCD'].nunique()))
    top = t.groupby('SPCD')['w'].sum().sort_values(ascending=False)
    log('commonest (trees per acre summed over plots): ' + ', '.join('%d:%.0f' % (int(k), v) for k, v in top.head(12).items()))
    # local plot numbers 1..n, in TM_ID order; the cells' grid in those
    order = {int(p): k + 1 for k, p in enumerate(ids)}
    lut = np.zeros(int(ids.max()) + 1 if len(ids) else 1, np.uint16)
    for p, k in order.items():
        lut[p] = k
    grid = lut[tm].astype(np.uint16)
    t = t.sort_values(['TM_ID', 'hm'])
    first = [0]
    recs = []
    by = dict(tuple(t.groupby('TM_ID')))
    for p in ids:
        g = by.get(int(p))
        if g is not None:
            for s, h, w in zip(g['SPCD'].astype(int), g['hm'], g['w']):
                recs.append((s, int(min(65535, round(h * 10))), float(w)))
        first.append(len(recs))
    out = os.path.join(P['dir'], 'bake', P['prefix'] + '.vbtmap')
    with open(out + '.part', 'wb') as f:
        f.write(b'VBTMAP1\0')
        f.write(struct.pack('<ii3fii', px, px, x0, x0, CELL, len(ids), len(recs)))
        f.write(grid.astype('<u2').tobytes())
        f.write(np.asarray(first, '<u4').tobytes())
        f.write(np.asarray(recs, dtype=[('s', '<u2'), ('h', '<u2'), ('w', '<f4')]).tobytes())
    os.replace(out + '.part', out)
    log('wrote %s (%.1f MB)' % (out, os.path.getsize(out) / 1e6))


if __name__ == '__main__':
    main()
