"""THE EAST MADE PINE FOREST (user 2026-10-31: "make the entire map the pine forest. only the east of the map needs changing.
remove the canyons from the map. procedurally generate more pine forest to the east" -> "Re-lay real Tahoe lidar").

The desert tools/tahoe_desert_east.py laid east of the Carson Range crest (LANDFIRE 7109 and the oasis 9901 on the species
grid, the Sonoran granite and scrub east of world x 3 km too) becomes Tahoe's own forest, re-laid from the map's real
lidar -- no scatter (the vegetation-from-lidar rule): a POOL of the west's densest forest windows (800 m, all forest cover,
no water, sand, town or desert) is tiled over the east in 500 m tiles, each tile a pool window picked by hash, turned
and mirrored (the 8 ways of a square), their edges wandering (warp, +-140 m -- no square seams). From each window: its
trees and shrubs (x, z, height, crown -- as the lidar found them), its cover (class + the photograph's colour) and its
species (the LANDFIRE cell under each). Over FEATHER m in from the desert's edge the old ground and the new mix in
patches (noise), the crest's real forest running on into the copies. No tree on water, sand, rock or ground steeper
than 38 deg. The ground's shape, rocks, boulders and caves are kept; the place's `desert 0` turns the cactus biome off.

    py -3 tools/tahoe_east_forest.py --src tahoe80X --dst tahoe80Y [--base tahoe80]

Writes <dst>.vbcov/.vbtrees/.vbshrubs/.vbevt/.vbplace; the .vbdem, rocks, boulders, caves and lake bed are hard links
(from --src, else --base). No tiles: tools/island_coast.py runs on it next (or vbtiles).
"""
import os, shutil, struct, sys, time
import numpy as np
from scipy import ndimage

DEM_DIR = 'C:/voxelbit/engine/assets/dem'


def arg(name, default=None):
    return sys.argv[sys.argv.index(name) + 1] if name in sys.argv else default


SRC = '%s/%s' % (DEM_DIR, arg('--src', 'tahoe80X'))
DST = '%s/%s' % (DEM_DIR, arg('--dst', 'tahoe80Y'))
BASE = '%s/%s' % (DEM_DIR, arg('--base', 'tahoe80'))
DEM_HDR, COV_HDR, EVT_HDR = 104, 210, 28
T = 500.0              # the tiles, m
A = 150.0              # each tile's window reaches A past it (the warp's room)
S = 800                # the pool's windows, m (T + 2 A + spare)
FEATHER = 360.0        # old ground and new mix over this, in from the desert's edge
POOL_STEP = 400        # the pool's candidate windows, every POOL_STEP m
POOL_MAX = 1500
EAST_X = 3000.0        # the Sonoran granite and scrub codes count only east of this (the west's 7090/7091 are real)
DESERT = (7109, 9901)
DESERT_EAST = (7090, 7091)
MAX_GRAD = np.tan(np.radians(38.0))
STRIP = 200


def log(m):
    print('[%s] %s' % (time.strftime('%H:%M:%S'), m), flush=True)


def width(p):
    return struct.unpack('<i', open(p, 'rb').read(12)[8:12])[0]


W = width(SRC + '.vbdem')
H = W / 2.0


def bad_code(g):
    return (np.isin(g, DESERT + DESERT_EAST + (7292, 7293)) | ((g >= 7295) & (g <= 7300)) | ((g >= 7900) & (g <= 7939)))


def warp(x, z):
    """The tiles' edges wander: |d| <= 140 m."""
    return (90.0 * np.sin(z / 211.0 + 0.3) + 50.0 * np.sin((x + z) / 97.0 + 1.7),
            90.0 * np.sin(x / 193.0 + 2.2) + 50.0 * np.sin((x - z) / 89.0 + 0.4))


def noise(x, z):
    """0..1, patches of 10..100 m: the feather's mix."""
    n = 0.5 + 0.25 * np.sin(x / 83.0 + 1.1) * np.cos(z / 71.0 + 0.3) + 0.15 * np.sin((x - z) / 37.0 + 2.0) \
        + 0.1 * np.sin(x / 13.1) * np.sin(z / 11.7)
    return np.clip(n, 0.0, 1.0)


def tile_hash(k, l):
    h = ((k.astype(np.int64) * 73856093) ^ (l.astype(np.int64) * 19349663) ^ 0x5bd1e995) & 0xffffffff
    for _ in range(2):
        h = ((h ^ (h >> 16)) * 0x45d9f3b) & 0xffffffff
    return h ^ (h >> 16)


def sym(u, v, s):
    """A tile's point -> its pool window's (the square's 8 ways)."""
    u = np.where(s & 4, S - u, u)
    r = s & 3
    for k in (1, 2, 3):
        m = r >= k
        u, v = np.where(m, v, u), np.where(m, S - u, v)
    return u, v


def isym(u, v, s):
    """sym's inverse: a pool window's point -> the tile's."""
    r = s & 3
    for k in (1, 2, 3):
        m = r >= k
        u, v = np.where(m, S - v, u), np.where(m, u, v)
    return np.where(s & 4, S - u, u), v


def tile_of(x, z):
    dx, dz = warp(x, z)
    return np.floor((x + dx) / T).astype(np.int64), np.floor((z + dz) / T).astype(np.int64)


class Evt:
    def __init__(self, path):
        b = open(path, 'rb').read()
        self.head = b[:EVT_HDR]
        self.w, self.h = struct.unpack('<2i', b[8:16])
        self.x0, self.z0, self.cell = struct.unpack('<3f', b[16:28])
        self.g = np.frombuffer(b[EVT_HDR:], np.int16).reshape(self.h, self.w).copy()

    def at(self, x, z):
        i = np.clip(np.floor((x - self.x0) / self.cell).astype(np.int64), 0, self.w - 1)
        j = np.clip(np.floor((z - self.z0) / self.cell).astype(np.int64), 0, self.h - 1)
        return self.g[j, i]


def desert_weight(ev):
    xs = ev.x0 + (np.arange(ev.w) + 0.5) * ev.cell
    zs = ev.z0 + (np.arange(ev.h) + 0.5) * ev.cell
    inmap = (np.abs(xs)[None, :] < H) & (np.abs(zs)[:, None] < H)
    M = (np.isin(ev.g, DESERT) | (np.isin(ev.g, DESERT_EAST) & (xs[None, :] > EAST_X))) & inmap
    dist = ndimage.distance_transform_edt(M | ~inmap) * ev.cell   # (the map's edge is no desert edge)
    t = np.clip(dist / FEATHER, 0.0, 1.0)
    wg = np.where(M, t * t * (3 - 2 * t), 0.0).astype(np.float32)
    log('desert: %.0f km2 of the map (%d cells)' % (M.sum() * ev.cell ** 2 / 1e6, M.sum()))
    return M, wg


def weight_at(ev, wg, x, z):
    fx = (x - ev.x0) / ev.cell - 0.5
    fz = (z - ev.z0) / ev.cell - 0.5
    return ndimage.map_coordinates(wg, [fz, fx], order=1, mode='constant', cval=0.0)


def read_recs(path):
    b = open(path, 'rb').read()
    n = struct.unpack('<i', b[8:12])[0]
    return b[:8], np.frombuffer(b[12:12 + 16 * n], np.float32).reshape(n, 4).copy()


def pool(ev, trees):
    cov = np.memmap(SRC + '.vbcov', np.uint8, 'r', COV_HDR, (2, W, W))
    cs = np.array(cov[0, 5::10, 5::10]) >> 4   # (the cover's class every 10 m)
    log('pool: cover sampled')
    nc = W // 100
    dens = np.zeros(nc * nc, np.int64)
    for a in range(0, len(trees), 5000000):
        t = trees[a:a + 5000000]
        ix = np.clip((t[:, 0] // 100).astype(np.int64), 0, nc - 1)
        iz = np.clip((t[:, 1] // 100).astype(np.int64), 0, nc - 1)
        dens += np.bincount(iz * nc + ix, minlength=nc * nc)
    dens = dens.reshape(nc, nc)
    bad = bad_code(ev.g)
    cand = []
    q = S // 10
    for bz in range(0, W - S, POOL_STEP):
        for bx in range(0, W - S, POOL_STEP):
            c = cs[bz // 10:bz // 10 + q, bx // 10:bx // 10 + q]
            if np.isin(c, (5, 9, 10, 11)).any() or (c == 1).mean() < 0.7:
                continue
            i0 = int((bx - H - ev.x0) // ev.cell); j0 = int((bz - H - ev.z0) // ev.cell)
            n = int(S // ev.cell) + 2
            if i0 < 0 or j0 < 0 or bad[j0:j0 + n, i0:i0 + n].any():
                continue
            cand.append((int(dens[bz // 100:(bz + S) // 100, bx // 100:(bx + S) // 100].sum()), bx, bz))
    cand.sort(reverse=True)
    top = cand[:max(1, len(cand) // 2)]
    rng = np.random.default_rng(7)
    pick = [top[i] for i in sorted(rng.choice(len(top), min(POOL_MAX, len(top)), replace=False))]
    pick.sort(key=lambda p: (p[2], p[1]))
    log('pool: %d forest windows qualify, %d picked from the densest half (%d..%d trees a window)' %
        (len(cand), len(pick), min(p[0] for p in pick), max(p[0] for p in pick)))
    org = np.array([(p[1], p[2]) for p in pick], np.int64)
    pc = np.empty((len(pick), S, S), np.uint8)
    for i, (bx, bz) in enumerate(org):
        pc[i] = cov[0, bz:bz + S, bx:bx + S]
    del cov
    log('pool: cover windows read (%.0f MB)' % (pc.nbytes / 1e6))
    return org, pc


def window_recs(org, recs):
    """Each pool window's records, in its own metres."""
    nc = W // 100
    cell = np.clip((recs[:, 1] // 100).astype(np.int64), 0, nc - 1) * nc + np.clip((recs[:, 0] // 100).astype(np.int64), 0, nc - 1)
    order = np.argsort(cell, kind='stable')
    cs = cell[order]
    out = []
    for bx, bz in org:
        idx = []
        for r in range(bz // 100, (bz + S) // 100):
            a = np.searchsorted(cs, r * nc + bx // 100)
            b = np.searchsorted(cs, r * nc + (bx + S) // 100)
            idx.append(order[a:b])
        w = recs[np.concatenate(idx)].copy()
        w[:, 0] -= bx
        w[:, 1] -= bz
        out.append(w)
    return out


def donor(org, x, z):
    """World points -> (pool window, its x, its z in metres)."""
    k, l = tile_of(x, z)
    u = x - (k * T - A)
    v = z - (l * T - A)
    h = tile_hash(k, l)
    pi = (h % len(org)).astype(np.int64)
    du, dv = sym(u, v, (h >> 12) & 7)
    return pi, du, dv


def cover(ev, M, wg, org, pc):
    t0 = time.time()
    shutil.copyfile(SRC + '.vbcov', DST + '.vbcov.part')
    log('cover: copied (%.0f s)' % (time.time() - t0))
    cov = np.memmap(DST + '.vbcov.part', np.uint8, 'r+', COV_HDR, (2, W, W))
    js, is_ = np.where(M)
    cx0 = max(0, int(ev.x0 + is_.min() * ev.cell + H) - 40); cx1 = min(W, int(ev.x0 + (is_.max() + 1) * ev.cell + H) + 40)
    rz0 = max(0, int(ev.z0 + js.min() * ev.cell + H) - 40); rz1 = min(W, int(ev.z0 + (js.max() + 1) * ev.cell + H) + 40)
    wx = (np.arange(cx0, cx1) - H + 0.5)
    took = mixed = 0
    for r0 in range(rz0, rz1, STRIP):
        r1 = min(rz1, r0 + STRIP)
        wz = (np.arange(r0, r1) - H + 0.5)
        X = np.broadcast_to(wx[None, :], (r1 - r0, cx1 - cx0))
        Z = np.broadcast_to(wz[:, None], (r1 - r0, cx1 - cx0))
        w = weight_at(ev, wg, X.ravel(), Z.ravel()).reshape(X.shape)
        sel = w > 1e-3
        if not sel.any():
            continue
        c0 = np.array(cov[0, r0:r1, cx0:cx1])
        x, z = X[sel], Z[sel]
        old = c0[sel]
        take = noise(x, z) < w[sel]
        new = old.copy()
        cls = old >> 4
        # the old ground left in the mix: its desert floor a dry meadow (grass, no sand)
        new = np.where(np.isin(cls, (10, 11)), (6 << 4) | (old & 15), new).astype(np.uint8)
        if take.any():
            pi, du, dv = donor(org, x[take], z[take])
            d = pc[pi, np.clip(dv.astype(np.int64), 0, S - 1), np.clip(du.astype(np.int64), 0, S - 1)]
            dc = d >> 4
            d = np.where(np.isin(dc, (3, 5, 9, 10, 11)), (1 << 4) | (d & 15), d).astype(np.uint8)
            keep = np.isin(cls[take], (3, 5, 9))   # (the ground's rock, water and sand stay)
            nt = new[take]
            nt[~keep] = d[~keep]
            new[take] = nt
            took += int(take.sum())
        mixed += int((~take).sum())
        c0[sel] = new
        cov[0, r0:r1, cx0:cx1] = c0
        if (r0 - rz0) % 10000 < STRIP:
            log('cover: row %d km' % (r0 // 1000))
    cov.flush()
    del cov
    os.replace(DST + '.vbcov.part', DST + '.vbcov')
    log('cover: %.0f km2 re-laid from the pool, %.0f km2 of the old ground left in the mix (%.0f min)' %
        (took / 1e6, mixed / 1e6, (time.time() - t0) / 60))


def species(ev, M, org):
    js, is_ = np.where(M)
    x = ev.x0 + (is_ + 0.5) * ev.cell
    z = ev.z0 + (js + 0.5) * ev.cell
    pi, du, dv = donor(org, x, z)
    code = ev.at(org[pi, 0] - H + du, org[pi, 1] - H + dv)
    bad = bad_code(code)
    if bad.any():
        vals, cnt = np.unique(code[~bad], return_counts=True)
        code = np.where(bad, vals[np.argmax(cnt)], code)
    g = ev.g.copy()
    g[js, is_] = code
    with open(DST + '.vbevt.part', 'wb') as f:
        f.write(ev.head + g.tobytes())
    os.replace(DST + '.vbevt.part', DST + '.vbevt')
    vals, cnt = np.unique(code, return_counts=True)
    top = sorted(zip(cnt, vals), reverse=True)[:6]
    log('.vbevt: %d desert cells now the pool\'s species (top: %s; %d bad ones the commonest)' %
        (len(code), ', '.join('%d x%d' % (v, c) for c, v in top), int(bad.sum())))


def plants(ev, M, wg, org, ext, recs, dem, cov, magic):
    win = window_recs(org, recs)
    # the desert's own plants out where the new ground came in
    x = recs[:, 0].astype(np.float64) - H
    z = recs[:, 1].astype(np.float64) - H
    js, is_ = np.where(M)
    xmin = ev.x0 + is_.min() * ev.cell - 40
    near = x > xmin
    drop = np.zeros(len(recs), bool)
    idx = np.where(near)[0]
    for a in range(0, len(idx), 4000000):
        q = idx[a:a + 4000000]
        drop[q] = noise(x[q], z[q]) < weight_at(ev, wg, x[q], z[q])
    kept = recs[~drop]
    # the pool's laid on every tile the desert touches
    k0 = int(np.floor((xmin - A) / T)); k1 = int(np.ceil((H + A) / T))
    l0 = int(np.floor((ev.z0 + js.min() * ev.cell - 40 - A) / T)); l1 = int(np.ceil((ev.z0 + (js.max() + 1) * ev.cell + 40 + A) / T))
    added = []
    n_try = n_slope = n_ground = 0
    for l in range(l0, l1):
        rows = []
        for k in range(k0, k1):
            # the tile's reach (the warp) on the species grid: any desert weight there?
            i0 = int((k * T - A - ev.x0) // ev.cell); i1 = int((k * T + T + A - ev.x0) // ev.cell) + 1
            j0 = int((l * T - A - ev.z0) // ev.cell); j1 = int((l * T + T + A - ev.z0) // ev.cell) + 1
            if i1 <= 0 or j1 <= 0 or not wg[max(0, j0):j1, max(0, i0):i1].any():
                continue
            h = tile_hash(np.array([k]), np.array([l]))[0]
            src = win[int(h % len(org))]
            if not len(src):
                continue
            s = np.full(len(src), (h >> 12) & 7, np.int64)
            u, v = isym(src[:, 0].astype(np.float64), src[:, 1].astype(np.float64), s)
            X = k * T - A + u
            Z = l * T - A + v
            tk, tl = tile_of(X, Z)
            ok = (tk == k) & (tl == l) & (np.abs(X) < H - 3) & (np.abs(Z) < H - 3)
            if not ok.any():
                continue
            out = src[ok].copy()
            X, Z = X[ok], Z[ok]
            ok = noise(X, Z) < weight_at(ev, wg, X, Z)
            out[:, 0] = X + H
            out[:, 1] = Z + H
            rows.append(out[ok])
        if not rows:
            continue
        out = np.concatenate(rows)
        n_try += len(out)
        c = np.clip(out[:, 0].astype(np.int64), 2, W - 3)
        r = np.clip(out[:, 1].astype(np.int64), 2, W - 3)
        cls = cov[0, r, c] >> 4
        g = np.isin(cls, (3, 5, 9, 10, 11))
        gx = (dem[r, c + 2] - dem[r, c - 2]) / 4.0
        gz = (dem[r + 2, c] - dem[r - 2, c]) / 4.0
        steep = np.hypot(gx, gz) > MAX_GRAD
        n_ground += int(g.sum())
        n_slope += int((steep & ~g).sum())
        added.append(out[~(g | steep)])
        if l % 20 == 0:
            log('%s: tile row %d of %d..%d' % (ext, l, l0, l1))
    add = np.concatenate(added) if added else np.zeros((0, 4), np.float32)
    allr = np.concatenate([kept, add])
    with open(DST + ext + '.part', 'wb') as f:
        f.write(magic + struct.pack('<i', len(allr)))
        f.write(allr.astype(np.float32).tobytes())
    os.replace(DST + ext + '.part', DST + ext)
    log('%s: %d of the desert\'s out, %d of the pool\'s laid in (%d on water/sand/rock and %d too steep left out) -> %d' %
        (ext, int(drop.sum()), len(add), n_ground, n_slope, len(allr)))


def links():
    for ext in ('.vbdem', '.vboutcrops', '.vbboulders', '.vbcavesites', '.vbbed', '.vbbed.coarse'):
        src = SRC + ext if os.path.exists(SRC + ext) else BASE + ext
        if not os.path.exists(src):
            log('(%s: none)' % ext)
            continue
        if os.path.exists(DST + ext):
            os.remove(DST + ext)
        os.link(src, DST + ext)
        log('%s: linked to %s' % (ext, os.path.basename(src)))


def place():
    lines = []
    for p in (SRC + '.vbplace', BASE + '.vbplace'):
        if os.path.exists(p):
            lines = [l.rstrip('\n') for l in open(p) if not (l.split() and l.split()[0] == 'desert')]
            break
    if not lines:
        lines = ['name tahoe']
    lines.append('desert 0')
    lines.append('# east forest: tools/tahoe_east_forest.py --src %s (%s) -- the desert re-laid from the west\'s lidar forest'
                 % (os.path.basename(SRC), time.strftime('%Y-%m-%d')))
    with open(DST + '.vbplace', 'w', newline='\n') as f:
        f.write('\n'.join(lines) + '\n')
    log('.vbplace written (desert 0)')


def main():
    t0 = time.time()
    ev = Evt(SRC + '.vbevt' if os.path.exists(SRC + '.vbevt') else BASE + '.vbevt')
    M, wg = desert_weight(ev)
    magic_t, trees = read_recs(SRC + '.vbtrees')
    log('trees read: %d' % len(trees))
    org, pc = pool(ev, trees)
    cover(ev, M, wg, org, pc)
    del pc
    species(ev, M, org)
    links()
    dem = np.memmap(SRC + '.vbdem', np.float32, 'r', DEM_HDR, (W, W))
    cov = np.memmap(DST + '.vbcov', np.uint8, 'r', COV_HDR, (2, W, W))
    plants(ev, M, wg, org, '.vbtrees', trees, dem, cov, magic_t)
    del trees
    magic_s, shrubs = read_recs(SRC + '.vbshrubs')
    plants(ev, M, wg, org, '.vbshrubs', shrubs, dem, cov, magic_s)
    place()
    log('done in %.0f min' % ((time.time() - t0) / 60))


if __name__ == '__main__':
    main()
