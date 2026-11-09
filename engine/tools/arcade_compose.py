"""THE ARCADE MAP (user 2026-11-02: "create us a call of duty styled map? a classic 3 lane map. put it on fps.bat" -- then "call it arcade.bat". use
the existing land terrain generation/trees/shrubs, etc. look to the black ops 3 red wood map and go off of that using existing
assets") -- OUR OWN LAYOUT on the genre's three-lane plan, in a big-tree forest; nothing of that map's own layout is copied.

A 6 km block of tahoe80CC round its tallest flat stand (block 9125, 56625 -- 180 trees over 35 m in 250 m, 11 m of relief,
120 m over the sea), every tree, shrub and boulder the lidar's, and in its middle the arena, shaped out of the ground itself:

    spawn A (west) ---- three lanes along x, ~220 m ---- spawn B (east)

        v
     +66 |=========== the berm (11 m, too steep to climb) ===========|
     +47 |   outer lane (trail; a knoll at u +35)                     |
     +22 |  A  ####### ridge ##  gap  ## creek ## gap ##### ridge ##  B |
       0 |   middle lane (trail)              ~creek~                 |
     -22 |     ####### ridge ##  gap  ## creek ## gap ##### ridge ##     |
     -47 |   outer lane (trail; a knoll at u -35)                     |
     -66 |=============================================================|
            -110        -50          0          +50          +110   u

    The RIDGES (5.5 m, steep, their own trees on top) are the lanes' walls; the GAPS at u +-50 and the dry CREEK winding
    across the middle (2.2 m down, cutting both ridges) are the connectors. Point-symmetric: (u, v) -> (-u, -v) is the
    same map, so neither spawn has the better side. The ground keeps 35% of its own rise and fall (not a floor plan).

TREES, SHRUBS, BOULDERS: the lidar's, thinned ONLY on each lane's walking line, the spawns, the gaps and the creek -- the
rest of them is the cover. The whole stand is a GIANT SEQUOIA GROVE (EVT 9990, treestream's grove rule: the tallest crowns
are sequoias), the redwood look from the trees we already have. Life: songbirds (no deer or bears in the lanes).

    py -3 tools/arcade_compose.py [--out C:/voxelbit/engine/assets/dem/arcade1]

Writes <out>.vbdem/.vbcov/.vbtrees/.vbshrubs/.vbboulders/.vbevt/.vbplace and .vbtile (vbtiles), as island_compose.py.

--buildings (user 2026-11-08, fps.bat: "use our existing pine forest for the map and add buildings and lanes" -- again
OUR layout in a Redwood-like big-tree forest, not that map's): a logging camp in the arena -- two fire lookouts (the game's
cabin.vox, 25 m up on their stone towers: the height) and six cozy log cabins, point-symmetric like everything else, each
on a levelled pad with the lidar's plants taken off it -- written as a houses file the engine reads with --build-mode and
V2_HOUSES_FILE (game/assets/build/fps-houses.txt), and the place named after <out> (fps.bat: fpsforest).

    py -3 tools/arcade_compose.py --out C:/voxelbit/engine/assets/dem/fpsforest --buildings
"""
import math, os, struct, subprocess, sys, time
import numpy as np

TOOLS = os.path.dirname(os.path.abspath(__file__))
DEM_DIR = 'C:/voxelbit/engine/assets/dem'


def arg(name, default=None):
    return sys.argv[sys.argv.index(name) + 1] if name in sys.argv else default


OUT = arg('--out', DEM_DIR + '/arcade1')
SRC = DEM_DIR + '/tahoe80CC'
SW = 80000                       # the source's width
W = 6000                         # this block's
SITE = (9125, 56625)             # the stand's middle, source block metres (x = column, z = row)
DC, DR = SITE[0] - W // 2, SITE[1] - W // 2   # source = dest + (DC, DR)
MID = W // 2                     # the arena's middle, dest block metres
DEM_HDR, COV_HDR = 104, 210

# -- the arena, metres round MID: u along the lanes (x), v across (z) --
U_HALF, V_HALF, CORNER = 110.0, 66.0, 18.0   # inside the berm
BERM_H, BERM_RISE, BERM_TOP, BLEND_OUT = 11.0, 7.0, 16.0, 45.0
RIDGE_V, RIDGE_H, RIDGE_FLAT, RIDGE_SLOPE, RIDGE_END = 22.0, 5.5, 4.0, 4.0, 84.0
GAPS = (-50.0, 50.0)
GAP_HALF = 4.5
CREEK_D, CREEK_BED, CREEK_BANK = 2.2, 2.5, 4.5
KNOLLS = ((-35.0, -47.0), (35.0, 47.0))
KNOLL_H, KNOLL_R = 2.8, 13.0
OUTER_LANE = 47.0
SPAWN_U = 90.0
KEEP_RELIEF = 0.35
GROVE_R = 1500.0                 # the sequoia grove's radius round the arena
BUILD = '--buildings' in sys.argv
HOUSES = arg('--houses', 'C:/voxelbit/game/assets/build/fps-houses.txt')
PLACE_NAME = os.path.basename(OUT)
# THE CAMP (--buildings): kind (0 the fire lookout, 1 the cozy log cabin), its middle (u, v); the game's models, axis-aligned
# -- footprints from their .vox (cabin 92 x 91 voxels, cozy_cabin 76 x 69). Each pair is (u, v) and (-u, -v).
KIND_SIZE = {0: (9.2, 9.1), 1: (7.6, 6.9)}
SITES = [
    # (the two fire lookouts -- (0, -72, -34) and (0, 72, 34) -- OUT, user 2026-11-08: "dont include the cabin in the map")
    (1, -25.0, 34.0), (1, 25.0, -34.0),         # cabins between the ridges and the outer lanes, mid-map
    (1, -62.0, 10.2), (1, 62.0, -10.2),         # cabins on the middle lane's edge, under the ridges
    (1, -102.0, -30.0), (1, 102.0, 30.0),       # one at each spawn
]
PAD_MARGIN, PAD_BLEND, PLANT_MARGIN = 1.0, 3.0, 2.0
PADS = []                                       # (kind, u0, v0, pad height ASL) -- filled by ground()


def site_rect(kind, cu, cv, grow=0.0):
    sx, sz = KIND_SIZE[kind]
    return cu - sx / 2 - grow, cu + sx / 2 + grow, cv - sz / 2 - grow, cv + sz / 2 + grow


def log(m):
    print('[%s] %s' % (time.strftime('%H:%M'), m), flush=True)


def ss(a, b, x):
    t = np.clip((x - a) / (b - a), 0.0, 1.0)
    return t * t * (3 - 2 * t)


def dither(i, j):
    h = (np.asarray(i).astype(np.uint64) * np.uint64(73856093)) ^ (np.asarray(j).astype(np.uint64) * np.uint64(19349663))
    h = (h ^ (h >> np.uint64(13))) * np.uint64(0x5bd1e995)
    return ((h >> np.uint64(8)) & np.uint64(0xffff)).astype(np.float64) / 65536.0


def edge_d(u, v):
    """Signed metres out from the arena's rounded rectangle (negative inside)."""
    qx = np.abs(u) - (U_HALF - CORNER)
    qz = np.abs(v) - (V_HALF - CORNER)
    out = np.hypot(np.maximum(qx, 0), np.maximum(qz, 0))
    return out + np.minimum(np.maximum(qx, qz), 0) - CORNER


def creek_u(v):
    return 5.0 * np.sin(v / 14.0)   # (odd in v: the map stays point-symmetric)


def shape(u, v):
    """The arena's own relief over the fitted plane: berm, ridges, knolls, creek -- and the blend weight to it."""
    d = edge_d(u, v)
    berm = BERM_H * ss(0.0, BERM_RISE, d)
    av = np.abs(v)
    along = 1.0 - ss(RIDGE_END - 6.0, RIDGE_END + 4.0, np.abs(u))
    for g in GAPS:
        along = along * ss(GAP_HALF, GAP_HALF + 4.0, np.abs(u - g))
    cu = creek_u(v)
    along = along * ss(6.0, 11.0, np.abs(u - cu))
    ridge = RIDGE_H * (1.0 - ss(RIDGE_FLAT, RIDGE_FLAT + RIDGE_SLOPE, np.abs(av - RIDGE_V))) * along
    knoll = np.zeros_like(u)
    for ku, kv in KNOLLS:
        knoll = np.maximum(knoll, KNOLL_H * (1.0 - ss(4.0, KNOLL_R, np.hypot(u - ku, v - kv))))
    inside = 1.0 - ss(-6.0, 2.0, d)
    creek = CREEK_D * (1.0 - ss(CREEK_BED, CREEK_BED + CREEK_BANK, np.abs(u - cu))) * inside
    m = 1.0 - ss(BERM_TOP, BLEND_OUT, d)
    return berm + ridge + knoll - creek, m, d


def cleared(u, v, path_half, creek_half, gap_half):
    """Where the lidar's plants come out: each lane's walking line, the spawns, the gaps, the creek (inside the berm)."""
    d = edge_d(u, v)
    av = np.abs(v)
    inside = d < -1.0
    lane = (np.abs(u) < SPAWN_U + 2) & ((np.abs(av - OUTER_LANE) < path_half) | (av < path_half))
    spawn = np.abs(u) >= SPAWN_U
    gap = np.zeros(np.shape(u), bool)
    for g in GAPS:
        gap |= (np.abs(u - g) < gap_half) & (np.abs(av - RIDGE_V) < RIDGE_FLAT + RIDGE_SLOPE + 2)
    creek = np.abs(u - creek_u(v)) < creek_half
    camp = np.zeros(np.shape(u), bool)
    if BUILD:   # (the camp's pads, and a margin round each)
        for kind, cu, cv in SITES:
            a, b, c, d2 = site_rect(kind, cu, cv, PLANT_MARGIN)
            camp |= (u >= a) & (u <= b) & (v >= c) & (v <= d2)
    return (inside & (lane | spawn | gap | creek)) | camp


def mm(path, width, dt, hdr, planes=None):
    shape_ = (width, width) if planes is None else (planes, width, width)
    return np.memmap(path, dt, 'r', hdr, shape_)


def ground():
    sdem = mm(SRC + '.vbdem', SW, np.float32, DEM_HDR)
    scov = mm(SRC + '.vbcov', SW, np.uint8, COV_HDR, 2)
    h = np.array(sdem[DR:DR + W, DC:DC + W], np.float64)
    c0 = np.array(scov[0, DR:DR + W, DC:DC + W])
    c1 = np.array(scov[1, DR:DR + W, DC:DC + W])
    # THE ARENA, in a window round the middle
    R = int(U_HALF + BLEND_OUT + 10)
    r0, r1, k0, k1 = MID - R, MID + R, MID - R, MID + R
    zz, xx = np.mgrid[r0:r1, k0:k1].astype(np.float64)
    u, v = xx - MID, zz - MID
    win = h[r0:r1, k0:k1]
    # the plane the arena stands on: a least-squares fit to the ground under it
    fit = edge_d(u, v) < 0
    A = np.stack([u[fit], v[fit], np.ones(int(fit.sum()))], 1)
    coef, *_ = np.linalg.lstsq(A, win[fit], rcond=None)
    plane = coef[0] * u + coef[1] * v + coef[2]
    rel, m, d = shape(u, v)
    new = plane + KEEP_RELIEF * (win - plane) + rel
    h[r0:r1, k0:k1] = m * new + (1.0 - m) * win
    # THE CAMP'S PADS (--buildings): each footprint (+ a metre) levelled at its median height, eased back over 3 m
    if BUILD:
        for kind, cu, cv in SITES:
            a, b, c, d2 = site_rect(kind, cu, cv)
            hw_ = h[r0:r1, k0:k1]
            foot = (u >= a) & (u <= b) & (v >= c) & (v <= d2)
            pad = float(np.median(hw_[foot]))
            # distance out from the footprint grown by the margin (0 inside it)
            du = np.maximum(np.maximum(a - PAD_MARGIN - u, u - b - PAD_MARGIN), 0.0)
            dv = np.maximum(np.maximum(c - PAD_MARGIN - v, v - d2 - PAD_MARGIN), 0.0)
            w = 1.0 - ss(0.0, PAD_BLEND, np.hypot(du, dv))
            h[r0:r1, k0:k1] = w * pad + (1.0 - w) * hw_
            PADS.append((kind, a, c, pad))
        log('camp: %d pads levelled (%s)' % (len(PADS), ', '.join('%.1f' % p[3] for p in PADS)))
    log('arena: plane %.1f m, tilt %.3f / %.3f; heights %.1f .. %.1f m' % (coef[2], coef[0], coef[1],
                                                                         float(h[r0:r1, k0:k1].min()), float(h[r0:r1, k0:k1].max())))
    # THE GROUND'S LOOK: bare dirt trails down the lanes, the creek's gravel (sand class) -- dithered edges
    jit = dither(xx.astype(np.int64), zz.astype(np.int64))
    av = np.abs(v)
    trail = (d < -2) & (np.abs(u) < SPAWN_U + 6) & ((np.abs(av - OUTER_LANE) < 1.2 + 0.8 * jit) | (av < 1.2 + 0.8 * jit))
    bed = (d < 0) & (np.abs(u - creek_u(v)) < CREEK_BED + 0.6 * jit)
    w0 = c0[r0:r1, k0:k1]; w1 = c1[r0:r1, k0:k1]
    w0 = np.where(trail, (6 << 4) | (w0 & 0x0F), w0)
    w0 = np.where(bed, (9 << 4) | (w0 & 0x0F), w0)
    w1 = np.where(trail | bed, 0, w1)
    c0[r0:r1, k0:k1] = w0.astype(np.uint8); c1[r0:r1, k0:k1] = w1.astype(np.uint8)

    dh = bytearray(open(SRC + '.vbdem', 'rb').read(DEM_HDR)); struct.pack_into('<2i', dh, 8, W, W)
    struct.pack_into('<2f', dh, 64, float(h.min()), float(h.max()))
    ch = bytearray(open(SRC + '.vbcov', 'rb').read(COV_HDR)); struct.pack_into('<2i', ch, 8, W, W)
    with open(OUT + '.vbdem', 'wb') as f:
        f.write(bytes(dh)); f.write(h.astype(np.float32).tobytes())
    with open(OUT + '.vbcov', 'wb') as f:
        f.write(bytes(ch)); f.write(c0.tobytes()); f.write(c1.tobytes())
    log('ground: %d x %d, %.1f .. %.1f m' % (W, W, float(h.min()), float(h.max())))


def plants():
    for ext, path_half, creek_half, gap_half in (('.vbtrees', 6.0, 9.0, 9.0), ('.vbshrubs', 4.5, 7.0, 8.0)):
        b = open(SRC + ext, 'rb').read(12)
        magic, n = b[:8], struct.unpack('<i', b[8:12])[0]
        rec = np.memmap(SRC + ext, np.float32, 'r', 12, (n, 4))
        x = np.array(rec[:, 0]); z = np.array(rec[:, 1])
        inb = (x >= DC) & (x < DC + W) & (z >= DR) & (z < DR + W)
        out = np.array(rec[inb], np.float32)
        out[:, 0] -= DC; out[:, 1] -= DR
        cut = cleared(out[:, 0] - MID, out[:, 1] - MID, path_half, creek_half, gap_half)
        out = out[~cut]
        with open(OUT + ext, 'wb') as f:
            f.write(magic + struct.pack('<i', len(out))); f.write(out.tobytes())
        log('%s: %d (%d cleared from the lanes, spawns, gaps and creek)' % (ext, len(out), int(cut.sum())))


def boulders():
    b = open(SRC + '.vbboulders', 'rb').read(12)
    n = struct.unpack('<i', b[8:12])[0]
    rec = np.array(np.memmap(SRC + '.vbboulders', np.float32, 'r', 12, (n, 8)))
    bx = rec[:, 0] + SW / 2 - DC     # (world, centred on the source -> dest block metres)
    bz = rec[:, 1] + SW / 2 - DR
    inb = (bx >= 0) & (bx < W) & (bz >= 0) & (bz < W)
    rec, bx, bz = rec[inb], bx[inb], bz[inb]
    # (off the walking lines' middles and out of the spawns and gaps -- the rest are the lanes' cover)
    cut = cleared(bx - MID, bz - MID, 2.5, 0.0, 6.0)
    rec, bx, bz = rec[~cut], bx[~cut], bz[~cut]
    rec[:, 0] = bx - W / 2
    rec[:, 1] = bz - W / 2
    with open(OUT + '.vbboulders', 'wb') as f:
        f.write(b'VBBOULD1' + struct.pack('<i', len(rec))); f.write(rec.astype(np.float32).tobytes())
    log('boulders: %d (%d cleared)' % (len(rec), int(cut.sum())))


def evt():
    hdr = open(SRC + '.vbevt', 'rb').read(28)
    ew, eh = struct.unpack('<2i', hdr[8:16])
    ex0, ez0, ecell = struct.unpack('<3f', hdr[16:28])
    cell = 30.0
    n = int(math.ceil(W / cell))
    x0 = z0 = -W / 2.0
    g = np.zeros((n, n), np.int16)
    xs = x0 + (np.arange(n) + 0.5) * cell
    src = np.memmap(SRC + '.vbevt', np.int16, 'r', 28, (eh, ew))
    for j in range(n):
        zw = z0 + (j + 0.5) * cell
        sx = xs + W / 2 + DC - SW / 2
        sz = zw + W / 2 + DR - SW / 2
        ci = np.clip(((sx - ex0) / ecell).astype(np.int64), 0, ew - 1)
        cj = int(np.clip((sz - ez0) / ecell, 0, eh - 1))
        g[j] = np.array(src[cj])[ci]
        # THE GROVE (treestream: EVT 9990 -- its tallest crowns the giant sequoias)
        grove = np.hypot(xs, zw) < GROVE_R
        g[j, grove] = 9990
    with open(OUT + '.vbevt', 'wb') as f:
        f.write(b'VBEVT1\0\0' + struct.pack('<2i3f', n, n, x0, z0, cell)); f.write(g.tobytes())
    log('.vbevt %d x %d, the grove %.1f km round' % (n, n, GROVE_R / 1000))


def place():
    # world = block - (W - 1) / 2: the arena's middle is world (0.5, 0.5); spawn A west, facing east (a compass bearing)
    hw = (W - 1) / 2.0
    with open(OUT + '.vbplace', 'w', newline='\n') as f:
        f.write('# THE ARCADE MAP (tools/arcade_compose.py %s): three lanes in a sequoia stand cut from tahoe80CC\n'
                % time.strftime('%Y-%m-%d'))
        f.write('name %s\n' % PLACE_NAME)
        f.write('lake 0\n')
        f.write('desert 0\n')
        f.write('life songbirds\n')
        f.write('sea 1426.9\n')   # (tahoe80CC's: its sea comes into this block 2-3 km out -- the sea rule, not a lake's)
        f.write('home %.1f %.1f 90\n' % (MID - SPAWN_U - 4 - hw, MID - hw))
    log('.vbplace written (home: spawn A)')
    if BUILD:   # the camp, as the engine's houses file: name, corner x z (world), base y (ASL with datum 0 -- loadHouses
        #         moves it onto the map's datum), datum, kind
        with open(HOUSES, 'w', newline='\n') as f:
            for kind, u0, v0, pad in PADS:
                f.write('%s %.2f %.2f %.2f 0.000 %d\n' % (PLACE_NAME, MID + u0 - hw, MID + v0 - hw, pad, kind))
        log('houses: %d written to %s' % (len(PADS), HOUSES))


def tiles():
    r = subprocess.run([os.path.join(TOOLS, 'vbtiles.exe'), OUT + '.vbdem', OUT + '.vbcov', OUT + '.vbtile'],
                       capture_output=True, text=True)
    if r.returncode != 0:
        sys.exit('vbtiles failed: ' + (r.stderr or r.stdout))
    log('tiles: ' + (r.stdout.strip().splitlines()[-1] if r.stdout.strip() else 'done'))


def main():
    t0 = time.time()
    ground()
    plants()
    boulders()
    evt()
    place()
    tiles()
    log('done in %.1f min' % ((time.time() - t0) / 60))


if __name__ == '__main__':
    main()
