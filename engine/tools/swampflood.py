"""swampflood.py -- put the water back in the swamp.

    python tools/swampflood.py assets/dem/swamp [--stage 0.2]

(2026-09-28, the cypress swamp.) The photograph cannot find a swamp's water:
NAIP sees the CROWNS over the flooded cypress, and the bayous and the borrow
canal are brown with silt, so rocky2vb classes them as meadow and rock, and
calls a speck of floor between two crowns "water". Both are wrong.

THE DEM KNOWS. 3DEP is hydro-flattened: every lake, bayou and canal is a
surface of ONE height, and nothing else in a lidar ground model is flat to the
millimetre over 5 m. So:

  1. OPEN WATER is where the DEM does not change across a 5 x 5 window, in
     connected bodies of 500 m^2 or more (Lake Fausse Pointe's bayous at 0.2 m,
     the levee's borrow canal at 1.8, the basin's lakes at 2.0 - 2.14);
  2. the lidar flew at LOW water -- the basin floor stands a few centimetres
     above its lakes -- and a cypress swamp is the spring flood, so each body is
     raised by STAGE and spreads over the ground below that, connected to it.
     Levels are taken highest first, so two bodies that meet are one water at
     the higher level, never a step in the surface;
  3. that water is flat (its height = the stage), the photograph's water
     specks on ground that stayed dry are forest again, Snow (the levee's
     pale gravel) is Rock, and the shore distance is recomputed.

The trees stay: the lidar crowns stand in the water (ChunkMesher's
swampTreeModel), and the engine caps the swamp's depth at kSwampDepthM.
"""
import sys

import numpy as np
from scipy import ndimage

FOREST, MEADOW, ROCK, SNOW, WATER = 1, 2, 3, 4, 5


def main():
    prefix = sys.argv[1]
    stage = 0.2
    if '--stage' in sys.argv:
        stage = float(sys.argv[sys.argv.index('--stage') + 1])
    dh = np.fromfile(prefix + '.vbdem', dtype=np.uint8, count=104)
    W, H = (int(v) for v in np.frombuffer(dh[8:16].tobytes(), dtype=np.int32))
    ch = np.fromfile(prefix + '.vbcov', dtype=np.uint8, count=210)
    dem = np.fromfile(prefix + '.vbdem', dtype=np.float32, offset=104, count=W * H).reshape(H, W)
    cov = np.fromfile(prefix + '.vbcov', dtype=np.uint8, offset=210, count=W * H).reshape(H, W)
    cls = cov >> 4
    tone = cov & 15

    # -- 1. open water: the hydro-flattened bodies ---------------------------
    rng = ndimage.maximum_filter(dem, 5) - ndimage.minimum_filter(dem, 5)
    lab, _ = ndimage.label(rng <= 0.002)
    area = np.bincount(lab.ravel())
    area[0] = 0
    openw = area[lab] >= 500
    lvl = np.round(dem * 20.0) / 20.0   # levels in 5 cm steps
    print(f'open water {100 * openw.mean():.1f}% of the block')

    # -- 2. the spring stage, highest level first ----------------------------
    water = np.zeros((H, W), dtype=bool)
    surf = np.zeros((H, W), dtype=np.float32)
    for L in sorted(set(np.unique(lvl[openw]).tolist()), reverse=True):
        seed = openw & (lvl == L) & ~water
        if seed.sum() < 30000:   # a pond is not a stage: 3 ha of one body
            continue
        top = L + stage
        low, _ = ndimage.label((dem < top) & ~water)
        keep = np.unique(low[seed])
        keep = keep[keep > 0]
        grow = np.isin(low, keep)
        water |= grow
        surf[grow] = top
        print(f'  level {L:5.2f} m -> {top:5.2f}: {100 * grow.mean():5.1f}% of the block')

    # The flood's edge through a hummocky floor is a spray of one-metre specks,
    # which the engine would draw as a ragged waterline: close then open by 2 m.
    raw = water
    water = ndimage.binary_opening(ndimage.binary_closing(water, iterations=2), iterations=2) | (raw & openw)
    fill = water & ~raw   # closed gaps take the nearest flooded cell's surface
    if fill.any():
        _, (iy, ix) = ndimage.distance_transform_edt(~raw, return_indices=True)
        surf[fill] = surf[iy[fill], ix[fill]]
        dem = np.where(fill, np.minimum(dem, surf), dem)

    # THE HUMMOCKS GO UNDER. The basin floor is 2.2 m +- 0.1 and the stage 2.3,
    # so a flooded basin is a sheet with thousands of islands of a few square
    # metres standing a few centimetres proud of it -- and the engine's water
    # surface is the DEM's, bilinear, so every one of them lifted the surface
    # round it by a voxel: a flat swamp drawn as a field of one-voxel steps. An
    # island under MAX_ISLE m^2 whose top is within 0.4 m of the water round
    # it is flooded; a real spoil bank or ridge is larger or higher.
    max_isle = 1500
    land, nl = ndimage.label(~water)
    if nl:
        size = np.bincount(land.ravel())
        _, (iy, ix) = ndimage.distance_transform_edt(~water, return_indices=True)
        near = surf[iy, ix]                      # the nearest water's surface
        rise = np.zeros(nl + 1, dtype=np.float32)
        np.maximum.at(rise, land.ravel(), (dem - near).ravel())
        small = (size < max_isle) & (rise < 0.4)
        small[0] = False
        isle = small[land]
        surf = np.where(isle, near, surf).astype(np.float32)
        water |= isle
        print(f'  {int(small.sum())} hummocks under {max_isle} m^2 flooded ({100 * isle.mean():.1f}% of the block)')

    # -- 3. the cover --------------------------------------------------------
    before = (cls == WATER).mean()
    cls = np.where(water, WATER, np.where(cls == WATER, FOREST, cls))
    cls = np.where(cls == SNOW, ROCK, cls)
    dem = np.where(water, surf, dem).astype(np.float32)
    print(f'water {100 * before:.1f}% (the photograph) -> {100 * water.mean():.1f}%')

    # shore distance in metres (rocky2vb's chamfer, exact here), 255 = far
    shore = np.minimum(255, np.round(ndimage.distance_transform_edt(water))).astype(np.uint8)
    cov = ((cls.astype(np.uint8) << 4) | tone).astype(np.uint8)
    with open(prefix + '.vbcov', 'wb') as f:
        f.write(ch.tobytes())
        f.write(cov.tobytes())
        f.write(shore.tobytes())
    lo, hi = float(dem.min()), float(dem.max())
    hdr = bytearray(dh.tobytes())
    hdr[64:72] = np.array([lo, hi], dtype=np.float32).tobytes()
    with open(prefix + '.vbdem', 'wb') as f:
        f.write(bytes(hdr))
        f.write(dem.tobytes())
    print(f'wrote {prefix}.vbcov / .vbdem, ground {lo:.2f} .. {hi:.2f} m')


if __name__ == '__main__':
    main()
