"""THE BLOCK'S GAME FILES, once its lidar is in (user 2026-10-23: the 60 km Tahoe -- "are you going to continue even
after you downloaded all the lidar?": the steps after the lidar run on their own, overnight).

    python tools/tahoe_finish.py --km 60 [--now]

Waits for the lidar run (source/places/tahoe100/lidar{KM}.log: "run done"; --now does not wait), then, each step
skipped when its output is already there (it resumes):
  1. the ground: tools/tahoe_sections.py assemble --km K -- the sections into bake/tahoe{K}.vbdem/.vbcov/.vbndvi, the
     towns made wild ground (tools/naturalize.py), the packed .vbtile;
  2. the trees and shrubs: tahoe40's own (as shipped) + every ring window's, in this block's metres
     (tahoe100_lidar.merge_trees) -> bake/tahoe{K}.vbtrees / .vbshrubs;
  3. the rocks: the ring windows' .vbrock -> one VBROCKS1 on tahoe40's own 128 m tile lattice (tools/rock2tiles,
     origin -20000 - 128 n), tahoe40.vbrocks laid in under it (the higher rock a cell), and every rock cell in a town
     dropped (naturalize.dev_at -- roofs, cars and walls read as rock) -> bake/tahoe{K}.vbrocks; tools/rock2boulders
     parts it -> .vbboulders + .vboutcrops; tools/vbpack packs the outcrops;
  4. the lake bed and the species map beside them: tahoe40.vbbed(.coarse) (world metres round the same middle) and
     bake/tahoe100.vbevt (the 100 km LANDFIRE grid, world metres) as tahoe{K}.vbbed / .vbevt;
  5. bake/tahoe{K}.finish.done.
NOT installed: the files stay in source/places/tahoe100/bake until they are copied into engine/assets/dem and the
launchers are pointed at them (by hand -- the user's game may be running).
"""
import os, shutil, struct, subprocess, sys, time
import numpy as np

TOOLS = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, TOOLS)
from places import P, TAHOE, NAME as P_NAME   # (--place NAME, tools/places.py)
KM = int(sys.argv[sys.argv.index('--km') + 1]) if '--km' in sys.argv else P['km']
PLACE = P['dir']
# --tag T: build as bake/tahoe{K}{T}.* -- a rebuild beside the installed files (hard links to bake/tahoe{K}.*), never
# into them while the game has them open (user 2026-10-24: the farm circles, rebuilt with the game running)
TAG = sys.argv[sys.argv.index('--tag') + 1] if '--tag' in sys.argv else ''
BAKE = PLACE + '/bake/%s%d%s' % (P['prefix'], KM, TAG)
T40 = 'C:/voxelbit/engine/assets/dem/tahoe40'
CE, CN = P['ce'], P['cn']
TC, CELL = 256, P.get('rock_cell', 0.5)  # rock2tiles' tile: 256 cells of 0.5 m = 128 m (a place's rock_cell: 0.25 -> 64 m)
TILE_M = TC * CELL


def log(msg):
    print('[%s] %s' % (time.strftime('%H:%M'), msg), flush=True)


def run(args, logname):
    t0 = time.time()
    with open(PLACE + '/' + logname, 'w') as f:
        r = subprocess.run(args, stdout=f, stderr=subprocess.STDOUT, creationflags=0x00004000)
    log('%s: exit %d in %.0f min' % (os.path.basename(args[0]) if not args[0].endswith('python.exe') else ' '.join(args[1:3]),
                                     r.returncode, (time.time() - t0) / 60))
    if r.returncode != 0:
        sys.exit('stopped: see %s/%s' % (PLACE, logname))


def ground():
    if os.path.exists(BAKE + '.vbtile') and os.path.exists(BAKE + '.vbcov'):
        log('ground: already assembled')
        return
    run([sys.executable, os.path.join(TOOLS, 'tahoe_sections.py'), 'assemble', '--km', str(KM), '--place', P_NAME] +
        (['--tag', TAG] if TAG else []),
        'finish_assemble%d%s.log' % (KM, TAG))


def patch40_km():
    """tahoe40's EMPTY km (the 10-24 progress map: no lidar tree or shrub on land -- its east edge), as a set of
    (i, j) km of THIS block: fewer than 50 trees + shrubs on a km that is over half land."""
    import tahoe100_lidar as L
    def recs(p):
        b = open(p, 'rb').read()
        k = struct.unpack('<i', b[8:12])[0]
        return np.frombuffer(b[12:12 + 16 * k], np.float32).reshape(k, 4)
    H = np.zeros((40, 40))
    for f in ('.vbtrees', '.vbshrubs'):
        a = recs(T40 + f)
        np.add.at(H, ((a[:, 1] // 1000).astype(int).clip(0, 39), (a[:, 0] // 1000).astype(int).clip(0, 39)), 1)
    cov = np.memmap(T40 + '.vbcov', np.uint8, 'r', 210, (40000, 40000))
    out = set()
    for j in range(40):
        land = ((np.asarray(cov[j * 1000:(j + 1) * 1000:20, ::20]) >> 4) != 5).reshape(50, 40, 50).mean((0, 2))
        for i in range(40):
            if land[i] > 0.5 and H[j, i] < 50:
                out.add((i + int(L.T40_E0 - L.E0) // 1000, j + int(L.N1 - L.T40_N1) // 1000))
    return out


def patch40():
    """THE HOLES IN TAHOE40 (tools/tahoe_redo_empty.py --patch40 baked their squares' windows): their trees and shrubs
    laid on its empty km only -- where it has its own, its own stand."""
    import tahoe100_lidar as L
    import tahoe_redo_empty as R
    kms = patch40_km()
    grid = np.zeros((L.KM, L.KM), bool)
    for i, j in kms:
        grid[j, i] = True
    for fname, dst in (('trees.vbtrees', BAKE + '.vbtrees'), ('shrubs.vbtrees', BAKE + '.vbshrubs')):
        b = open(dst, 'rb').read()
        k = struct.unpack('<i', b[8:12])[0]
        base = np.frombuffer(b[12:12 + 16 * k], np.float32).reshape(k, 4)
        add = []
        for i, j, ce, cn in L.windows():
            name = 'win_%d_%d' % (i, j)
            p = os.path.join(L.WORK, name, fname)
            if name not in R.PATCH40 or not os.path.exists(p):
                continue
            w = open(p, 'rb').read()
            n = struct.unpack('<i', w[8:12])[0]
            a = np.frombuffer(w[12:12 + 16 * n], np.float32).reshape(n, 4).copy()
            a[:, 0] += (ce - L.PAD) - L.E0
            a[:, 1] += L.N1 - (cn + L.PAD)
            ki = (a[:, 0] // 1000).astype(int).clip(0, L.KM - 1)
            kj = (a[:, 1] // 1000).astype(int).clip(0, L.KM - 1)
            keep = grid[kj, ki]
            add.append(a[keep])
        if add:
            allr = np.concatenate([base] + add)
            with open(dst, 'wb') as f:
                f.write(b'VBTREE1\0' + struct.pack('<i', len(allr)) + allr.tobytes())
            log('patch40: %d %s laid on %d of tahoe40\'s empty km' % (sum(len(x) for x in add), fname.split('.')[0], len(kms)))


def trees():
    # (a re-fetch of empty windows still running -- tools/tahoe_redo_empty.py -- is waited out: its windows' trees
    #  and rocks belong in this merge)
    lg = PLACE + '/redo%d.log' % KM
    while os.path.exists(lg) and 'redo done' not in open(lg, errors='replace').read():
        time.sleep(60)
    if os.path.exists(BAKE + '.vbtrees') and os.path.exists(BAKE + '.vbshrubs'):
        log('trees: already merged')
        return
    import tahoe100_lidar as L   # (reads --km and --place from sys.argv: the same block)
    nt = L.merge_trees('trees.vbtrees', BAKE + '.vbtrees', T40 + '.vbtrees' if TAHOE else None)
    ns = L.merge_trees('shrubs.vbtrees', BAKE + '.vbshrubs', T40 + '.vbshrubs' if TAHOE else None)
    log('trees: %d trees, %d shrubs' % (nt, ns))
    # ...AND META'S CROWNS WHERE NO LIDAR FLEW (tools/meta_canopy.py, 2026-11-12): block metres like the merge's own;
    # meta_canopy already left out everything within 20 m of a lidar tile, so nothing is doubled
    mt = BAKE + '.metatrees'
    if os.path.exists(mt):
        m = open(mt, 'rb').read()
        k = struct.unpack('<i', m[8:12])[0]
        b = open(BAKE + '.vbtrees', 'rb').read()
        n0 = struct.unpack('<i', b[8:12])[0]
        with open(BAKE + '.vbtrees', 'wb') as f:
            f.write(b'VBTREE1\0' + struct.pack('<i', n0 + k) + b[12:12 + 16 * n0] + m[12:12 + 16 * k])
        log('trees: + %d from Meta\'s canopy height map where no lidar flew (%d in all)' % (k, n0 + k))
    # ...AND NONE ON A CLIFF FACE (user 2026-11-12, a North Cascades wall with firs standing on it: "remove the trees from
    # really steep edges"): a place's max_tree_slope -- a tree or shrub whose foot's ground (the 1 m .vbdem, +-2 m) is
    # steeper than it goes; a ledge ~4 m wide keeps its own
    if P.get('max_tree_slope'):
        dem = np.memmap(BAKE + '.vbdem', np.float32, 'r', 104, (L.W, L.W))
        for ext in ('.vbtrees', '.vbshrubs'):
            b = open(BAKE + ext, 'rb').read()
            n = struct.unpack('<i', b[8:12])[0]
            a = np.frombuffer(b[12:12 + 16 * n], np.float32).reshape(n, 4)
            i = np.clip(a[:, 0].astype(np.int64), 2, L.W - 3)
            j = np.clip(a[:, 1].astype(np.int64), 2, L.W - 3)
            gx = (np.asarray(dem[j, i + 2]) - np.asarray(dem[j, i - 2])) / 4.0
            gz = (np.asarray(dem[j + 2, i]) - np.asarray(dem[j - 2, i])) / 4.0
            keep = np.hypot(gx, gz) <= float(P['max_tree_slope'])
            k = a[keep]
            with open(BAKE + ext, 'wb') as f:
                f.write(b'VBTREE1\0' + struct.pack('<i', len(k)) + k.tobytes())
            log('trees: %s -- %d of %d off faces steeper than %.2f (max_tree_slope)' % (ext, n - len(k), n, P['max_tree_slope']))
        del dem
    if TAHOE:
        patch40()
    # PLANTED TREES OUT (user 2026-10-24, the raw Earth: Carson Valley's windbreaks stood in straight rows): every tree
    # on the ring's farm land and valley floors and in the Great Basin side's towns (naturalize.planted_at), the river's
    # own riparian woods kept. The shrubs stay (the valleys' sagebrush is theirs).
    if P.get('city'):   # (a CITY keeps its street and park trees -- they are the city's, not a farm's windbreak)
        log('trees: a city -- its planted trees kept')
        return
    # ...AND A DESERT THAT ASKS (keep_planted -- the Superstitions, 2026-11-23: the rule took 278,280 of 818,194 crowns, a
    #  third -- LANDFIRE's 30 m road cells (7299, 7.9% of the square) and Gold Canyon's edge: saguaros by the trails and
    #  washes, desert plants on any crown there)
    if P.get('keep_planted'):
        log('trees: keep_planted -- every crown kept (no farm or town rule)')
        return
    import naturalize
    naturalize.set_dem(BAKE + '.vbdem')
    b = open(BAKE + '.vbtrees', 'rb').read()
    n = struct.unpack('<i', b[8:12])[0]
    a = np.frombuffer(b[12:12 + 16 * n], np.float32).reshape(n, 4)
    W = KM * 1000
    E, N = (CE - W / 2) + a[:, 0].astype(np.float64), (CN + W / 2) - a[:, 1].astype(np.float64)
    drop = np.zeros(n, bool)
    for k0 in range(0, n, 2_000_000):
        k1 = min(n, k0 + 2_000_000)
        drop[k0:k1] = naturalize.planted_at(E[k0:k1], N[k0:k1])
    keep = a[~drop]
    with open(BAKE + '.vbtrees', 'wb') as f:
        f.write(b'VBTREE1\0' + struct.pack('<i', len(keep)) + keep.tobytes())
    log('trees: %d planted trees dropped (farm land, valley floors, desert towns), %d kept' % (int(drop.sum()), len(keep)))
    if TAHOE:
        revegetate()


# -- THE OLD FIELDS PLANTED AGAIN, FROM REAL LIDAR (user 2026-10-24, Carson Valley: "theres literally nothing here" ->
# "Copy real lidar"): the valley floors naturalize lays as the valley (the farms, towns, ditches, ponds) had only the
# farms' lidar -- nothing natural to keep. Each 60 m tile of them takes a real 60 m tile of lidar plants, turned and
# mirrored at random: the RIVER'S OWN willows and cottonwoods (LANDFIRE riparian near a lake or river, off the valleys)
# on the floodplain, the GREAT BASIN'S SAGEBRUSH (its sagebrush types below 1,650 m, east of the middle, far from any
# town) everywhere else -- their real positions, sizes and spacing, moved. What lands is kept by the ground naturalize
# drew there: all of it on the dry sagebrush ground, a few plants on bare ground and meadow, none in water.
REVEG_TILE = 60.0
SAGE_CODES = (7080, 7124, 7125, 7126, 7127)
DRY, BARE, MEADOW, WATER = 7, 6, 2, 5


def revegetate():
    import naturalize
    W = KM * 1000
    E0B, N1B = CE - W / 2, CN + W / 2
    naturalize.set_dem(BAKE + '.vbdem')
    ev = naturalize.evt()
    b = open(naturalize.EVT, 'rb').read()
    ew, eh, ex0, ez0, ec = struct.unpack('<ii3f', b[8:28])
    g = np.frombuffer(b[28:28 + 2 * ew * eh], np.int16).reshape(eh, ew)
    dem = np.memmap(BAKE + '.vbdem', np.float32, 'r', 104, (W, W))
    cov = np.memmap(BAKE + '.vbcov', np.uint8, 'r', 210, (2, W, W))

    def code(E, N):
        i = np.clip(((E - CE - ex0) / ec).astype(np.int64), 0, ew - 1)
        j = np.clip(((CN - N - ez0) / ec).astype(np.int64), 0, eh - 1)
        return g[j, i]

    def px(E, N):
        return (np.clip((E - E0B).astype(np.int64), 0, W - 1), np.clip((N1B - N).astype(np.int64), 0, W - 1))

    def target(E, N):
        return naturalize.in_ring(E, N) & naturalize.valley_at(E, N)

    def donor(kind, E, N):
        ok = naturalize.in_ring(E, N) & ~naturalize.valley_at(E, N) & naturalize.wild_at(E, N)
        if kind == 'sage':
            x, z = px(E, N)
            ok &= np.isin(code(E, N), SAGE_CODES) & ((E - CE) > 10000.0) & (np.asarray(dem[z, x]) < 1650.0)
        else:
            ok &= naturalize.grid_at(10, E, N)
        return ok

    def load(p):
        bb = open(p, 'rb').read()
        n = struct.unpack('<i', bb[8:12])[0]
        return np.frombuffer(bb[12:12 + 16 * n], np.float32).reshape(n, 4).copy()

    lay = {'trees': load(BAKE + '.vbtrees'), 'shrubs': load(BAKE + '.vbshrubs')}
    T = REVEG_TILE
    # the donor tiles: every 60 m tile whose centre and four corners are donor ground of its kind
    tiles = {}
    for kind in ('sage', 'rip'):
        cand = set()
        for name, a in lay.items():
            E, N = E0B + a[:, 0].astype(np.float64), N1B - a[:, 1].astype(np.float64)
            m = donor(kind, E, N)
            cand |= set(zip((E[m] // T).astype(np.int64).tolist(), (N[m] // T).astype(np.int64).tolist()))
        cand = np.array(sorted(cand), np.int64).reshape(-1, 2)
        good = np.ones(len(cand), bool)
        for fx, fy in ((0.5, 0.5), (0.02, 0.02), (0.98, 0.02), (0.02, 0.98), (0.98, 0.98)):
            good &= donor(kind, (cand[:, 0] + fx) * T, (cand[:, 1] + fy) * T)
        tiles[kind] = cand[good]
        log('revegetate: %d donor tiles of %s' % (len(tiles[kind]), 'sagebrush' if kind == 'sage' else 'river woods'))
    # each layer's records by tile
    byTile = {}
    for name, a in lay.items():
        E, N = E0B + a[:, 0].astype(np.float64), N1B - a[:, 1].astype(np.float64)
        key = (E // T).astype(np.int64) * 1000003 + (N // T).astype(np.int64)
        order = np.argsort(key, kind='stable')
        ks = key[order]
        byTile[name] = (order, ks)
    orig = dict(lay)   # (the donors are read from these: byTile's order indexes them)
    # the target tiles, and what is there now: the shrubs on the old fields go (the fields' own, the ditch rows')
    S = lay['shrubs']
    SE, SN = E0B + S[:, 0].astype(np.float64), N1B - S[:, 1].astype(np.float64)
    gone = target(SE, SN)
    lay['shrubs'] = S[~gone]
    gx, gy = np.meshgrid(np.arange(int(E0B // T), int((E0B + W) // T) + 1), np.arange(int((N1B - W) // T), int(N1B // T) + 1))
    gx, gy = gx.ravel(), gy.ravel()
    hit = np.zeros(len(gx), bool)
    for fx, fy in ((0.5, 0.5), (0.02, 0.02), (0.98, 0.02), (0.02, 0.98), (0.98, 0.98)):
        hit |= target((gx + fx) * T, (gy + fy) * T)
    gx, gy = gx[hit], gy[hit]
    # (the river woods only ALONG THE CHANNELS -- within ~90 m of a real lake's or river's water, or touching LANDFIRE's
    #  riparian: the first cut gave the whole 600 m floodplain the woods' tiles, 850,000 cottonwoods over 59 km2 where
    #  the valley had wet meadow with willows down its sloughs)
    cx, cy = (gx + 0.5) * T, (gy + 0.5) * T
    flood = naturalize.field_at(4, cx, cy) > 0.3
    for dx, dy in ((0, 0), (T, 0), (-T, 0), (0, T), (0, -T)):
        flood |= naturalize.grid_at(10, cx + dx, cy + dy)
    log('revegetate: %d field tiles (%.0f km2), %d of them on the floodplain; %d field shrubs cleared' %
        (len(gx), len(gx) * T * T / 1e6, int(flood.sum()), int(gone.sum())))
    rng = np.random.default_rng(20261024)
    added = {'trees': [], 'shrubs': []}
    for t in range(len(gx)):
        kind = 'rip' if flood[t] and len(tiles['rip']) else 'sage'
        src = tiles[kind][rng.integers(len(tiles[kind]))]
        rot, mir = int(rng.integers(4)), bool(rng.integers(2))
        for name in ('trees', 'shrubs'):
            order, ks = byTile[name]
            k = src[0] * 1000003 + src[1]
            lo, hi = np.searchsorted(ks, k), np.searchsorted(ks, k, side='right')
            if hi <= lo:
                continue
            r = orig[name][order[lo:hi]]
            u = (E0B + r[:, 0].astype(np.float64)) - src[0] * T   # metres east in the donor tile
            v = (N1B - r[:, 1].astype(np.float64)) - src[1] * T   # metres north
            if mir:
                u = T - u
            for _ in range(rot):
                u, v = v, T - u
            E, N = gx[t] * T + u, gy[t] * T + v
            out = r.copy()
            out[:, 0], out[:, 1] = (E - E0B).astype(np.float32), (N1B - N).astype(np.float32)
            added[name].append((out, E, N, kind))
    for name in ('trees', 'shrubs'):
        if not added[name]:
            continue
        recs = np.concatenate([o for o, E, N, k in added[name]])
        E = np.concatenate([E for o, E, N, k in added[name]])
        N = np.concatenate([N for o, E, N, k in added[name]])
        isRip = np.concatenate([np.full(len(o), k == 'rip') for o, E, N, k in added[name]])
        x, z = px(E, N)
        cls = np.asarray(cov[0, z, x]) >> 4 if len(E) else np.zeros(0, np.uint8)
        u = rng.random(len(E))
        keep = target(E, N) & (cls != WATER)
        keep &= isRip | (cls == DRY) | ((cls == BARE) & (u < 0.1)) | ((cls == MEADOW) & (u < 0.15))
        lay[name] = np.concatenate([lay[name], recs[keep]])
        log('revegetate: %d %s copied onto the old fields (%d from the river woods)' % (int(keep.sum()), name,
                                                                                      int((keep & isRip).sum())))
    for name, path in (('trees', BAKE + '.vbtrees'), ('shrubs', BAKE + '.vbshrubs')):
        with open(path, 'wb') as f:
            f.write(b'VBTREE1\0' + struct.pack('<i', len(lay[name])) + lay[name].astype(np.float32).tobytes())


def read_head(path):
    f = open(path, 'rb')
    h = f.read(32)
    assert h[:8] == b'VBROCKS1', path
    x0, z0, cell, tc, tx, ty = struct.unpack('<3f3i', h[8:32])
    off = np.frombuffer(f.read(8 * tx * ty), np.int64)
    return f, x0, z0, cell, tc, tx, ty, off


def read_tile(f, off):
    f.seek(int(off))
    b = f.read(TC * TC * 3)
    return (np.frombuffer(b[:TC * TC * 2], np.uint16).reshape(TC, TC).copy(),
            np.frombuffer(b[TC * TC * 2:], np.uint8).reshape(TC, TC).copy())


def rocks():
    import naturalize
    out = BAKE + '.vbrocks'
    if not TAHOE:
        return rocks_place(naturalize, out)
    # the block on tahoe40's lattice: n tiles out from its -20000 corner, enough to hold the block's half-side
    n = int(np.ceil((KM * 500 - 20000) / TILE_M))
    X0 = -20000.0 - n * TILE_M
    size = 40000.0 + 2 * n * TILE_M   # ...and its far side (tahoe40's 313 tiles reach 64 m past +20000; this covers it)
    ring = PLACE + '/bake/tahoe%d_ring.vbrocks' % KM   # (the ring's own rocks: no tag, nothing in them changes)
    if not os.path.exists(out):
        if not os.path.exists(ring):
            import tahoe100_lidar as L
            import tahoe_redo_empty as R   # (+ tahoe40's patched squares: the max per cell keeps its own rocks)
            ws = [os.path.join(L.WORK, 'win_%d_%d' % (i, j), 'rocks.vbrock') for i, j, ce, cn in L.windows()
                  if not L.inner(ce, cn) or 'win_%d_%d' % (i, j) in R.PATCH40]
            ws = [p for p in ws if os.path.exists(p) and os.path.getsize(p) > 28]
            log('rocks: %d ring windows -> one raster at %.0f, %.0f m wide' % (len(ws), X0, size))
            run([os.path.join(TOOLS, 'rock2tiles.exe'), ring + '.part', '0', '0', str(X0), str(X0), str(size), '5000'] + ws,
                'finish_rock2tiles%d.log' % KM)
            os.replace(ring + '.part', ring)
        fr, rx0, rz0, rcell, rtc, rtx, rty, roff = read_head(ring)
        ft, tx0, tz0, tcell, ttc, ttx, tty, toff = read_head(T40 + '.vbrocks')
        assert rtc == TC and ttc == TC and rcell == CELL and tcell == CELL and rx0 == X0
        sx, sz = int(round((tx0 - rx0) / TILE_M)), int(round((tz0 - rz0) / TILE_M))   # tahoe40's tile (0, 0) in ours
        assert abs((tx0 - rx0) - sx * TILE_M) < 1e-3, 'tahoe40 is off the lattice'
        naturalize.set_dem(BAKE + '.vbdem')   # (the valley floors: the same mask the ground was laid with)
        f, eE, eN, cell = naturalize.evt()[:4]
        offs = np.zeros(rtx * rty, np.int64)
        kept = dropped = 0
        t0 = time.time()
        ii = (np.arange(TC) + 0.5) * CELL
        with open(out + '.part', 'wb') as fo:
            fo.write(b'VBROCKS1' + struct.pack('<3f3i', rx0, rz0, CELL, TC, rtx, rty))
            fo.write(b'\0' * (8 * rtx * rty))
            for ty in range(rty):
                for tx in range(rtx):
                    k = ty * rtx + tx
                    a, b = tx - sx, ty - sz
                    has_t = 0 <= a < ttx and 0 <= b < tty and toff[b * ttx + a] != 0
                    if roff[k] == 0 and not has_t:
                        continue
                    h, e = read_tile(fr, roff[k]) if roff[k] else (np.zeros((TC, TC), np.uint16), np.zeros((TC, TC), np.uint8))
                    if has_t:
                        h2, e2 = read_tile(ft, toff[b * ttx + a])
                        m = h2 > h
                        h[m], e[m] = h2[m], e2[m]
                    # NO TOWNS: a town's rock cells are its roofs, cars and walls (the 30 m map first: most tiles have none)
                    wx0, wz0 = rx0 + tx * TILE_M, rz0 + ty * TILE_M
                    u0, u1 = int((CE + wx0 - eE) / cell) - 2, int((CE + wx0 + TILE_M - eE) / cell) + 3
                    v0, v1 = int((eN - (CN - wz0)) / cell) - 2, int((eN - (CN - wz0 - TILE_M)) / cell) + 3
                    sub = f[max(0, v0):max(0, v1), max(0, u0):max(0, u1)]
                    if sub.size and sub.max() > 0.15:
                        E = CE + wx0 + ii[None, :]
                        N = CN - (wz0 + ii[:, None])
                        dev = naturalize.dev_at(np.broadcast_to(E, (TC, TC)), np.broadcast_to(N, (TC, TC))) & (h > 0)
                        dropped += int(dev.sum())
                        h[dev], e[dev] = 0, 0
                    if not h.any():
                        continue
                    offs[k] = fo.tell()
                    fo.write(h.tobytes())
                    fo.write(e.tobytes())
                    kept += 1
                if ty % 50 == 0:
                    log('rocks: row %d / %d, %d tiles, %d town cells dropped (%.0f min)' % (ty, rty, kept, dropped,
                                                                                           (time.time() - t0) / 60))
            fo.seek(32)
            fo.write(offs.tobytes())
        os.replace(out + '.part', out)
        log('rocks: %d tiles, %d town rock cells dropped -> %s' % (kept, dropped, out))
    if not os.path.exists(BAKE + '.vboutcrops') or not os.path.exists(BAKE + '.vbboulders'):
        run([os.path.join(TOOLS, 'rock2boulders.exe'), out, BAKE + '_split'], 'finish_rock2boulders%d.log' % KM)
        os.replace(BAKE + '_split.vbboulders', BAKE + '.vbboulders')
        run([os.path.join(TOOLS, 'vbpack.exe'), BAKE + '_split.vboutcrops', BAKE + '.vboutcrops'], 'finish_vbpack%d.log' % KM)
        os.remove(BAKE + '_split.vboutcrops')   # (unpacked: nothing reads it -- vbpack's .vboutcrops is the game's)
    log('rocks: boulders and outcrops written')


def rocks_place(naturalize, out):
    """A new place's rocks: its windows' .vbrock on one lattice from the block's corner (no tahoe40 under it), every
    rock cell in a town dropped (naturalize.dev_at), then boulders + outcrops as Tahoe's."""
    import tahoe100_lidar as L
    W = KM * 1000
    if not os.path.exists(out):
        ws = [os.path.join(L.WORK, 'win_%d_%d' % (i, j), 'rocks.vbrock') for i, j, ce, cn in L.windows()]
        ws = [p for p in ws if os.path.exists(p) and os.path.getsize(p) > 28]
        if os.path.exists(out + '.prog') and os.path.exists(out + '.raw'):
            log('rocks: the raw and its town pass picked up where they stopped (%s.prog)' % out)
        else:
            log('rocks: %d windows -> one raster at %.0f, %d m wide' % (len(ws), -W / 2, W))
            run([os.path.join(TOOLS, 'rock2tiles.exe'), out + '.raw', '0', '0', str(-W / 2), str(-W / 2), str(W), '5000'] + ws,
                'finish_rock2tiles%d.log' % KM)
        naturalize.set_dem(BAKE + '.vbdem')
        fr, rx0, rz0, rcell, rtc, rtx, rty, roff = read_head(out + '.raw')
        assert rtc == TC and rcell == CELL
        # a disk that filled under rock2tiles leaves a short raw (its writes fail silently): stop, never ship holes
        need = int(roff.max()) + TC * TC * 3 if roff.any() else 0
        have = os.path.getsize(out + '.raw')
        if have < need:
            fr.close()
            os.remove(out + '.raw')
            raise SystemExit('rocks: raw is short (%d of %d bytes -- disk full?), removed' % (have, need))
        log('rocks: raw %.1f GB, %d tiles' % (have / 1e9, int(np.count_nonzero(roff))))
        fr.close()
        # town cells dropped IN PLACE (user 2026-11-22, the 100 km raw filled the disk: a second copy beside it
        # doubled the peak) -- a tile left empty just loses its offset, the raw then becomes the .vbrocks
        # (user 2026-11-22: the pass ran out of memory at ~87% with the game open -- it saves where it is every 20000
        #  tiles, a rerun goes on from there; the town drop is idempotent, so a tile done twice is the same tile)
        offs = roff.copy()
        kept = dropped = start = 0
        if os.path.exists(out + '.prog'):
            with np.load(out + '.prog', allow_pickle=False) as pr:   # (closed: Windows won't replace an open file)
                offs, kept, dropped, start = pr['offs'].copy(), int(pr['kept']), int(pr['dropped']), int(pr['start'])
            log('rocks: town pass resumed at tile %d' % start)
        ii = (np.arange(TC) + 0.5) * CELL
        ks = np.nonzero(roff)[0]
        with open(out + '.raw', 'r+b') as fo:
            for q in range(start, len(ks)):
                if q > start and q % 20000 == 0:
                    fo.flush()
                    with open(out + '.prog.part', 'wb') as fp:
                        np.savez(fp, offs=offs, kept=kept, dropped=dropped, start=q)
                    os.replace(out + '.prog.part', out + '.prog')
                    log('rocks: town pass %d / %d tiles' % (q, len(ks)))
                k = ks[q]
                h, e = read_tile(fo, roff[k])
                wx0, wz0 = rx0 + (k % rtx) * TILE_M, rz0 + (k // rtx) * TILE_M
                E = np.broadcast_to(CE + wx0 + ii[None, :], (TC, TC))
                N = np.broadcast_to(CN - (wz0 + ii[:, None]), (TC, TC))
                dev = naturalize.dev_at(E, N) & (h > 0)
                if dev.any():
                    dropped += int(dev.sum())
                    h[dev], e[dev] = 0, 0
                    if not h.any():
                        offs[k] = 0
                        continue
                    fo.seek(int(roff[k]))
                    fo.write(h.tobytes())
                    fo.write(e.tobytes())
                kept += 1
            fo.seek(32)
            fo.write(offs.tobytes())
        os.replace(out + '.raw', out)
        if os.path.exists(out + '.prog'):
            os.remove(out + '.prog')
        log('rocks: %d tiles, %d town rock cells dropped -> %s' % (kept, dropped, out))
    if not os.path.exists(BAKE + '.vboutcrops') or not os.path.exists(BAKE + '.vbboulders'):
        # (a rock_cell place -- Sequoia, user 2026-10-29: "implement all 3 bullet points for the rocks": the boulders' own
        #  lidar shapes for the engine's stones (.vbbshapes), and the low wide slabs up to 14 m stood as bodies too)
        extra = ['--shapes', '360', '--slab-len', '14', '--slab-area', '100', '--slab-h', '1.5'] if P.get('rock_cell') else []
        # (max_tall: a "boulder" taller than this times its length is a post the rock rule let through -- dropped, cells and
        #  all -- the Smokies, 2026-11-14: 82% of its 40.9 M, and 5 fps at 50 km)
        if P.get('max_tall'):
            extra += ['--max-tall', str(P['max_tall'])]
        # (user 2026-11-22: the disk filled under vbpack after 79 min of rock2boulders -- its boulders were already in
        #  place and its unpacked outcrops whole, so a rerun packs them instead of splitting every rock again)
        def split_whole():
            # (a disk that filled under rock2boulders leaves its outcrops short -- its writes fail silently, it exits 0:
            #  dia100, 2026-11-22, vbpack "short read at record 1953412" 13 min in)
            p = BAKE + '_split.vboutcrops'
            if not os.path.exists(p):
                return False
            f, *_, o = read_head(p)
            f.close()
            return int(o.max()) < os.path.getsize(p)
        if os.path.exists(BAKE + '.vbboulders') and split_whole() and os.environ.get('V2_FINISH_REBOULDER') != '1':
            log('rocks: boulders kept, the split outcrops packed (rock2boulders not run again)')
        else:
            run([os.path.join(TOOLS, 'rock2boulders.exe'), out, BAKE + '_split'] + extra, 'finish_rock2boulders%d.log' % KM)
            if not split_whole():
                raise SystemExit('rocks: rock2boulders left its outcrops short -- disk full? (%s_split.vboutcrops)' % BAKE)
            os.replace(BAKE + '_split.vbboulders', BAKE + '.vbboulders')
        if os.path.exists(BAKE + '_split.vbbshapes'):
            # (grown_stones: the place wears Tahoe's GROWN stone library, not its own lidar stones -- kept aside as
            #  .vbbshapes.lidar, which the engine does not read. Diablo, user 2026-11-14: "can you replace diablos rocks with
            #  lake tahoes rocks")
            os.replace(BAKE + '_split.vbbshapes', BAKE + ('.vbbshapes.lidar' if P.get('grown_stones') else '.vbbshapes'))
        run([os.path.join(TOOLS, 'vbpack.exe'), BAKE + '_split.vboutcrops', BAKE + '.vboutcrops'], 'finish_vbpack%d.log' % KM)
        os.remove(BAKE + '_split.vboutcrops')   # (unpacked: nothing reads it -- vbpack's .vboutcrops is the game's)
    log('rocks: boulders and outcrops written')


def beside():
    if not TAHOE:   # (a new place: its species map; no lake survey -- its lakes' beds are the lidar's own ground)
        if not os.path.exists(BAKE + '.vbevt'):
            shutil.copyfile(PLACE + '/bake/%s.vbevt' % P['prefix'], BAKE + '.vbevt')
        # ...and TREEMAP's tree lists (tools/treemap_species.py, 2026-11-12), when the place has them
        tm = PLACE + '/bake/%s.vbtmap' % P['prefix']
        if os.path.exists(tm) and not os.path.exists(BAKE + '.vbtmap'):
            shutil.copyfile(tm, BAKE + '.vbtmap')
        # ...and THE PLACE (engine world/place.h): its snow line, desert, lake, home -- from tools/places.py
        pl = P.get('place')
        if pl:
            with open(BAKE + '.vbplace', 'w') as f:
                f.write('# %s -- tools/places.py (%s), written by tahoe_finish\n' % (os.path.basename(BAKE), P_NAME))
                for k in ('name', 'snowline', 'desert', 'lake'):
                    f.write('%-9s %s\n' % (k, pl[k]))
                if 'rock' in pl:
                    f.write('rock      %s\n' % pl['rock'])
                if 'life' in pl:   # ('songbirds': the songbirds and a few kinds only -- the Grand Canyon, 2026-10-30)
                    f.write('life      %s\n' % pl['life'])
                if pl.get('city'):   # (a CITY: its built ground is not made the woods' floor -- New York, 2026-11-04)
                    f.write('city      1\n')
                if pl.get('town'):   # (a TOWN in the woods -- Mammoth Lakes, earth.bat 2026-11-09: its built ground its own,
                    f.write('town      1\n')   #  but the trees stay the place's own species, not New York's -- place.h town)
                f.write('home      %g %g %g\n' % tuple(pl['home']))
        log('species map and place beside them')
        return
    for src, dst in ((T40 + '.vbbed', BAKE + '.vbbed'), (T40 + '.vbbed.coarse', BAKE + '.vbbed.coarse'),
                     (PLACE + '/bake/tahoe100.vbevt', BAKE + '.vbevt')):
        if not os.path.exists(dst):
            shutil.copyfile(src, dst)
    log('lake bed and species map beside them')


def main():
    if '--now' not in sys.argv:
        lg = PLACE + '/lidar%d.log' % KM   # (Tahoe's lidar%d.log; a place's the same, in its own folder)
        while not (os.path.exists(lg) and 'run done' in open(lg, errors='replace').read()):
            time.sleep(300)
        log('lidar run done')
    ground()
    trees()
    rocks()
    beside()
    open(BAKE + '.finish.done', 'w').write('ok\n')
    log('finished: %s.* ready to install' % BAKE)


if __name__ == '__main__':
    main()
