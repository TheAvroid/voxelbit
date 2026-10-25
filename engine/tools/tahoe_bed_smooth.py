"""LAKE TAHOE'S BED WITH NO STEEP DROP-OFFS (user 2026-10-25: "theres a steep drop off underwater at the floor bed
located at -23 434 735. investigate, fix, and smooth it out alot more" -- Rubicon Point's wall, world (-4119, 13023),
0 -> 100 m deep over ~130 m, 35-50 deg in the 1998 survey -- then "make sure there are no steep drop offs in lake
tahoe").

    py -3 tools/tahoe_bed_smooth.py --bed IN.vbbed --dem MAP.vbdem --out OUT.vbbed [--deg 12] [--sigma 6]

The .vbbed (world/bedtiles.h: 2 m cells, depth under the surface in cm, 0 = none) is rewritten whole:
  1. every cell is LAND (the DEM not at Lake Tahoe's level 1897.89 m -- other lakes count as land: the survey is
     Tahoe's), SURVEYED, or a HOLE (Tahoe water the survey missed -- much of the shore, which the engine used to fill
     with the nearest survey depth, a wall at the waterline);
  2. THE SLOPE CAP: depth <= min over every known cell q of depth(q) + tan(deg) * distance (land is depth 0) -- a cone
     erosion, two chamfer passes over the 8 neighbours; it only ever RAISES the floor (a wall becomes a ramp from its
     foot's own depth, the shore a beach), never digs;
  3. the holes get the middle of the two slope-capped extensions of the known cells (the cap from above, the same
     cone from below) -- smooth, and no steeper than the cap;
  4. a Gaussian of --sigma m (a blur keeps the cap), land back to 0, every Tahoe water cell at least 1 cm (the engine
     reads 0 as no survey);
  5. OUT.vbbed with every tile that holds Tahoe water, and OUT.vbbed.coarse (the engine's 32 m whole-lake cache, the
     same format BedTiles::buildCoarse writes) beside it, written AFTER it so the engine takes it.
OUT is always a NEW file (written to .part, then moved): a hard link to IN -- the shipped tahoe40's -- is never
written through.
"""
import os, struct, sys, time
import numpy as np
from scipy import ndimage


def arg(name, default=None):
    return sys.argv[sys.argv.index(name) + 1] if name in sys.argv else default


BED, DEM, OUT = arg('--bed'), arg('--dem'), arg('--out')
DEG = float(arg('--deg', 12.0))
SIGMA = float(arg('--sigma', 6.0))
LAKE = 1897.89          # Lake Tahoe's surface, m ASL (the DEM's hydro-flat)
DEM_HDR = 104


def log(m):
    print('[%s] %s' % (time.strftime('%H:%M:%S'), m), flush=True)


def read_bed(path):
    f = open(path, 'rb')
    hd = f.read(32)
    x0, z0, cell = struct.unpack('<3f', hd[8:20])
    tc, tx, ty = struct.unpack('<3i', hd[20:32])
    off = np.frombuffer(f.read(8 * tx * ty), np.int64).reshape(ty, tx)
    cm = np.zeros((ty * tc, tx * tc), np.uint16)
    for b in range(ty):
        for a in range(tx):
            if off[b, a]:
                f.seek(int(off[b, a]))
                cm[b * tc:(b + 1) * tc, a * tc:(a + 1) * tc] = np.frombuffer(f.read(tc * tc * 2), np.uint16).reshape(tc, tc)
    return hd, x0, z0, cell, tc, tx, ty, cm


def cone(f, a):
    """f <- min over q of f(q) + a * (chamfer steps to q), in place: 8 neighbours (a straight, a*sqrt2 diagonal), one
    pass down the rows and one up, each row swept both ways by a running min (+inf: unknown)."""
    b = np.float32(a * np.sqrt(2.0))
    a = np.float32(a)
    H, W = f.shape
    ramp = np.arange(W, dtype=np.float32) * a

    def row(r, p):
        if p is not None:
            np.minimum(r, p + a, out=r)
            np.minimum(r[1:], p[:-1] + b, out=r[1:])
            np.minimum(r[:-1], p[1:] + b, out=r[:-1])
        np.minimum(r, np.minimum.accumulate(r - ramp) + ramp, out=r)
        q = r[::-1]
        np.minimum(q, np.minimum.accumulate(q - ramp) + ramp, out=q)

    for j in range(H):
        row(f[j], f[j - 1] if j else None)
    for j in range(H - 2, -1, -1):
        row(f[j], f[j + 1])
    return f


def slope_deg(d, water, cell):
    gz, gx = np.gradient(d, cell)
    s = np.degrees(np.arctan(np.hypot(gx, gz)))[water]
    return np.percentile(s, [50, 99, 99.9]), float(s.max())


def main():
    t0 = time.time()
    hd, x0, z0, cell, tc, tx, ty, cm = read_bed(BED)
    H, W = cm.shape
    log('bed %s: %d x %d cells of %.0f m, %d tiles stored' % (BED, W, H, cell, int((cm.reshape(ty, tc, tx, tc) > 0).any((1, 3)).sum())))
    # the DEM under every bed cell's middle (the block is centred on world 0)
    n = struct.unpack('<i', open(DEM, 'rb').read(12)[8:12])[0]
    dem = np.memmap(DEM, np.float32, 'r', DEM_HDR, (n, n))
    i0, j0 = int(x0 + cell / 2 + n // 2), int(z0 + cell / 2 + n // 2)
    step = int(cell)
    water = np.zeros((H, W), bool)
    for r0 in range(0, H, 1024):
        r1 = min(H, r0 + 1024)
        s = np.array(dem[j0 + r0 * step:j0 + r1 * step:step, i0:i0 + W * step:step])
        water[r0:r1, :s.shape[1]] = np.abs(s - LAKE) < 0.25
    del dem
    depth = cm.astype(np.float32) * 0.01
    surveyed = water & (cm > 0)
    holes = water & ~surveyed
    log('Tahoe water %.1f km2: surveyed %.1f km2, holes %.1f km2 (%.0f s)' % (
        water.sum() * cell * cell / 1e6, surveyed.sum() * cell * cell / 1e6, holes.sum() * cell * cell / 1e6, time.time() - t0))
    old = depth.copy()
    old[~water] = 0.0
    p, mx = slope_deg(old, surveyed, cell)
    log('before: surveyed slope median %.1f, 99%% %.1f, 99.9%% %.1f, max %.1f deg' % (p[0], p[1], p[2], mx))
    del old
    a = float(np.tan(np.radians(DEG))) * cell
    # 2. the cap from above (land 0, survey, holes unknown)
    up = np.where(holes, np.float32(np.inf), np.where(water, depth, 0.0)).astype(np.float32)
    del depth
    cone(up, a)
    log('cap at %.1f deg (%.3f m a %.0f m cell) done (%.0f s)' % (DEG, a, cell, time.time() - t0))
    # 3. the holes: the middle of the cap and the same cone from below
    lo = np.where(holes, np.float32(np.inf), -up).astype(np.float32)
    cone(lo, a)
    np.negative(lo, out=lo)
    d = np.where(holes, 0.5 * (up + lo), up).astype(np.float32)
    del up, lo
    d[~water] = 0.0
    np.maximum(d, 0.0, out=d)
    log('holes filled (%.0f s)' % (time.time() - t0))
    # 4. the blur
    if SIGMA > 0:
        d = ndimage.gaussian_filter(d, SIGMA / cell, mode='nearest').astype(np.float32)
    d[~water] = 0.0
    d[water] = np.maximum(d[water], 0.01)
    p, mx = slope_deg(d, water, cell)
    log('after: water slope median %.1f, 99%% %.1f, 99.9%% %.1f, max %.1f deg; deepest %.1f m (%.0f s)' % (
        p[0], p[1], p[2], mx, float(d.max()), time.time() - t0))
    out_cm = np.zeros((H, W), np.uint16)
    out_cm[water] = np.clip(np.rint(d[water] * 100.0), 1, 65535).astype(np.uint16)
    del d
    # 5. the file: header as IN's, then the index, then every tile with water in it
    tiles = out_cm.reshape(ty, tc, tx, tc).swapaxes(1, 2)
    keep = (tiles > 0).any((2, 3))
    off = np.zeros((ty, tx), np.int64)
    pos = 32 + 8 * tx * ty
    for b in range(ty):
        for a_ in range(tx):
            if keep[b, a_]:
                off[b, a_] = pos
                pos += tc * tc * 2
    with open(OUT + '.part', 'wb') as f:
        f.write(hd)
        f.write(off.tobytes())
        for b in range(ty):
            for a_ in range(tx):
                if keep[b, a_]:
                    f.write(np.ascontiguousarray(tiles[b, a_]).tobytes())
    os.replace(OUT + '.part', OUT)
    log('wrote %s: %d tiles (%.0f MB)' % (OUT, int(keep.sum()), pos / 1e6))
    # the 32 m whole-lake cache (BedTiles::buildCoarse): the mean of each 16 x 16's surveyed cells, holes from the nearest
    per = 16
    cw, ch = (W + per - 1) // per, (H + per - 1) // per
    pad = np.zeros((ch * per, cw * per), np.uint16)
    pad[:H, :W] = out_cm
    blk = pad.reshape(ch, per, cw, per).astype(np.uint32)
    s, c = blk.sum((1, 3)), (blk > 0).sum((1, 3))
    co = np.where(c > 0, s // np.maximum(c, 1), 0).astype(np.uint16)
    if (c > 0).any():
        idx = ndimage.distance_transform_edt(c == 0, return_distances=False, return_indices=True)
        co = co[idx[0], idx[1]]
    with open(OUT + '.coarse.part', 'wb') as f:
        f.write(struct.pack('<2i', cw, ch))
        f.write(co.astype(np.uint16).tobytes())
    os.replace(OUT + '.coarse.part', OUT + '.coarse')
    log('wrote %s.coarse: %d x %d -- done (%.0f s)' % (OUT, cw, ch, time.time() - t0))


if __name__ == '__main__':
    main()
