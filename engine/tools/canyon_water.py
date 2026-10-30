"""THE CANYON'S ONLY WATER IS ITS RIVER -- the cover's water cells not joined to the Colorado made bare ground.

    py -3.13 tools/canyon_water.py --place canyon --km 10      (between tahoe_sections first and tahoe_finish)

User 2026-10-30, the Grand Canyon: a turquoise pond with reeds at the spawn on Yaki Point's rim -> "go for it". geobake
calls a flat dark cell with no infrared water (NAIP: a road loop, a parking lot, a cliff's shadow on a ledge), and the
canyon's October photograph is full of shadow: ~0.1 km2 of "ponds" on the rim and 0.12 km2 down the walls, against the
river's 0.71 km2 (700-800 m). Here a water body (8-connected cells of class 5) stays only if it reaches below RIVER_M --
the Colorado and whatever runs into it; every other one becomes class 6, bare ground, its colour index kept. The shore
byte (the second plane: metres from the water's edge in, 0 on land) is 0 on the new land and measured again on the water
that stays (a Euclidean distance, as geobake's chamfer, capped at 255).

bake/<prefix><km>.vbcov: a 210-byte header, W x H cover bytes (class << 4 | colour), W x H shore bytes; the .vbdem beside
it (104-byte header, W x H float32 metres ASL) gives the heights.
"""
import os, sys
import numpy as np
from scipy import ndimage

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import places   # noqa: E402  (reads --place)

RIVER_M = float(places.P.get('river_only', 765.0))   # (places.py river_only -- tahoe_sections assemble runs this then)
KM = int(sys.argv[sys.argv.index('--km') + 1]) if '--km' in sys.argv else places.P['km']
BAKE = os.path.join(places.P['dir'], 'bake', '%s%d' % (places.P['prefix'], KM))


def main():
    W = H = KM * 1000
    cov = np.memmap(BAKE + '.vbcov', np.uint8, 'r+', offset=210, shape=(2, H, W))
    dem = np.memmap(BAKE + '.vbdem', np.float32, 'r', offset=104, shape=(H, W))
    cls = cov[0] >> 4
    water = cls == 5
    lab, n = ndimage.label(water, structure=np.ones((3, 3)))
    low = np.unique(lab[water & (np.asarray(dem) < RIVER_M)])
    keep = np.isin(lab, low[low > 0])
    drop = water & ~keep
    print('water: %d bodies, %.3f km2; kept %d joined to the river (%.3f km2), made bare %.3f km2' %
          (n, water.sum() / 1e6, len(low[low > 0]), keep.sum() / 1e6, drop.sum() / 1e6))
    c = np.asarray(cov[0])
    c[drop] = (6 << 4) | (c[drop] & 0x0F)
    cov[0] = c
    shore = np.minimum(255, np.rint(ndimage.distance_transform_edt(keep))).astype(np.uint8)
    shore[~keep] = 0
    cov[1] = shore
    cov.flush()
    print('wrote', BAKE + '.vbcov')


if __name__ == '__main__':
    main()
