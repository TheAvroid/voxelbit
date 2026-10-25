"""THE EAST PLANTED FULL, FROM REAL LIDAR (user 2026-10-24: "I want you to plant trees, shrubbery, rocks, all over the
east side of the map" -> "its still very bare").

    python tools/tahoe_plant_east.py --km 60 --from e --to f

The Great Basin side is sparse as the lidar measured it -- the sagebrush and the pinyon-juniper are open stands, and
the valleys' old fields had nothing (tools/tahoe_finish.revegetate). Here every 60 m tile east of world x 10 km is
TOPPED UP to the density of the densest quarter of the real stands of its own kind, by copying real lidar tiles of that
kind (turned and mirrored at random) -- never a random scatter:
  WOOD    LANDFIRE's woodland and forest (pinyon-juniper, mountain mahogany, the Carson Range's conifers, cliff and
          canyon): the densest real woodland tiles' trees and shrubs
  RIP     the riparian woods and shrubland: the densest real riparian tiles'
  SAGE    everything else on land (sagebrush, desert scrub, grass, the valleys): the densest real sagebrush tiles'
A copied plant lands only in a gap -- no tree within TREE_GAP m of it, no shrub within SHRUB_GAP m -- so every real
plant stays where it is; nothing lands in water.
ROCKS: the rock raster's 128 m tiles east of 10 km with less rock than the rockiest quarter of the east's natural ground
take a real rocky tile's cells (turned and mirrored) into their EMPTY cells off water -- then rock2boulders splits them
into boulders and outcrops as every bake does.
The block's other files (ground, cover, lake bed, species map) are hard links to --from's.
"""
import os, struct, subprocess, sys, time
import numpy as np
from scipy.spatial import cKDTree

TOOLS = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, TOOLS)
from places import P

KM = int(sys.argv[sys.argv.index('--km') + 1]) if '--km' in sys.argv else 60
SRC = P['dir'] + '/bake/%s%d%s' % (P['prefix'], KM, sys.argv[sys.argv.index('--from') + 1] if '--from' in sys.argv else '')
DST = P['dir'] + '/bake/%s%d%s' % (P['prefix'], KM, sys.argv[sys.argv.index('--to') + 1])
W = KM * 1000
CE, CN = P['ce'], P['cn']
E0B, N1B = CE - W / 2, CN + W / 2
EAST_X = 10000.0          # world x east of which the side is planted
T = 60.0                  # a plant tile, m
TREE_GAP, SHRUB_GAP = 2.5, 1.0
DONOR_Q = 0.75            # the densest quarter of the real stands
WOOD = (7019, 7062, 9006, 7031, 7027, 7028, 7032, 7044, 7033, 7058, 7050, 7051, 7052, 7054, 7055, 7056, 7057, 7061, 7011,
        9213, 9125)
RIPC = (9003, 9019, 9022, 9503, 9629, 9129, 9011, 9829)   # (the marsh's squares: the valleys' willows)
WATER = 5


def log(m):
    print('[%s] %s' % (time.strftime('%H:%M'), m), flush=True)


def recs(p):
    b = open(p, 'rb').read()
    n = struct.unpack('<i', b[8:12])[0]
    return np.frombuffer(b[12:12 + 16 * n], np.float32).reshape(n, 4).copy()


def write_recs(p, a):
    with open(p + '.part', 'wb') as f:
        f.write(b'VBTREE1\0' + struct.pack('<i', len(a)) + a.astype(np.float32).tobytes())
    os.replace(p + '.part', p)


def main():
    import naturalize
    naturalize.set_dem(SRC + '.vbdem')
    b = open(naturalize.EVT, 'rb').read()
    ew, eh, ex0, ez0, ec = struct.unpack('<ii3f', b[8:28])
    g = np.frombuffer(b[28:28 + 2 * ew * eh], np.int16).reshape(eh, ew)
    cov = np.memmap(SRC + '.vbcov', np.uint8, 'r', 210, (2, W, W))

    def code(wx, wz):   # world x, z
        i = np.clip(((wx - ex0) / ec).astype(np.int64), 0, ew - 1)
        j = np.clip(((wz - ez0) / ec).astype(np.int64), 0, eh - 1)
        return g[j, i]

    def kind(wx, wz):
        c = code(wx, wz)
        return np.where(np.isin(c, WOOD), 0, np.where(np.isin(c, RIPC), 1, 2))   # 0 wood, 1 rip, 2 sage

    def wet(wx, wz):
        x = np.clip((wx + W / 2).astype(np.int64), 0, W - 1)
        z = np.clip((wz + W / 2).astype(np.int64), 0, W - 1)
        return (np.asarray(cov[0, z, x]) >> 4) == WATER

    lay = {'trees': recs(SRC + '.vbtrees'), 'shrubs': recs(SRC + '.vbshrubs')}
    # every record's 60 m tile (world metres: file - W/2)
    tile = {}
    for name, a in lay.items():
        wx, wz = a[:, 0].astype(np.float64) - W / 2, a[:, 1].astype(np.float64) - W / 2
        tile[name] = ((wx // T).astype(np.int64), (wz // T).astype(np.int64))
    nx = int(W // T)
    off = nx // 2

    def counts(name):
        tx, tz = tile[name]
        ok = (tx >= -off) & (tx < off) & (tz >= -off) & (tz < off)
        H = np.zeros((nx, nx), np.int64)
        np.add.at(H, (tz[ok] + off, tx[ok] + off), 1)
        return H
    CT, CS = counts('trees'), counts('shrubs')
    # every tile's kind and state, at its centre and four corners
    gz, gx = np.mgrid[-off:off, -off:off]
    pts = ((0.5, 0.5), (0.05, 0.05), (0.95, 0.05), (0.05, 0.95), (0.95, 0.95))
    K = kind((gx + 0.5) * T, (gz + 0.5) * T)
    pure = np.ones_like(K, bool)
    anyWet = np.zeros_like(K, bool)
    for fx, fy in pts:
        pure &= kind((gx + fx) * T, (gz + fy) * T) == K
        anyWet |= wet((gx + fx) * T, (gz + fy) * T)
    east = (gx + 0.5) * T > EAST_X
    E, N = CE + (gx + 0.5) * T, CN - (gz + 0.5) * T
    wild = ~naturalize.valley_at(E, N) & naturalize.wild_at(E, N)
    land = east & ~anyWet
    # THE DONORS: the densest quarter of each kind's pure, wild, dry tiles in the east (wood by trees, the rest by all)
    donors, target = {}, {}
    for k, nm in ((0, 'woodland'), (1, 'riparian'), (2, 'sagebrush')):
        m = land & pure & wild & (K == k)
        score = (CT if k == 0 else CT + CS)[m]
        if not score.size:
            continue
        cut = np.quantile(score, DONOR_Q)
        dj, di = np.nonzero(m & ((CT if k == 0 else CT + CS) >= cut) & ((CT + CS) > 0))
        donors[k] = np.stack([di - off, dj - off], 1)
        target[k] = (np.median(CT[m & ((CT if k == 0 else CT + CS) >= cut)]), np.median(CS[m & ((CT if k == 0 else CT + CS) >= cut)]))
        log('%s: %d donor tiles (the densest quarter: %.0f trees, %.0f shrubs a tile)' % (nm, len(donors[k]), *target[k]))
    # records by tile, for the copy
    byTile = {}
    for name, a in lay.items():
        tx, tz = tile[name]
        key = (tx + off) * 100003 + (tz + off)
        order = np.argsort(key, kind='stable')
        byTile[name] = (order, key[order])
    # THE TOP-UP: every east land tile below its kind's donor density takes one donor tile's plants into its gaps
    rng = np.random.default_rng(20261024 + 7)
    tj, ti = np.nonzero(land & ((CT + CS) < np.vectorize(lambda k: sum(target.get(int(k), (0, 0))))(K)))
    log('%d of the east\'s %d land tiles below their kind\'s density' % (len(tj), int(land.sum())))
    new = {'trees': [], 'shrubs': []}
    for t in range(len(tj)):
        k = int(K[tj[t], ti[t]])
        if k not in donors:
            continue
        src = donors[k][rng.integers(len(donors[k]))]
        rot, mir = int(rng.integers(4)), bool(rng.integers(2))
        for name in ('trees', 'shrubs'):
            order, ks = byTile[name]
            kk = (src[0] + off) * 100003 + (src[1] + off)
            lo, hi = np.searchsorted(ks, kk), np.searchsorted(ks, kk, side='right')
            if hi <= lo:
                continue
            r = lay[name][order[lo:hi]]
            u = (r[:, 0].astype(np.float64) - W / 2) - src[0] * T
            v = (r[:, 1].astype(np.float64) - W / 2) - src[1] * T
            if mir:
                u = T - u
            for _ in range(rot):
                u, v = v, T - u
            o = r.copy()
            o[:, 0] = ((ti[t] - off) * T + u + W / 2).astype(np.float32)
            o[:, 1] = ((tj[t] - off) * T + v + W / 2).astype(np.float32)
            new[name].append(o)
    # ...INTO THE GAPS: no tree within TREE_GAP of a new tree, no plant within SHRUB_GAP of a new shrub; none in water
    treesKD = cKDTree(lay['trees'][:, :2])
    for name in ('trees', 'shrubs'):
        if not new[name]:
            continue
        o = np.concatenate(new[name])
        wx, wz = o[:, 0].astype(np.float64) - W / 2, o[:, 1].astype(np.float64) - W / 2
        keep = ~wet(wx, wz)
        if name == 'trees':
            d, _ = treesKD.query(o[:, :2], k=1, distance_upper_bound=TREE_GAP)
            keep &= ~np.isfinite(d)
        else:
            d1, _ = treesKD.query(o[:, :2], k=1, distance_upper_bound=SHRUB_GAP)
            d2, _ = cKDTree(lay['shrubs'][:, :2]).query(o[:, :2], k=1, distance_upper_bound=SHRUB_GAP)
            keep &= ~np.isfinite(d1) & ~np.isfinite(d2)
        lay[name] = np.concatenate([lay[name], o[keep]])
        log('%s: %d copied into the gaps (of %d offered)' % (name, int(keep.sum()), len(o)))
    write_recs(DST + '.vbtrees', lay['trees'])
    write_recs(DST + '.vbshrubs', lay['shrubs'])
    rocks(kind, wet, naturalize, CE, CN)
    for x in ('.vbdem', '.vbcov', '.vbtile', '.vbbed', '.vbbed.coarse', '.vbevt', '.vbndvi'):
        if os.path.exists(SRC + x) and not os.path.exists(DST + x):
            os.link(SRC + x, DST + x)
    log('done: %s.* ready to install' % DST)


def rocks(kind, wet, naturalize, CE, CN):
    """The rock raster's east tiles below the rockiest quarter take a real rocky tile's cells into their empty ones."""
    src = SRC + '.vbrocks'
    f = open(src, 'rb')
    h = f.read(32)
    assert h[:8] == b'VBROCKS1'
    x0, z0, cell, tc, tx, ty = struct.unpack('<3f3i', h[8:32])
    offs = np.frombuffer(f.read(8 * tx * ty), np.int64)
    TM = tc * cell
    jj, ii = np.divmod(np.arange(tx * ty), tx)
    cx, cz = x0 + (ii + 0.5) * TM, z0 + (jj + 0.5) * TM
    E, N = CE + cx, CN - cz
    east = cx > EAST_X
    wild = ~naturalize.valley_at(E, N) & naturalize.wild_at(E, N)
    dry = ~wet(cx, cz)
    frac = np.zeros(tx * ty)
    for k in np.nonzero(east & (offs != 0))[0]:
        f.seek(int(offs[k]))
        frac[k] = np.count_nonzero(np.frombuffer(f.read(tc * tc * 2), np.uint16)) / float(tc * tc)
    nat = east & wild & dry & (offs != 0)
    cut = np.quantile(frac[nat], DONOR_Q)
    donors = np.nonzero(nat & (frac >= cut))[0]
    want = np.median(frac[donors])
    targets = set(np.nonzero(east & dry & (frac < want * 0.5))[0].tolist())
    log('rocks: %d donor tiles (the rockiest quarter, median %.1f%% rock), %d east tiles below half that' %
        (len(donors), 100 * want, len(targets)))
    rng = np.random.default_rng(20261024 + 11)
    out = DST + '.vbrocks'
    newOff = np.zeros(tx * ty, np.int64)
    added = 0
    with open(out + '.part', 'wb') as fo:
        fo.write(h)
        fo.write(b'\0' * (8 * tx * ty))
        for k in range(tx * ty):
            if offs[k] == 0 and k not in targets:
                continue
            if offs[k]:
                f.seek(int(offs[k]))
                b = f.read(tc * tc * 3)
                hh = np.frombuffer(b[:tc * tc * 2], np.uint16).reshape(tc, tc).copy()
                ee = np.frombuffer(b[tc * tc * 2:], np.uint8).reshape(tc, tc).copy()
            else:
                hh, ee = np.zeros((tc, tc), np.uint16), np.zeros((tc, tc), np.uint8)
            if k in targets:
                d = int(donors[rng.integers(len(donors))])
                f.seek(int(offs[d]))
                b = f.read(tc * tc * 3)
                dh = np.frombuffer(b[:tc * tc * 2], np.uint16).reshape(tc, tc)
                de = np.frombuffer(b[tc * tc * 2:], np.uint8).reshape(tc, tc)
                rot, mir = int(rng.integers(4)), bool(rng.integers(2))
                if mir:
                    dh, de = dh[:, ::-1], de[:, ::-1]
                dh, de = np.rot90(dh, rot), np.rot90(de, rot)
                # only into empty cells off water
                j0, i0 = divmod(k, tx)
                zz = z0 + j0 * TM + (np.arange(tc) + 0.5) * cell
                xx = x0 + i0 * TM + (np.arange(tc) + 0.5) * cell
                wetc = wet(np.broadcast_to(xx[None, :], (tc, tc)), np.broadcast_to(zz[:, None], (tc, tc)))
                m = (hh == 0) & (dh > 0) & ~wetc
                hh[m], ee[m] = dh[m], de[m]
                added += int(m.sum())
            if not hh.any():
                continue
            newOff[k] = fo.tell()
            fo.write(hh.tobytes())
            fo.write(ee.tobytes())
        fo.seek(32)
        fo.write(newOff.tobytes())
    f.close()
    os.replace(out + '.part', out)
    log('rocks: %d rock cells (%.1f km2 of 0.5 m cells) copied in -> %s' % (added, added * cell * cell / 1e6, out))
    r = subprocess.run([os.path.join(TOOLS, 'rock2boulders.exe'), out, DST + '_split'], capture_output=True, text=True)
    log('rock2boulders exit %d %s' % (r.returncode, (r.stdout.strip().splitlines() or [''])[-1]))
    os.replace(DST + '_split.vbboulders', DST + '.vbboulders')
    r = subprocess.run([os.path.join(TOOLS, 'vbpack.exe'), DST + '_split.vboutcrops', DST + '.vboutcrops'], capture_output=True, text=True)
    log('vbpack exit %d' % r.returncode)
    os.remove(DST + '_split.vboutcrops')   # (unpacked: nothing reads it -- vbpack's .vboutcrops is the game's)


if __name__ == '__main__':
    main()
