"""THE OASIS IN THE DESERT (user 2026-10-25: "I want you to add a custom oasis to the desert. I want this desert to be a
small lush tropical island spot in the desert. I want you to gather the lidar data from the old v1.7 build to build all
the assets. the rocks too.")

v1.7's tropics was Kualoa, windward Oahu (3DEP HI_NOAAMauiOahu_2_B20). tools/oasis_fetch.py brings a 1.6 km square of
its points round the Moli'i fishpond (source/places/oasis/kualoa_s.npz) and a 1 m grid of them (grid1m_s.npz: ground,
canopy over it, point counts, water returns; wat_s.npy the water). A 360 m disc of it -- the fishpond's north lobe, the
forest round it -- is laid into the desert in a hollow 5.4 km east of the crest:

  the ground   the desert's own, sunk 2.5 m in the middle, flattened toward the pond and carrying Kualoa's own relief;
               the pond one level, its banks a flat shore ring (ClipGround's pond rule: banks level within 1 m);
               blended back into the desert from 180 to 230 m out
  the cover    the pond water, sand beach round it and where the fishpond ran on (cut off by the disc), grass and
               forbs under the canopy, meadow grass in the open
  the plants   Kualoa's lidar crowns (local maxima of its canopy) and shrubs where they stand -- the engine makes them
               palms, hala and the island's broadleaves (TreeStream::oasisTreeSpecies); the desert's own removed
  the rocks    Kualoa's ground relief standing proud (> 0.3 m over 9 m round, bare of canopy) into the rock raster --
               rock2boulders makes them boulders, the engine Kualoa's basalt (world/basaltgen.h)
  the species  ClipGround::kOasisEvt (9901) over its 30 m squares

    py -3 tools/tahoe_oasis.py --from p --to q        (bake/tahoe60p.* -> bake/tahoe60q.*)
"""
import os, shutil, struct, subprocess, sys, time
import numpy as np
from scipy import ndimage

TOOLS = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, TOOLS)
import naturalize   # (its value noise)

KM = 60
W = KM * 1000
BAKE = 'C:/voxelbit/source/places/tahoe100/bake/tahoe%d' % KM
SRC = BAKE + sys.argv[sys.argv.index('--from') + 1]
DST = BAKE + sys.argv[sys.argv.index('--to') + 1]
OASIS = 'C:/voxelbit/source/places/oasis'
COV_HDR, DEM_HDR = 210, 104
DATUM = 1397.275146484375
OASIS_EVT = 9901

CX, CZ = 48610, 31780          # the oasis's middle, block metres (world x 18610, z 1780): a hollow 5.4 km past the crest
KX, KY = 80, -240              # ...Kualoa's under it, metres east / north of kualoa_s's middle (the fishpond's north lobe)
R, RB = 180.0, 230.0           # the oasis's edge; the ground back to the desert's by RB
HALF = 260                     # the window worked, metres each way
POND_R = 110.0                 # the fishpond kept inside this (the disc cuts it: the rest is shore)
SINK_M = 2.5                   # the hollow sunk this much more in the middle
TREE_MIN_H, SHRUB_MIN_H = 3.0, 0.6
ROCK_RELIEF_M, ROCK_WIN, ROCK_MAX_M = 0.3, 9, 3.0


def log(m):
    print('[%s] %s' % (time.strftime('%H:%M'), m), flush=True)


def smoothstep(a, b, x):
    t = np.clip((x - a) / (b - a), 0.0, 1.0)
    return t * t * (3 - 2 * t)


def window():
    """The worked window: block X, Z of each 1 m cell's middle, its distance from the oasis's middle, and Kualoa's grid
    indices under it (col = east + 800, row = 800 - north)."""
    n = 2 * HALF
    X = CX - HALF + np.arange(n) + 0.5
    Z = CZ - HALF + np.arange(n) + 0.5
    XX, ZZ = np.meshgrid(X, Z)
    rr = np.hypot(XX - CX, ZZ - CZ)
    edge = R + 18.0 * naturalize.fbm(XX, ZZ, 40.0, 1201)   # (a ragged edge, not a circle)
    ci = (KX + 800 + (np.arange(n) - HALF)).astype(np.int64)
    cj = (800 - KY + (np.arange(n) - HALF)).astype(np.int64)
    return XX, ZZ, rr, edge, ci, cj


def kualoa(ci, cj):
    g = np.load(OASIS + '/grid1m_s.npz')
    sl = (slice(cj[0], cj[-1] + 1), slice(ci[0], ci[-1] + 1))
    G = g['G'][sl].astype(np.float64)
    chm = np.clip(g['chm'][sl].astype(np.float64), 0.0, 40.0)
    wat = np.load(OASIS + '/wat_s.npy')[sl]
    return G, chm, wat


def pond_of(wat, rr, XX, ZZ):
    lim = POND_R * (1.0 + 0.12 * naturalize.fbm(XX, ZZ, 30.0, 1207))
    p = wat & (rr < lim)
    lab, n = ndimage.label(p)
    if n == 0:
        raise SystemExit('no water under the oasis -- KX/KY')
    sizes = ndimage.sum(p, lab, range(1, n + 1))
    p = lab == (1 + int(np.argmax(sizes)))
    p = ndimage.binary_fill_holes(p)
    p = ndimage.gaussian_filter(p.astype(np.float64), 3.0) > 0.5   # (an organic edge: no lidar stair-steps)
    lab, n = ndimage.label(p)
    sizes = ndimage.sum(p, lab, range(1, n + 1))
    return lab == (1 + int(np.argmax(sizes)))


def ground(XX, ZZ, rr, edge, G, chm, wat, pond):
    dem = np.memmap(DST + '.vbdem', np.float32, 'r+', DEM_HDR, (W, W))
    z0, x0 = CZ - HALF, CX - HALF
    D = np.array(dem[z0:z0 + 2 * HALF, x0:x0 + 2 * HALF], np.float64)
    B = ndimage.gaussian_filter(D, 30.0, mode='nearest')
    bowl = 1.0 - smoothstep(130.0, RB, rr)
    T = B - SINK_M * bowl
    L = float(np.mean(T[pond])) - 0.6
    dp = ndimage.distance_transform_edt(~pond)
    # Kualoa's own relief over its water (its banks' low ground), on the land
    Gw = float(np.percentile(G[(dp > 0) & (dp < 3)], 20))
    relief = np.clip(G - Gw, 0.0, 6.0)
    # flattened toward the pond over 30 m, Kualoa's relief on it, the shore a flat ring (the pond's banks)
    f = smoothstep(0.0, 30.0, dp)
    H = L + (T - L) * f + 0.8 * relief * bowl
    H = np.maximum(H, L + 0.15 + 0.6 * smoothstep(0.0, 10.0, dp))
    H = np.where(dp <= 2.0, L + 0.15, H)
    H = np.where(pond, L, H)
    wt = smoothstep(edge, edge + (RB - R), rr)
    out = H * (1 - wt) + D * wt
    out = np.where(pond, L, out)
    dem[z0:z0 + 2 * HALF, x0:x0 + 2 * HALF] = out.astype(np.float32)
    dem.flush()
    log('ground: the pond %.0f m2 at %.2f m (the desert round it %.1f .. %.1f m), Kualoa relief to %.1f m' %
        (float(pond.sum()), L, float(D.min()), float(D.max()), float(relief.max())))
    return dp


def cover(XX, ZZ, rr, edge, chm, wat, pond, dp):
    """THE DESERT'S OWN FLOOR, GRASS ON IT (user 2026-10-25: "in the oasis dont change the terrain color. keep it the
    desert terrain. just add grass on top and tropical bushes and trees"): the land class 11 (ClipGround: the desert's
    sand and earth, as 10, with a sward of blades) over the desert's own colour index -- read from SRC, untouched; the
    fishpond's flat the disc cut off stays the desert's bare floor (10: the foliage not all the way round, "nevermind");
    the pond water."""
    src = np.memmap(SRC + '.vbcov', np.uint8, 'r', COV_HDR, (2, W, W))
    cov = np.memmap(DST + '.vbcov', np.uint8, 'r+', COV_HDR, (2, W, W))
    z0, x0 = CZ - HALF, CX - HALF
    c0 = np.array(src[0, z0:z0 + 2 * HALF, x0:x0 + 2 * HALF])
    c1 = np.array(src[1, z0:z0 + 2 * HALF, x0:x0 + 2 * HALF])
    # ...ITS EDGE FRAYED, NOT A LINE (user 2026-10-25: "can you blend the edges of the oasis better" -- from afar the grass
    # stopped at one sharp outline): over a 50 m band (20 m in from the ragged edge to 30 m out) the grass gives way to
    # the desert by clumps -- the band's own share, and noise at 7 m and 2.5 m on it -- so it thins into patches and
    # tufts of green out on the sand and the desert's floor runs in between
    band = (rr - (edge - 20.0)) / 50.0
    inside = band + 1.2 * naturalize.fbm(XX, ZZ, 7.0, 1221) + 0.6 * naturalize.fbm(XX, ZZ, 2.5, 1223) < 0.5
    flat = wat & ~pond
    low = c0 & np.uint8(15)
    cls = np.where(flat, np.uint8(10 << 4) | low, np.uint8(11 << 4) | low)
    cls = np.where(pond, np.uint8(5 << 4), cls)
    c0 = np.where(inside | pond, cls, c0).astype(np.uint8)
    c1 = np.where(pond, np.uint8(255), np.where(inside, np.uint8(0), c1)).astype(np.uint8)
    cov[0, z0:z0 + 2 * HALF, x0:x0 + 2 * HALF] = c0
    cov[1, z0:z0 + 2 * HALF, x0:x0 + 2 * HALF] = c1
    cov.flush()
    log("cover: %d m2 pond, %d of the desert's floor with grass on it, %d bare (the fishpond's cut-off flat)" %
        (int(pond.sum()), int((inside & ~pond & ~flat).sum()), int((inside & flat).sum())))


def crowns(chm, lo, hi, size):
    s = ndimage.gaussian_filter(chm, 1.0)
    peak = (s == ndimage.maximum_filter(s, size=size)) & (s >= lo) & (s < hi)
    jj, ii = np.nonzero(peak)
    h = chm[jj, ii]
    # the crown's radius: the mean, over 8 directions, of how far the canopy holds over half the crown's height
    dirs = [(1, 0), (1, 1), (0, 1), (-1, 1), (-1, 0), (-1, -1), (0, -1), (1, -1)]
    r = np.zeros(len(jj))
    for dx, dz in dirs:
        reach = np.full(len(jj), 8.0)
        live = np.ones(len(jj), bool)
        step = np.hypot(dx, dz)
        for k in range(1, 9):
            y, x = np.clip(jj + dz * k, 0, s.shape[0] - 1), np.clip(ii + dx * k, 0, s.shape[1] - 1)
            stop = live & (s[y, x] < 0.5 * h)
            reach[stop] = (k - 0.5) * step
            live &= ~stop
        r += reach
    r = r / 8.0
    # ...NO WIDER THAN ITS SHARE OF THE GAP TO THE NEXT CROWN (user 2026-10-25: "some trees are built within each other in
    # the oasis"): under a closed canopy the canopy never falls to half a crown's height, so every radius ran to the 8 m
    # cap and the engine took its widest models 6 m apart. A crown is at most 0.55 of the way to its nearest neighbour.
    if len(jj) > 1:
        from scipy.spatial import cKDTree
        pts = np.stack([ii, jj], 1).astype(np.float64)
        d, _ = cKDTree(pts).query(pts, 2)
        r = np.minimum(r, 0.55 * d[:, 1])
    return jj, ii, h, np.clip(r, 0.4, 9.0)


def spaced(jj, ii, h):
    """The crowns kept, tallest first, none nearer another than 0.3 of their mean height + 1.5 m -- the models' own
    crowns (about that wide) then stand side by side, not through each other."""
    from scipy.spatial import cKDTree
    order = np.argsort(-h)
    pts = np.stack([ii, jj], 1).astype(np.float64)
    tree = cKDTree(pts)
    keep = np.zeros(len(h), bool)
    for k in order:
        ok = True
        for m in tree.query_ball_point(pts[k], 0.3 * float(h[k]) + 1.5 + 0.3 * 30.0):
            if keep[m] and np.hypot(*(pts[k] - pts[m])) < 0.3 * 0.5 * float(h[k] + h[m]) + 1.5:
                ok = False
                break
        keep[k] = ok
    return keep


UNDER_SL = None   # (kualoa's slice of the window -- set by main)


def plants(XX, ZZ, rr, edge, chm, pond, dp):
    inside = (rr < edge) & ~pond & (dp > 1.5)
    tj, ti, th, tr = crowns(chm, TREE_MIN_H, 60.0, 5)
    sj, si, sh, sr = crowns(chm, SHRUB_MIN_H, TREE_MIN_H, 3)
    tk = inside[tj, ti]
    tk &= spaced(tj, ti, th)
    sk = inside[sj, si]
    # (a shrub under a tree's crown is its own lower branches: none within a crown of a kept tree)
    tree_mask = np.zeros(chm.shape, bool)
    tree_mask[tj[tk], ti[tk]] = True
    near = ndimage.distance_transform_edt(~tree_mask)
    sk &= near[sj, si] > 2.0
    # ...AND THE UNDERSTOREY (the canopy hides it from above: 3 shrubs in the first bake): Kualoa's returns 0.5 - 3 m
    # over its ground (under_s.npy, a count a square metre), their densest knots at least 4 m apart
    u = ndimage.gaussian_filter(np.load(OASIS + '/under_s.npy')[UNDER_SL].astype(np.float64), 1.5)
    knot = (u == ndimage.maximum_filter(u, size=5)) & (u >= 1.0) & inside
    uj, ui = np.nonzero(knot)
    uh = np.clip(0.8 + 0.25 * u[uj, ui], 0.8, 3.0)
    sj, si = np.concatenate([sj[sk], uj]), np.concatenate([si[sk], ui])
    sh, sr = np.concatenate([sh[sk], uh]), np.concatenate([sr[sk], 0.45 * uh + 0.3])
    sk = np.ones(len(sj), bool)
    out = {}
    for ext, jj, ii, hh, rr_, keep in (('.vbtrees', tj, ti, th, tr, tk), ('.vbshrubs', sj, si, sh, sr, sk)):
        add = np.stack([XX[jj[keep], ii[keep]], ZZ[jj[keep], ii[keep]], hh[keep], rr_[keep]], 1).astype(np.float32)
        b = open(SRC + ext, 'rb').read()
        n = struct.unpack('<i', b[8:12])[0]
        a = np.frombuffer(b[12:12 + 16 * n], np.float32).reshape(n, 4)
        gone = np.hypot(a[:, 0] - CX, a[:, 1] - CZ) < R + 25.0
        out_a = np.concatenate([a[~gone], add])
        with open(DST + ext + '.part', 'wb') as f:
            f.write(b'VBTREE1\0' + struct.pack('<i', len(out_a)) + out_a.tobytes())
        os.replace(DST + ext + '.part', DST + ext)
        out[ext] = (int(gone.sum()), len(add))
        log('%s: %d of the desert\'s cleared, %d of Kualoa\'s laid (heights %.1f .. %.1f m)' %
            (ext, int(gone.sum()), len(add), float(add[:, 2].min()) if len(add) else 0, float(add[:, 2].max()) if len(add) else 0))
    return out


def rocks(XX, ZZ, rr, edge, G, chm, wat, pond):
    relief = G - ndimage.uniform_filter(G, ROCK_WIN, mode='nearest')
    rock = (relief > ROCK_RELIEF_M) & (chm < 1.0) & ~wat & ~pond & (rr < edge)
    hcm = np.where(rock, np.minimum(relief, ROCK_MAX_M) * 100.0, 0.0)
    # (the raster is 0.5 m: each metre's four cells)
    h2 = np.repeat(np.repeat(hcm, 2, 0), 2, 1)
    r2 = np.repeat(np.repeat(rr, 2, 0), 2, 1)
    e2 = ndimage.distance_transform_edt(h2 > 0) * 50.0 - 25.0
    e2 = np.where(h2 > 0, np.clip(np.rint(e2), 0, 255), 0).astype(np.uint8)
    h2 = np.rint(h2).astype(np.uint16)
    clear = r2 < R + 25.0
    src = open(SRC + '.vbrocks', 'rb')
    hdr = src.read(32)
    x0, z0, cell, tc, tx, ty = struct.unpack('<3f3i', hdr[8:32])
    offs = np.frombuffer(src.read(8 * tx * ty), np.int64).copy()
    TM = tc * cell
    # the window's 0.5 m cells in the raster's centred metres
    wx0, wz0 = (CX - HALF) - W / 2, (CZ - HALF) - W / 2
    i0, i1 = int(np.floor((wx0 - x0) / TM)), int(np.floor((wx0 + 2 * HALF - x0) / TM))
    j0, j1 = int(np.floor((wz0 - z0) / TM)), int(np.floor((wz0 + 2 * HALF - z0) / TM))
    shutil.copyfile(SRC + '.vbrocks', DST + '.vbrocks.part')
    gone = laid = 0
    with open(DST + '.vbrocks.part', 'r+b') as f:
        f.seek(0, 2)
        for tj_ in range(max(0, j0), min(ty, j1 + 1)):
            for ti_ in range(max(0, i0), min(tx, i1 + 1)):
                k = tj_ * tx + ti_
                if offs[k]:
                    src.seek(int(offs[k]))
                    bb = src.read(tc * tc * 3)
                    hh = np.frombuffer(bb[:tc * tc * 2], np.uint16).reshape(tc, tc).copy()
                    ee = np.frombuffer(bb[tc * tc * 2:], np.uint8).reshape(tc, tc).copy()
                else:
                    hh, ee = np.zeros((tc, tc), np.uint16), np.zeros((tc, tc), np.uint8)
                # this tile's cells in the window's 0.5 m grid
                ox = ((x0 + ti_ * TM) - wx0) / cell
                oz = ((z0 + tj_ * TM) - wz0) / cell
                a = np.arange(tc)
                wi, wj = (ox + a).astype(np.int64), (oz + a).astype(np.int64)
                vi, vj = (wi >= 0) & (wi < h2.shape[1]), (wj >= 0) & (wj < h2.shape[0])
                if not vi.any() or not vj.any():
                    continue
                sub = np.ix_(np.nonzero(vj)[0], np.nonzero(vi)[0])
                wsub = np.ix_(wj[vj], wi[vi])
                cl = clear[wsub]
                gone += int(((hh[sub] > 0) & cl).sum())
                hs, es = hh[sub], ee[sub]
                hs[cl], es[cl] = h2[wsub][cl], e2[wsub][cl]
                hh[sub], ee[sub] = hs, es
                laid += int((h2[wsub][cl] > 0).sum())
                if offs[k]:
                    pos = int(offs[k])
                elif hh.any():
                    f.seek(0, 2)
                    pos = f.tell()
                    offs[k] = pos
                else:
                    continue
                f.seek(pos)
                f.write(hh.tobytes())
                f.write(ee.tobytes())
        f.seek(32)
        f.write(offs.tobytes())
    src.close()
    os.replace(DST + '.vbrocks.part', DST + '.vbrocks')
    log("rocks: %d of the desert's cells cleared, %d of Kualoa's laid" % (gone, laid))
    r = subprocess.run([os.path.join(TOOLS, 'rock2boulders.exe'), DST + '.vbrocks', DST + '_split'], capture_output=True, text=True)
    log('rock2boulders exit %d' % r.returncode)
    os.replace(DST + '_split.vbboulders', DST + '.vbboulders')
    r = subprocess.run([os.path.join(TOOLS, 'vbpack.exe'), DST + '_split.vboutcrops', DST + '.vboutcrops'], capture_output=True, text=True)
    log('vbpack exit %d' % r.returncode)
    os.remove(DST + '_split.vboutcrops')


def tiles():
    r = subprocess.run([os.path.join(TOOLS, 'vbtiles.exe'), DST + '.vbdem', DST + '.vbcov', DST + '.vbtile', '--align-datum',
                        repr(DATUM)], capture_output=True, text=True)
    log('vbtiles exit %d %s' % (r.returncode, (r.stdout.strip().splitlines() or [''])[-1]))


def species():
    b = bytearray(open(SRC + '.vbevt', 'rb').read())
    w, h, x0, z0, cell = struct.unpack('<ii3f', b[8:28])
    g = np.frombuffer(bytes(b[28:28 + 2 * w * h]), np.int16).reshape(h, w).copy()
    bx = x0 + (np.arange(w) + 0.5) * cell + W / 2
    bz = z0 + (np.arange(h) + 0.5) * cell + W / 2
    m = np.hypot(bx[None, :] - CX, bz[:, None] - CZ) < R + 25.0
    g[m] = OASIS_EVT
    b[28:28 + 2 * w * h] = g.tobytes()
    open(DST + '.vbevt.part', 'wb').write(bytes(b))
    os.replace(DST + '.vbevt.part', DST + '.vbevt')
    log('species: %d squares of %.0f m are the oasis (%d)' % (int(m.sum()), cell, OASIS_EVT))


def main():
    t0 = time.time()
    for ext in ('.vbdem', '.vbcov') if '--plants-only' not in sys.argv and '--cover-only' not in sys.argv else ():
        shutil.copyfile(SRC + ext, DST + ext + '.part')
        os.replace(DST + ext + '.part', DST + ext)
        log('copied %s' % ext)
    for ext in ('.vbbed', '.vbbed.coarse', '.vbplace', '.vbndvi', '.crest.npy'):
        if os.path.exists(SRC + ext) and not os.path.exists(DST + ext):
            os.link(SRC + ext, DST + ext)
    XX, ZZ, rr, edge, ci, cj = window()
    G, chm, wat = kualoa(ci, cj)
    global UNDER_SL
    UNDER_SL = (slice(cj[0], cj[-1] + 1), slice(ci[0], ci[-1] + 1))
    pond = pond_of(wat, rr, XX, ZZ)
    if '--plants-only' in sys.argv:   # (the plants again over a finished bake: nothing else is touched)
        plants(XX, ZZ, rr, edge, chm, pond, ndimage.distance_transform_edt(~pond))
        return
    if '--cover-only' in sys.argv:    # (the cover again over a finished bake, and the tiles that carry it)
        cover(XX, ZZ, rr, edge, chm, wat, pond, ndimage.distance_transform_edt(~pond))
        tiles()
        return
    dp = ground(XX, ZZ, rr, edge, G, chm, wat, pond)
    cover(XX, ZZ, rr, edge, chm, wat, pond, dp)
    plants(XX, ZZ, rr, edge, chm, pond, dp)
    rocks(XX, ZZ, rr, edge, G, chm, wat, pond)
    species()
    tiles()
    open(DST + '.oasis.done', 'w').write('ok\n')
    log('done in %.0f s: %s.* ready to install (the oasis at world x %d z %d)' % (time.time() - t0, DST, CX - W // 2, CZ - W // 2))


if __name__ == '__main__':
    main()
