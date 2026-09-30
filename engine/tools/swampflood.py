"""swampflood.py -- put the water back in the swamp.

    python tools/swampflood.py assets/dem/swamp [--stage 0.2] [--sloughs 0.4] [--no-rock]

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

--sloughs MARGIN (2026-09-29, Congaree): a floodplain whose DEM flattens only
the river. Its guts, sloughs and oxbows are real channels in the lidar ground,
never flattened, so step 1 cannot see them. Any ground MARGIN metres or more
below the floodplain floor round it (the median over ~60 m) is water, at a
surface MARGIN under that floor -- so a gut's water follows the valley down
instead of standing as one sheet, and only the floodplain floods (the bluff's
ravines stay dry). Bodies under 300 m^2 are specks and stay forest.

--no-rock: a floodplain has no rock. What the photograph calls rock there is
pale leaf litter and mud in the old meander swales, drawn as stone; it becomes
forest floor (the swamp's litter and soil).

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

    # -- 2b. the sloughs (--sloughs) -------------------------------------------
    if '--sloughs' in sys.argv:
        margin = float(sys.argv[sys.argv.index('--sloughs') + 1])
        small = dem[::4, ::4]
        floor = ndimage.zoom(ndimage.median_filter(small, size=15), 4, order=1)[:H, :W]
        floor = ndimage.gaussian_filter(floor, 6)
        plain = floor < np.percentile(dem, 50) + 4.0      # the floodplain, not the bluff
        top = floor - margin
        slough = plain & (dem < top) & ~water
        lab, n = ndimage.label(slough, structure=np.ones((3, 3)))
        size = np.bincount(lab.ravel())
        size[0] = 0
        slough = size[lab] >= 300
        water |= slough
        surf = np.where(slough, top, surf).astype(np.float32)
        print(f'  sloughs {margin:.2f} m under the floor: {100 * slough.mean():.1f}% of the block, '
              f'{int((size >= 300).sum())} bodies')

    # -- 2c. the back swamps (--backswamp) --------------------------------------
    # (2026-09-29, "bump up the water surface area" with photos of cypress
    # standing in open water.) The sloughs are CHANNELS -- low against the floor
    # 60 m round them. A back swamp is a FLAT that lies low against the whole
    # floodplain round it: the same test against the median over ~400 m, so a
    # broad low flat floods as a sheet with its trees standing in it.
    if '--backswamp' in sys.argv:
        bm = float(sys.argv[sys.argv.index('--backswamp') + 1])
        small = dem[::8, ::8]
        broad = ndimage.zoom(ndimage.median_filter(small, size=51), 8, order=1)[:H, :W]
        broad = ndimage.gaussian_filter(broad, 12)
        plain = broad < np.percentile(dem, 50) + 4.0
        btop = broad - bm
        back = plain & (dem < btop) & ~water
        lab, n = ndimage.label(back, structure=np.ones((3, 3)))
        size = np.bincount(lab.ravel())
        size[0] = 0
        back = size[lab] >= 2000
        water |= back
        surf = np.where(back, btop, surf).astype(np.float32)
        print(f'  back swamps {bm:.2f} m under the plain: {100 * back.mean():.1f}% of the block, '
              f'{int((size >= 2000).sum())} bodies')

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
    if '--no-rock' in sys.argv:
        cls = np.where(cls == ROCK, FOREST, cls)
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
