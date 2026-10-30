"""THE FLOOR'S MOSS, FROM THE SCANS (user 2026-10-28: "try to scan for moss on the ground and create moss on the ground"
-- "it should be all scanned from the data though and not added on").

No survey or map names moss. The first try read it straight off the lidar: the laser is near-infrared (1064 nm), where
a living moss mat is bright and needle litter dull, and it reaches the floor under the crowns. MEASURED, IT DOES NOT
(Trinity Lake's first two windows, 2026-10-28): the floor's brightness, ranked shade by shade, picked the same share of
north slopes and drainages as the floor at large (26-34% north-facing against 29-33%, 12-31% in hollows against
17-19%) -- uncalibrated intensity is the canopy's interception and each flight line's gain, not the floor's colour. So
it is kept in moss.npz ('i') but scored for nothing.

What the scans DO measure is where moss grows -- the shaded, damp floor of the mesic woods:

    shade   the lidar's canopy cover (first returns over 2 m / all first returns), over 6 m -- moss wants deep shade
    damp    the lidar's ground (the window's 1 m ground.vbdem): a slope facing north, or a hollow under its 60 m
            neighbourhood (a drainage, a seep) -- the floor that stays wet through California's dry summer
    wood    LANDFIRE's type there (bake/<prefix>.vbevt): the mesic mixed conifer, red fir, subalpine and riparian woods
            mossy; the mixed evergreen and dry-mesic less; chaparral, oak woodland and serpentine hardly
    flat    few herb/shrub returns (0.15-1 m up): moss lies on the ground; a layer over it is ferns or brush

moss = shade x damp x wood x flat, 0..255 a 2 m cell -> bake/<prefix><km>.vbmoss, the engine's ClipGround (its floor
goes to its moss family there; rock, water and sand stay as the ground's own classes say).

    py -3 tools/moss_scan.py --place trinity [--km 20]

.vbmoss: b'VBMOSS1\\0', int32 w, h (cells), float64 x0, z0 (world metres of the NW corner; world x = E - ce,
z = cn - N), float32 cell (m), int32 tile, tilesX, tilesY, uint64 offset a tile (0: no moss in it), the tiles' bytes
(tile x tile uint8, row by row).
"""
import glob
import os
import struct
import sys

import numpy as np
from scipy import ndimage

from places import P

KM = int(sys.argv[sys.argv.index('--km') + 1]) if '--km' in sys.argv else P['km']
W = KM * 1000
E0, N1 = float(P['ce']) - W / 2, float(P['cn']) + W / 2
CORE, PAD = 5000, 100
CELL = 2.0
TILE = 256
OUT = os.path.join(P['dir'], 'bake', '%s%d.vbmoss' % (P['prefix'], KM))
EVT = os.path.join(P['dir'], 'bake', '%s.vbevt' % P['prefix'])

# LANDFIRE's types by how mossy their floor is (BpS descriptions: the mesic conifer and riparian woods carry moss mats;
# the summer-dry types a litter of needles and leaves)
WOOD = {7028: 1.0, 7032: 0.9, 7044: 0.9, 7033: 0.5, 7058: 0.6, 7043: 0.75, 7027: 0.5, 7030: 0.4, 7261: 0.4, 7260: 0.3,
        7021: 0.25, 7022: 0.25, 7023: 0.25, 7031: 0.2, 7029: 0.15, 7098: 0.1, 7105: 0.05, 7097: 0.05, 7170: 0.05,
        9129: 1.0, 9629: 0.9, 9272: 0.9, 9003: 0.8, 7055: 0.9, 7056: 1.0, 7051: 0.5, 7052: 0.6, 7061: 0.6}


def smooth(t, a, b):
    x = np.clip((t - a) / (b - a), 0.0, 1.0)
    return x * x * (3.0 - 2.0 * x)


def load_evt():
    if not os.path.exists(EVT):
        return None
    with open(EVT, 'rb') as f:
        f.read(8)
        w, h = struct.unpack('<ii', f.read(8))
        g = struct.unpack('<fff', f.read(12))
        a = np.frombuffer(f.read(w * h * 2), np.int16).reshape(h, w)
    return a, g


def score(m, ground, x0w, z0w, evt):
    """The window's CORE (5000 m, 2 m cells): m its moss.npz (pad included), ground its 1 m ground.vbdem (the core),
    x0w, z0w the core's NW corner in world metres."""
    c0, n = int(round(PAD / CELL)), int(round(CORE / CELL))
    sl = (slice(c0, c0 + n), slice(c0, c0 + n))
    g, first = m['g'].astype(np.float32), m['first'].astype(np.float32)
    shade = ndimage.uniform_filter(np.where(first > 0, m['can'] / np.maximum(first, 1.0), 0.0), 3, mode='nearest')[sl]
    low = m['low'].astype(np.float32)
    flat = (1.0 - smooth(low / np.maximum(g + low, 1.0), 0.15, 0.4))[sl]
    # the damp: north-facing, or a hollow below its 60 m neighbourhood
    g2 = ground.reshape(n, 2, n, 2).mean(axis=(1, 3))
    dr, dc = np.gradient(g2, CELL)   # rows run south: ground rising southward faces north
    north = dr / np.maximum(np.hypot(dr, dc), 1e-6)
    hollow = ndimage.uniform_filter(g2, 31, mode='nearest') - g2
    damp = np.clip(0.75 * smooth(north, -0.3, 0.8) + 0.8 * smooth(hollow, 0.3, 2.0), 0.0, 1.0)
    # the wood, LANDFIRE's 30 m cells under each 2 m one
    wood = np.full((n, n), 0.3, np.float32)
    if evt is not None:
        a, (ex0, ez0, ecell) = evt
        xs = x0w + (np.arange(n) + 0.5) * CELL
        zs = z0w + (np.arange(n) + 0.5) * CELL
        ii = np.clip(((xs - ex0) / ecell).astype(np.int64), 0, a.shape[1] - 1)
        jj = np.clip(((zs - ez0) / ecell).astype(np.int64), 0, a.shape[0] - 1)
        codes = a[np.ix_(jj, ii)]
        lut = np.vectorize(lambda c: WOOD.get(int(c), 0.2))
        u, inv = np.unique(codes, return_inverse=True)
        wood = lut(u).astype(np.float32)[inv].reshape(codes.shape) if len(u) else wood
        wood = ndimage.uniform_filter(wood, 9, mode='nearest')   # (no 30 m cell edge to stop on)
    moss = smooth(shade, 0.45, 0.75) * damp * wood * flat
    moss[g[sl] + low[sl] == 0] = 0.0   # (no returns at all: water, nothing to say)
    return moss, shade, north, hollow


def main():
    n = int(round(W / CELL))
    grid = np.zeros((n, n), np.uint8)
    wins = sorted(glob.glob(os.path.join(P['dir'], 'trees', 'win_*', 'moss.npz')))
    if not wins:
        print('moss: no moss.npz in any window (baked before the moss pass?)')
        return 1
    evt = load_evt()
    shaded = mossy = 0
    for f in wins:
        wd = os.path.dirname(f)
        m = np.load(f)
        e0, n1 = float(m['e0']), float(m['n1'])
        try:
            ground = np.fromfile(os.path.join(wd, 'ground.vbdem'), dtype=np.float32, offset=104,
                                 count=CORE * CORE).reshape(CORE, CORE)
        except ValueError:
            print('  %s: no ground.vbdem -- skipped' % os.path.basename(wd))
            continue
        x0w, z0w = (e0 + PAD) - float(P['ce']), float(P['cn']) - (n1 - PAD)
        moss, shade, north, hollow = score(m, ground, x0w, z0w, evt)
        cn = moss.shape[0]
        gx = int(round((e0 + PAD - E0) / CELL))
        gy = int(round((N1 - (n1 - PAD)) / CELL))
        x0, y0 = max(gx, 0), max(gy, 0)
        x1, y1 = min(gx + cn, n), min(gy + cn, n)
        if x1 <= x0 or y1 <= y0:
            continue
        grid[y0:y1, x0:x1] = np.clip(moss[y0 - gy:y1 - gy, x0 - gx:x1 - gx] * 255.0, 0, 255).astype(np.uint8)
        sh = shade > 0.45
        on = moss > 0.45
        shaded += int(sh.sum())
        mossy += int(on.sum())
        print('  %s: moss on %.1f%% of its floor (%.1f%% of the shaded) -- north-facing %.0f%% of it (%.0f%% of the '
              'floor), in hollows %.0f%% (%.0f%%)' % (os.path.basename(wd), 100.0 * on.mean(), 100.0 * on[sh].mean() if sh.any() else 0.0,
              100.0 * (north[on] > 0.5).mean() if on.any() else 0.0, 100.0 * (north > 0.5).mean(),
              100.0 * (hollow[on] > 1.0).mean() if on.any() else 0.0, 100.0 * (hollow > 1.0).mean()), flush=True)
    tiles = (n + TILE - 1) // TILE
    offs = []
    blobs = []
    at = 8 + 8 + 16 + 4 + 12 + 8 * tiles * tiles
    for ty in range(tiles):
        for tx in range(tiles):
            t = np.zeros((TILE, TILE), np.uint8)
            part = grid[ty * TILE:(ty + 1) * TILE, tx * TILE:(tx + 1) * TILE]
            t[:part.shape[0], :part.shape[1]] = part
            if not t.any():
                offs.append(0)
                continue
            offs.append(at)
            blobs.append(t.tobytes())
            at += TILE * TILE
    os.makedirs(os.path.dirname(OUT), exist_ok=True)
    with open(OUT + '.part', 'wb') as fo:
        fo.write(b'VBMOSS1\0')
        fo.write(struct.pack('<ii', n, n))
        fo.write(struct.pack('<dd', -W / 2, -W / 2))
        fo.write(struct.pack('<f', CELL))
        fo.write(struct.pack('<iii', TILE, tiles, tiles))
        fo.write(struct.pack('<%dQ' % len(offs), *offs))
        for b in blobs:
            fo.write(b)
    os.replace(OUT + '.part', OUT)
    print('moss: %d windows -> %s (%d x %d at %.0f m, %d of %d tiles with moss, %.1f MB); moss on %.1f%% of the shaded '
          'floor' % (len(wins), OUT, n, n, CELL, len(blobs), tiles * tiles, os.path.getsize(OUT) / 1e6,
                     100.0 * mossy / max(shaded, 1)), flush=True)
    return 0


if __name__ == '__main__':
    sys.exit(main())
