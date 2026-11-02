"""THE GRAND CANYON IN THE PINE FOREST (user 2026-10-31: "can you merge the canyons map to the pine forest map" ->
"Inside, east side" + "Shift canyon to fit").

The 20 km canyon (source/places/canyon/bake/gca20) is laid into the 80 km Tahoe block over the Nevada desert on its east
side: flush with the block's EAST edge (the map's end -- no seam there), rows centred on the block's middle (due east of
the lake). The canyon is LOWERED as a whole by SHIFT (the median of Tahoe's ground just outside the three seams less the
canyon's own along them), so its rims meet the desert and it keeps its full depth; over FEATHER m inside the west, north
and south edges the heights blend from Tahoe's to the canyon's and the cover and plants take one or the other a metre at
a time by the same weight (dithered, as tahoe_paste_inner). The canyon's water inside the band (its river ramping up to
the desert) becomes bare ground -- a sloped river would be a sloped lake.

The river then sits far under Tahoe's old lowest ground, so the block's DATUM goes down with it (vbtiles --align-datum
on the old datum's 10 cm lattice): world y moves up by the difference -- the engine's homes convert by the datum, the
houses and /sethome lines carry the datum they were saved on (app_room / app_spawn). The .vbplace keeps the horizon's
plain at the old lowest ground (plain) and names the canyon's square and its shift (canyon) for the engine.

    py -3 tools/tahoe_paste_canyon.py [--src tahoe80Q] [--dst tahoe80R] [--feather 1500] [--row0 30000]

Writes engine/assets/dem/<dst>.*: .vbdem/.vbcov/.vbtrees/.vbshrubs/.vbboulders/.vbcavesites/.vbevt/.vbplace its own,
.vbtile rebuilt (vbtiles), .vbbed(.coarse) only with --bed (see links); .vboutcrops by tools/rockmerge (the canyon's 0.25 m rocks onto
Tahoe's 0.5 m lattice).
"""
import os, shutil, struct, subprocess, sys, time
import numpy as np

TOOLS = os.path.dirname(os.path.abspath(__file__))
DEM_DIR = 'C:/voxelbit/engine/assets/dem'


def arg(name, default=None):
    return sys.argv[sys.argv.index(name) + 1] if name in sys.argv else default


SRC = '%s/%s' % (DEM_DIR, arg('--src', 'tahoe80Q'))
DST = '%s/%s' % (DEM_DIR, arg('--dst', 'tahoe80R'))
CAN = arg('--canyon', 'C:/voxelbit/source/places/canyon/bake/gca20')
FEATHER = int(arg('--feather', 1500))
# ON TOP OF THE LAND (user 2026-10-31: "the canyons seem to go downwards from the regular terrain. can we shift the canyon
# to sit ontop of terrain instead of below water level"): the canyon RAISED so its river (its lowest ground) meets the
# land outside its seams and its rims stand over it as a plateau -- the datum stays Tahoe's own (nothing goes under it)
ON_TOP = '--on-top' in sys.argv
W = 80000
WG = struct.unpack('<i', open(CAN + '.vbdem', 'rb').read(12)[8:12])[0]   # the canyon's own size (20 or 30 km)
C0 = W - WG                          # the canyon's west column in the block: flush with its east edge
R0 = int(arg('--row0', (W - WG) // 2))   # its north row: centred north-south
# ...OR IN THE BOTTOM RIGHT CORNER (user 2026-10-31: "remove the current canyon position on the map and put it in the
# bottom right corner"): flush with the east AND the south edge -- seams only on its west and north
if arg('--corner') == 'se':
    R0 = W - WG
# THE SEAMS: the sides that meet Tahoe (a side on the map's own edge has none) -- 1 west, 2 north, 4 east, 8 south
SEAMS = (1 if C0 > 0 else 0) | (2 if R0 > 0 else 0) | (4 if C0 + WG < W else 0) | (8 if R0 + WG < W else 0)
CX, CZ = C0 + WG / 2 - W / 2, R0 + WG / 2 - W / 2   # the canyon's world (0, 0) in Tahoe's world
DEM_HDR, COV_HDR = 104, 210
STRIP = 1000
OLD_DATUM = 857.035   # tahoe80Q's (its .vbtile) -- the lattice the new datum keeps


def log(m):
    print('[%s] %s' % (time.strftime('%H:%M'), m), flush=True)


# A SEAM THAT WANDERS (user 2026-10-31: "blend in the canyon more naturally with the pine forest and surrounding biomes"):
# the distance in from a seam side moved by a smooth wave of the WORLD position, +-WARP_M -- shifted in by WARP_M, so it
# never reaches past the square (nothing of the canyon outside its own data). place.h canyonWeight, TraceGround's
# canyonHere and tools/rockmerge.cpp take the same wave (the .vbplace's canyon line says so)
WARP = (2 if arg('--warp') == '2' else 1) if '--warp' in sys.argv else 0   # (--warp 2: and the lobes)
WARP_M = 1320.0
ROUND = float(arg('--round', 0))


def warp(wx, wz):
    return 900.0 * np.sin(wx / 2300.0 + 1.3) * np.cos(wz / 1900.0 + 0.7) + 420.0 * np.sin((wx + wz) / 830.0 + 2.1)


def seam_dist(i, j):
    """Metres in from the nearest SEAM side (SEAMS); a side on the map's edge is no seam."""
    shape = np.broadcast(np.asarray(i), np.asarray(j)).shape
    a = np.full(shape, 1e9)
    b = np.full(shape, 1e9)
    if SEAMS & 1: a = np.minimum(a, i)
    if SEAMS & 4: a = np.minimum(a, WG - 1 - i)
    if SEAMS & 2: b = np.minimum(b, j)
    if SEAMS & 8: b = np.minimum(b, WG - 1 - j)
    # ROUND CORNERS (user 2026-10-31: "infuse it naturally with the current map ... blend it in organically and
    # naturally"): where two seams meet, a quarter circle of ROUND m -- no square corner (place.h canyonRound)
    corner = (a < ROUND) & (b < ROUND)
    d = np.where(corner, ROUND - np.hypot(ROUND - np.minimum(a, ROUND), ROUND - np.minimum(b, ROUND)), np.minimum(a, b))
    if WARP:
        wx, wz = np.asarray(i, np.float64) + C0 - W / 2.0, np.asarray(j, np.float64) + R0 - W / 2.0
        d = d - WARP_M + warp(wx, wz)
        if WARP >= 2:   # (place.h canyonLobe, kCanyonLobeM)
            d = d - 3000.0 * (0.5 + 0.28 * np.sin(wx / 4100.0 + 0.4) * np.cos(wz / 3700.0 + 1.9) + 0.22 * np.sin((wx - 0.6 * wz) / 2900.0 + 0.8))
    return d


# ...OR THE CANYON'S OWN SHAPE (user 2026-11-02: "more irregular like this picture" + "where the red circle is, the land
# is very flat"): --mask <file>.vbcanyon, tools/canyon_mask.py's -- the rugged, lidar-flown canyon only, its weights on a
# 50 m lattice over the square, bilinear (place.h canyonWeight, TraceGround's canyonHere and rockmerge read the same
# file the same way). Warp 3 in the place's canyon line says so.
MASK = arg('--mask')
if MASK:
    _mb = open(MASK, 'rb').read()
    assert _mb[:8] == b'VBCANYM1', MASK + ': not a VBCANYM1'
    MASK_N, MASK_CELL = struct.unpack('<i', _mb[8:12])[0], struct.unpack('<f', _mb[12:16])[0]
    MASK_W = np.frombuffer(_mb[28:], np.float32).reshape(MASK_N, MASK_N).astype(np.float64)
    WARP = 3


def mask_weight(i, j):
    u = np.clip(np.asarray(i, np.float64) / MASK_CELL, 0, MASK_N - 1.000001)
    v = np.clip(np.asarray(j, np.float64) / MASK_CELL, 0, MASK_N - 1.000001)
    i0, j0 = np.floor(u).astype(np.int64), np.floor(v).astype(np.int64)
    fu, fv = u - i0, v - j0
    return ((MASK_W[j0, i0] * (1 - fu) + MASK_W[j0, i0 + 1] * fu) * (1 - fv) +
            (MASK_W[j0 + 1, i0] * (1 - fu) + MASK_W[j0 + 1, i0 + 1] * fu) * fv)


def weight(i, j):
    """Canyon columns i, rows j -> how much is the canyon's: 0 at a seam side, 1 FEATHER m in (seam_dist)."""
    if MASK:
        return mask_weight(i, j)
    d = seam_dist(i, j).astype(np.float64)
    t = np.clip(d / FEATHER, 0.0, 1.0)
    return t * t * (3 - 2 * t)


def dither(i, j):
    """A fixed 0..1 per metre (the same metre always the same), so a cell's cover and its plants choose alike."""
    h = (i.astype(np.uint64) * np.uint64(73856093)) ^ (j.astype(np.uint64) * np.uint64(19349663))
    h = (h ^ (h >> np.uint64(13))) * np.uint64(0x5bd1e995)
    return ((h >> np.uint64(8)) & np.uint64(0xffff)).astype(np.float64) / 65536.0


def wins(i, j):
    """The canyon's cells: inside its square and the dither under the weight."""
    i, j = np.asarray(i), np.asarray(j)
    inside = (i >= 0) & (i < WG) & (j >= 0) & (j < WG)
    ci, cj = np.clip(i, 0, WG - 1), np.clip(j, 0, WG - 1)
    return inside & (dither(ci, cj) < weight(ci, cj))


def copy(ext):
    t0 = time.time()
    if os.path.exists(DST + ext):
        os.remove(DST + ext)
    shutil.copyfile(SRC + ext, DST + ext + '.part')
    os.replace(DST + ext + '.part', DST + ext)
    log('copied %s (%.0f s)' % (ext, time.time() - t0))


def shift_for():
    """Tahoe's ground just outside the west, north and south seams against the canyon's own along them (medians: the
    gorge crosses the west seam)."""
    dem = np.memmap(SRC + '.vbdem', np.float32, 'r', DEM_HDR, (W, W))
    can = np.memmap(CAN + '.vbdem', np.float32, 'r', DEM_HDR, (WG, WG))
    out, own = [], []
    if SEAMS & 1: out.append(np.array(dem[R0:R0 + WG, C0 - 50])), own.append(np.array(can[:, 0]))
    if SEAMS & 2: out.append(np.array(dem[R0 - 50, C0:C0 + WG])), own.append(np.array(can[0, :]))
    if SEAMS & 4: out.append(np.array(dem[R0:R0 + WG, C0 + WG + 49])), own.append(np.array(can[:, WG - 1]))
    if SEAMS & 8: out.append(np.array(dem[R0 + WG + 49, C0:C0 + WG])), own.append(np.array(can[WG - 1, :]))
    out, own = np.concatenate(out), np.concatenate(own)
    if ON_TOP:
        low = float(np.array(can[::10, ::10]).min())
        s = float(np.median(out)) - low
        log("seams: Tahoe outside median %.0f m, the canyon's river %.0f m -> shift %+.0f m (on top)" % (np.median(out), low, s))
        return s
    s = float(np.median(out) - np.median(own))
    log('seams: Tahoe outside median %.0f m, the canyon along them %.0f m -> shift %.0f m' % (np.median(out), np.median(own), s))
    return s


def ground(shift):
    for ext in ('.vbdem', '.vbcov'):
        copy(ext)
    dem = np.memmap(DST + '.vbdem', np.float32, 'r+', DEM_HDR, (W, W))
    cov = np.memmap(DST + '.vbcov', np.uint8, 'r+', COV_HDR, (2, W, W))
    cdem = np.memmap(CAN + '.vbdem', np.float32, 'r', DEM_HDR, (WG, WG))
    ccov = np.memmap(CAN + '.vbcov', np.uint8, 'r', COV_HDR, (2, WG, WG))
    lo, hi = struct.unpack('<2f', open(SRC + '.vbdem', 'rb').read(DEM_HDR)[64:72])
    i = np.arange(WG)
    dried = 0
    for j0 in range(0, WG, STRIP):
        j1 = min(WG, j0 + STRIP)
        jj = np.arange(j0, j1)[:, None]
        w = weight(i[None, :], jj)
        take = dither(i[None, :], jj) < w
        r0, r1, c0, c1 = R0 + j0, R0 + j1, C0, C0 + WG
        a = np.array(dem[r0:r1, c0:c1], np.float64)
        b = np.array(cdem[j0:j1], np.float64) + shift
        new = (a + (b - a) * w).astype(np.float32)
        dem[r0:r1, c0:c1] = new
        lo, hi = min(lo, float(new.min())), max(hi, float(new.max()))
        c, s = np.array(ccov[0, j0:j1]), np.array(ccov[1, j0:j1])
        dry = ((c >> 4) == 5) & (w < 0.999)   # the canyon's water in the band: bare ground, no shore
        c[dry] = (6 << 4) | (c[dry] & 0x0F)
        s[dry] = 0
        dried += int(dry.sum())
        for p, src in ((0, c), (1, s)):
            cv = np.array(cov[p, r0:r1, c0:c1])
            cv[take] = src[take]
            cov[p, r0:r1, c0:c1] = cv
        if j0 % 5000 == 0:
            log('ground: canyon row %d km' % (j0 // 1000))
    dem.flush(), cov.flush()
    del dem, cov
    with open(DST + '.vbdem', 'r+b') as f:
        f.seek(64)
        f.write(struct.pack('<2f', lo, hi))
    log('ground pasted at column %d row %d (world %.0f, %.0f), shift %.0f m: heights %.1f .. %.1f m; %d water cells in '
        'the band made bare' % (C0, R0, CX, CZ, shift, lo, hi, dried))
    return lo


def plants():
    """VBTREE1: x, z (block metres from the NW corner), height, radius."""
    for ext in ('.vbtrees', '.vbshrubs'):
        def read(p):
            b = open(p, 'rb').read()
            k = struct.unpack('<i', b[8:12])[0]
            if len(b) != 12 + 16 * k:
                sys.exit('%s: %d bytes for %d records -- not a plain VBTREE1' % (p, len(b), k))
            return b[:8], np.frombuffer(b[12:], np.float32).reshape(k, 4)
        magic, r = read(SRC + ext)
        _, rc = read(CAN + ext)
        bi = np.rint(r[:, 0]).astype(np.int64) - C0
        bj = np.rint(r[:, 1]).astype(np.int64) - R0
        keep = ~wins(bi, bj)
        ci, cj = np.rint(rc[:, 0]).astype(np.int64), np.rint(rc[:, 1]).astype(np.int64)
        moved = rc[wins(ci, cj)].copy()
        moved[:, 0] += C0
        moved[:, 1] += R0
        out = np.concatenate([r[keep], moved])
        with open(DST + ext + '.part', 'wb') as f:
            f.write(magic + struct.pack('<i', len(out)))
            f.write(out.astype(np.float32).tobytes())
        os.replace(DST + ext + '.part', DST + ext)
        log('%s: %d of Tahoe\'s kept (%d dropped), %d of the canyon\'s laid in -> %d' %
            (ext, int(keep.sum()), int((~keep).sum()), len(moved), len(out)))


def boulders():
    """VBBOULD1: int32 n, then n x 8 floats -- world x, z, len, wid, yaw, hMax, hMean, area (no height: on the ground)."""
    def read(p):
        b = open(p, 'rb').read()
        if b[:8] != b'VBBOULD1':
            sys.exit(p + ': not a VBBOULD1')
        k = struct.unpack('<i', b[8:12])[0]
        if len(b) != 12 + 32 * k:
            sys.exit('%s: %d bytes for %d boulders' % (p, len(b), k))
        return np.frombuffer(b[12:], np.float32).reshape(k, 8)
    r, rc = read(SRC + '.vbboulders'), read(CAN + '.vbboulders')
    bi = np.rint(r[:, 0] + W / 2).astype(np.int64) - C0
    bj = np.rint(r[:, 1] + W / 2).astype(np.int64) - R0
    keep = ~wins(bi, bj)
    ci = np.rint(rc[:, 0] + WG / 2).astype(np.int64)
    cj = np.rint(rc[:, 1] + WG / 2).astype(np.int64)
    moved = rc[wins(ci, cj)].copy()
    moved[:, 0] += CX
    moved[:, 1] += CZ
    out = np.concatenate([r[keep], moved]).astype(np.float32)
    with open(DST + '.vbboulders.part', 'wb') as f:
        f.write(b'VBBOULD1' + struct.pack('<i', len(out)))
        f.write(out.tobytes())
    os.replace(DST + '.vbboulders.part', DST + '.vbboulders')
    log('.vbboulders: %d of Tahoe\'s kept, %d of the canyon\'s laid in -> %d' % (int(keep.sum()), len(moved), len(out)))


def caves():
    """Text: world x z, the way in (dx dz), a seed -- Tahoe's off the canyon's square, the canyon's well inside it."""
    out, kt, kc = [], 0, 0
    for line in open(SRC + '.vbcavesites'):
        p = line.split()
        if len(p) >= 2:
            i, j = float(p[0]) + W / 2 - C0, float(p[1]) + W / 2 - R0
            if -200 <= i < WG + 200 and -200 <= j < WG + 200:
                continue
            kt += 1
        out.append(line.rstrip('\r\n'))
    for line in open(CAN + '.vbcavesites'):
        p = line.split()
        if len(p) < 2:
            continue
        x, z = float(p[0]), float(p[1])
        i, j = x + WG / 2, z + WG / 2
        if (weight(i, j) < 0.999) if MASK else (seam_dist(i, j) < FEATHER + 200):
            continue
        p[0], p[1] = '%.1f' % (x + CX), '%.1f' % (z + CZ)
        out.append(' '.join(p))
        kc += 1
    with open(DST + '.vbcavesites', 'w', newline='\r\n') as f:
        f.write('\n'.join(out) + '\n')
    log('.vbcavesites: %d of Tahoe\'s, %d of the canyon\'s' % (kt, kc))


def evt():
    """VBEVT1: int32 w h, float x0 z0 cell (world), int16 classes -- the canyon's classes over its square (nearest cell),
    where the canyon's weight is past half."""
    def read(p):
        b = open(p, 'rb').read()
        w, h = struct.unpack('<2i', b[8:16])
        x0, z0, cell = struct.unpack('<3f', b[16:28])
        return b[:28], (x0, z0, cell), np.frombuffer(b[28:], np.int16).reshape(h, w).copy()
    hdr, (x0, z0, cell), g = read(SRC + '.vbevt')
    _, (cx0, cz0, ccell), cg = read(CAN + '.vbevt')
    h, w = g.shape
    xs = x0 + (np.arange(w) + 0.5) * cell
    zs = z0 + (np.arange(h) + 0.5) * cell
    ii = np.rint(xs + W / 2).astype(np.int64) - C0
    jj = np.rint(zs + W / 2).astype(np.int64) - R0
    cols = np.where((ii >= 0) & (ii < WG))[0]
    rows = np.where((jj >= 0) & (jj < WG))[0]
    n = 0
    for r in rows:
        wv = weight(ii[cols], np.full(len(cols), jj[r]))
        m = wv >= 0.5
        ci = np.clip(((xs[cols] - CX - cx0) / ccell).astype(np.int64), 0, cg.shape[1] - 1)
        cj = int(np.clip((zs[r] - CZ - cz0) / ccell, 0, cg.shape[0] - 1))
        g[r, cols[m]] = cg[cj, ci[m]]
        n += int(m.sum())
    with open(DST + '.vbevt.part', 'wb') as f:
        f.write(hdr + g.astype(np.int16).tobytes())
    os.replace(DST + '.vbevt.part', DST + '.vbevt')
    log('.vbevt: %d cells the canyon\'s' % n)


def links():
    # (NOT ON A FILLED TAHOE -- user 2026-10-31, "the lake is artifacting": the .vbbed is LAKE TAHOE's survey, filled over
    #  since tahoe80N; its "surface" read off the mountains there (1944 m) matched a lake in the old basin, which took
    #  Tahoe's 400 m depths on half of it -- a straight seam. --bed links it anyway)
    if '--bed' not in sys.argv:
        log('.vbbed left out (Lake Tahoe is filled -- its survey would dye a lake that is not it)')
        return
    for ext in ('.vbbed', '.vbbed.coarse'):
        if os.path.exists(SRC + ext):
            if os.path.exists(DST + ext):
                os.remove(DST + ext)
            os.link(SRC + ext, DST + ext)
    log('.vbbed(.coarse) hard-linked')


def tiles():
    t0 = time.time()
    r = subprocess.run([os.path.join(TOOLS, 'vbtiles.exe'), DST + '.vbdem', DST + '.vbcov', DST + '.vbtile',
                        '--align-datum', '%.6f' % OLD_DATUM], capture_output=True, text=True)
    if r.returncode != 0:
        sys.exit('vbtiles failed: ' + (r.stderr or r.stdout))
    datum = struct.unpack('<f', open(DST + '.vbtile', 'rb').read(28)[24:28])[0]
    log('tiles: %s (%.0f s), datum %.3f m (was %.3f)' % (r.stdout.strip().splitlines()[-1] if r.stdout.strip() else 'done',
                                                         time.time() - t0, datum, OLD_DATUM))
    return datum


def place(shift, old_low):
    # (the source's own lines kept -- `desert 0` above all: without it the canyon's scrub codes are the cactus desert)
    keep = []
    if os.path.exists(SRC + '.vbplace'):
        keep = [l.rstrip('\n') for l in open(SRC + '.vbplace') if l.split() and l.split()[0] not in ('name', 'plain', 'canyon')]
    with open(DST + '.vbplace', 'w', newline='\n') as f:
        f.write('# %s + the Grand Canyon (%s, %d km) -- tools/tahoe_paste_canyon.py %s\n' %
                (os.path.basename(SRC), os.path.basename(CAN), WG // 1000, time.strftime('%Y-%m-%d')))
        f.write('name tahoe\n')
        for l in keep:
            f.write(l + '\n')
        f.write('plain %.3f\n' % old_low)   # the horizon's plain at Tahoe's own lowest ground, not the canyon's river
        f.write('canyon %.1f %.1f %.1f %.1f %.1f %d %d %d %d\n' % (C0 - W / 2, R0 - W / 2, C0 + WG - W / 2, R0 + WG - W / 2, shift,
                                                              FEATHER, SEAMS, WARP, ROUND))   # (feather, sides, wave, corners)
    if MASK:   # (beside the map, as <map>.vbcanyon: the engine reads it by the map's name)
        shutil.copyfile(MASK, DST + '.vbcanyon')
    log('.vbplace written')


def main():
    t0 = time.time()
    old_low = struct.unpack('<f', open(SRC + '.vbdem', 'rb').read(DEM_HDR)[64:68])[0]
    shift = float(arg('--shift', shift_for()))
    ground(shift)
    plants()
    boulders()
    caves()
    evt()
    links()
    place(shift, old_low)
    tiles()
    log('done in %.0f min (outcrops: tools/rockmerge next)' % ((time.time() - t0) / 60))


if __name__ == '__main__':
    main()
