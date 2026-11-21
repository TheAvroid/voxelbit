"""SAND FROM THE WATER UP TO THE TREES (user 2026-11-17, Diablo Lake from the air: "on north cacades the beaches are wrong
looking: make them sandy up to the tree shoreline").

    py -3 tools/shore_sand.py --place diablo --km 50 [--dry-run] [--preview X0 Z0 X1 Z1]
    py -3 tools/shore_sand.py --place diablo --km 50 --undo

PAINT ONLY -- the ground's shape is not touched (11-13 the user had beaches.py's cut banks taken out: "remove the beaches",
"restore the terrain how it was"). The bare strip a lake leaves between its water and the first trees -- grey forest
floor, dry grass, gravel in the photo's classes -- becomes cover class 9, the beach (ClipGround: fam Sand, smooth, no
blade, no stone; TraceGround's sand), and nothing past it:

- THE TREE LINE is the baked crowns themselves (.vbtrees, each a disc of its crown radius), closed over gaps narrower
  than 2 x kCloseM so a stand reads as one edge: the sand runs from the water to it and stops.
- only the bank of real water (a body of >= kMinWaterM2 -- not the photo's wet specks in the woods), only land that
  touches it through other sand, within kReachM of the water and kRiseM above its level, not past kMaxSlope (a cliff into
  the lake keeps its rock), never a road (class 12) or a water cell.
- its inland edge frays over the last kFrayM metres by a hash, so it meets the forest floor without a ruled line.

Bushes and loose boulders standing on the new sand are taken out. Every change is kept to undo: <bake>.shoresand-undo.npz
(the cells and their old cover bytes) and <bake>.{vbshrubs,vbboulders}.before-shoresand; --undo puts them back and
rebuilds the .vbtile.
Refuses to run while v1.exe runs (the game streams its ground from the .vbtile this rewrites).
"""
import os, shutil, struct, subprocess, sys
import numpy as np

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from places import P, NAME

KM = int(sys.argv[sys.argv.index('--km') + 1]) if '--km' in sys.argv else P['km']
W = KM * 1000
BAKE = P['dir'] + '/bake/%s%d' % (P['prefix'], KM)
TOOLS = os.path.dirname(os.path.abspath(__file__))
UNDO = BAKE + '.shoresand-undo.npz'
TILE, PAD = 2000, 400   # (the pad > the reach: a tile sees every way its sand joins the water -- 120 left straight seams)
kMinWaterM2 = 4000      # a lake, a river's reach (cells are 1 m2)
kReachM = 250.0         # the most sand a bank gets, metres from the water (user 11-17: wide shore meadows too -- "just sandy beaches up to the shoreline")
kRiseM = 30.0           # ...and the highest it climbs over the water's level (Diablo's banks: half the open strip is 5+ m up)
kMaxSlope = 1.2         # steeper (~50 deg) keeps its own ground -- a cliff into the lake stays rock
kCloseM = 5             # crowns closer than 2x this are one forest edge
kFrayM = 3.0
kCrownK = 0.8           # a crown's disc on the ground, x its radius (the canopy's outer twigs are not the trunk line)
kOpenSlackM = 15.0      # (see the tree-line test in sand_mask)
kBankM = 60.0           # the bank proper: within this, any open ground to the trees (kRiseM, kMaxSlope)
kFlatRiseM, kFlatSlope = 3.0, 0.2   # past it, only flats this low over the water and this level
kStandM2 = 400         # a stand smaller than this (a lone tree, a pair) stands IN the sand -- it is not the tree line
# THE VALLEY'S OPEN SHORES (user 2026-11-18, a point and an island on Diablo Lake grey gravel and grass to the water's edge:
# "go around north cascades and clean up the beaches ... make the beaches sandy"): no tree line to run up to, so the rule
# below left them. On a lake under kLowLakeM (the valley's reservoirs -- Diablo 367 m, Gorge, Ross 490 m -- not the alpine
# lakes that rule was kept off) a bank kOpenBandM deep, at most kOpenRiseM over the water and gently sloped is sand too
kLowLakeM = 900.0
# THE TREE-LINE RULE (user 2026-11-20 -- standing): on by default; --bank60 gives the old 60 m bank + flats rule
TO_TREES = '--bank60' not in sys.argv
kOpenBandM, kOpenRiseM, kOpenSlope = 45.0, 8.0, 0.6


def log(s):
    print(s, flush=True)


def game_running():
    """The map's .vbtile in use -- a game streaming THIS map (another map's game, a shader warm-up, a test: not). Windows
    will not rename a file another process has open, so a rename there and back is the test (user 2026-11-20: "so I cant
    open ui.bat while you keep working?" -- any v1.exe used to stop every pass)"""
    t = BAKE + '.vbtile'
    if not os.path.exists(t):
        return False
    try:
        os.rename(t, t + '.chk')
        os.rename(t + '.chk', t)
        return False
    except PermissionError:
        return True


def load_pts(path, stride):
    b = open(path, 'rb').read()
    n = struct.unpack('<i', b[8:12])[0]
    return b, np.frombuffer(b[12:12 + 4 * stride * n], np.float32).reshape(n, stride)


def disk(r):
    y, x = np.ogrid[-r:r + 1, -r:r + 1]
    return x * x + y * y <= r * r


def sand_mask(cov, dem, trees, a0, a1, b0, b1, stats):
    """the sand of the tile [a0:a1) x [b0:b1) (rows z, columns x), computed with its pad"""
    from scipy import ndimage
    c = np.asarray(cov[0, a0:a1, b0:b1]) >> 4
    water = c == 5
    if not water.any():
        return None
    wl, wn = ndimage.label(water)
    sizes = np.bincount(wl.ravel())
    big = sizes >= kMinWaterM2
    big[0] = False
    water = big[wl]
    if not water.any():
        return None
    dist, (ni, nj) = ndimage.distance_transform_edt(~water, return_indices=True)
    near = dist <= kReachM
    if not near.any():
        return None
    h = np.asarray(dem[a0:a1, b0:b1], np.float32)
    rise = h - h[ni, nj]
    gz, gx = np.gradient(h)
    slope = np.hypot(gx, gz)
    # THE TREE LINE: every crown's disc on the ground, closed over the gaps between neighbours
    forest = np.zeros(c.shape, bool)
    sel = (trees[:, 0] >= b0 - 8) & (trees[:, 0] < b1 + 8) & (trees[:, 1] >= a0 - 8) & (trees[:, 1] < a1 + 8)
    t = trees[sel]
    if len(t):
        ti = np.floor(t[:, 0]).astype(np.int64) - b0
        tj = np.floor(t[:, 1]).astype(np.int64) - a0
        tr = np.clip(t[:, 3] * kCrownK, 1.0, 7.0)
        R = int(np.ceil(tr.max()))
        for dy in range(-R, R + 1):
            for dx in range(-R, R + 1):
                dd = dx * dx + dy * dy
                k = dd <= tr * tr
                ii, jj = ti[k] + dx, tj[k] + dy
                ok = (ii >= 0) & (ii < c.shape[1]) & (jj >= 0) & (jj < c.shape[0])
                forest[jj[ok], ii[ok]] = True
    forest = ndimage.binary_closing(forest, structure=disk(kCloseM), border_value=0)
    fl, fn = ndimage.label(forest)
    if fn:
        fs = np.bincount(fl.ravel())
        keep = fs >= kStandM2
        keep[0] = False
        forest = keep[fl]
    cand = (c != 5) & near & (rise <= kRiseM) & (slope <= kMaxSlope) & (c != 12) & (~forest)
    # the inland edge frayed: a cell's own reach up to kFrayM short, by a hash of its world cell
    fr = ((np.arange(a0, a1)[:, None].astype(np.int64) * 73856093) ^ (np.arange(b0, b1)[None, :].astype(np.int64) * 19349663))
    fr = ((fr ^ (fr >> 13)) & 1023).astype(np.float32) / 1023.0
    fdist = ndimage.distance_transform_edt(~forest) if forest.any() else np.full(c.shape, 1e9, np.float32)
    cand &= ~((fdist <= kFrayM) & (fr < 0.5 * (1.0 - fdist / kFrayM)))
    cand &= dist <= kReachM - kFrayM * fr
    openShore = cand & (h[ni, nj] < kLowLakeM) & (dist <= kOpenBandM - kFrayM * fr) & (rise <= kOpenRiseM) & (slope <= kOpenSlope)
    # ...PAST THE BANK, ONLY THE FLATS AT THE WATER'S LEVEL (the 250 m reach on its own spread round blobs of sand up open
    # alpine slopes): beyond kBankM a cell is sand only kFlatRiseM or less over the water and nearly level -- a delta's or
    # a shore meadow's flat, as the user's photo (11-17: a wide meadow left grass between the lake and the trees)
    # ...ALL THE WAY TO THE TREE LINE (user 2026-11-20, a grass band left between Ross Lake's sand and its forest: "make it a
    # rule to have sandy beaches up to the tree shore line"): the kBankM limit and the flats-only rule past it are gone --
    # any open ground within kReachM, kRiseM and kMaxSlope whose way on to the forest's edge ends within reach (below) is sand
    if not TO_TREES:
        cand &= (dist <= kBankM) | ((rise <= kFlatRiseM) & (slope <= kFlatSlope))
    # ...AND ONLY WHERE THERE IS A TREE LINE TO RUN UP TO (the first full run: 11 km2, a third of it ringing the alpine
    # lakes over 1000 m, where no tree stopped it and every talus shore went sand out to kReachM): a cell's way on to the
    # forest's edge must end within reach of the water
    # (the bank's own sand needs trees within kBankM + slack of the water -- an open alpine lake keeps its shore; only a
    #  flat at the water's level may run the whole kReachM to a tree line)
    flat = (rise <= kFlatRiseM) & (slope <= kFlatSlope)
    if TO_TREES:
        cand &= dist + fdist <= kReachM + kOpenSlackM
    else:
        cand &= (dist + fdist <= kBankM + kOpenSlackM) | (flat & (dist + fdist <= kReachM + kOpenSlackM))
    cand |= openShore
    # ...only what touches the water through other sand
    lab, n = ndimage.label(cand | water)
    touch = np.zeros(n + 1, bool)
    touch[np.unique(lab[water])] = True
    m = cand & touch[lab]
    stats['was'] += np.bincount(c[m].ravel(), minlength=16)
    return m


def run(dry, preview):
    from scipy import ndimage  # noqa: F401  (fail early if missing)
    if not dry and game_running():
        sys.exit('shore_sand: the game is running -- it streams this map from the .vbtile this rewrites. Close it first.')
    if not dry and os.path.exists(UNDO):
        sys.exit('shore_sand: already applied (%s) -- --undo first to run it again' % UNDO)
    cov = np.memmap(BAKE + '.vbcov', np.uint8, 'r' if dry else 'r+', 210, (2, W, W))
    dem = np.memmap(BAKE + '.vbdem', np.float32, 'r', 104, (W, W))
    _, trees = load_pts(BAKE + '.vbtrees', 4)
    log('shore_sand: %s %d km, %d crowns' % (NAME, KM, len(trees)))
    stats = {'was': np.zeros(16, np.int64)}
    cells, old = [], []
    x0, z0, x1, z1 = preview if preview else (0, 0, W, W)
    for j0 in range(0, W, TILE):
        if j0 + TILE <= z0 or j0 >= z1:
            continue
        for i0 in range(0, W, TILE):
            if i0 + TILE <= x0 or i0 >= x1:
                continue
            a0, b0 = max(0, j0 - PAD), max(0, i0 - PAD)
            a1, b1 = min(W, j0 + TILE + PAD), min(W, i0 + TILE + PAD)
            m = sand_mask(cov, dem, trees, a0, a1, b0, b1, stats)
            if m is None:
                continue
            ja, ia = j0 - a0, i0 - b0
            core = m[ja:ja + min(TILE, W - j0), ia:ia + min(TILE, W - i0)]
            jj, ii = np.nonzero(core)
            if not len(jj):
                continue
            flat = (jj.astype(np.int64) + j0) * W + (ii.astype(np.int64) + i0)
            blk = np.asarray(cov[0, j0:j0 + core.shape[0], i0:i0 + core.shape[1]])
            ob = blk[jj, ii]
            cells.append(flat)
            old.append(ob)
            if not dry:
                nb = blk.copy()
                nb[jj, ii] = np.uint8(9 << 4) | (ob & 15)
                cov[0, j0:j0 + core.shape[0], i0:i0 + core.shape[1]] = nb
        log('  row %d/%d: %d cells so far' % (j0 // TILE + 1, (W + TILE - 1) // TILE, sum(len(c) for c in cells)))
    cells = np.concatenate(cells) if cells else np.zeros(0, np.int64)
    old = np.concatenate(old) if old else np.zeros(0, np.uint8)
    was = stats['was']
    log('shore_sand: %d cells of sand (%.2f km2); they were: %s' % (
        len(cells), len(cells) / 1e6, ', '.join('class %d %.0f%%' % (k, 100.0 * was[k] / max(1, was.sum())) for k in range(16) if was[k])))
    if dry:
        return cells, old
    np.savez(UNDO, cells=cells, old=old)
    cov.flush()
    del cov
    sand = set()  # (membership by flat index, for the plants)
    cs = np.sort(cells)

    def on_sand(i, j):
        f = np.clip(j, 0, W - 1).astype(np.int64) * W + np.clip(i, 0, W - 1).astype(np.int64)
        k = np.searchsorted(cs, f)
        k = np.minimum(k, len(cs) - 1)
        return cs[k] == f if len(cs) else np.zeros(len(f), bool)

    for ext, stride, offset in (('.vbshrubs', 4, 0.0), ('.vbboulders', 8, W / 2)):
        p = BAKE + ext
        if not os.path.exists(p):
            continue
        b, a = load_pts(p, stride)
        on = on_sand(np.floor(a[:, 0] + offset), np.floor(a[:, 1] + offset))
        if not os.path.exists(p + '.before-shoresand'):
            shutil.copyfile(p, p + '.before-shoresand')
        k = a[~on]
        with open(p + '.part', 'wb') as f:
            f.write(b[:8] + struct.pack('<i', len(k)) + k.tobytes())
        os.replace(p + '.part', p)
        log('  %s: %d of %d off the sand' % (ext, int(on.sum()), len(a)))
    retile()
    return cells, old


def retile():
    # (no 5 GB copy of the old .vbtile: it is made from the .vbdem + .vbcov alone, so the undo rebuilds it the same way)
    r = subprocess.run([os.path.join(TOOLS, 'vbtiles.exe'), BAKE + '.vbdem', BAKE + '.vbcov', BAKE + '.vbtile.part'],
                       capture_output=True, text=True)
    log('vbtiles exit %d %s' % (r.returncode, (r.stdout.strip().splitlines() or [''])[-1]))
    if r.returncode:
        sys.exit(r.stderr[-2000:])
    os.replace(BAKE + '.vbtile.part', BAKE + '.vbtile')


def undo():
    if game_running():
        sys.exit('shore_sand: the game is running -- close it first.')
    with np.load(UNDO) as u:   # (closed again before the os.remove below -- Windows will not delete an open file)
        cells, old = u['cells'], u['old']
    cov = np.memmap(BAKE + '.vbcov', np.uint8, 'r+', 210, (2, W, W))
    flat = cov[0].reshape(-1)
    flat[cells] = old
    cov.flush()
    del flat, cov
    for ext in ('.vbshrubs', '.vbboulders'):
        if os.path.exists(BAKE + ext + '.before-shoresand'):
            os.replace(BAKE + ext + '.before-shoresand', BAKE + ext)
    os.remove(UNDO)
    log('shore_sand: undone (%d cells back)' % len(cells))
    retile()


def save_preview(cells_old, box, path):
    """the box before | after, top-down: cover classes by colour, the sand yellow"""
    from PIL import Image
    cells, _ = cells_old
    x0, z0, x1, z1 = box
    cov = np.memmap(BAKE + '.vbcov', np.uint8, 'r', 210, (2, W, W))
    c = (np.asarray(cov[0, z0:z1, x0:x1]) >> 4).astype(np.int64)
    pal = np.array([[60, 60, 60], [46, 74, 40], [120, 150, 70], [140, 140, 140], [200, 200, 200], [30, 90, 120],
                    [150, 130, 110], [170, 160, 90], [90, 110, 60], [235, 215, 160], [80, 80, 80], [80, 80, 80],
                    [40, 40, 40], [80, 80, 80], [80, 80, 80], [80, 80, 80]], np.uint8)
    img = pal[c]
    # the crowns, dark green dots
    _, trees = load_pts(BAKE + '.vbtrees', 4)
    s = (trees[:, 0] >= x0) & (trees[:, 0] < x1) & (trees[:, 1] >= z0) & (trees[:, 1] < z1)
    ti = (trees[s, 0] - x0).astype(int)
    tj = (trees[s, 1] - z0).astype(int)
    img[tj, ti] = (20, 50, 20)
    after = img.copy()
    fz, fx = cells // W, cells % W
    k = (fx >= x0) & (fx < x1) & (fz >= z0) & (fz < z1)
    after[fz[k] - z0, fx[k] - x0] = (235, 215, 160)
    out = np.concatenate([img, np.full((img.shape[0], 8, 3), 255, np.uint8), after], 1)
    Image.fromarray(out).save(path)
    log('preview -> %s' % path)


if __name__ == '__main__':
    if '--undo' in sys.argv:
        undo()
        sys.exit(0)
    pv = None
    if '--preview' in sys.argv:
        k = sys.argv.index('--preview')
        pv = tuple(int(v) for v in sys.argv[k + 1:k + 5])
    dry = '--dry-run' in sys.argv
    co = run(dry, pv)
    if pv:
        save_preview(co, pv, sys.argv[sys.argv.index('--out') + 1] if '--out' in sys.argv else BAKE + '.shoresand-preview.png')
