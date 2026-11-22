"""WATER, CLEANED (user 2026-11-20, the 80 km North Cascades: Ross Lake with a straight white line across it -- "theres a line
through the water.. clean this up... make sure this doesnt happen anywhere else" -- and Chilliwack Lake with its docks and log
booms drawn as rectangles of sand: "clean up the water... looks terrible").

The photo and the lidar see things AT THE WATER'S LEVEL as land: docks, floating cabins, log booms, a survey's seam across a
lake, mud specks on a drawn-down reservoir's flats. The cover calls them forest or bare ground, shore_sand rings them with sand,
and the water draws a shallow glow round each. Real islands, spits and bars stand higher.

In and round every BIG water body (8-connected cover class 5, >= kBigM2 in the tile's window):
  A. land in a GAP of it narrower than 2 x kGapM (the water closed over it),
  B. a land fleck under kFleckM2 the water surrounds,
  C. a WATER speck under kSpeckM2 standing alone within kSpeckReachM of it (the flats' puddles) -- made land instead,
and A/B only where the ground is no more than kRiseM over the water's level there (the nearest big water cell's height).
A/B cells become water: the nearest water cell's cover byte (class + colour) and its height -- the surface flat. C cells take
the nearest land cell's byte (their height kept). Never a road (class 12) or anything past class 9.

    py -3 water_clean.py --place diablo --km 80 [--dry] [--preview X0 Z0 X1 Z1 out.png] [--no-retile] [--again]
    py -3 water_clean.py --place diablo --km 80 --undo

Undo: <bake>.waterclean-undo.npz (cells, old cover bytes, old heights). Refuses to write while a game runs (the game streams
its ground from the .vbtile this rebuilds).
"""
import os
import subprocess
import sys
import time

import numpy as np
from scipy import ndimage

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from places import P  # noqa: E402

KM = int(sys.argv[sys.argv.index('--km') + 1]) if '--km' in sys.argv else P['km']
W = KM * 1000
BAKE = P['dir'] + '/bake/%s%d' % (P['prefix'], KM)
TOOLS = os.path.dirname(os.path.abspath(__file__))
# (--again: a second run over an already cleaned bake -- after a new rule or a reservoir_pool -- with its own undo)
_AG = sys.argv[sys.argv.index('--again') + 1] if '--again' in sys.argv and sys.argv.index('--again') + 1 < len(sys.argv) and sys.argv[sys.argv.index('--again') + 1].isdigit() else '2'
UNDO = BAKE + ('.waterclean%s-undo.npz' % _AG if '--again' in sys.argv else '.waterclean-undo.npz')   # (--again N: the Nth run's own)
TILE, HALO = 4000, 300
kBigM2 = 20000        # a lake, a river's reach
kGapM = 6             # A: gaps narrower than 2 x this
kFleckM2 = 2000       # B: flecks under this
kRiseM = 2.0          # A/B: at most this over the water's level
kSpeckM2 = 600        # C: lone water specks under this ...
kSpeckReachM = 300    # ... within this of big water
kFlatM = 0.3          # F: a big body this flat (10th..90th percentile) is a lake, levelled to its median
kPatchM2 = 300        # G: a flat water patch this big gives its level
kSurfM = 0.25         # G: ground this near a lake's level, flat, joined to it, is the lake (hydro-flattened)
kSurfSlope = 0.03      # ...and no steeper than this (the coarse DEMs leave a lake 1-2 % of ripple)
kSurfSlopeMissed = 0.10   # ...up to this on a lake the photo mostly missed (kMissedFrac)
kMissedFrac = 0.3         # ...the at-level ground joined to it at least this much of its water
kSurfReachM = 600     # ...within this of it
kThinM = 20          # D: land thinner than 2 x this reaching into big water (piers, booms, pens)
kSinkM = 3.0         # A/B/D: land at most this far UNDER the water's level (a dam's air side is not a pier)


def log(s):
    print(time.strftime('%H:%M:%S'), s, flush=True)


def game_running():
    r = subprocess.run(['tasklist', '/FI', 'IMAGENAME eq v1.exe', '/NH'], capture_output=True, text=True)
    return 'v1.exe' in r.stdout


def disk(r):
    y, x = np.ogrid[-r:r + 1, -r:r + 1]
    return x * x + y * y <= r * r


def tile_fix(c8, h):
    """(cells to water, cells to land) masks, and the new bytes/heights for them -- over the whole window"""
    cls = c8 >> 4
    water = cls == 5
    if not water.any():
        return None
    editable = cls <= 9
    # G (FIRST): THE LAKE'S OWN FLAT SURFACE (user 11-20, a tarn north of Chilliwack in Canada: green water patches in a
    # sand flat -- the DEM's hydro-flattened surface, 1551.41 m to the centimetre, was half water and half "sand": the
    # Sentinel-2 photo called the glacial-turquoise / iced half of it bare ground, and shore_sand painted the flat at the
    # water's level; the patches, each under kBigM2, were no "big water" to the rules below). A flat water patch (>=
    # kPatchM2, 10th..90th percentile within kFlatM) gives its level; ground within kSurfM of it and dead flat (the
    # hydro-flattening leaves ~0 slope, no land is) joined to it through such ground IS the lake: water, the nearest
    # patch's byte, at the level -- so the patches are one body before A-F look at it
    g = np.zeros(h.shape, bool)
    lab0, _ = ndimage.label(water, structure=np.ones((3, 3)))
    lakeW = np.zeros(h.shape, bool)
    lev = np.zeros(h.shape, np.float32)
    for k, sl in enumerate(ndimage.find_objects(lab0), start=1):
        if sl is None:
            continue
        comp = lab0[sl] == k
        if comp.sum() < kPatchM2:
            continue
        p10, med, p90 = np.percentile(h[sl][comp], [10, 50, 90])
        if p90 - p10 >= kFlatM:
            continue
        lakeW[sl] |= comp
        lev[sl][comp] = med
    if lakeW.any():
        gd, (gi, gj) = ndimage.distance_transform_edt(~lakeW, return_indices=True)
        glv = lev[gi, gj]
        gz, gx = np.gradient(h)
        surf = ~water & editable & (np.abs(h - glv) <= kSurfM) & (np.hypot(gx, gz) <= kSurfSlope) & (gd <= kSurfReachM)
        if surf.any():
            gl, gn = ndimage.label(lakeW | surf, structure=np.ones((3, 3)))
            hasL = np.zeros(gn + 1, bool)
            hasL[np.unique(gl[lakeW])] = True
            hasL[0] = False
            g = surf & hasL[gl]
            # ...AND A LAKE THE PHOTO MOSTLY MISSED (user 11-20, the same tarn after G: straight bands of sand across it --
            # the coarse Canadian DEM ripples, so half its at-level ground was steeper than kSurfSlope): where the ground
            # at the level joined to a lake comes to kMissedFrac of that lake's own water or more, the photo got the lake
            # wrong -- up to kSurfSlopeMissed is taken there. A true shore's at-level strip is a thin fraction of its lake
            surfM = ~water & editable & (np.abs(h - glv) <= kSurfM) & (np.hypot(gx, gz) <= kSurfSlopeMissed) & (gd <= kSurfReachM)
            if surfM.any():
                ml, mn = ndimage.label(lakeW | surfM, structure=np.ones((3, 3)))
                wet_n = np.bincount(ml[lakeW], minlength=mn + 1)
                dry_n = np.bincount(ml[surfM], minlength=mn + 1)
                missed = (wet_n > 0) & (dry_n >= kMissedFrac * np.maximum(wet_n, 1))
                missed[0] = False
                g |= surfM & missed[ml]
            if g.any():
                c8, h = c8.copy(), h.copy()
                c8[g] = c8[gi[g], gj[g]]
                h[g] = glv[g]
                cls = c8 >> 4
                water = cls == 5
        del lab0
    lab, n = ndimage.label(water, structure=np.ones((3, 3)))
    sizes = np.bincount(lab.ravel())
    bigl = sizes >= kBigM2
    bigl[0] = False
    big = bigl[lab]
    if not big.any():
        if not g.any():
            return None
        ii, jj = np.indices(h.shape)
        return g, np.zeros_like(g), ii, jj, h, c8
    # F: A LAKE IS FLAT (11-20: a pen's inside joined to Chilliwack Lake stood 0.2-0.7 m over it, a dotted line of glints;
    # a survey seam across a lake does the same): a big body whose heights' 10th..90th percentiles lie within kFlatM is a
    # lake, and every cell of it off its median by more than 5 cm (and no more than kRiseM) is set to the median. A river
    # slopes -- its spread is wider -- and is left alone.
    hl = h.copy()
    flatfix = np.zeros(h.shape, bool)
    lake = np.zeros(h.shape, bool)   # (the flat bodies -- G)
    for k, sl in enumerate(ndimage.find_objects(lab), start=1):
        if sl is None or not bigl[k]:
            continue
        comp = lab[sl] == k
        hs = h[sl][comp]
        p10, med, p90 = np.percentile(hs, [10, 50, 90])
        if p90 - p10 >= kFlatM:
            continue
        off = comp & (np.abs(h[sl] - med) > 0.05) & (np.abs(h[sl] - med) <= kRiseM)
        if off.any():
            hl[sl][off] = med
            flatfix[sl] |= off
        lake[sl] |= comp
    # the nearest big water cell (its height = the water's level there; its byte = the water's look)
    dist, (wi, wj) = ndimage.distance_transform_edt(~big, return_indices=True)
    lvl = hl[wi, wj]
    # ...AND NO MORE THAN kSinkM UNDER IT (user 2026-11-21, Diablo Dam: "theres this weird peicces of water" -- D took the
    #  dam's downstream top, 50-100 m UNDER the lake, as a pier and raised 205 m2 of it to the lake's level: a pillar of
    #  'lake' in front of the dam face. A dock, a boom, a mud fleck is AT the water's level; land far below it is a dam's
    #  air side or a cliff under a reservoir)
    low = (h <= lvl + kRiseM) & (h >= lvl - kSinkM)
    # A: gaps
    closed = ndimage.binary_closing(big, structure=disk(kGapM), border_value=1)
    a = closed & ~big & ~water
    # B: flecks the big water surrounds (the land's components, small, every neighbour big water or itself)
    land = ~big
    ll, ln = ndimage.label(land, structure=np.ones((3, 3)))
    lsz = np.bincount(ll.ravel())
    small = lsz < kFleckM2
    small[0] = False
    ring = ndimage.binary_dilation(land, structure=np.ones((3, 3))) & ~land   # big water cells next to land
    # a component touching the window's edge is not known to be enclosed
    edge = np.zeros_like(land)
    edge[0, :] = edge[-1, :] = edge[:, 0] = edge[:, -1] = True
    touches_edge = np.zeros(ln + 1, bool)
    touches_edge[np.unique(ll[edge & land])] = True
    # enclosed: all of its 8-neighbours outside it are big water -- i.e. it does not touch other land of another component
    # (components ARE maximal, so any land neighbour is itself: enclosed == not touching the edge)
    b = land & small[ll] & ~touches_edge[ll]
    # D: THIN land reaching into it (user 11-20, Chilliwack Lake: a log-boom pen 350 m long, its sides 15-20 m wide, too
    # wide for A's closing): land no disc of radius kThinM fits in (an opening, by two distance transforms), next to big
    # water -- a pier, a boom, a pen's wall. A shore backed by the hillside holds the disc and stays.
    land = ~water
    core = ndimage.distance_transform_edt(land) > kThinM
    opened = ndimage.distance_transform_edt(~core) <= kThinM if core.any() else np.zeros_like(land)
    d = land & ~opened & (dist <= 2 * kThinM)
    to_water = (a | b | d) & low & editable & ~water
    # E: a small pool the fill joins to the big water (the pen's own inside, a pool behind a boom) takes the big water's
    # level -- left at its own it stood up to 0.7 m over the lake, a dotted line of glints where the pen was (11-20)
    joined, jn = ndimage.label(big | to_water | (water & ~big), structure=np.ones((3, 3)))
    hasBig = np.zeros(jn + 1, bool)
    hasBig[np.unique(joined[big])] = True
    hasBig[0] = False
    relevel = (water & ~big & hasBig[joined] & (np.abs(h - lvl) > 0.05) & (np.abs(h - lvl) <= kRiseM)) | flatfix
    # C: lone water specks near big water
    spk = water & ~big & (sizes[lab] < kSpeckM2) & (dist <= kSpeckReachM)
    to_land = spk & ~relevel & ~g
    del ring
    # G's cells keep G'S level and byte (11-20 BUG, the fourth run: they took the nearest BIG water's height -- when the
    # merged tarn stayed under kBigM2, that was another lake hundreds of metres down, and 781k cells sank into pits)
    if g.any():
        ii, jj = np.indices(h.shape)
        wi, wj, lvl = np.where(g, ii, wi), np.where(g, jj, wj), np.where(g, h, lvl)
    return to_water | relevel | g, to_land, wi, wj, lvl, c8


def run(dry, preview, retile_after):
    if not dry and game_running():
        sys.exit('water_clean: the game is running -- close it first.')
    if not dry and os.path.exists(UNDO):
        sys.exit('water_clean: already applied (%s) -- --undo first' % UNDO)
    cov = np.memmap(BAKE + '.vbcov', np.uint8, 'r' if dry else 'r+', 210, (2, W, W))
    dem = np.memmap(BAKE + '.vbdem', np.float32, 'r' if dry else 'r+', 104, (W, W))
    x0, z0, x1, z1 = (preview[0] + W // 2, preview[1] + W // 2, preview[2] + W // 2, preview[3] + W // 2) if preview else (0, 0, W, W)
    cells_l, oldc_l, oldh_l = [], [], []
    nw = nl = 0
    for j0 in range(0, W, TILE):
        if j0 + TILE <= z0 or j0 >= z1:
            continue
        for i0 in range(0, W, TILE):
            if i0 + TILE <= x0 or i0 >= x1:
                continue
            a0, b0 = max(0, j0 - HALO), max(0, i0 - HALO)
            a1, b1 = min(W, j0 + TILE + HALO), min(W, i0 + TILE + HALO)
            c8 = np.asarray(cov[0, a0:a1, b0:b1])
            if not ((c8 >> 4) == 5).any():
                continue
            h = np.asarray(dem[a0:a1, b0:b1])
            r = tile_fix(c8, h)
            if r is None:
                continue
            tw, tl, wi, wj, lvl, csrc = r
            ja, ia = j0 - a0, i0 - b0
            hh, ww = min(TILE, W - j0), min(TILE, W - i0)
            core = np.zeros_like(tw)
            core[ja:ja + hh, ia:ia + ww] = True
            tw &= core
            tl &= core
            if not tw.any() and not tl.any():
                continue
            newc = c8.copy()
            newh = h.copy()
            jj, ii = np.nonzero(tw)
            newc[jj, ii] = csrc[wi[jj, ii], wj[jj, ii]]   # (csrc: G's new water already water)
            newh[jj, ii] = lvl[jj, ii]
            # THE SAFETY NET (after the 11-20 pits): no rule here moves the ground more than kRiseM (+ a margin) -- a cell
            # one would move further is left as it was, byte and height
            wild = tw & (np.abs(newh - h) > kRiseM + 0.5)
            if wild.any():
                newc[wild], newh[wild] = c8[wild], h[wild]
                tw = tw & ~wild
                log('  (%d cells held back: their new height was more than %.1f m off)' % (int(wild.sum()), kRiseM + 0.5))
            if tl.any():
                landm = (c8 >> 4) != 5
                _, (li, lj) = ndimage.distance_transform_edt(~landm, return_indices=True)
                kk, mm = np.nonzero(tl)
                newc[kk, mm] = c8[li[kk, mm], lj[kk, mm]]
            ch = tw | tl
            cj, ci = np.nonzero(ch)
            cells_l.append((cj.astype(np.int64) + a0) * W + (ci.astype(np.int64) + b0))
            oldc_l.append(c8[cj, ci])
            oldh_l.append(h[cj, ci])
            nw += int(tw.sum())
            nl += int(tl.sum())
            if not dry:
                cov[0, a0:a1, b0:b1] = newc
                dem[a0:a1, b0:b1] = newh
        log('  row %d/%d: %d to water, %d to land so far' % (j0 // TILE + 1, (W + TILE - 1) // TILE, nw, nl))
    cells = np.concatenate(cells_l) if cells_l else np.zeros(0, np.int64)
    oldc = np.concatenate(oldc_l) if oldc_l else np.zeros(0, np.uint8)
    oldh = np.concatenate(oldh_l) if oldh_l else np.zeros(0, np.float32)
    log('water_clean: %d cells made water (%.3f km2), %d specks made land (%.3f km2)' % (nw, nw / 1e6, nl, nl / 1e6))
    if dry:
        return cells, oldc
    np.savez(UNDO, cells=cells, oldc=oldc, oldh=oldh)
    cov.flush()
    dem.flush()
    del cov, dem
    if retile_after:
        retile()
    return cells, oldc


def retile():
    r = subprocess.run([os.path.join(TOOLS, 'vbtiles.exe'), BAKE + '.vbdem', BAKE + '.vbcov', BAKE + '.vbtile.part'],
                       capture_output=True, text=True)
    log('vbtiles exit %d %s' % (r.returncode, (r.stdout.strip().splitlines() or [''])[-1]))
    if r.returncode:
        sys.exit(r.stderr[-2000:])
    os.replace(BAKE + '.vbtile.part', BAKE + '.vbtile')


def undo():
    if game_running():
        sys.exit('water_clean: the game is running -- close it first.')
    with np.load(UNDO) as u:
        cells, oldc, oldh = u['cells'], u['oldc'], u['oldh']
    cov = np.memmap(BAKE + '.vbcov', np.uint8, 'r+', 210, (2, W, W))
    dem = np.memmap(BAKE + '.vbdem', np.float32, 'r+', 104, (W, W))
    cov[0].reshape(-1)[cells] = oldc
    dem.reshape(-1)[cells] = oldh
    cov.flush()
    dem.flush()
    del cov, dem
    os.remove(UNDO)
    log('water_clean: undone (%d cells back)' % len(cells))
    retile()


def preview_png(box, path):
    """the window's cover before | after, side by side (classes coloured), from a dry run's cells"""
    from PIL import Image
    x0, z0, x1, z1 = box
    cov = np.memmap(BAKE + '.vbcov', np.uint8, 'r', 210, (2, W, W))
    dem = np.memmap(BAKE + '.vbdem', np.float32, 'r', 104, (W, W))
    a0, b0, a1, b1 = z0 + W // 2, x0 + W // 2, z1 + W // 2, x1 + W // 2
    c8 = np.asarray(cov[0, max(0, a0 - HALO):a1 + HALO, max(0, b0 - HALO):b1 + HALO])
    h = np.asarray(dem[max(0, a0 - HALO):a1 + HALO, max(0, b0 - HALO):b1 + HALO])
    r = tile_fix(c8, h)
    pal = np.array([(0, 0, 0), (40, 90, 50), (140, 190, 110), (130, 130, 130), (200, 160, 100), (30, 90, 200), (190, 180, 160),
                    (170, 200, 120), (90, 140, 70), (250, 240, 200), (255, 255, 255), (200, 0, 200), (60, 60, 60), (255, 0, 0),
                    (0, 255, 255), (255, 255, 0)], np.uint8)
    before = (c8 >> 4)
    after = before.copy()
    if r is not None:
        tw, tl, wi, wj, _, _ = r
        after[tw] = 5
        landm = before != 5
        _, (li, lj) = ndimage.distance_transform_edt(~landm, return_indices=True)
        after[tl] = before[li[tl], lj[tl]]
        log('preview: %d to water, %d to land in the window' % (int(tw.sum()), int(tl.sum())))
    s = slice(HALO if a0 - HALO >= 0 else 0, None)
    img = np.concatenate([pal[before][s, s], np.full((before[s, s].shape[0], 8, 3), 255, np.uint8), pal[after][s, s]], axis=1)
    im = Image.fromarray(img)
    im.thumbnail((1800, 1800))
    im.save(path)
    log('preview -> %s' % path)


if __name__ == '__main__':
    if '--undo' in sys.argv:
        undo()
    elif '--preview' in sys.argv:
        k = sys.argv.index('--preview')
        box = [int(v) for v in sys.argv[k + 1:k + 5]]
        preview_png(box, sys.argv[k + 5])
    else:
        run('--dry' in sys.argv, None, '--no-retile' not in sys.argv)
