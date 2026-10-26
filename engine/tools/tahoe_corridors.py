"""THE CLEARED CORRIDORS GROWN OVER, FROM REAL LIDAR (user 2026-10-24: "I also want you to fill in the roads on the map
with vegetation/rocks" -- a straight treeless strip cut through solid forest).

    python tools/tahoe_corridors.py --km 60 --from f --to g

The lidar forest is cut by roads, power lines, ski runs and firebreaks: long, narrow, treeless gaps through the trees,
most of them nowhere in LANDFIRE (8% of them are its roads). Found at 10 m: the treed cells (a crown in or beside),
closed with a 40 m disc (every gap under ~80 m wide filled), the gaps left -- not water, not rock -- that are >= 300 m
long and <= 70 m wide (1,397 of them on tahoe60, 27.7 km2, 582 km). Each 60 m tile of a corridor takes the NEAREST
fully forested real tile beside it (within 300 m, >= 90% treed, no corridor or water in it): its trees and shrubs
(into the gaps -- no tree within 2.5 m, no plant within 1 m), its rock cells (into empty ones) and its ground's cover
and NDVI, laid onto the corridor's own cells by the same offset -- the forest across the road, carried over it.
The ground (.vbdem), lake bed, species map are hard links to --from's.
"""
import os, shutil, struct, subprocess, sys, time
import numpy as np
from scipy import ndimage
from scipy.spatial import cKDTree

TOOLS = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, TOOLS)
from places import P

KM = int(sys.argv[sys.argv.index('--km') + 1]) if '--km' in sys.argv else 60
SRC = P['dir'] + '/bake/%s%d%s' % (P['prefix'], KM, sys.argv[sys.argv.index('--from') + 1] if '--from' in sys.argv else '')
DST = P['dir'] + '/bake/%s%d%s' % (P['prefix'], KM, sys.argv[sys.argv.index('--to') + 1])
W = KM * 1000
C = 10                    # the corridor grid, m
T = 60                    # a fill tile, m (a multiple of C)
LONG, WIDE = 300.0, 70.0
TREE_GAP, PLANT_GAP = 2.5, 1.0


def log(m):
    print('[%s] %s' % (time.strftime('%H:%M'), m), flush=True)


def recs(p):
    b = open(p, 'rb').read()
    k = struct.unpack('<i', b[8:12])[0]
    return np.frombuffer(b[12:12 + 16 * k], np.float32).reshape(k, 4).copy()


def write_recs(p, a):
    with open(p + '.part', 'wb') as f:
        f.write(b'VBTREE1\0' + struct.pack('<i', len(a)) + a.astype(np.float32).tobytes())
    os.replace(p + '.part', p)


def corridors(trees, cov):
    n = W // C
    Tc = np.zeros((n, n), np.int32)
    np.add.at(Tc, (np.clip((trees[:, 1] // C).astype(int), 0, n - 1), np.clip((trees[:, 0] // C).astype(int), 0, n - 1)), 1)
    treed = ndimage.binary_dilation(Tc > 0, iterations=1)
    cls = np.zeros((n, n), np.uint8)
    for j0 in range(0, W, 1000):
        cls[j0 // C:(j0 + 1000) // C] = np.asarray(cov[0, j0 + C // 2:j0 + 1000:C, C // 2::C]) >> 4
    water, rock = (cls == 5) | (cls == 9), cls == 3   # (9: the sea's beaches -- sand, never a corridor to fill)
    r = 4
    yy, xx = np.mgrid[-r:r + 1, -r:r + 1]
    forest = ndimage.binary_closing(treed, structure=xx * xx + yy * yy <= r * r)
    gap = forest & ~treed & ~water & ~rock
    lab, m = ndimage.label(gap, structure=np.ones((3, 3)))
    idx = np.arange(1, m + 1)
    area = ndimage.sum(gap, lab, idx) * C * C
    length = np.array([np.hypot(o[0].stop - o[0].start, o[1].stop - o[1].start) * C for o in ndimage.find_objects(lab)])
    keep = (length >= LONG) & (area / np.maximum(length, 1) <= WIDE)
    corr = np.isin(lab, idx[keep])
    log('corridors: %d, %.1f km2, %.0f km' % (int(keep.sum()), corr.sum() * C * C / 1e6, length[keep].sum() / 1000))
    return corr, treed, water


def main():
    lay = {'trees': recs(SRC + '.vbtrees'), 'shrubs': recs(SRC + '.vbshrubs')}
    cov0 = np.memmap(SRC + '.vbcov', np.uint8, 'r', 210, (2, W, W))
    corr, treed, water = corridors(lay['trees'], cov0)
    # the fill tiles: every 60 m tile with corridor in it, and its donor -- the nearest clean, treed tile within 300 m
    k = T // C
    nt = W // T
    # (WHOLE TILES ONLY, 2026-10-26: the 70 km is 7000 cells of 10 m -- not a whole number of 60 m tiles, and the
    #  reshape refused it; the last part-tile strip along two edges, 40 m, takes no fill)
    e = nt * k
    cT = corr[:e, :e].reshape(nt, k, nt, k).any(axis=(1, 3))
    tT = treed[:e, :e].reshape(nt, k, nt, k).mean(axis=(1, 3))
    bad = (corr | water)[:e, :e].reshape(nt, k, nt, k).any(axis=(1, 3))
    good = (tT >= 0.9) & ~bad
    gj, gi = np.nonzero(good)
    donorKD = cKDTree(np.stack([gi, gj], 1))
    tj, ti = np.nonzero(cT)
    d, q = donorKD.query(np.stack([ti, tj], 1), k=1, distance_upper_bound=300.0 / T)
    ok = np.isfinite(d)
    tj, ti, src = tj[ok], ti[ok], q[ok]
    log('%d corridor tiles, %d with a forest tile within 300 m' % (len(ok), int(ok.sum())))
    # the corridor at 1 m, as a lookup on the 10 m grid
    def inCorr(x, z):
        return corr[np.clip((z // C).astype(np.int64), 0, W // C - 1), np.clip((x // C).astype(np.int64), 0, W // C - 1)]
    # PLANTS: the donor tile's records moved by the tile offset, kept in the corridor and in the gaps
    byTile = {}
    for name, a in lay.items():
        # (a row stride of nt + 1: a plant in the part-tile strip is column nt, not the next row's column 0)
        key = (a[:, 1] // T).astype(np.int64) * (nt + 1) + (a[:, 0] // T).astype(np.int64)
        order = np.argsort(key, kind='stable')
        byTile[name] = (order, key[order])
    treeKD = cKDTree(lay['trees'][:, :2])
    shrubKD = cKDTree(lay['shrubs'][:, :2])
    for name in ('trees', 'shrubs'):
        order, ks = byTile[name]
        out = []
        for t in range(len(tj)):
            sj, si = gj[src[t]], gi[src[t]]
            kk = sj * (nt + 1) + si
            lo, hi = np.searchsorted(ks, kk), np.searchsorted(ks, kk, side='right')
            if hi <= lo:
                continue
            r = lay[name][order[lo:hi]].copy()
            r[:, 0] += (ti[t] - si) * T
            r[:, 1] += (tj[t] - sj) * T
            out.append(r)
        if not out:
            continue
        o = np.concatenate(out)
        keep = inCorr(o[:, 0], o[:, 1])
        if name == 'trees':
            dd, _ = treeKD.query(o[:, :2], k=1, distance_upper_bound=TREE_GAP)
            keep &= ~np.isfinite(dd)
        else:
            d1, _ = treeKD.query(o[:, :2], k=1, distance_upper_bound=PLANT_GAP)
            d2, _ = shrubKD.query(o[:, :2], k=1, distance_upper_bound=PLANT_GAP)
            keep &= ~np.isfinite(d1) & ~np.isfinite(d2)
        lay[name] = np.concatenate([lay[name], o[keep]])
        log('%s: %d carried into the corridors' % (name, int(keep.sum())))
    write_recs(DST + '.vbtrees', lay['trees'])
    write_recs(DST + '.vbshrubs', lay['shrubs'])
    # THE GROUND'S COVER AND NDVI: the donor's cells onto the corridor's own, by the same offset
    for ext in ('.vbcov', '.vbndvi'):
        if not os.path.exists(DST + ext):
            shutil.copyfile(SRC + ext, DST + ext + '.part')
            os.replace(DST + ext + '.part', DST + ext)
    cov = np.memmap(DST + '.vbcov', np.uint8, 'r+', 210, (2, W, W))
    ndv = np.memmap(DST + '.vbndvi', np.uint8, 'r+', 16, (W, W))
    cells = 0
    for t in range(len(tj)):
        sj, si = gj[src[t]], gi[src[t]]
        y0, x0, sy0, sx0 = tj[t] * T, ti[t] * T, sj * T, si * T
        m = np.repeat(np.repeat(corr[y0 // C:(y0 + T) // C, x0 // C:(x0 + T) // C], C, 0), C, 1)
        for pl in (0, 1):
            dst = np.array(cov[pl, y0:y0 + T, x0:x0 + T])
            dst[m] = np.asarray(cov[pl, sy0:sy0 + T, sx0:sx0 + T])[m]
            cov[pl, y0:y0 + T, x0:x0 + T] = dst
        dn = np.array(ndv[y0:y0 + T, x0:x0 + T])
        dn[m] = np.asarray(ndv[sy0:sy0 + T, sx0:sx0 + T])[m]
        ndv[y0:y0 + T, x0:x0 + T] = dn
        cells += int(m.sum())
    cov.flush(), ndv.flush()
    log('ground: %.1f km2 of corridor laid with the forest floor beside it' % (cells / 1e6))
    rocks(tj, ti, gj, gi, src, corr)
    r = subprocess.run([os.path.join(TOOLS, 'vbtiles.exe'), SRC + '.vbdem', DST + '.vbcov', DST + '.vbtile', '--align-datum',
                        '1397.275146484375'], capture_output=True, text=True)
    log('vbtiles exit %d %s' % (r.returncode, (r.stdout.strip().splitlines() or [''])[-1]))
    for ext in ('.vbdem', '.vbbed', '.vbbed.coarse', '.vbevt', '.vbplace'):
        if os.path.exists(SRC + ext) and not os.path.exists(DST + ext):
            os.link(SRC + ext, DST + ext)
    log('done: %s.* ready to install' % DST)


def rocks(tj, ti, gj, gi, src, corr):
    """The donor's rock cells (0.5 m) into the corridor's empty ones, by the same offset."""
    f = open(SRC + '.vbrocks', 'rb')
    h = f.read(32)
    x0, z0, cell, tc, tx, ty = struct.unpack('<3f3i', h[8:32])
    offs = np.frombuffer(f.read(8 * tx * ty), np.int64)
    TM = tc * cell
    cache = {}

    def tile(k):
        if k not in cache:
            if 0 <= k < tx * ty and offs[k]:
                f.seek(int(offs[k]))
                b = f.read(tc * tc * 3)
                cache[k] = [np.frombuffer(b[:tc * tc * 2], np.uint16).reshape(tc, tc).copy(),
                            np.frombuffer(b[tc * tc * 2:], np.uint8).reshape(tc, tc).copy()]
            else:
                cache[k] = None
        return cache[k]

    def cellsAt(px, pz):   # block-local metres -> (tile index, row, col)
        wx, wz = px - W / 2, pz - W / 2
        ci = np.floor((wx - x0) / cell).astype(np.int64)
        cj = np.floor((wz - z0) / cell).astype(np.int64)
        return (cj // tc) * tx + (ci // tc), cj % tc, ci % tc

    changed = {}
    added = 0
    s = int(round(1 / cell))   # rock cells a metre (2)
    for t in range(len(tj)):
        sj, si = gj[src[t]], gi[src[t]]
        y0, x0b = tj[t] * T, ti[t] * T
        m = np.repeat(np.repeat(corr[y0 // C:(y0 + T) // C, x0b // C:(x0b + T) // C], C * s, 0), C * s, 1)
        jj, ii = np.nonzero(m)
        if not len(jj):
            continue
        pz = y0 + (jj + 0.5) * cell
        px = x0b + (ii + 0.5) * cell
        dk, dr, dc = cellsAt(px - (ti[t] - si) * T, pz - (tj[t] - sj) * T)
        tk, tr, tcc = cellsAt(px, pz)
        for kk in np.unique(dk):
            dt = tile(int(kk))
            if dt is None:
                continue
            sel = dk == kk
            hv, ev = dt[0][dr[sel], dc[sel]], dt[1][dr[sel], dc[sel]]
            has = hv > 0
            for k2 in np.unique(tk[sel][has]):
                k2 = int(k2)
                if k2 not in changed:
                    t2 = tile(k2)
                    changed[k2] = [t2[0].copy(), t2[1].copy()] if t2 is not None else [np.zeros((tc, tc), np.uint16), np.zeros((tc, tc), np.uint8)]
                q = has & (tk[sel] == k2)
                rr, cc = tr[sel][q], tcc[sel][q]
                empty = changed[k2][0][rr, cc] == 0
                changed[k2][0][rr[empty], cc[empty]] = hv[q][empty]
                changed[k2][1][rr[empty], cc[empty]] = ev[q][empty]
                added += int(empty.sum())
    out = DST + '.vbrocks'
    newOff = np.zeros(tx * ty, np.int64)
    with open(out + '.part', 'wb') as fo:
        fo.write(h)
        fo.write(b'\0' * (8 * tx * ty))
        for k in range(tx * ty):
            if k in changed:
                hh, ee = changed[k]
            elif offs[k]:
                f.seek(int(offs[k]))
                b = f.read(tc * tc * 3)
                hh = np.frombuffer(b[:tc * tc * 2], np.uint16)
                ee = np.frombuffer(b[tc * tc * 2:], np.uint8)
            else:
                continue
            if not np.any(hh):
                continue
            newOff[k] = fo.tell()
            fo.write(np.asarray(hh, np.uint16).tobytes())
            fo.write(np.asarray(ee, np.uint8).tobytes())
        fo.seek(32)
        fo.write(newOff.tobytes())
    f.close()
    os.replace(out + '.part', out)
    log('rocks: %d rock cells carried into the corridors' % added)
    r = subprocess.run([os.path.join(TOOLS, 'rock2boulders.exe'), out, DST + '_split'], capture_output=True, text=True)
    log('rock2boulders exit %d' % r.returncode)
    os.replace(DST + '_split.vbboulders', DST + '.vbboulders')
    r = subprocess.run([os.path.join(TOOLS, 'vbpack.exe'), DST + '_split.vboutcrops', DST + '.vboutcrops'], capture_output=True, text=True)
    log('vbpack exit %d' % r.returncode)
    os.remove(DST + '_split.vboutcrops')   # (unpacked: nothing reads it -- vbpack's .vboutcrops is the game's)


if __name__ == '__main__':
    main()
