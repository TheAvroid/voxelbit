"""THE GIANTS' REAL TOPS (user 2026-11-27: the 60 m lidar cap -> "yes", fix it): lpc2trees drops every canopy cell over
--max-chm (60 m by default -- the cliff-face cut) and fills the hole from its neighbours, so a 70 m Douglas-fir came out
a ~58-60 m tree. Diablo was baked without max_chm, and its raw LAZ is gone -- but every window kept surface.npz
(tahoe100_lidar keep_buildings): the highest non-ground return of each 1 m cell over the window's ground, cut only at
120 m. Checked on six windows' uncapped 30-56 m trees: that surface's top within 1.5 m of the record agrees with
lpc2trees' height to a median +0.02..+0.12 m (p10 -0.16, p90 +0.4). So the capped trees' tops are re-read from it.

    py -3 tools/giant_tops.py [--place diablo] [--km 100] [--min-h 56.5] [--apply]

Every block tree record (bake/<prefix><km>.vbtrees, block metres from the NW corner) at --min-h or over, in a lidar
window's core, gets   new = the surface's max within RAD m of it   when ALL of:
    new > old + 0.3           (only the cap is undone: a tree is never made shorter)
    new <= MAX_H (95 m)       (the tallest Douglas-fir measured, Oregon's Doerner fir, is 99.7 m; none known over ~90 here)
    SUPPORT: >= 2 of the 5x5 cells round the cell hold at least new - 3 m (a crown's top, not one bird or noise return)
    NOT A CLIFF: the top stands >= 0.75 new over the HIGHEST ground within 8 m (a cliff's rim within 8 m of a 70 m
              "tree" is the artefact the cut was for; a real giant on a 35 deg slope keeps ~0.9) and >= 0.35 new over the
              highest within 20 m (real 45-56 m crowns: p5 0.31-0.43)
    GREEN: NAIP's NDVI (the window's ground.vbndvi, 0..255) at the top's 3x3 >= 120 -- a crown, not bare rock: the flat
              85-95 m "tops" the dry run found were cliffs whose rim the ground never got (real crowns: p5 99-165, the
              capped ones' p5 ~150)
    A PEAK: the top >= 4 m over the median of the surface on a ring 5 m out (real crowns' p1 4.3-6.4)
    A CROWN, NOT NOISE: the median of its 3x3 >= 0.8 new (real 45-56 m crowns: p1 0.76-0.90) and at most 10% of its 7x7
              under 0.3 new -- WA_CentralWildfire_D22 (flown in the 2022 fires' smoke) has unclassed returns at 80-98 m
              speckled over 5-7 m brush; a real 60 m+ top has no ground within 3 m of it
    NOT FROM THE SMOKE: windows that took any of WA_CentralWildfire_D22 (their lpc2trees.log names it -- 31, all on the dry
              east side, where no 60 m tree grows) are left as they are: its noise passes every test above in places
Without --apply it only counts. --apply rewrites the heights in place (nothing else in the record moves) and first writes
<file>.giants-undo.npz (the record indices and their old heights): `--undo` puts them back.
"""
import os, struct, sys
import numpy as np

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from places import P, NAME

CORE, PAD = 5000, 100
RAD = 2.5
MAX_H = 95.0
CLIFF_R = 8
WIDE_R = 20
MIN_NDVI = 120
MIN_RING = 4.0


def arg(name, default=None):
    return sys.argv[sys.argv.index(name) + 1] if name in sys.argv else default


def main():
    km = int(arg('--km', 100))
    min_h = float(arg('--min-h', 56.5))
    W = km * 1000
    E0, N1 = float(P['ce']) - W / 2, float(P['cn']) + W / 2
    path = os.path.join(P['dir'], 'bake', '%s%d.vbtrees' % (P['prefix'], km))
    undo = path + '.giants-undo.npz'
    with open(path, 'rb') as f:
        hdr = f.read(12)
    assert hdr[:7] == b'VBTREE1', path
    n = struct.unpack('<i', hdr[8:12])[0]
    if '--undo' in sys.argv:
        u = np.load(undo)
        rec = np.memmap(path, np.float32, 'r+', offset=12, shape=(n, 4))
        rec[u['idx'], 2] = u['old']
        rec.flush()
        print('undone: %d heights put back' % len(u['idx']), flush=True)
        return
    rec = np.memmap(path, np.float32, 'r', offset=12, shape=(n, 4))
    print('%s: %d records' % (path, n), flush=True)
    sel = []
    step = 8_000_000
    for a in range(0, n, step):   # (2 GB: in pieces)
        h = np.asarray(rec[a:a + step, 2])
        sel.append(a + np.nonzero(h >= min_h)[0])
    sel = np.concatenate(sel)
    r = np.asarray(rec[sel])
    print('%d records at %.1f m or over' % (len(sel), min_h), flush=True)
    wi = np.floor(r[:, 0] / CORE).astype(int)
    wj = np.floor(r[:, 1] / CORE).astype(int)
    newh = r[:, 2].copy()
    why = np.zeros(len(sel), np.int8)   # 0 no window, 1 changed, 2 no higher, 3 too tall, 4 no support, 5 cliff, 6 not green, 7 no peak, 8 noise, 9 smoke survey
    T = os.path.join(P['dir'], 'trees')
    for key in sorted(set(zip(wi.tolist(), wj.tolist()))):
        i, j = key
        ce, cn = int(E0 + i * CORE), int(N1 - j * CORE)
        wd = os.path.join(T, 'win_%d_%d' % (ce // 1000, cn // 1000))
        k = np.nonzero((wi == i) & (wj == j))[0]
        if not (os.path.exists(wd + '/surface.npz') and os.path.exists(wd + '/ground.vbdem')):
            continue
        lg = os.path.join(wd, 'lpc2trees.log')
        if os.path.exists(lg) and 'CentralWildfire_D22' in open(lg, encoding='utf-8', errors='replace').read():
            why[k] = 9
            continue
        surf = np.load(wd + '/surface.npz')['h'].astype(np.float32) / 10.0
        g = np.fromfile(wd + '/ground.vbdem', np.float32, offset=104).reshape(CORE, CORE)
        nd = np.fromfile(wd + '/ground.vbndvi', np.uint8, offset=16).reshape(CORE, CORE)
        R = int(np.ceil(RAD))
        for q in k:
            x = r[q, 0] - i * CORE + PAD
            z = r[q, 1] - j * CORE + PAD
            ci, cj = int(x), int(z)
            if ci < R + 2 or cj < R + 2 or ci >= surf.shape[1] - R - 2 or cj >= surf.shape[0] - R - 2:
                continue
            a = surf[cj - R:cj + R + 1, ci - R:ci + R + 1]
            t = float(a.max())
            if t <= r[q, 2] + 0.3:
                why[q] = 2
                continue
            if t > MAX_H:
                why[q] = 3
                continue
            tj, ti = np.unravel_index(int(a.argmax()), a.shape)
            tj, ti = cj - R + tj, ci - R + ti
            b = surf[tj - 2:tj + 3, ti - 2:ti + 3]
            if int((b >= t - 3.0).sum()) < 2:
                why[q] = 4
                continue
            gi, gj = ti - PAD, tj - PAD
            g0 = g[min(max(gj, 0), CORE - 1), min(max(gi, 0), CORE - 1)]
            gw = g[max(gj - CLIFF_R, 0):gj + CLIFF_R + 1, max(gi - CLIFF_R, 0):gi + CLIFF_R + 1]
            gw2 = g[max(gj - WIDE_R, 0):gj + WIDE_R + 1, max(gi - WIDE_R, 0):gi + WIDE_R + 1]
            if gw.size == 0 or (g0 + t) - float(gw.max()) < 0.75 * t or (g0 + t) - float(gw2.max()) < 0.35 * t:
                why[q] = 5
                continue
            gc = nd[max(gj - 1, 0):gj + 2, max(gi - 1, 0):gi + 2]
            if gc.size == 0 or int(gc.max()) < MIN_NDVI:
                why[q] = 6
                continue
            if tj < 5 or ti < 5 or tj + 5 >= surf.shape[0] or ti + 5 >= surf.shape[1]:
                continue
            ring = np.concatenate([surf[tj - 5, ti - 5:ti + 6], surf[tj + 5, ti - 5:ti + 6], surf[tj - 5:tj + 6, ti - 5],
                                   surf[tj - 5:tj + 6, ti + 5]])
            if t - float(np.median(ring)) < MIN_RING:
                why[q] = 7
                continue
            n7 = surf[tj - 3:tj + 4, ti - 3:ti + 4]
            if float(np.median(surf[tj - 1:tj + 2, ti - 1:ti + 2])) < 0.8 * t or float((n7 < 0.3 * t).mean()) > 0.10:
                why[q] = 8
                continue
            newh[q] = t
            why[q] = 1
    ch = why == 1
    print('changed %d | no higher %d | over %.0f m %d | no support %d | cliff %d | not green %d | no peak %d | noise %d | smoke survey %d | no window %d' % (
        ch.sum(), (why == 2).sum(), MAX_H, (why == 3).sum(), (why == 4).sum(), (why == 5).sum(), (why == 6).sum(),
        (why == 7).sum(), (why == 8).sum(), (why == 9).sum(), (why == 0).sum()), flush=True)
    if '--list' in sys.argv:   # the tallest kept, to look at (block metres -> world x, z: minus W/2)
        for q in np.argsort(-newh * ch)[:int(arg('--list'))]:
            print('  %.1f m (was %.1f) world x %.0f z %.0f' % (newh[q], r[q, 2], r[q, 0] - W / 2, r[q, 1] - W / 2))
    if ch.any():
        bins = [56, 60, 62, 65, 70, 75, 80, 85, 90, 96]
        print('new heights %s: %s' % (bins, np.histogram(newh[ch], bins=bins)[0].tolist()), flush=True)
        print('gain mean %.2f m, max %.1f m; tallest %.1f m' % ((newh[ch] - r[ch, 2]).mean(), (newh[ch] - r[ch, 2]).max(),
                                                               newh[ch].max()), flush=True)
    if '--apply' in sys.argv and ch.any():
        if os.path.exists(undo):
            sys.exit('%s already exists -- applied before; --undo first' % undo)
        idx = sel[ch]
        np.savez(undo, idx=idx, old=r[ch, 2])
        del rec
        w = np.memmap(path, np.float32, 'r+', offset=12, shape=(n, 4))
        w[idx, 2] = newh[ch]
        w.flush()
        print('applied: %d heights; undo in %s' % (len(idx), undo), flush=True)


if __name__ == '__main__':
    main()
