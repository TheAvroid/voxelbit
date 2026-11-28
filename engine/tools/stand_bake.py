"""THE STAND UNDER EVERY 30 m CELL: HOW MUCH OF IT STANDS DEAD, AND WHETHER IT IS OLD GROWTH (user 2026-11-27 late: "any
other data we missing to improve the forest?" -> "do all 3": real dead trees and burn scars, old growth vs young stands).

    py -3 tools/stand_bake.py --place diablo --km 100 --mtbs DIR [--year 2026] [--out PATH]

Two public-domain sources, both measured:

  * USFS TREEMAP 2023 (RDS-2026-0038; already on disk for treemap_species.py): every 30 m forest pixel imputed to a Forest
    Inventory and Analysis plot, and every plot's measured trees -- LIVE AND DEAD (STATUSCD 1 / 2), their diameter, height
    and cause of death. Per plot:
        dead  = standing dead trees per acre / all trees per acre, trees >= 5 in (12.7 cm) -- TreeMap's own TPA_DEAD rule
        old   = old growth by the Pacific Northwest's structural test (Franklin et al. 1986; USFS R6 interim definitions):
                west-side types (Douglas-fir, western hemlock, redcedar, silver fir, alder, maple dominate the basal area):
                >= 8 live trees an acre >= 32 in (81 cm); the high and dry types (mountain hemlock, subalpine fir, Engelmann
                spruce, the pines, larches): >= 10 an acre >= 21 in (53 cm)
  * MTBS (USGS + USFS, public domain): the thematic burn severity of every fire since 1984, 30 m, one raster a year
    (fetched from the IIPP image service USFS_EDW_MTBS_CONUS clipped to the map -- mtbs_<year>.tif in --mtbs, the
    map's UTM grid, north first). Killed by class (Miller & Thode 2007's basal-area mortality bands, their middles):
        1 unburned/low 0.03, 2 low 0.15, 3 moderate 0.45, 4 high 0.85
    ...and still STANDING by --year: x exp(-years / 14) (Pacific Northwest conifer snags: about half down within ten
    years of the fire). Fires add: 1 - prod(1 - d).
  The cell's dead = max(plot, fires) -- the plots imputed onto a burn are often burned plots already; the max never
  counts one fire twice. Capped at 95%.

Writes "VBSTAND1\\0", int32 w, h, float32 x0, z0, cell, then uint8 dead[w*h] (0..200 = 0..100%), uint8 flags[w*h]
(1 old growth, 2 the dead mostly fire-killed, 4 mostly insects or disease), north first, the grid of landfire_evt /
treemap_species (NW corner world (-W/2, -W/2)) -> <dir>/bake/<prefix><km>.vbstand (the engine: TreeStream::loadStand,
beside the map as <map>.vbstand).
"""
import glob, os, re, struct, sys
import numpy as np

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from places import P, NAME
import treemap_species as tms

CELL = 30.0
MTBS_KILL = {1: 0.03, 2: 0.15, 3: 0.45, 4: 0.85}
SNAG_TAU = 14.0
# FIA species codes whose basal area makes a plot WEST-SIDE (the 32 in test); everything else the 21 in test
WEST = {202, 263, 242, 11, 351, 312, 17, 231, 492, 747, 361, 375}   # Douglas-fir, W hemlock, W redcedar, silver fir,
#   red alder, bigleaf maple, grand fir, Pacific yew, Pacific dogwood, black cottonwood, Pacific madrone, paper birch


def log(s):
    print(s, flush=True)


def arg(name, default=None):
    return sys.argv[sys.argv.index(name) + 1] if name in sys.argv else default


def plot_stats(ids):
    import pandas as pd
    keep = set(int(x) for x in ids)
    cols = ['TM_ID', 'STATUSCD', 'TPA_UNADJ', 'SPCD', 'DIA', 'AGENTCD']
    parts = []
    for ch in pd.read_csv(tms.CSV, usecols=cols, chunksize=2_000_000):
        ch = ch[ch['TM_ID'].isin(keep)]
        if len(ch):
            parts.append(ch)
    t = pd.concat(parts)
    t = t[t['TPA_UNADJ'] > 0]
    big = t[t['DIA'] >= 5.0]
    live = big[big['STATUSCD'] == 1].groupby('TM_ID')['TPA_UNADJ'].sum()
    dead = big[big['STATUSCD'] == 2].groupby('TM_ID')['TPA_UNADJ'].sum()
    d = big[big['STATUSCD'] == 2]
    agent = d.assign(fire=(d['AGENTCD'] // 10 == 3) * d['TPA_UNADJ'], bug=(d['AGENTCD'] // 10).isin([1, 2]) * d['TPA_UNADJ'])
    fire = agent.groupby('TM_ID')['fire'].sum()
    bug = agent.groupby('TM_ID')['bug'].sum()
    lv = t[t['STATUSCD'] == 1]
    ba = lv.assign(ba=0.005454 * lv['DIA'] ** 2 * lv['TPA_UNADJ'])
    west_ba = ba[ba['SPCD'].isin(WEST)].groupby('TM_ID')['ba'].sum()
    all_ba = ba.groupby('TM_ID')['ba'].sum()
    l32 = lv[lv['DIA'] >= 32.0].groupby('TM_ID')['TPA_UNADJ'].sum()
    l21 = lv[lv['DIA'] >= 21.0].groupby('TM_ID')['TPA_UNADJ'].sum()
    out = {}
    for p in keep:
        L, D = float(live.get(p, 0.0)), float(dead.get(p, 0.0))
        frac = D / (L + D) if L + D > 0 else 0.0
        west = float(west_ba.get(p, 0.0)) >= 0.5 * float(all_ba.get(p, 1e-9))
        old = float(l32.get(p, 0.0)) >= 8.0 if west else float(l21.get(p, 0.0)) >= 10.0
        fl = 1 if old else 0
        if D > 0:
            if float(fire.get(p, 0.0)) >= 0.5 * D:
                fl |= 2
            elif float(bug.get(p, 0.0)) >= 0.5 * D:
                fl |= 4
        out[p] = (frac, fl)
    return out


def main():
    km = int(arg('--km', 100))
    year = float(arg('--year', 2026))
    mdir = arg('--mtbs')
    tms.unpack()
    px, x0, tm = tms.plot_grid(km)
    ids = np.unique(tm[tm > 0])
    log('%s %d km: %d x %d cells, %d forest, %d plots' % (NAME, km, px, px, int((tm > 0).sum()), len(ids)))
    st = plot_stats(ids)
    lut_d = np.zeros(int(ids.max()) + 1, np.float32)
    lut_f = np.zeros(int(ids.max()) + 1, np.uint8)
    for p, (fr, fl) in st.items():
        lut_d[p], lut_f[p] = fr, fl
    dead = lut_d[tm]
    flags = lut_f[tm]
    dead[tm == 0] = 0.0
    flags[tm == 0] = 0
    log('plots: dead share mean %.1f%% over forest cells; old growth %.1f%% of forest cells' % (
        100 * dead[tm > 0].mean(), 100 * (flags[tm > 0] & 1).mean()))
    fire = np.zeros((px, px), np.float32)
    if mdir:
        import rasterio
        for path in sorted(glob.glob(os.path.join(mdir, 'mtbs_*.tif'))):
            y = int(re.search(r'mtbs_(\d{4})', path).group(1))
            a = rasterio.open(path).read(1)
            if a.shape != (px, px):
                sys.exit('%s is %s, the grid %dx%d -- fetch it on the map grid' % (path, a.shape, px, px))
            k = np.zeros(256, np.float32)
            for c, m in MTBS_KILL.items():
                k[c] = m
            d = k[a] * np.exp(-max(0.0, year - y) / SNAG_TAU)
            fire = 1.0 - (1.0 - fire) * (1.0 - d)
            log('  %d: %.1f km2 burned (high %.1f), standing dead now x%.2f' % (
                y, ((a >= 1) & (a <= 4)).sum() * CELL * CELL / 1e6, (a == 4).sum() * CELL * CELL / 1e6,
                np.exp(-max(0.0, year - y) / SNAG_TAU)))
        burned = fire > dead
        flags[burned & (fire >= 0.1)] = (flags[burned & (fire >= 0.1)] & 1) | 2
        dead = np.maximum(dead, fire)
    dead = np.minimum(dead, 0.95)
    log('final: forest cells dead share mean %.1f%%, cells >= 50%% dead: %.1f km2, fire-flagged %.1f km2, old growth %.1f km2' % (
        100 * dead[tm > 0].mean(), (dead >= 0.5).sum() * CELL * CELL / 1e6, ((flags & 2) > 0).sum() * CELL * CELL / 1e6,
        ((flags & 1) > 0).sum() * CELL * CELL / 1e6))
    out = arg('--out', os.path.join(P['dir'], 'bake', '%s%d.vbstand' % (P['prefix'], km)))
    with open(out + '.part', 'wb') as f:
        f.write(b'VBSTAND1\0')
        f.write(struct.pack('<ii3f', px, px, x0, x0, CELL))
        f.write(np.round(dead * 200.0).astype(np.uint8).tobytes())
        f.write(flags.astype(np.uint8).tobytes())
    os.replace(out + '.part', out)
    log('wrote %s' % out)


if __name__ == '__main__':
    main()
