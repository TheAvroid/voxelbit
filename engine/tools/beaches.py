"""SANDY BEACHES ROUND A BAKED MAP'S WATER -- AS WIDE AS THE WATER IS (20..45 m on open water, little on a narrow reach) (user 2026-11-12, Diablo Lake from the air: "I want you to add beaches to the
water: sandy beaches" + "pull the beaches backwards, dont fill in the existing water with beach").

    py -3 tools/beaches.py --place diablo --km 20 [--plants]

The LAND along the water's edge becomes cover class 9 -- the beach (ClipGround: fam Sand, smooth, no blade, no litter;
TraceGround's sand) -- in a strip 6..16 m wide that wanders along the shore on a ~60 m noise; not where the bank is steep
(a cliff into the lake keeps its rock -- the DEM's slope past kMaxSlope), not on a road (class 12), never a water cell:
the strip is pulled back from the water onto the land, the lake keeps every cell it had. The original cover is kept
once as <bake>.vbcov.before-beaches (a second run starts from it), the tiles repacked (vbtiles), and with --plants the
trees and bushes whose foot is on the new sand are taken out (<bake>.vbtrees/.vbshrubs.before-beaches kept once).
"""
import os, shutil, struct, subprocess, sys
import numpy as np

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from places import P, NAME

KM = int(sys.argv[sys.argv.index('--km') + 1]) if '--km' in sys.argv else P['km']
W = KM * 1000
BAKE = P['dir'] + '/bake/%s%d' % (P['prefix'], KM)
TOOLS = os.path.dirname(os.path.abspath(__file__))
WMIN, WMAX = 30.0, 70.0     # the strip's width on open water, metres (user 2026-11-12: "the beaches need to be much larger")
kRise = 0.04                # the beach's rise off the water, metres a metre (70 m -> 2.8 m)
kBlendM = 25.0              # behind the sand, the cut eases back into the old ground over this far (no wall)
kFrayM = 5.0                # the sand's inland edge frays into the ground over its last few metres
kMaxCut = 6.0               # deeper than this the shore keeps its own ground (a cliff into the lake)
TILE, PADT = 2000, 160      # worked in tiles (an EDT of the whole 20 km square is ~3 GB); the pad holds the width test
kMinWaterM2 = 4000          # a lake, a river's reach -- not a speck of the photograph's 'water' (cells are 1 m2)


def log(s):
    print(s, flush=True)


def width_noise(i0, j0, n_i, n_j):
    """6..16 m by a smooth ~60 m value noise, the same at any tile edge (world-fixed lattice)"""
    cell = 60.0
    gi0, gj0 = int(np.floor(i0 / cell)), int(np.floor(j0 / cell))
    gi1, gj1 = int(np.floor((i0 + n_i) / cell)) + 2, int(np.floor((j0 + n_j) / cell)) + 2
    gi, gj = np.meshgrid(np.arange(gi0, gi1), np.arange(gj0, gj1))
    h = (gi.astype(np.int64) * 374761393 + gj.astype(np.int64) * 668265263 + 1093) & 0xFFFFFFFF
    h = ((h ^ (h >> 13)) * 1274126177) & 0xFFFFFFFF
    v = ((h ^ (h >> 16)) & 1023) / 1023.0
    x = (np.arange(i0, i0 + n_i) + 0.5) / cell - gi0
    z = (np.arange(j0, j0 + n_j) + 0.5) / cell - gj0
    xi, zi = np.floor(x).astype(int), np.floor(z).astype(int)
    fx, fz = x - xi, z - zi
    fx, fz = fx * fx * (3 - 2 * fx), fz * fz * (3 - 2 * fz)
    a = v[np.ix_(zi, xi)]; b = v[np.ix_(zi, xi + 1)]; c = v[np.ix_(zi + 1, xi)]; d = v[np.ix_(zi + 1, xi + 1)]
    t = (a + (b - a) * fx[None, :]) + ((c + (d - c) * fx[None, :]) - (a + (b - a) * fx[None, :])) * fz[:, None]
    return WMIN + (WMAX - WMIN) * t


def main():
    from scipy import ndimage
    # NEVER UNDER A RUNNING GAME (2026-11-12: a second run rewrote the .vbtile while earth.bat was up -- the game streams
    # its ground tiles from that file, and a block of the map's ground went missing, trees standing on the void)
    if 'v1.exe' in subprocess.run(['tasklist', '/FI', 'IMAGENAME eq v1.exe'], capture_output=True, text=True).stdout.lower():
        sys.exit('beaches: the game is running -- it streams this map from the files this rewrites. Close it first.')
    if not os.path.exists(BAKE + '.vbcov.before-beaches'):
        shutil.copyfile(BAKE + '.vbcov', BAKE + '.vbcov.before-beaches')
    orig = np.memmap(BAKE + '.vbcov.before-beaches', np.uint8, 'r', 210, (2, W, W))
    cov = np.memmap(BAKE + '.vbcov', np.uint8, 'r+', 210, (2, W, W))
    # THE GROUND IS CUT BACK INTO A BEACH (user 2026-11-12: "the beaches need to be much larger in surface area" -- the
    # first runs only coloured what was already flat, and Diablo's shores are steep): from the ORIGINAL DEM (kept once
    # as .vbdem.before-beaches), each beach cell is lowered to a gentle rise off the water (kRise a metre), a short bank
    # (kBlendM, eased) back to the old ground behind it, never cut deeper than kMaxCut -- a cliff stays a cliff. Lowered only:
    # no water filled, nothing raised
    if not os.path.exists(BAKE + '.vbdem.before-beaches'):
        shutil.copyfile(BAKE + '.vbdem', BAKE + '.vbdem.before-beaches')
    dem = np.memmap(BAKE + '.vbdem.before-beaches', np.float32, 'r', 104, (W, W))
    demOut = np.memmap(BAKE + '.vbdem', np.float32, 'r+', 104, (W, W))
    for j0 in range(0, W, TILE):   # (in strips: the 50 km map's ground is 10 GB)
        demOut[j0:j0 + TILE] = dem[j0:j0 + TILE]
    beach = np.zeros((W, W), bool)
    lowered = np.zeros((W, W), bool)
    for j0 in range(0, W, TILE):
        for i0 in range(0, W, TILE):
            a0, b0 = max(0, j0 - PADT), max(0, i0 - PADT)
            a1, b1 = min(W, j0 + TILE + PADT), min(W, i0 + TILE + PADT)
            c = np.asarray(orig[0, a0:a1, b0:b1])
            water = (c >> 4) == 5
            if not water.any():
                continue
            # ...ONLY REAL WATER (the first run: 9.2 km2 of sand -- the photograph's water class is also thousands of
            # specks in the woods, shadows and wet hollows, and each got a beach): a water body under kMinWaterM2 is left
            # as it is and gets none
            wl, wn = ndimage.label(water)
            if wn:
                sizes = np.bincount(wl.ravel())
                big = sizes >= kMinWaterM2
                big[0] = False
                water = big[wl]
            if not water.any():
                continue
            # metres to the nearest water cell (0 on the water) -- and WHICH water cell that is
            dist, (ni, nj) = ndimage.distance_transform_edt(~water, return_indices=True)
            # ...AS WIDE AS THE WATER IS (user 2026-11-12, a narrow reach between cliffs: "make sure to adjust the beaches
            # based on the width as well ... these shouldnt get much beach"): the water's own distance to its bank, its
            # most within ~120 m, x2 = how wide the water is there; the beach's share of its full width rises from none at
            # 40 m of water to all of it at 300 m
            wd = ndimage.distance_transform_edt(water)
            wwide = 2.0 * ndimage.maximum_filter(wd, size=241)
            share = np.clip((wwide[ni, nj] - 40.0) / 260.0, 0.0, 1.0)
            h = np.asarray(dem[a0:a1, b0:b1], np.float32)
            wl = h[ni, nj]                                     # the water's level at its nearest cell
            wid = width_noise(b0, a0, b1 - b0, a1 - a0) * share
            # ...BLENDED, NOT WALLED (user 2026-11-12: "make the beaches blend in with the other terrain better. you made
            # walls where the terrain and sand meet"): on the sand the ground is the gentle rise; behind it, over
            # kBlendM, it eases (smoothstep) from the sand's top edge back to the old ground, so it meets the old ground
            # at the far side with no step -- was a 0.9 bank stopped dead after 8 m
            target = wl + 0.15 + kRise * np.minimum(dist, wid)
            tb = np.clip((dist - wid) / kBlendM, 0.0, 1.0)
            tb = tb * tb * (3.0 - 2.0 * tb)
            ramp = np.where(dist <= wid, target, target + (h - target) * tb)
            cut = h - ramp
            edgeCut = np.where(dist <= wid, cut, h - target)   # (what the sand's own edge would take off here)
            reach = (~water) & (dist <= wid + kBlendM) & ((c >> 4) != 12) & (wid > 0.5)
            m0 = reach & (edgeCut <= kMaxCut)
            # the sand's inland edge FRAYED: a cell's own threshold up to kFrayM short of the width, by a hash
            fr = ((np.arange(a0, a1)[:, None].astype(np.int64) * 73856093) ^ (np.arange(b0, b1)[None, :].astype(np.int64) * 19349663))
            fr = ((fr ^ (fr >> 13)) & 1023).astype(np.float32) / 1023.0
            m = m0 & (dist <= wid - kFrayM * fr)
            # (and only the strip that TOUCHES the water: a level patch 10 m inland behind a steep bank is not a beach)
            lab, n = ndimage.label(m | water)
            touch = np.zeros(n + 1, bool)
            touch[np.unique(lab[water])] = True
            m &= touch[lab]
            # the lowering: the beach and its bank behind it, where it touches the beach
            lab2, n2 = ndimage.label(m0 | water)
            t2 = np.zeros(n2 + 1, bool)
            t2[np.unique(lab2[water])] = True
            low = m0 & t2[lab2] & (cut > 0.0)
            hn = np.where(low, np.minimum(h, ramp), h).astype(np.float32)
            # ...AND NO STEP ALONG THE SHORE EITHER: the lowering itself smoothed (~4 m) so a cut cell beside one too steep to
            # cut tapers into it; lowered only, never on the water or a road
            dlt = ndimage.gaussian_filter((hn - h).astype(np.float32), 4.0)
            dlt[water | ((c >> 4) == 12)] = 0.0
            hn = (h + np.minimum(dlt, 0.0)).astype(np.float32)
            low = hn < h - 0.05
            ja, ia = j0 - a0, i0 - b0
            sl = (slice(ja, ja + min(TILE, W - j0)), slice(ia, ia + min(TILE, W - i0)))
            beach[j0:j0 + TILE, i0:i0 + TILE] = m[sl]
            lowered[j0:j0 + TILE, i0:i0 + TILE] = (hn < h - 0.3)[sl]
            demOut[j0:j0 + TILE, i0:i0 + TILE] = hn[sl]
    c0 = np.array(orig[0])
    was12 = (c0 >> 4) == 12
    c0[beach] = np.uint8(9 << 4) | (c0[beach] & 15)
    cov[0] = c0
    cov[1] = orig[1]
    cov.flush()
    del cov
    demOut.flush()
    del demOut
    log('beaches: the ground lowered on %d cells (%.1f km2) -- cut back into the banks' % (int(lowered.sum()), lowered.sum() / 1e6))
    log('beaches: %d cells of sand along the water (%.1f km2), none on it; roads untouched: %s' % (
        int(beach.sum()), beach.sum() / 1e6, bool(not (beach & was12).any())))
    if not os.path.exists(BAKE + '.vbtile.before-beaches'):
        shutil.copyfile(BAKE + '.vbtile', BAKE + '.vbtile.before-beaches')
    r = subprocess.run([os.path.join(TOOLS, 'vbtiles.exe'), BAKE + '.vbdem', BAKE + '.vbcov', BAKE + '.vbtile'],
                       capture_output=True, text=True)
    log('vbtiles exit %d %s' % (r.returncode, (r.stdout.strip().splitlines() or [''])[-1]))
    if r.returncode:
        sys.exit(r.stderr[-2000:])
    if '--plants' in sys.argv:
        for ext in ('.vbtrees', '.vbshrubs'):
            p = BAKE + ext
            src = p + '.before-beaches' if os.path.exists(p + '.before-beaches') else p   # (a second run: from before the first)
            b = open(src, 'rb').read()
            n = struct.unpack('<i', b[8:12])[0]
            a = np.frombuffer(b[12:12 + 16 * n], np.float32).reshape(n, 4)
            i = np.clip(a[:, 0].astype(int), 0, W - 1)
            j = np.clip(a[:, 1].astype(int), 0, W - 1)
            on = beach[j, i] | lowered[j, i]   # (on the sand, or on ground cut down from under it)
            if not os.path.exists(p + '.before-beaches'):
                shutil.copyfile(p, p + '.before-beaches')
            k = a[~on]
            with open(p + '.part', 'wb') as f:
                f.write(b'VBTREE1\0' + struct.pack('<i', len(k)) + k.tobytes())
            os.replace(p + '.part', p)
            log('plants: %s -- %d of %d off the sand' % (ext, int(on.sum()), n))
        # ...AND THE STONES (user 2026-11-12: "get the stone off the sandy beaches"): the loose lidar boulders on the sand or
        # the lowered ground behind it (their x, z are the map's frame: the cover's column x + W/2, row z + W/2); the
        # outcrops' raise the engine leaves off a beach cell itself (ClipGround: class 9 takes no rock)
        p = BAKE + '.vbboulders'
        if os.path.exists(p):
            src = p + '.before-beaches' if os.path.exists(p + '.before-beaches') else p
            b = open(src, 'rb').read()
            n = struct.unpack('<i', b[8:12])[0]
            a = np.frombuffer(b[12:12 + 32 * n], np.float32).reshape(n, 8)
            i = np.clip((a[:, 0] + W / 2).astype(int), 0, W - 1)
            j = np.clip((a[:, 1] + W / 2).astype(int), 0, W - 1)
            on = beach[j, i] | lowered[j, i]
            if not os.path.exists(p + '.before-beaches'):
                shutil.copyfile(p, p + '.before-beaches')
            k = a[~on]
            with open(p + '.part', 'wb') as f:
                f.write(b[:8] + struct.pack('<i', len(k)) + k.tobytes())
            os.replace(p + '.part', p)
            log('stones: %d of %d boulders off the sand' % (int(on.sum()), n))


if __name__ == '__main__':
    main()
