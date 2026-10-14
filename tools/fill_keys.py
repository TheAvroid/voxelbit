"""fill_keys.py -- the Tahoe Keys' canals and lagoons made land and forest (user 2026-10-13: "can you fill all of
this land with terrain and forest ... this is the neighborhoods. make it look natural").

  py tools/fill_keys.py plan          the fill mask, rendered -- nothing written
  py tools/fill_keys.py apply         writes it (backups first): .vbdem heights, .vbcov cover, trees + shrubs
  py tools/fill_keys.py tiles         patches the .vbtile's tiles over the box (only while no v1.exe runs)
  py tools/fill_keys.py undo          puts every byte back from the backup

WHAT IS FILLED: inside BOX, the water (cover class 5) that is not the open lake. The lake is told from the canals by
size: the water eroded by ERODE_M keeps the open lake (its piece touching the box's north edge) and loses the narrow
inlets, which cuts the canals and lagoons off it; the lake is that piece grown back by ERODE_M (within the water), and
the rest of the water in the box is filled.

HOW: heights -- each filled metre takes the nearest real ground's height, smoothed (SMOOTH_M), never below the lake
level + LIFT_M, with a gentle real-looking roll (ROLL_M, a smoothed random field); cover -- the DONOR stand's cover
byte at the same offset, so the forest floor is the forest's; trees and shrubs -- the donor stand's own lidar crowns
and shrubs, moved by the same offset, wherever they land on filled ground ("vegetation from lidar": real measured
stands, carried, never a scatter). The donor is natural forest near the Keys, chosen by `plan` (dense, dry, gentle).
"""
import os
import sys
import time

import numpy as np
from scipy import ndimage

D = 'C:/voxelbit/engine/assets/dem/tahoe40'
BACKUP = 'C:/voxelbit/source/places/tahoe40/keys-fill-backup'
W = H = 40000
HALF = 19999.5                       # world = sample - (w - 1) / 2
DEM_OFF, COV_OFF = 104, 210
BOX = (0, 4400, 16000, 18300)        # world x0 x1 z0 z1 -- the Keys, the lagoon west of it, the marsh's edge
ERODE_M = 30                         # half the widest inlet to cut
SMOOTH_M = 8.0
LIFT_M = 0.6
ROLL_M = 0.35
LAKE_Z_EDGE = 'north'
DONOR = None                         # (dx, dz): donor = filled cell + offset; chosen by plan, set by --donor dx dz


def box_slices():
    x0, x1, z0, z1 = BOX
    c0, c1 = int(x0 + HALF), int(x1 + HALF)
    r0, r1 = int(z0 + HALF), int(z1 + HALF)
    return slice(r0, r1), slice(c0, c1)


def maps(mode='r'):
    dem = np.memmap(D + '.vbdem', dtype=np.float32, mode=mode, offset=DEM_OFF, shape=(H, W))
    cov = np.memmap(D + '.vbcov', dtype=np.uint8, mode=mode, offset=COV_OFF, shape=(H, W))
    return dem, cov


MIN_PIECE_M2 = 300   # water pieces smaller than this are pools / mis-read roofs, already drawn as ground -- left alone


def trees(path, sel=None):
    """(n, 4) float32 records: x, z in the DEM's sample grid, height, crown radius."""
    n = int(np.fromfile(path, dtype=np.int32, count=1, offset=8)[0])
    return np.memmap(path, dtype=np.float32, mode='r', offset=12, shape=(n, 4))


def donor_score(fill, dx, dz, dens, cov):
    """How much of the fill the donor offset (world metres) covers with dry, forested ground: fill cells at 20 m."""
    rs, cs = box_slices()
    f20 = fill[::20, ::20]
    r0, c0 = rs.start + int(dz), cs.start + int(dx)
    if r0 < 0 or c0 < 0 or r0 + fill.shape[0] > H or c0 + fill.shape[1] > W:
        return -1.0, 0.0
    dc = np.asarray(cov[r0:r0 + fill.shape[0]:20, c0:c0 + fill.shape[1]:20])
    dry = (dc >> 4) != 5
    # the donor's crowns a hectare per 20 m cell, from the density grid (world x from -20000, 20 m cells)
    gi0 = (BOX[0] + dx + 20000) // 20
    gj0 = (BOX[2] + dz + 20000) // 20
    dd = dens[gj0:gj0 + f20.shape[0], gi0:gi0 + f20.shape[1]] * 25.0   # crowns a 400 m2 cell -> a hectare
    if dd.shape != f20.shape:
        return -1.0, 0.0
    good = dry & (dd >= 120) & (dd <= 600)
    return float((f20 & good).sum()) / max(1, f20.sum()), float(dd[f20 & dry].mean() if (f20 & dry).any() else 0.0)


def fill_mask(cov_box):
    water = (cov_box >> 4) == 5
    k = ERODE_M
    disk = np.hypot(*np.mgrid[-k:k + 1, -k:k + 1]) <= k
    # erosion by a 61 m disk on 8.9 M cells: done at 2 m (half resolution), it is a mask, not a measurement
    w2 = water[::2, ::2]
    d2 = disk[::2, ::2]
    er = ndimage.binary_erosion(w2, structure=d2, border_value=1)
    lab, n = ndimage.label(er)
    north = np.unique(lab[0, :])
    north = north[north > 0]
    lake2 = np.isin(lab, north)
    lake2 = ndimage.binary_dilation(lake2, structure=d2) & w2
    lake = np.repeat(np.repeat(lake2, 2, 0), 2, 1)[:water.shape[0], :water.shape[1]] & water
    fill = water & ~lake
    lab, n = ndimage.label(fill)
    sizes = ndimage.sum(fill, lab, range(1, n + 1))
    keep = np.zeros(n + 1, bool)
    keep[1:] = sizes >= MIN_PIECE_M2
    return keep[lab] & fill, lake, water


def render(path, cov_box, fill, lake, step=4):
    g = np.full(cov_box.shape + (3,), 90, np.uint8)
    g[lake] = (40, 120, 255)
    g[fill] = (255, 200, 40)
    g = g[::step, ::step]
    for k in range(0, cov_box.shape[0], 500):
        g[k // step, :] = (255, 60, 60)
    for k in range(0, cov_box.shape[1], 500):
        g[:, k // step] = (255, 60, 60)
    with open(path, 'wb') as f:
        f.write(b'P6 %d %d 255\n' % (g.shape[1], g.shape[0]))
        f.write(g.tobytes())


def plan(out):
    rs, cs = box_slices()
    dem, cov = maps()
    cb = np.asarray(cov[rs, cs])
    fill, lake, water = fill_mask(cb)
    print('box %s: %.2f km2 of water, %.2f km2 the lake, %.2f km2 to fill' %
          (BOX, water.sum() / 1e6, lake.sum() / 1e6, fill.sum() / 1e6))
    lab, n = ndimage.label(fill)
    sizes = np.sort(ndimage.sum(fill, lab, range(1, n + 1)))[::-1]
    print('fill pieces: %d; the biggest (m2):' % n, [int(s) for s in sizes[:8]])
    render(out, cb, fill, lake)
    print('rendered', out, '(yellow = fill, blue = the lake kept, red lines every 500 m from world', BOX[0], BOX[2], ')')
    # THE DONOR: the crowns' density at 20 m over the whole map, then every offset west and south-west of the Keys
    t = trees(D + '.vbtrees')
    xs, zs = t[:, 0] - HALF, t[:, 1] - HALF
    dens, _, _ = np.histogram2d(zs, xs, bins=[2000, 2000], range=[[-20000, 20000], [-20000, 20000]])
    best = []
    for dx in range(-12000, -3999, 250):
        for dz in range(-4000, 1501, 250):
            s, d = donor_score(fill, dx, dz, dens, cov)
            if s > 0:
                best.append((s, d, dx, dz))
    best.sort(reverse=True)
    for s, d, dx, dz in best[:6]:
        print('  donor offset %+6d %+6d: %.0f%% of the fill on dry forest, %.0f crowns a hectare' % (dx, dz, 100 * s, d))


DONORS = 4            # stands carried, each assigned the 20 m blocks it covers with dry forest, best first
DONOR_APART_M = 1000  # ...at least this far apart, or they are one stand


def find_donors(fill, cov):
    t = trees(D + '.vbtrees')
    dens, _, _ = np.histogram2d(t[:, 1] - HALF, t[:, 0] - HALF, bins=[2000, 2000],
                                range=[[-20000, 20000], [-20000, 20000]])
    cand = []
    for dx in range(-12000, -3999, 250):
        for dz in range(-4000, 1701, 250):
            s, d = donor_score(fill, dx, dz, dens, cov)
            if s > 0:
                cand.append((s, d, dx, dz))
    cand.sort(reverse=True)
    out = []
    for s, d, dx, dz in cand:
        if all(np.hypot(dx - a, dz - b) >= DONOR_APART_M for _, _, a, b in out):
            out.append((s, d, dx, dz))
        if len(out) == DONORS:
            break
    return out, dens


def no_v1():
    import subprocess
    r = subprocess.run(['tasklist', '/FI', 'IMAGENAME eq v1.exe', '/NH'], capture_output=True, text=True)
    return 'v1.exe' not in r.stdout


def apply():
    stamp = time.strftime('%Y%m%d-%H%M%S')
    bdir = BACKUP + '/' + stamp
    os.makedirs(bdir)
    rs, cs = box_slices()
    dem, cov = maps('r+')
    hb = np.array(dem[rs, cs])
    cb = np.array(cov[rs, cs])
    fill, lake, water = fill_mask(cb)
    nt = int(np.fromfile(D + '.vbtrees', dtype=np.int32, count=1, offset=8)[0])
    ns = int(np.fromfile(D + '.vbshrubs', dtype=np.int32, count=1, offset=8)[0])
    # THE BACKUP FIRST: the box's heights and cover as they were, and how many crowns / shrubs the files held
    np.savez_compressed(bdir + '/box.npz', dem=hb, cov=cb, box=np.array(BOX), trees=nt, shrubs=ns)
    print('backup  %s (box heights + cover; trees %d, shrubs %d)' % (bdir, nt, ns))

    # HEIGHTS: the nearest real ground's, smoothed, a gentle roll on it, never under the lake + LIFT_M
    land = ~water
    idx = ndimage.distance_transform_edt(~land, return_distances=False, return_indices=True)
    near = hb[idx[0], idx[1]]
    sm = ndimage.gaussian_filter(near.astype(np.float32), SMOOTH_M)
    rng = np.random.default_rng(0x4B455953)
    roll = ndimage.gaussian_filter(rng.standard_normal(hb.shape).astype(np.float32), 25.0)
    roll *= ROLL_M / max(1e-6, float(roll.std()) * 2.0)
    level = float(np.median(hb[lake])) if lake.any() else float(hb[water].min())
    newh = np.maximum(sm + roll, level + LIFT_M)
    print('heights the lake at %.2f m; filled ground %.2f .. %.2f m' % (level, float(newh[fill].min()), float(newh[fill].max())))

    # THE DONORS, and which 20 m block each one gives
    donors, dens = find_donors(fill, cov)
    for s, d, dx, dz in donors:
        print('donor   %+6d %+6d: %.0f%% of the fill dry forest, %.0f crowns a hectare' % (dx, dz, 100 * s, d))
    f20 = fill[::20, ::20]
    owner = np.full(f20.shape, -1, np.int8)
    for k, (_, _, dx, dz) in enumerate(donors):
        r0, c0 = rs.start + dz, cs.start + dx
        dc = np.asarray(cov[r0:r0 + fill.shape[0]:20, c0:c0 + fill.shape[1]:20])
        gi0, gj0 = (BOX[0] + dx + 20000) // 20, (BOX[2] + dz + 20000) // 20
        dd = dens[gj0:gj0 + f20.shape[0], gi0:gi0 + f20.shape[1]] * 25.0
        ok = f20 & (owner < 0) & ((dc >> 4) != 5) & (dd >= 120) & (dd <= 600)
        owner[ok] = k
    owner[f20 & (owner < 0)] = 0   # (what no stand covers takes the best one's floor, and its trees where it has them)
    own = np.repeat(np.repeat(owner, 20, 0), 20, 1)[:fill.shape[0], :fill.shape[1]]
    print('blocks  ' + ', '.join('donor %d %.0f%%' % (k, 100.0 * (owner == k).sum() / max(1, f20.sum())) for k in range(len(donors))))

    # COVER: the donor's byte at the same offset; its water (or none) -> the nearest real ground's
    newc = cb[idx[0], idx[1]].copy()
    for k, (_, _, dx, dz) in enumerate(donors):
        r0, c0 = rs.start + dz, cs.start + dx
        dcov = np.asarray(cov[r0:r0 + fill.shape[0], c0:c0 + fill.shape[1]])
        m = fill & (own == k) & ((dcov >> 4) != 5)
        newc[m] = dcov[m]

    # TREES AND SHRUBS: the donor's own, moved by its offset, where they land on filled ground it owns
    adds = {}
    for ext in ('vbtrees', 'vbshrubs'):
        t = trees(D + '.' + ext)
        got = []
        for k, (_, _, dx, dz) in enumerate(donors):
            wx, wz = t[:, 0] - HALF, t[:, 1] - HALF
            sel = (wx >= BOX[0] + dx) & (wx < BOX[1] + dx) & (wz >= BOX[2] + dz) & (wz < BOX[3] + dz)
            r = np.array(t[sel])
            ci = np.floor(r[:, 0] - HALF - dx - BOX[0]).astype(int)
            ri = np.floor(r[:, 1] - HALF - dz - BOX[2]).astype(int)
            inb = (ci >= 0) & (ci < fill.shape[1]) & (ri >= 0) & (ri < fill.shape[0])
            r, ci, ri = r[inb], ci[inb], ri[inb]
            keep = fill[ri, ci] & (own[ri, ci] == k)
            r = r[keep]
            r[:, 0] -= dx
            r[:, 1] -= dz
            got.append(r)
        adds[ext] = np.concatenate(got) if got else np.zeros((0, 4), np.float32)
        print('%-8s %d carried onto the fill' % (ext[2:], len(adds[ext])))

    # WRITE: the box, then the records appended and the counts bumped
    hb2 = hb.copy()
    hb2[fill] = newh[fill]
    cb2 = cb.copy()
    cb2[fill] = newc[fill]
    dem[rs, cs] = hb2
    cov[rs, cs] = cb2
    dem.flush()
    cov.flush()
    del dem, cov
    for ext, n0 in (('vbtrees', nt), ('vbshrubs', ns)):
        a = adds[ext].astype(np.float32)
        with open(D + '.' + ext, 'r+b') as f:
            f.seek(12 + 16 * n0)
            f.write(a.tobytes())
            f.truncate()
            f.seek(8)
            f.write(np.int32(n0 + len(a)).tobytes())
    print('written: %.2f km2 filled' % (fill.sum() / 1e6))
    if no_v1():
        tiles()
    else:
        print('a v1.exe is running: the .vbtile is NOT patched -- run `py tools/fill_keys.py tiles` once it closes '
              '(or the next launch rebakes it from the .vbdem, ~6 min)')


LEVELS, TILE = 6, 256
REC = TILE * TILE * 3


def tile_header():
    with open(D + '.vbtile', 'rb') as f:
        b = f.read(128)
    assert b[:7] == b'VBTILE1', 'not a VBTILE1 file'
    levels, tile, w0, h0 = np.frombuffer(b[8:24], np.int32)
    datum = float(np.frombuffer(b[24:28], np.float32)[0])
    return int(levels), int(tile), int(w0), int(h0), datum


def tile_offsets(w0, h0):
    offs, o = [], 128
    for d in range(LEVELS):
        lw, lh = (w0 + (1 << d) - 1) >> d, (h0 + (1 << d) - 1) >> d
        tx, ty = (lw + TILE - 1) // TILE, (lh + TILE - 1) // TILE
        offs.append((o, tx, ty))
        o += tx * ty * REC
    return offs


def make_tile(dem, cov, datum, d, tx, ty):
    """The record DemTiles::bake writes for level d's tile (tx, ty), from the 1 m data -- the same float steps."""
    s = 1 << d
    r0, c0 = ty * TILE * s, tx * TILE * s
    rows, cols = min(TILE * s, H - r0), min(TILE * s, W - c0)   # (a tile over the data's edge holds less)
    lh = (np.asarray(dem[r0:r0 + rows, c0:c0 + cols], np.float32) - np.float32(datum)) * np.float32(10.0)
    lc = np.asarray(cov[r0:r0 + rows:s, c0:c0 + cols:s])
    for _ in range(d):
        # the bake pairs the edge's last sample with itself (x1 = min(lw - 1, x0 + 1)) -- only ever at the data's edge
        if lh.shape[0] % 2:
            lh = np.vstack([lh, lh[-1:]])
        if lh.shape[1] % 2:
            lh = np.hstack([lh, lh[:, -1:]])
        a, b, c, e = lh[0::2, 0::2], lh[0::2, 1::2], lh[1::2, 0::2], lh[1::2, 1::2]
        lh = np.float32(0.25) * (((a + b) + c) + e)
    # ...and a short tile is filled out with its last row and column (the bake's clamp)
    lh = np.pad(lh, ((0, TILE - lh.shape[0]), (0, TILE - lh.shape[1])), mode='edge')
    lc = np.pad(lc, ((0, TILE - lc.shape[0]), (0, TILE - lc.shape[1])), mode='edge')
    hq = np.clip(np.floor(lh + np.float32(0.5)), 0, 65535).astype('<u2')
    return hq.tobytes() + lc.astype(np.uint8).tobytes()


def tiles(check_only=False):
    if not no_v1():
        sys.exit('a v1.exe is running -- close the game first')
    levels, tile, w0, h0, datum = tile_header()
    assert levels == LEVELS and tile == TILE and w0 == W and h0 == H
    offs = tile_offsets(w0, h0)
    dem, cov = maps()
    # THE CHECK FIRST: an untouched tile, rebuilt here, must be the file's byte for byte -- or nothing is written
    with open(D + '.vbtile', 'rb') as f:
        for d in range(LEVELS):
            o, tx, ty = offs[d]
            cx = ((BOX[0] - 6000 + 20000) >> d) // TILE
            cy = ((BOX[2] + 20000) >> d) // TILE
            f.seek(o + (cy * tx + cx) * REC)
            have = f.read(REC)
            mine = make_tile(dem, cov, datum, d, cx, cy)
            if have != mine:
                diff = int(np.count_nonzero(np.frombuffer(have, np.uint8) != np.frombuffer(mine, np.uint8)))
                sys.exit('the tile check FAILED at level %d (%d bytes differ) -- not writing' % (d, diff))
    print('tile check: an untouched tile rebuilt byte-identical at every level')
    if check_only:
        return
    n = 0
    with open(D + '.vbtile', 'r+b') as f:
        for d in range(LEVELS):
            o, tx, ty = offs[d]
            x0, x1 = (int(BOX[0] + HALF) >> d) // TILE, (int(BOX[1] + HALF) >> d) // TILE
            y0, y1 = (int(BOX[2] + HALF) >> d) // TILE, (int(BOX[3] + HALF) >> d) // TILE
            for y in range(y0, y1 + 1):
                for x in range(x0, x1 + 1):
                    f.seek(o + (y * tx + x) * REC)
                    f.write(make_tile(dem, cov, datum, d, x, y))
                    n += 1
    now = time.time()
    os.utime(D + '.vbtile', (now + 2, now + 2))   # newer than the .vbdem: no rebake at the next launch
    print('tiles   %d patched over the box at all %d levels' % (n, LEVELS))


def undo():
    stamps = sorted(os.listdir(BACKUP))
    if not stamps:
        sys.exit('no backup')
    z = np.load(BACKUP + '/' + stamps[-1] + '/box.npz')
    assert tuple(z['box']) == BOX
    rs, cs = box_slices()
    dem, cov = maps('r+')
    dem[rs, cs] = z['dem']
    cov[rs, cs] = z['cov']
    dem.flush()
    cov.flush()
    del dem, cov
    for ext, key in (('vbtrees', 'trees'), ('vbshrubs', 'shrubs')):
        n0 = int(z[key])
        with open(D + '.' + ext, 'r+b') as f:
            f.seek(12 + 16 * n0)
            f.truncate()
            f.seek(8)
            f.write(np.int32(n0).tobytes())
    print('undone from', stamps[-1])
    if no_v1():
        tiles()


if __name__ == '__main__':
    cmd = sys.argv[1] if len(sys.argv) > 1 else 'plan'
    if cmd == 'plan':
        plan(sys.argv[2] if len(sys.argv) > 2 else 'keys_plan.ppm')
    elif cmd == 'apply':
        apply()
    elif cmd == 'tiles':
        tiles()
    elif cmd == 'checktiles':
        tiles(check_only=True)
    elif cmd == 'undo':
        undo()
