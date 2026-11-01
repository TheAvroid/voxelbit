"""THE OLD MOUNTAINS BACK OVER LAKE TAHOE (user 2026-10-31: "restore the mountains to cover up lake tahoe again" -> "your
just restoring the lake tahoe mountains right? before we made it a lake again").

tools/tahoe_fill_lake.py is seeded, but it picks its quilted ridges and its donor forest from the map round the lake --
run on today's map (the east mirrored, the canyon, the sea) it would draw other mountains. So it is run on the ORIGINAL
lake map, as it was when the mountains were made (--fill, from --base tahoe80), and this lays that fill onto today's map:

  the lake        every cell the fill changed (the old lake and its seam ramps): ground, both cover bytes -- and the trees,
                  shrubs, boulders and LANDFIRE species there
  its shore band  ZONE_M round the old water: the ground back to the original banks the fill was ramped to (today's lake
                  beaches flattened them), today's lake SAND back to the original shore's cover and its trees and shrubs;
                  the rest of today's shore (the roads grown over, its rocks) as it is
  everything else today's map, untouched

    py -3 tools/tahoe_fill_transplant.py --fill tahoe80N2 --base tahoe80 --src tahoe80F --dst tahoe80A

Writes <dst>.vbdem/.vbcov/.vbevt/.vbtrees/.vbshrubs/.vbboulders/.vbtile; the rest hard links to --src's (not its lake bed:
a filled lake keeps no survey).
"""
import os, shutil, struct, subprocess, sys, time
import numpy as np
from scipy import ndimage

TOOLS = os.path.dirname(os.path.abspath(__file__))
DEM_DIR = 'C:/voxelbit/engine/assets/dem'


def arg(name, default=None):
    return sys.argv[sys.argv.index(name) + 1] if name in sys.argv else default


FILL = '%s/%s' % (DEM_DIR, arg('--fill', 'tahoe80N2'))
BASE = '%s/%s' % (DEM_DIR, arg('--base', 'tahoe80'))
SRC = '%s/%s' % (DEM_DIR, arg('--src', 'tahoe80F'))
DST = '%s/%s' % (DEM_DIR, arg('--dst', 'tahoe80A'))
W = 80000
H = W / 2.0
R0, R1, C0, C1 = 22000, 57500, 29000, 50000   # tahoe_fill_lake's box (block rows/cols)
LEVEL = 1897.89
ZONE_M = 200.0
M = 4                     # the zone's mask cells, m
STRIP = 1000
OLD_DATUM = 857.035


def log(m):
    print('[%s] %s' % (time.strftime('%H:%M:%S'), m), flush=True)


def mm(p, kind, mode='r'):
    if kind == 'dem':
        return np.memmap(p + '.vbdem', np.float32, mode, 104, (W, W))
    return np.memmap(p + '.vbcov', np.uint8, mode, 210, (2, W, W))


def masks():
    """At M m over the box: the fill's cells (changed vs the base) and the old lake's ZONE_M band."""
    fd, bd = mm(FILL, 'dem'), mm(BASE, 'dem')
    fc, bc = mm(FILL, 'cov'), mm(BASE, 'cov')
    nr, nc = (R1 - R0) // M, (C1 - C0) // M
    changed = np.zeros((nr, nc), bool)
    lake = np.zeros((nr, nc), bool)
    for r0 in range(R0, R1, STRIP):
        r1 = min(R1, r0 + STRIP)
        a, b = np.array(fd[r0:r1, C0:C1]), np.array(bd[r0:r1, C0:C1])
        ca, cb = np.array(fc[0, r0:r1, C0:C1]), np.array(bc[0, r0:r1, C0:C1])
        ch = (np.abs(a - b) > 0.01) | (ca != cb)
        lk = ((cb >> 4) == 5) & (np.abs(b - LEVEL) < 0.05)
        k = (r1 - r0) // M
        changed[(r0 - R0) // M:(r0 - R0) // M + k] = ch[:k * M].reshape(k, M, nc, M).any(axis=(1, 3))
        lake[(r0 - R0) // M:(r0 - R0) // M + k] = lk[:k * M].reshape(k, M, nc, M).any(axis=(1, 3))
    zone = ndimage.distance_transform_edt(~lake) * M <= ZONE_M
    log('the fill changed %.1f km2; the old lake %.1f km2; its %d m zone %.1f km2' %
        (changed.sum() * M * M / 1e6, lake.sum() * M * M / 1e6, int(ZONE_M), zone.sum() * M * M / 1e6))
    return changed, zone


def up(mask, r0, r1):
    """The M m mask over block rows r0..r1 and the box's columns, at 1 m."""
    sub = mask[(r0 - R0) // M:(r1 - R0 + M - 1) // M]
    big = np.repeat(np.repeat(sub, M, 0), M, 1)
    return big[:r1 - r0, :C1 - C0]


def ground(changed, zone):
    t0 = time.time()
    for ext in ('.vbdem', '.vbcov'):
        shutil.copyfile(SRC + ext, DST + ext + '.part')
    log('copied today\'s ground and cover (%.0f s)' % (time.time() - t0))
    fd, fc = mm(FILL, 'dem'), mm(FILL, 'cov')
    sd = mm(SRC, 'dem')
    od = np.memmap(DST + '.vbdem.part', np.float32, 'r+', 104, (W, W))
    oc = np.memmap(DST + '.vbcov.part', np.uint8, 'r+', 210, (2, W, W))
    sand_back = np.zeros_like(changed)
    reverted = 0
    for r0 in range(R0, R1, STRIP):
        r1 = min(R1, r0 + STRIP)
        ch, zn = up(changed, r0, r1), up(zone, r0, r1)
        f_d = np.array(fd[r0:r1, C0:C1])
        s_d = np.array(sd[r0:r1, C0:C1])
        f0, f1 = np.array(fc[0, r0:r1, C0:C1]), np.array(fc[1, r0:r1, C0:C1])
        o0, o1 = np.array(oc[0, r0:r1, C0:C1]), np.array(oc[1, r0:r1, C0:C1])
        take_d = ch | zn                                  # the fill, and the original banks round it
        sand = zn & ~ch & ((o0 >> 4) == 9)                # today's lake sand
        take_c = ch | sand
        reverted += int((take_d & ~ch & (np.abs(f_d - s_d) > 0.05)).sum())
        od[r0:r1, C0:C1] = np.where(take_d, f_d, s_d)
        oc[0, r0:r1, C0:C1] = np.where(take_c, f0, o0)
        oc[1, r0:r1, C0:C1] = np.where(take_c, f1, o1)
        k = (r1 - r0) // M
        sand_back[(r0 - R0) // M:(r0 - R0) // M + k] |= sand[:k * M].reshape(k, M, -1, M).any(axis=(1, 3))
    od.flush(), oc.flush()
    lo, hi = float('inf'), float('-inf')
    for r0 in range(0, W, 4000):
        s = np.array(od[r0:r0 + 4000])
        lo, hi = min(lo, float(s.min())), max(hi, float(s.max()))
    del od, oc
    with open(DST + '.vbdem.part', 'r+b') as f:
        f.seek(64); f.write(struct.pack('<2f', lo, hi))
    for ext in ('.vbdem', '.vbcov'):
        os.replace(DST + ext + '.part', DST + ext)
    log('ground: the fill laid; %.2f km2 of the shore back to its original banks; %.2f km2 of lake sand back to its cover' %
        (reverted / 1e6, sand_back.sum() * M * M / 1e6))
    return sand_back


def in_mask(mask, bx, bz):
    r = ((bz - R0) // M).astype(np.int64)
    c = ((bx - C0) // M).astype(np.int64)
    ok = (r >= 0) & (c >= 0) & (r < mask.shape[0]) & (c < mask.shape[1])
    out = np.zeros(len(bx), bool)
    out[ok] = mask[r[ok], c[ok]]
    return out


def records(ext, size, take, block):
    """Today's records out of `take`, the fill's in it. block: x, z are block metres (trees), else world (boulders)."""
    def read(p):
        b = open(p + ext, 'rb').read()
        n = struct.unpack('<i', b[8:12])[0]
        return b[:8], np.frombuffer(b[12:12 + 4 * size * n], np.float32).reshape(n, size)
    magic, s = read(SRC)
    _, f = read(FILL)
    off = 0.0 if block else H
    keep = ~in_mask(take, s[:, 0].astype(np.float64) + off, s[:, 1].astype(np.float64) + off)
    add = in_mask(take, f[:, 0].astype(np.float64) + off, f[:, 1].astype(np.float64) + off)
    out = np.concatenate([s[keep], f[add]])
    with open(DST + ext + '.part', 'wb') as fo:
        fo.write(magic + struct.pack('<i', len(out)))
        fo.write(out.astype(np.float32).tobytes())
    os.replace(DST + ext + '.part', DST + ext)
    log('%s: %d of today\'s out, %d of the fill\'s in -> %d' % (ext, int((~keep).sum()), int(add.sum()), len(out)))


def species(changed):
    b = open(SRC + '.vbevt', 'rb').read()
    w, h = struct.unpack('<2i', b[8:16])
    x0, z0, cell = struct.unpack('<3f', b[16:28])
    g = np.frombuffer(b[28:], np.int16).reshape(h, w).copy()
    fb = open(FILL + '.vbevt', 'rb').read()
    fg = np.frombuffer(fb[28:], np.int16).reshape(h, w)
    xs = x0 + (np.arange(w) + 0.5) * cell + H
    zs = z0 + (np.arange(h) + 0.5) * cell + H
    X, Z = np.meshgrid(xs, zs)
    m = in_mask(changed, X.ravel(), Z.ravel()).reshape(h, w)
    g[m] = fg[m]
    with open(DST + '.vbevt.part', 'wb') as f:
        f.write(b[:28] + g.tobytes())
    os.replace(DST + '.vbevt.part', DST + '.vbevt')
    log('.vbevt: %d cells the fill\'s species' % int(m.sum()))


def main():
    t0 = time.time()
    changed, zone = masks()
    sand_back = ground(changed, zone)
    take = changed | sand_back
    records('.vbtrees', 4, take, True)
    records('.vbshrubs', 4, take, True)
    records('.vbboulders', 8, changed, False)
    species(changed)
    for ext in ('.vboutcrops', '.vbcavesites', '.vbplace'):
        if os.path.exists(DST + ext):
            os.remove(DST + ext)
        os.link(SRC + ext, DST + ext)
    for ext in ('.vbbed', '.vbbed.coarse'):
        if os.path.exists(DST + ext):
            os.remove(DST + ext)
    r = subprocess.run([os.path.join(TOOLS, 'vbtiles.exe'), DST + '.vbdem', DST + '.vbcov', DST + '.vbtile', '--align-datum',
                        '%.6f' % OLD_DATUM], capture_output=True, text=True)
    if r.returncode != 0:
        sys.exit('vbtiles failed: ' + (r.stderr or r.stdout))
    log('tiles: %s' % r.stdout.strip().splitlines()[-1])
    log('done in %.0f min' % ((time.time() - t0) / 60))


if __name__ == '__main__':
    main()
