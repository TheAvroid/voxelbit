"""THE 10-30 MOUNTAINS OVER LAKE TAHOE, ON TODAY'S MAP (user 2026-11-01: "can you restore the lake tahoe with the mountains
instead of the lake. but keep the current lake version on file as well" -- "im really just interested in getting the same
mountains").

tools/tahoe_fill_lake.py builds its mountains by quilting the Sierra's own relief out of its DONOR area -- read from the
map it is run on. Run on today's map (the island, the east mirrored, the coast) the donor area differs and so would the
mountains. So the fill is run on the ORIGINAL map exactly as on 10-30 (--src tahoe80 --dst tahoe80N2: its fixed seeds give
the same ranges) and this lays its lake region into a copy of today's map:

  inside   every column within TAKE_M of Lake Tahoe's old water (the original map's: cover 5 at the hydro level, the big
           one) takes the fill's -- ground, both cover bytes, the LANDFIRE stand; its trees, shrubs and boulders replace
           the base's there. That reaches past today's widened lake beaches (tahoe_lake_beach x3.8 + beach_clean), so no
           sand ring is left round the new mountains
  seam     the ground eased from the fill's to the base's over FEATHER_M outside it (the two are the same real ground
           there, give or take today's beach easing)
  outside  today's map untouched; .vboutcrops, .vbcavesites, .vbplace, .vbbed linked from it

    py -3 tools/tahoe_transplant_fill.py --base tahoe80B --fill tahoe80N2 --orig tahoe80 --dst tahoe80A

Then tools/vbtiles.exe for <dst>.vbtile (run here).
"""
import os, shutil, struct, subprocess, sys, time

import numpy as np
from scipy import ndimage

TOOLS = os.path.dirname(os.path.abspath(__file__))
DEM = 'C:/voxelbit/engine/assets/dem/'


def arg(name, default):
    return sys.argv[sys.argv.index(name) + 1] if name in sys.argv else default


BASE, FILL, ORIG, DST = (DEM + arg('--base', 'tahoe80B'), DEM + arg('--fill', 'tahoe80N2'), DEM + arg('--orig', 'tahoe80'),
                         DEM + arg('--dst', 'tahoe80A'))
W = 80000
LEVEL = 1897.89
R0, R1, C0, C1 = 21000, 58500, 28000, 51000   # the lake's box (tahoe_fill_lake's) with room for TAKE_M + FEATHER_M
G = 10
TAKE_M = float(arg('--take-m', 320.0))
FEATHER_M = 60.0
STRIP = 500
OLD_DATUM = 857.035
t0 = time.time()


def log(m):
    print('[%5.0f s] %s' % (time.time() - t0, m), flush=True)


def dem_mm(p, mode='r'):
    return np.memmap(p + '.vbdem', np.float32, mode, 104, (W, W))


def cov_mm(p, mode='r'):
    return np.memmap(p + '.vbcov', np.uint8, mode, 210, (2, W, W))


def main():
    # -- the mask, at 10 m: the original lake, and how far out from it each cell is
    od, oc = dem_mm(ORIG), cov_mm(ORIG)
    d10 = np.array([np.asarray(od[r, C0:C1:G]) for r in range(R0, R1, G)])
    c10 = np.array([np.asarray(oc[0, r, C0:C1:G]) for r in range(R0, R1, G)]) >> 4
    w = (c10 == 5) & (np.abs(d10 - LEVEL) < 0.05)
    lab, n = ndimage.label(w)
    sz = ndimage.sum(w, lab, range(1, n + 1))
    lake = lab == (int(np.argmax(sz)) + 1)
    lake = ndimage.binary_fill_holes(lake)
    dist = (ndimage.distance_transform_edt(~lake) * G).astype(np.float32)
    log('lake %.1f km2; taken within %.0f m of it: %.1f km2' % (lake.sum() * G * G / 1e6, TAKE_M, (dist <= TAKE_M).sum() * G * G / 1e6))
    del od, oc

    # -- ground and cover: the base copied, the box rewritten a strip at a time
    for ext in ('.vbdem', '.vbcov'):
        t = time.time()
        shutil.copyfile(BASE + ext, DST + ext + '.part')
        log('%s copied (%.0f s)' % (ext, time.time() - t))
    bd, fd = dem_mm(BASE), dem_mm(FILL)
    fc = cov_mm(FILL)
    dd = np.memmap(DST + '.vbdem.part', np.float32, 'r+', 104, (W, W))
    dc = np.memmap(DST + '.vbcov.part', np.uint8, 'r+', 210, (2, W, W))
    cols = np.arange(C0, C1)
    seamMax = 0.0
    for r0 in range(R0, R1, STRIP):
        r1 = min(R1, r0 + STRIP)
        rows = np.arange(r0, r1)
        # the 10 m distance at every 1 m column (nearest 10 m cell)
        dr = np.clip((rows - R0) // G, 0, dist.shape[0] - 1)
        dcol = np.clip((cols - C0) // G, 0, dist.shape[1] - 1)
        D = dist[dr][:, dcol]
        take = D <= TAKE_M
        feather = (D > TAKE_M) & (D <= TAKE_M + FEATHER_M)
        if not (take.any() or feather.any()):
            continue
        b = np.array(bd[r0:r1, C0:C1])
        f = np.array(fd[r0:r1, C0:C1])
        k = np.clip(1.0 - (D - TAKE_M) / FEATHER_M, 0.0, 1.0)
        k = k * k * (3 - 2 * k)
        out = np.where(take, f, np.where(feather, f * k + b * (1 - k), b)).astype(np.float32)
        edge = feather & (D > TAKE_M + FEATHER_M - G)
        if edge.any():
            seamMax = max(seamMax, float(np.abs(f[edge] - b[edge]).max()))
        dd[r0:r1, C0:C1] = out
        for pl in (0, 1):
            cb = np.array(dc[pl, r0:r1, C0:C1])
            cb[take] = np.asarray(fc[pl, r0:r1, C0:C1])[take]
            dc[pl, r0:r1, C0:C1] = cb
    dd.flush(), dc.flush()
    del dd, dc, bd, fd, fc
    os.replace(DST + '.vbdem.part', DST + '.vbdem')
    os.replace(DST + '.vbcov.part', DST + '.vbcov')
    log('ground + cover laid in (fill vs base at the feather\'s outer edge: up to %.2f m)' % seamMax)

    def inside(x, z):   # file metres (0..W) -> taken?
        i = ((z - R0) // G).astype(np.int64)
        j = ((x - C0) // G).astype(np.int64)
        ok = (i >= 0) & (j >= 0) & (i < dist.shape[0]) & (j < dist.shape[1])
        res = np.zeros(len(x), bool)
        res[ok] = dist[i[ok], j[ok]] <= TAKE_M
        return res

    # -- the stands (LANDFIRE, 30 m): the fill's inside
    bb = open(BASE + '.vbevt', 'rb').read()
    fb = open(FILL + '.vbevt', 'rb').read()
    ew, eh = struct.unpack('<ii', bb[8:16])
    x0, z0, cell = struct.unpack('<3f', bb[16:28])
    be = np.frombuffer(bb[28:28 + 2 * ew * eh], '<i2').reshape(eh, ew).copy()
    fe = np.frombuffer(fb[28:28 + 2 * ew * eh], '<i2').reshape(eh, ew)
    zz, xx = np.mgrid[0:eh, 0:ew]
    wx = x0 + (xx + 0.5) * cell + W / 2.0   # (world -> file metres)
    wz = z0 + (zz + 0.5) * cell + W / 2.0
    m = inside(wx.ravel(), wz.ravel()).reshape(eh, ew)
    be[m] = fe[m]
    with open(DST + '.vbevt', 'wb') as f:
        f.write(bb[:28] + be.tobytes() + bb[28 + 2 * ew * eh:])
    log('.vbevt: %d stands from the fill' % int(m.sum()))

    # -- the records: the base's outside, the fill's inside
    for ext, size, world in (('.vbtrees', 16, False), ('.vbshrubs', 16, False), ('.vbboulders', 32, True)):
        def load(p):
            b = open(p + ext, 'rb').read()
            n = struct.unpack('<i', b[8:12])[0]
            return b[:8], np.frombuffer(b[12:12 + size * n], np.float32).reshape(n, size // 4)
        head, br = load(BASE)
        _, fr = load(FILL)
        off = W / 2.0 if world else 0.0
        keepB = ~inside(br[:, 0].astype(np.float64) + off, br[:, 1].astype(np.float64) + off)
        takeF = inside(fr[:, 0].astype(np.float64) + off, fr[:, 1].astype(np.float64) + off)
        out = np.concatenate([br[keepB], fr[takeF]])
        with open(DST + ext + '.part', 'wb') as f:
            f.write(head + struct.pack('<i', len(out)))
            f.write(out.astype(np.float32).tobytes())
        os.replace(DST + ext + '.part', DST + ext)
        log('%s: %d of the base kept, %d from the fill (%d)' % (ext, int(keepB.sum()), int(takeF.sum()), len(out)))

    # -- the rest: today's, linked
    for ext in ('.vboutcrops', '.vbcavesites', '.vbplace', '.vbbed', '.vbbed.coarse'):
        if os.path.exists(BASE + ext):
            if os.path.exists(DST + ext):
                os.remove(DST + ext)
            os.link(BASE + ext, DST + ext)
    t = time.time()
    r = subprocess.run([os.path.join(TOOLS, 'vbtiles.exe'), DST + '.vbdem', DST + '.vbcov', DST + '.vbtile', '--align-datum',
                        '%.6f' % OLD_DATUM], capture_output=True, text=True)
    if r.returncode != 0:
        sys.exit('vbtiles failed: ' + (r.stderr or r.stdout))
    log('tiles: %s (%.0f s)' % (r.stdout.strip().splitlines()[-1], time.time() - t))
    log('done')


if __name__ == '__main__':
    main()
