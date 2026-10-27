"""A REAL CAVE'S SHAPE, FROM ITS SCAN (user 2026-10-26: "Convert one or two real scans (Elaphes first) into voxels as cave
shapes, the same way the lidar trees were made, instead of the shapes I generated").

    py -3.13 tools/cave_scan.py [scan.laz] [out.vbcave]

The Creux des Elaphes (Bauges, Savoie): EDYTEM / USMB / CNRS's terrestrial laser scan, 94,465,064 RGB points, Etalab
Licence Ouverte 2.0 (reuse with credit -- source/caves/elaphes/CREDITS.txt). The points are the cave's WALLS seen from
inside it; the game wants its AIR. So, at the game's 10 cm:
  1. every point into its cell, the cell's photograph colour averaged; a cell with KEEP points or more is wall
  2. the wall's pinholes closed (a 3^3 closing): the scanner's shadows behind boulders and round corners, a few cells
  3. a cell is AIR when wall stands on all six sides of it along the axes -- inside the scanned skin -- and not wall
  4. the air's largest piece (6-connected) kept: the cave, not the scraps between a boulder and the wall
  5. the walls' colours brought to PALETTE shades (k-means on the walls' own), each wall cell its nearest
Written, z up (the scan's own), x along its length:

    'VBCAVE01' | int32 nx, ny, nz (x, the scan's y, UP) | float32 cell_m | float32 ox, oy, oz (the scan's metres of cell 0)
    | int32 nPal | nPal * 3 uint8 | nx*ny*nz uint8 cells, x fastest then y then up: 0 rock, 1 air, 2+ wall of shade (v-2)

Printed: the cave's size, its air and wall cells, how much of the air touches the box's sides (where the skin is open).
"""
import os, struct, sys, time
import numpy as np
import laspy
from scipy import ndimage
from scipy.cluster.vq import kmeans2

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
SRC = sys.argv[1] if len(sys.argv) > 1 else os.path.join(ROOT, 'source', 'caves', 'elaphes', 'Exp-Cloud-ELAPHS-94M-sanitized.laz')
OUT = sys.argv[2] if len(sys.argv) > 2 else os.path.join(ROOT, 'game', 'assets', 'caves', 'elaphes.vbcave')
CELL = 0.1
KEEP = 3          # points a cell needs to be wall (lone strays are dust and the scanner's noise)
PALETTE = 24
PAD = 3           # rock cells round the scan


def main():
    t0 = time.time()
    with laspy.open(SRC) as f:
        h = f.header
        lo = np.array(h.mins) - PAD * CELL
        dims = np.ceil((np.array(h.maxs) - lo) / CELL).astype(int) + PAD
        nx, ny, nz = int(dims[0]), int(dims[1]), int(dims[2])
        ncell = nx * ny * nz
        count = np.zeros(ncell, np.uint32)
        rgb = np.zeros((ncell, 3), np.float32)
        print('cave_scan: %d points, %.1f x %.1f x %.1f m -> %d x %d x %d cells of %.0f cm' % (
            h.point_count, *(np.array(h.maxs) - np.array(h.mins)), nx, ny, nz, CELL * 100), flush=True)
        for chunk in f.chunk_iterator(4_000_000):
            ix = ((np.asarray(chunk.x) - lo[0]) / CELL).astype(np.int64)
            iy = ((np.asarray(chunk.y) - lo[1]) / CELL).astype(np.int64)
            iz = ((np.asarray(chunk.z) - lo[2]) / CELL).astype(np.int64)
            lin = ix + iy * nx + iz * nx * ny
            count += np.bincount(lin, minlength=ncell).astype(np.uint32)
            for c, ch in enumerate((chunk.red, chunk.green, chunk.blue)):
                rgb[:, c] += np.bincount(lin, weights=np.asarray(ch, np.float64) / 257.0, minlength=ncell).astype(np.float32)
    wall = count >= KEEP
    print('  %d wall cells from the points (%.0f s)' % (int(wall.sum()), time.time() - t0), flush=True)
    W = wall.reshape(nz, ny, nx)   # (up, y, x)
    W = ndimage.binary_closing(W, structure=np.ones((3, 3, 3), bool), iterations=1)
    # AIR: wall on all six sides along the axes
    sides = np.zeros(W.shape, np.uint8)
    for ax in range(3):
        f1 = np.maximum.accumulate(W, axis=ax)
        f2 = np.flip(np.maximum.accumulate(np.flip(W, axis=ax), axis=ax), axis=ax)
        sides += f1.astype(np.uint8) + f2.astype(np.uint8)
    air = (sides == 6) & ~W
    lab, n = ndimage.label(air)
    if n == 0:
        sys.exit('cave_scan: no enclosed air found')
    sizes = ndimage.sum(air, lab, index=np.arange(1, n + 1))
    keep = int(np.argmax(sizes)) + 1
    air = lab == keep
    print('  air: %d pieces, the cave the biggest -- %d cells (%.0f m3), %.0f%% of all enclosed air' % (
        n, int(air.sum()), air.sum() * CELL ** 3, 100.0 * sizes.max() / sizes.sum()), flush=True)
    # (the walls kept: those touching the cave's air -- the rest is the scan's outside and its scraps)
    touch = ndimage.binary_dilation(air, structure=ndimage.generate_binary_structure(3, 1), iterations=2) & W
    # THE WALLS' COLOURS, the photograph's
    cnt = count.reshape(nz, ny, nx)
    col = (rgb.reshape(nz, ny, nx, 3) / np.maximum(cnt, 1)[..., None])
    wc = col[touch & (cnt > 0)]
    rng = np.random.default_rng(7)
    smp = wc[rng.choice(len(wc), size=min(len(wc), 200_000), replace=False)].astype(np.float64)
    pal, _ = kmeans2(smp, PALETTE, minit='++', seed=7)
    pal = np.clip(pal, 0, 255)
    order = np.argsort(pal.sum(1))
    pal = pal[order]
    # every kept wall its nearest shade (a cell the closing filled has no points: its neighbours' shade)
    filled = col.copy()
    have = cnt > 0
    if (~have & touch).any():
        idx = ndimage.distance_transform_edt(~have, return_distances=False, return_indices=True)
        filled = col[tuple(idx)]
    tw = filled[touch]
    d = ((tw[:, None, :] - pal[None, :, :]) ** 2).sum(2)
    shade = np.argmin(d, 1).astype(np.uint8)
    cells = np.zeros(W.shape, np.uint8)
    cells[air] = 1
    cells[touch] = shade + 2
    # how open the skin is: the cave's air on the box's faces
    faces = sum(int(air[s].sum()) for s in ((0,), (-1,), (slice(None), 0), (slice(None), -1), (Ellipsis, 0), (Ellipsis, -1)))
    os.makedirs(os.path.dirname(OUT), exist_ok=True)
    with open(OUT, 'wb') as fo:
        fo.write(b'VBCAVE01' + struct.pack('<iiif3f', nx, ny, nz, CELL, *[float(v) for v in lo]))
        fo.write(struct.pack('<i', len(pal)) + np.round(pal).astype(np.uint8).tobytes())
        fo.write(cells.tobytes())   # (up, y, x) in memory = x fastest, then y, then up
    print('  walls: %d cells in %d shades (%s ... %s); air on the box faces: %d cells' % (
        int(touch.sum()), len(pal), tuple(np.round(pal[0]).astype(int)), tuple(np.round(pal[-1]).astype(int)), faces))
    # a look from above and from the side: the air, for a person to check
    top = air.any(0)
    side = air.any(1)
    np.save(os.path.join(os.path.dirname(OUT), 'elaphes_top.npy'), top)
    np.save(os.path.join(os.path.dirname(OUT), 'elaphes_side.npy'), side)
    print('cave_scan: wrote %s (%.1f MB) in %.0f s' % (OUT, os.path.getsize(OUT) / 1e6, time.time() - t0))


if __name__ == '__main__':
    main()
