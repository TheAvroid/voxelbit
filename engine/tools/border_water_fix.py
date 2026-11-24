"""THE BORDER STRIP'S FALSE WATER, MADE LAND AGAIN (user 2026-11-23, flying dia100: "heres a huge wall ... fix it" -- a box
of water hundreds of metres tall with flat sides -- and "the river is also broken": water in steps between cliffs).

The US/Canada data gap along the 49th parallel (border_seam's header: a WILD band, then a PLATEAU of one exact height --
geobake's nodata fill) came with a land cover of WATER over much of it (the photo had nothing real there either: on dia100's
west 446,222 plateau cells, no bake pass's doing). And water_clean's rule G took the flat plateau for a lake's surface and
made more of it water. border_seam leaves water alone (to keep a real river that crosses the gap), so it ramped the ground
UP TO the 1,125 m plateau instead of replacing it: the wall; and its bridged slopes under water_clean's water: the steps.

So the COVER is fixed first, then border_seam bridges the HEIGHTS:
 (1) THE GAP, found as border_seam finds it (border_seam.gap_mask -- per column, the strip from the line to the plateau
     run's end): its water cells get the land cover of the column's first dry cell south of the gap.
 (2) THE FALSE BODIES: in the strip, every water body whose cells water_clean turned from land to water lie mostly
     (kGapShare) in the gap gets all of water_clean's cells back (its undo's old cover), and the shore sand painted round
     it (shore_sand's undo, within kSandM). A real lake with its fix outside the gap is left alone.
 Heights are not touched here: run border_seam after (it rebuilds the .vbtile).

    py -3 border_water_fix.py --place diablo --km 100 [--dry]     (with border_seam UNDONE: the gap is read off its heights)
    py -3 border_water_fix.py --place diablo --km 100 --undo
Undo: <bake>.borderwater3-undo.npz (every cover cell it wrote). Refuses while a game runs, or with border_seam applied.
"""
import os
import subprocess
import sys
import time

import numpy as np
from scipy import ndimage

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from places import P  # noqa: E402
import border_seam as BS  # noqa: E402  (its gap finder and its constants -- same --place / --km)

KM = BS.KM
W = BS.W
BAKE = BS.BAKE
TOOLS = BS.TOOLS
UNDO = BAKE + '.borderwater3-undo.npz'
kGapShare = 0.5             # a body whose land-made-water cells are mostly in the gap is false
kSandM = 60                 # shore sand painted within this of a restored cell goes back
kWater = 5


def log(s):
    print(time.strftime('[%H:%M:%S] ') + s, flush=True)


def retile():
    r = subprocess.run([os.path.join(TOOLS, 'vbtiles.exe'), BAKE + '.vbdem', BAKE + '.vbcov', BAKE + '.vbtile.part'],
                       capture_output=True, text=True)
    log('vbtiles exit %d %s' % (r.returncode, (r.stdout.strip().splitlines() or [''])[-1]))
    if r.returncode:
        sys.exit(r.stderr[-2000:])
    os.replace(BAKE + '.vbtile.part', BAKE + '.vbtile')


def pick(dem, cov):
    r0, r1, bad = BS.gap_mask(dem)   # rows r0..r1 of the map; bad: the gap (before any water exclusion)
    log('the gap: rows %d..%d, %.2f km2' % (r0, r1, bad.sum() / 1e6))
    strip = np.asarray(cov[0, r0:r1, :])
    wat = (strip >> 4) == kWater
    # THE STRIP'S WATER BODIES, and which are REAL: a body with over kRealOut of its water outside the gap crosses it
    # (Ross Lake: 542,165 cells in the gap, 6.05 M outside) -- never touched, by (1) or (2)
    kRealOut = 0.3
    lab, n = ndimage.label(wat, structure=np.ones((3, 3), bool))
    nb = n + 1
    totW = np.bincount(lab[wat], minlength=nb)
    insW = np.bincount(lab[wat & bad], minlength=nb)
    real = (totW - insW) > kRealOut * totW
    real[0] = True
    log('water bodies touching the gap: %d; real (over %.0f%% outside it, kept): %d' %
        (int((insW > 0).sum()), 100 * kRealOut, int(((insW > 0) & real).sum())))
    # (1) the gap's water (not a real body's): the column's first dry cell south of its gap end
    gw = bad & wat & ~real[lab]
    rows_any = bad.any(axis=0)
    last = np.where(rows_any, bad.shape[0] - 1 - np.argmax(bad[::-1, :], axis=0), -1)
    fill = np.zeros(W, np.uint8)
    have = np.zeros(W, bool)
    for i in np.nonzero(gw.any(axis=0))[0]:
        s = strip[last[i] + 1:last[i] + 400, i]
        dry = np.nonzero((s >> 4) != kWater)[0]
        if len(dry):
            fill[i] = s[dry[0]]
            have[i] = True
    rr, cc = np.nonzero(gw & have[None, :])
    gcells = (rr + r0).astype(np.int64) * W + cc
    gnew = fill[cc]
    log('(1) the gap\'s water made land: %d cells (%d columns without a dry cell south: left)' %
        (len(gcells), int((gw.any(axis=0) & ~have).sum())))
    # (2) the false bodies
    with np.load(BAKE + '.waterclean-undo.npz') as u:
        cells, oldc = u['cells'], u['oldc']
    zz = cells // W
    inb = (zz >= r0) & (zz < r1)
    cells, oldc = cells[inb], oldc[inb]
    o = np.argsort(cells)
    cells, oldc = cells[o], oldc[o]
    cr, cc2 = cells // W - r0, cells % W
    cur = strip[cr, cc2]
    l2w = ((oldc >> 4) != kWater) & ((cur >> 4) == kWater)
    gap = bad[cr, cc2]
    cl = lab[cr, cc2]
    del lab
    tot = np.bincount(cl[l2w], minlength=nb)
    ing = np.bincount(cl[l2w & gap], minlength=nb)
    false_ = np.nonzero((tot > 0) & (ing > kGapShare * tot) & ~real)[0]
    false_ = false_[false_ > 0]
    for b in false_[np.argsort(-tot[false_])][:12]:
        sel = cl == b
        log('  false body %d: %d land-made-water cells, %.0f%% in the gap, x %d..%d' %
            (b, tot[b], 100.0 * ing[b] / tot[b], int(cc2[sel].min()) - W // 2, int(cc2[sel].max()) - W // 2))
    log('(2) water bodies in the strip: %d; with water_clean land: %d; false: %d' % (n, int((tot > 0).sum()), len(false_)))
    take = np.isin(cl, false_) & (cl > 0)
    wcells, woldc = cells[take], oldc[take]
    # the shore sand painted round them
    mask = np.zeros(bad.shape, bool)
    mask[wcells // W - r0, wcells % W] = True
    mask = ndimage.binary_dilation(mask, iterations=kSandM)
    with np.load(BAKE + '.shoresand-undo.npz') as u:
        sc, so = u['cells'], u['old']
    sz = sc // W
    sin = (sz >= r0) & (sz < r1)
    sc, so = sc[sin], so[sin]
    near = mask[sc // W - r0, sc % W]
    sc, so = sc[near], so[near]
    # one value per cell, the later rule winning: the gap's fill, then the bodies' old cover, then the sand's
    allc = np.concatenate([gcells, wcells, sc])
    allv = np.concatenate([gnew, woldc, so])
    order = np.arange(len(allc))
    _, first_from_end = np.unique(allc[::-1], return_index=True)
    keep = len(allc) - 1 - first_from_end
    allc, allv = allc[keep], allv[keep]
    log('(2) cells back to their old cover: %d; shore sand round them: %d -> %d cells written in all' %
        (len(wcells), len(sc), len(allc)))
    return allc, allv


def run(dry):
    if not dry and BS.game_running():
        sys.exit('border_water_fix: the game is running -- close it first.')
    if os.path.exists(BS.UNDO):
        sys.exit('border_water_fix: border_seam is applied -- the gap is read off the heights it replaces: '
                 'border_seam --undo first')
    if not dry and os.path.exists(UNDO):
        sys.exit('border_water_fix: already applied -- --undo first')
    dem = np.memmap(BAKE + '.vbdem', np.float32, 'r', 104, (W, W))
    cov = np.memmap(BAKE + '.vbcov', np.uint8, 'r' if dry else 'r+', 210, (2, W, W))
    cells, vals = pick(dem, cov)
    if dry:
        log('(dry) nothing written')
        return
    flat = cov[0].reshape(-1)
    np.savez(UNDO, cells=cells, curc=np.asarray(flat[cells]))
    flat[cells] = vals
    cov.flush()
    del cov, flat, dem
    log('written (%d cells); run border_seam next (it rebuilds the tiles)' % len(cells))


def undo():
    if BS.game_running():
        sys.exit('border_water_fix: the game is running -- close it first.')
    with np.load(UNDO) as u:
        cells, curc = u['cells'], u['curc']
    cov = np.memmap(BAKE + '.vbcov', np.uint8, 'r+', 210, (2, W, W))
    cov[0].reshape(-1)[cells] = curc
    cov.flush()
    del cov
    os.rename(UNDO, UNDO + time.strftime('.used-%H%M%S'))
    log('border_water_fix: undone -- rebuilding the tiles')
    retile()


if __name__ == '__main__':
    if '--undo' in sys.argv:
        undo()
    else:
        run('--dry' in sys.argv)
