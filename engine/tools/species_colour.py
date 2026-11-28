"""WHAT COLOUR EACH SPECIES' CROWN IS, FROM THE AIR (user 2026-11-27 night: "is there anything else we can do to refine how
the trees look?" -> "do all 5", #4: needle colour per species from the 2023 aerial photos).

    py -3 tools/species_colour.py [--place diablo] [--km 100] [--tiles 40] [--per-tile 6000] [--share 0.75]

NAIP 2023 (USDA, public domain; source/places/<place>/naip, 60 cm, R G B NIR, flown 9-10 Sep 2023 here) read at the lidar's
crown tops (bake/<prefix><km>.vbtrees) in the 30 m cells whose TreeMap 2023 plot is one species' stand (>= --share of its
live basal area -- treemap_species' plot grid and tree table). At each top the brighter half of the 5 x 5 pixels (3 m: the
sunlit side of the crown; the shaded side is the shadow's colour, not the needles'). Each tile's own conifer mean divides
it out (a tile is one flight line: sun, haze and the camera's gain cancel), so a species' colour is a RATIO to the
forest's average -- what the models' palettes are set against. Prints per species: crowns, the ratio R G B and NIR, and
the absolute median for reference.
"""
import glob, os, struct, sys
import numpy as np

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from places import P, NAME
import treemap_species as tms

SPECIES = {202: 'Douglas-fir', 263: 'western hemlock', 242: 'western redcedar', 11: 'Pacific silver fir',
           264: 'mountain hemlock', 19: 'subalpine fir', 93: 'Engelmann spruce', 108: 'lodgepole pine',
           119: 'western white pine', 122: 'ponderosa pine', 101: 'whitebark pine', 351: 'red alder', 312: 'bigleaf maple',
           73: 'western larch', 72: 'subalpine larch', 747: 'black cottonwood'}


def arg(name, default=None):
    return sys.argv[sys.argv.index(name) + 1] if name in sys.argv else default


def main():
    km = int(arg('--km', 100))
    ntiles = int(arg('--tiles', 40))
    per = int(arg('--per-tile', 6000))
    share = float(arg('--share', 0.75))
    W = km * 1000
    E0, N1 = float(P['ce']) - W / 2, float(P['cn']) + W / 2
    tms.unpack()
    px, x0, tm = tms.plot_grid(km)
    ids = np.unique(tm[tm > 0])
    import pandas as pd
    keep = set(int(x) for x in ids)
    parts = []
    for ch in pd.read_csv(tms.CSV, usecols=['TM_ID', 'STATUSCD', 'SPCD', 'DIA', 'TPA_UNADJ'], chunksize=2_000_000):
        ch = ch[ch['TM_ID'].isin(keep) & (ch['STATUSCD'] == 1) & (ch['TPA_UNADJ'] > 0)]
        if len(ch):
            parts.append(ch)
    t = pd.concat(parts)
    t = t.assign(ba=0.005454 * t['DIA'] ** 2 * t['TPA_UNADJ'])
    g = t.groupby(['TM_ID', 'SPCD'])['ba'].sum().reset_index()
    tot = g.groupby('TM_ID')['ba'].sum()
    g['share'] = g['ba'] / g['TM_ID'].map(tot)
    dom = g[g['share'] >= share]
    lut = np.zeros(int(ids.max()) + 1, np.int32)
    lut[dom['TM_ID'].values.astype(int)] = dom['SPCD'].values.astype(int)
    cellSp = lut[tm]
    cellSp[tm == 0] = 0
    print('%s: %d plots one species >= %.0f%%; cells: %s' % (NAME, len(dom), 100 * share, {SPECIES.get(int(s), s): int((cellSp == s).sum())
          for s in np.unique(cellSp) if s and (cellSp == s).sum() > 500}), flush=True)
    path = os.path.join(P['dir'], 'bake', '%s%d.vbtrees' % (P['prefix'], km))
    n = struct.unpack('<i', open(path, 'rb').read(12)[8:12])[0]
    rec = np.memmap(path, np.float32, 'r', offset=12, shape=(n, 4))
    import rasterio
    tiles = sorted(glob.glob(os.path.join(P['dir'], 'naip', '*.tif')))
    tiles = tiles[::max(1, len(tiles) // ntiles)][:ntiles]
    rng = np.random.default_rng(7)
    acc = {}   # species -> list of (ratio rgbn, abs rgbn)
    for ti, tp in enumerate(tiles):
        r = rasterio.open(tp)
        b = r.bounds
        # the tile's trees: a random block of records is no use (they are by window) -- the block coords of its box
        bx0, bx1 = b.left - E0, b.right - E0
        bz0, bz1 = N1 - b.top, N1 - b.bottom
        sel = []
        step = 8_000_000
        for a in range(0, n, step):
            q = np.asarray(rec[a:a + step])
            m = (q[:, 0] >= bx0 + 3) & (q[:, 0] < bx1 - 3) & (q[:, 1] >= bz0 + 3) & (q[:, 1] < bz1 - 3) & (q[:, 2] >= 12.0)
            if m.any():
                sel.append(q[m])
        if not sel:
            continue
        q = np.concatenate(sel)
        ci = np.floor((q[:, 0] - W / 2 - x0) / 30.0).astype(int)   # (world x = block - W/2; the grid's NW corner x0)
        cj = np.floor((q[:, 1] - W / 2 - x0) / 30.0).astype(int)
        ok = (ci >= 0) & (cj >= 0) & (ci < px) & (cj < px)
        q, ci, cj = q[ok], ci[ok], cj[ok]
        sp = cellSp[cj, ci]
        if len(q) > per * 3:
            k = rng.choice(len(q), per * 3, replace=False)
            q, sp = q[k], sp[k]
        img = r.read()   # 4 x H x W
        col = ((q[:, 0] + E0) - b.left) / 0.6
        row = (b.top - (N1 - q[:, 1])) / 0.6
        rows = []
        for (c, w), s in zip(zip(col.astype(int), row.astype(int)), sp):
            if c < 3 or w < 3 or c >= r.width - 3 or w >= r.height - 3:
                continue
            win = img[:, w - 2:w + 3, c - 2:c + 3].reshape(4, -1).astype(np.float32)
            br = win[:3].sum(0)
            top = win[:, br >= np.median(br)]
            rows.append((int(s), top.mean(1)))
        if not rows:
            continue
        allc = np.array([v for s, v in rows])
        mean = allc.mean(0)
        for s, v in rows:
            if s:
                acc.setdefault(s, []).append((v / mean, v))
        print('  tile %d/%d %s: %d crowns, mean RGBN %s' % (ti + 1, len(tiles), os.path.basename(tp), len(rows), np.round(mean).astype(int)), flush=True)
    print('\nspecies               crowns    ratio R    G     B    NIR  | abs R   G   B  NIR | G/R   B/G   bright')
    for s, v in sorted(acc.items(), key=lambda kv: -len(kv[1])):
        if len(v) < 50:
            continue
        rat = np.median(np.array([a for a, _ in v]), 0)
        ab = np.median(np.array([b2 for _, b2 in v]), 0)
        print('%-20s %7d   %5.3f %5.3f %5.3f %5.3f | %3.0f %3.0f %3.0f %3.0f | %4.2f  %4.2f  %5.3f' % (
            SPECIES.get(s, str(s)), len(v), rat[0], rat[1], rat[2], rat[3], ab[0], ab[1], ab[2], ab[3], ab[1] / ab[0], ab[2] / ab[1],
            rat[:3].mean()))


if __name__ == '__main__':
    main()
