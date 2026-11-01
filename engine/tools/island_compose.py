"""THE ISLAND PROTOTYPE (user 2026-10-31: a Fortnite-style map -> "could you make a seperate island.bat prototype. make the
first map 20kmx20km. use the pine forest and the canyons.... for the winter landscape, just reuse the pine forest, remove
the trees, add penguins and polar bears, ice spikes, etc, make it look like antartica").

One 20 km block, three zones cut from maps already built, an island coast round them and the sea to the horizon:

    north 20 x 10 km   THE PINE FOREST  tahoe80Q round home (world -10.4..9.6 km, -9.7..0.3 km)
    south-west 10 km   ANTARCTICA       tahoe80Q's granite high country (world -22..-12 km, 4..14 km) -- no trees, no
                                        shrubs, bare ground (the engine lays snow over all of it: place.h `arctic`)
    south-east 10 km   THE GRAND CANYON gca20's middle (Yaki Point, the gorge -- it runs out to the sea)

Each zone is moved up or down as a whole (the forest's middle SEA+350 m, Antarctica's SEA+700 m, the canyon's river
SEA+3 m) and the zones blend over FEATHER m (heights by weight, cover and plants by the same dithered weight). THE
COAST: a noisy ring round the middle; the land eases down to the sea over COAST_M, a sand beach along it, the sea flat at
SEA (water class, its shore plane the metres out from the edge -- the shore rule's depth); the .vbplace's `sea` runs it
on past the block's edge.

    py -3 tools/island_compose.py [--out C:/voxelbit/engine/assets/dem/isl20]

Writes <out>.vbdem/.vbcov/.vbtrees/.vbshrubs/.vbboulders/.vbevt/.vbplace and .vbtile (vbtiles). No outcrops or caves in
the prototype.
"""
import math, os, struct, subprocess, sys, time
import numpy as np
from scipy import ndimage

TOOLS = os.path.dirname(os.path.abspath(__file__))
DEM_DIR = 'C:/voxelbit/engine/assets/dem'


def arg(name, default=None):
    return sys.argv[sys.argv.index(name) + 1] if name in sys.argv else default


OUT = arg('--out', DEM_DIR + '/isl20')
TAHOE = DEM_DIR + '/tahoe80Q'
CANYON = 'C:/voxelbit/source/places/canyon/bake/gca20'
W = 20000
SEA = 1000.0            # m ASL: the sea's surface (the .vbplace's `sea`)
FEATHER = 3000.0        # the zones' seams (2000 -> 3000, user 2026-10-31: "the lines are pretty abrupt when transitioning between the biomes. smooth it out better")
# A ROUND ISLAND, THE SEA ALL ROUND IT (user 2026-10-31: "make sure that its a circular island with water surrounding it"):
# its radius round the middle, and how far the coast wanders off the circle (coves and points, not a new shape)
COAST_R, COAST_NOISE = 8600.0, 450.0
COAST_M = 700.0         # the land eases down to the sea over this
BEACH_M = 56.0          # sand this far in from the water (+- noise) -- doubled (user 2026-10-31: "double the width of the beach and make the other biomes match")
STRIP = 500
BOULDER_KEEP = {'canyon': 0.30, 'arctic': 0.15}   # the share of a zone's boulders kept, its biggest (see boulders)
DEM_HDR, COV_HDR = 104, 210

# the zones: name, dest rect (c0, r0, c1, r1), source (path, its width, dc, dr: src = dest + (dc, dr)), target
ZONES = [
    ('forest', (0, 0, 20000, 10000), (TAHOE, 80000, 29600, 30300), ('median', 350.0)),
    ('arctic', (0, 10000, 10000, 20000), (TAHOE, 80000, 18000, 34000), ('median', 700.0)),
    ('canyon', (10000, 10000, 20000, 20000), (CANYON, 20000, -5000, -5000), ('min', 3.0)),
]


def log(m):
    print('[%s] %s' % (time.strftime('%H:%M'), m), flush=True)


def dither(i, j):
    h = (i.astype(np.uint64) * np.uint64(73856093)) ^ (j.astype(np.uint64) * np.uint64(19349663))
    h = (h ^ (h >> np.uint64(13))) * np.uint64(0x5bd1e995)
    return ((h >> np.uint64(8)) & np.uint64(0xffff)).astype(np.float64) / 65536.0


def soft(c, r, rect):
    """A zone's raw weight at dest (c, r): 1 well inside its rect, 0 well outside, easing over FEATHER across its edge --
    except an edge on the block's own edge, which runs on."""
    c0, r0, c1, r1 = rect
    d = np.full(np.broadcast(c, r).shape, 1e9)
    if c0 > 0: d = np.minimum(d, c - c0)
    if r0 > 0: d = np.minimum(d, r - r0)
    if c1 < W: d = np.minimum(d, c1 - c)
    if r1 < W: d = np.minimum(d, r1 - r)
    t = np.clip(d / FEATHER + 0.5, 0.0, 1.0)
    return t * t * (3 - 2 * t)


def weights(c, r):
    s = np.stack([soft(c, r, z[1]) for z in ZONES])
    tot = np.maximum(s.sum(0), 1e-9)
    return s / tot


def pick(c, r, w):
    """Which zone a metre is: the dithered draw by the weights (cover, plants -- one draw a metre)."""
    u = dither(np.asarray(c), np.asarray(r))
    acc = np.cumsum(w, axis=0)
    out = (u[None] >= acc).sum(0).astype(np.int8)
    return np.minimum(out, len(ZONES) - 1)


def coast(c, r):
    """Metres in from the coast (negative: out at sea)."""
    x, z = c - W / 2.0, r - W / 2.0
    th = np.arctan2(z, x)
    rad = np.hypot(x, z)
    R = COAST_R + COAST_NOISE * (0.55 * np.sin(3 * th + 0.7) + 0.3 * np.sin(5 * th + 2.1) + 0.15 * np.sin(11 * th + 4.0))
    R += 160.0 * np.sin(x / 310.0 + 1.3) * np.cos(z / 270.0 + 0.4)   # (a ragged shore, coves and points)
    return R - rad


def mm(path, width, dt, hdr, planes=None):
    shape = (width, width) if planes is None else (planes, width, width)
    return np.memmap(path, dt, 'r', hdr, shape)


def shifts():
    out = []
    for name, rect, (src, sw, dc, dr), (how, val) in ZONES:
        dem = mm(src + '.vbdem', sw, np.float32, DEM_HDR)
        c0, r0, c1, r1 = rect
        h = np.array(dem[r0 + dr:r1 + dr:20, c0 + dc:c1 + dc:20], np.float64)
        ref = float(np.median(h)) if how == 'median' else float(h.min())
        out.append(SEA + val - ref)
        log('%s: its %s %.0f m -> shift %+.0f m' % (name, how, ref, out[-1]))
    return out


def ground(sh):
    tdem = open(TAHOE + '.vbdem', 'rb').read(DEM_HDR)
    tcov = open(TAHOE + '.vbcov', 'rb').read(COV_HDR)
    dh = bytearray(tdem); struct.pack_into('<2i', dh, 8, W, W)
    ch = bytearray(tcov); struct.pack_into('<2i', ch, 8, W, W)
    srcs = [(mm(z[2][0] + '.vbdem', z[2][1], np.float32, DEM_HDR), mm(z[2][0] + '.vbcov', z[2][1], np.uint8, COV_HDR, 2))
            for z in ZONES]
    fd = open(OUT + '.vbdem.part', 'wb'); fd.write(bytes(dh))
    c0p = open(OUT + '.vbcov.p0', 'wb'); c1p = open(OUT + '.vbcov.p1', 'wb')
    lo, hi = 1e9, -1e9
    c = np.arange(W)[None, :]
    land_ok = 0
    for r0 in range(0, W, STRIP):
        r = np.arange(r0, r0 + STRIP)[:, None]
        cc, rr = np.broadcast_arrays(c, r)
        w = weights(cc, rr)
        zi = pick(cc, rr, w)
        h = np.zeros(cc.shape, np.float64)
        cov0 = np.zeros(cc.shape, np.uint8)
        cov1 = np.zeros(cc.shape, np.uint8)
        for k, (name, rect, (src, sw, dc, dr), _) in enumerate(ZONES):
            if w[k].max() <= 0:
                continue
            dem, cov = srcs[k]
            sr0, sr1 = r0 + dr, r0 + STRIP + dr
            sc0, sc1 = dc, W + dc
            # (the source's rows and columns for this strip, clipped to it -- past its edge the nearest edge row/col)
            rows = np.clip(np.arange(sr0, sr1), 0, sw - 1)
            cols = np.clip(np.arange(sc0, sc1), 0, sw - 1)
            hk = np.array(dem[rows[0]:rows[-1] + 1][:, cols[0]:cols[-1] + 1], np.float64) if (rows[-1] - rows[0] + 1 == STRIP and cols[-1] - cols[0] + 1 == W) else np.array(dem[rows][:, cols], np.float64)
            h += w[k] * (hk + sh[k])
            m = zi == k
            if m.any():
                ck0 = np.array(cov[0][rows][:, cols])
                ck1 = np.array(cov[1][rows][:, cols])
                if name == 'arctic':   # no grass, no woods: bare ground (the snow is the engine's); its lakes kept
                    wet = (ck0 >> 4) == 5
                    ck0 = np.where(wet, ck0, (6 << 4) | (ck0 & 0x0F)).astype(np.uint8)
                    ck1 = np.where(wet, ck1, 0).astype(np.uint8)
                cov0[m], cov1[m] = ck0[m], ck1[m]
        # THE COAST
        d = coast(cc.astype(np.float64), rr.astype(np.float64))
        sea = d < 0
        t = np.clip(d / COAST_M, 0.0, 1.0)
        ease = t * t * (3 - 2 * t)
        bn = BEACH_M * (1.0 + 0.45 * np.sin(cc / 57.0) * np.cos(rr / 63.0))
        beach = (~sea) & (d < bn)
        land = SEA + 0.6 + np.maximum(h - SEA, 0.5) * ease
        land = np.where(beach, SEA + 0.12 + 0.03 * d, land)
        hout = np.where(sea, SEA, land)
        # (no LAGOONS behind the sand: a source's lakes in the coastal band, eased down near the sea's level, stood as
        #  ragged shallows between the beach and the land -- the band is dry ground)
        lagoon = (~sea) & (~beach) & (d < COAST_M * 1.3) & ((cov0 >> 4) == 5)
        cov0 = np.where(lagoon, (6 << 4) | (cov0 & 0x0F), cov0).astype(np.uint8)
        cov1 = np.where(lagoon, 0, cov1).astype(np.uint8)
        cov0 = np.where(sea, (5 << 4) | 5, np.where(beach, (9 << 4) | (cov0 & 0x0F), cov0)).astype(np.uint8)
        cov1 = np.where(sea, np.minimum(255, np.rint(-d)).astype(np.uint8), np.where(beach, 0, cov1)).astype(np.uint8)
        fd.write(hout.astype(np.float32).tobytes())
        c0p.write(cov0.tobytes()); c1p.write(cov1.tobytes())
        lo, hi = min(lo, float(hout.min())), max(hi, float(hout.max()))
        land_ok += int((~sea).sum())
        if r0 % 5000 == 0:
            log('ground: row %d km' % (r0 // 1000))
    fd.close(); c0p.close(); c1p.close()
    with open(OUT + '.vbdem.part', 'r+b') as f:
        f.seek(64); f.write(struct.pack('<2f', lo, hi))
    os.replace(OUT + '.vbdem.part', OUT + '.vbdem')
    with open(OUT + '.vbcov.part', 'wb') as f:
        f.write(bytes(ch))
        for p in (OUT + '.vbcov.p0', OUT + '.vbcov.p1'):
            with open(p, 'rb') as g:
                while True:
                    b = g.read(64 << 20)
                    if not b: break
                    f.write(b)
            os.remove(p)
    os.replace(OUT + '.vbcov.part', OUT + '.vbcov')
    log('ground: heights %.1f .. %.1f m, %.1f km2 of land' % (lo, hi, land_ok / 1e6))


def dest_keep(x, z):
    """Records (block metres, dest): which zone draws them (the same draw as the cover), and is it land, off the beach."""
    c = np.clip(np.rint(x).astype(np.int64), 0, W - 1)
    r = np.clip(np.rint(z).astype(np.int64), 0, W - 1)
    zi = pick(c, r, weights(c, r))
    d = coast(c.astype(np.float64), r.astype(np.float64))
    return zi, d


def plants():
    for ext in ('.vbtrees', '.vbshrubs'):
        outs = []
        magic = None
        for k, (name, rect, (src, sw, dc, dr), _) in enumerate(ZONES):
            if name == 'arctic':
                continue   # (no trees, no shrubs in Antarctica)
            b = open(src + ext, 'rb').read()
            n = struct.unpack('<i', b[8:12])[0]
            magic = b[:8]
            rec = np.frombuffer(b[12:12 + 16 * n], np.float32).reshape(n, 4).copy()
            rec[:, 0] -= dc
            rec[:, 1] -= dr
            inb = (rec[:, 0] >= 0) & (rec[:, 0] < W) & (rec[:, 1] >= 0) & (rec[:, 1] < W)
            rec = rec[inb]
            zi, d = dest_keep(rec[:, 0], rec[:, 1])
            keep = (zi == k) & (d > BEACH_M * 1.6)
            outs.append(rec[keep])
            log('%s %s: %d' % (name, ext, int(keep.sum())))
        out = np.concatenate(outs)
        with open(OUT + ext, 'wb') as f:
            f.write(magic + struct.pack('<i', len(out)))
            f.write(out.astype(np.float32).tobytes())


def boulders():
    outs = []
    for k, (name, rect, (src, sw, dc, dr), _) in enumerate(ZONES):
        b = open(src + '.vbboulders', 'rb').read()
        n = struct.unpack('<i', b[8:12])[0]
        rec = np.frombuffer(b[12:12 + 32 * n], np.float32).reshape(n, 8).copy()
        # world (centred on the source) -> dest block metres -> dest world (centred on the island)
        bx = rec[:, 0] + sw / 2 - dc
        bz = rec[:, 1] + sw / 2 - dr
        inb = (bx >= 0) & (bx < W) & (bz >= 0) & (bz < W)
        rec, bx, bz = rec[inb], bx[inb], bz[inb]
        zi, d = dest_keep(bx, bz)
        keep = (zi == k) & (d > BEACH_M * 1.6)
        rec = rec[keep]
        rec[:, 0] = bx[keep] - W / 2
        rec[:, 1] = bz[keep] - W / 2
        # THINNED TO THE FOREST'S DENSITY (user 2026-10-31: "the map seems to run much worse" -- 634k instances in the
        # TLAS against Tahoe's 407k: the canyon's lidar finds ~12,600 boulders a km2, Tahoe's ~4,600): the zone's biggest
        # kept (area, field 7), the rest -- the gravel the lidar called boulders -- left out; Antarctica's under its snow
        frac = BOULDER_KEEP.get(name, 1.0)
        if frac < 1.0 and len(rec):
            cut = np.quantile(rec[:, 7], 1.0 - frac)
            rec = rec[rec[:, 7] >= cut]
        outs.append(rec)
        log('%s boulders: %d (kept the biggest %.0f%%)' % (name, len(rec), 100 * frac))
    out = np.concatenate(outs).astype(np.float32)
    with open(OUT + '.vbboulders', 'wb') as f:
        f.write(b'VBBOULD1' + struct.pack('<i', len(out)))
        f.write(out.tobytes())


def evt():
    cell = 30.0
    n = int(math.ceil(W / cell))
    x0 = z0 = -W / 2.0
    g = np.zeros((n, n), np.int16)
    xs = x0 + (np.arange(n) + 0.5) * cell
    for j in range(n):
        zw = z0 + (j + 0.5) * cell
        c = np.clip((xs + W / 2).astype(np.int64), 0, W - 1)
        r = np.full(n, int(min(W - 1, max(0, zw + W / 2))))
        zi = np.argmax(weights(c, r), axis=0)
        for k, (name, rect, (src, sw, dc, dr), _) in enumerate(ZONES):
            m = zi == k
            if not m.any():
                continue
            hdr = open(src + '.vbevt', 'rb').read(28)
            ew, eh = struct.unpack('<2i', hdr[8:16])
            ex0, ez0, ecell = struct.unpack('<3f', hdr[16:28])
            # dest world -> source world: + (dc, dr) in block metres, re-centred on the source
            sx = xs[m] + W / 2 + dc - sw / 2
            sz = zw + W / 2 + dr - sw / 2
            ci = np.clip(((sx - ex0) / ecell).astype(np.int64), 0, ew - 1)
            cj = int(np.clip((sz - ez0) / ecell, 0, eh - 1))
            row = np.memmap(src + '.vbevt', np.int16, 'r', 28 + cj * ew * 2, (ew,))
            g[j, m] = np.array(row)[ci]
    # THE SEA IS OPEN WATER, ANTARCTICA SNOW AND ICE (LANDFIRE 7292, 7293): the sources' own classes there were land --
    # a town's (developed) under the sea drained its water as "a pool" (ClipGround::builtAt) and left dry patches, snowed
    # on in Antarctica; Tahoe's granite outcrop (7090) counts as desert on a desert map
    cc = np.clip(x0 + (np.arange(n) + 0.5) * cell + W / 2, 0, W - 1)
    for j in range(n):
        rr = np.full(n, min(W - 1.0, max(0.0, z0 + (j + 0.5) * cell + W / 2)))
        zi = np.argmax(weights(cc.astype(np.int64), rr.astype(np.int64)), axis=0)
        g[j, zi == 1] = 7293
        g[j, coast(cc, rr) < 0] = 7292
    with open(OUT + '.vbevt', 'wb') as f:
        f.write(b'VBEVT1\0\0' + struct.pack('<2i3f', n, n, x0, z0, cell))
        f.write(g.tobytes())
    log('.vbevt %d x %d' % (n, n))


def place(sh):
    cz = ZONES[2][1]
    az = ZONES[1][1]
    with open(OUT + '.vbplace', 'w', newline='\n') as f:
        f.write('# THE ISLAND PROTOTYPE (tools/island_compose.py %s): the pine forest north, Antarctica south-west, the Grand '
                'Canyon south-east, the sea round it\n' % time.strftime('%Y-%m-%d'))
        f.write('name island\n')
        f.write('lake 0\n')
        f.write('desert 0\n')   # (no Sonoran cacti, and snow on all of Antarctica: its granite would read as desert)
        f.write('sea %.1f\n' % SEA)
        # the canyon: its square (world), how far it was moved, the seam's feather and sides (1 west, 2 north)
        # (the zones blend CENTRED on their edges -- soft() -- and the engine eases in FROM a side: so the sides that meet
        #  another zone go FEATHER/2 out, over the whole FEATHER)
        f.write('canyon %.1f %.1f %.1f %.1f %.1f %d %d\n' % (cz[0] - W / 2 - FEATHER / 2, cz[1] - W / 2 - FEATHER / 2,
                                                        cz[2] - W / 2, cz[3] - W / 2, sh[2], FEATHER, 1 | 2))
        # Antarctica: its square (world), the seam's feather and sides (2 north, 4 east)
        f.write('arctic %.1f %.1f %.1f %.1f %d %d\n' % (az[0] - W / 2, az[1] - W / 2 - FEATHER / 2, az[2] - W / 2 + FEATHER / 2,
                                                     az[3] - W / 2, FEATHER, 2 | 4))
        # home: the forest's middle, a little north of the island's middle, facing south (the three zones in view)
        f.write('home 0 -2500 180\n')
    log('.vbplace written')


def tiles():
    r = subprocess.run([os.path.join(TOOLS, 'vbtiles.exe'), OUT + '.vbdem', OUT + '.vbcov', OUT + '.vbtile'],
                       capture_output=True, text=True)
    if r.returncode != 0:
        sys.exit('vbtiles failed: ' + (r.stderr or r.stdout))
    log('tiles: ' + (r.stdout.strip().splitlines()[-1] if r.stdout.strip() else 'done'))


def main():
    t0 = time.time()
    sh = shifts()
    ground(sh)
    plants()
    boulders()
    evt()
    place(sh)
    tiles()
    log('done in %.0f min' % ((time.time() - t0) / 60))


if __name__ == '__main__':
    main()
