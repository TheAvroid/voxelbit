"""THE GIANT SEQUOIA GROVES burned into a place's LANDFIRE raster (user 2026-10-29, Sequoia National Park: "make sure to
gather new data for the new trees"). LANDFIRE has no class of its own for a sequoia grove (Giant Forest reads as the
Sierra's mixed conifer), so the groves' real outlines -- the 2023 giant sequoia map units (USDA Forest Service, NPS SEKI
and partners: 92 groves, the park's from its Sequoia Tree Inventory; ArcGIS 'SEGI_Map_Units_DRAFT_2022' layer 0,
fetched as UTM 11 GeoJSON into <dir>/groves/) -- go in as EVT code 9990: every 30 m cell whose middle lies in a grove.
TreeStream::speciesAt draws the giant sequoias there by the lidar crown's height (the tallest crowns in a grove are
the sequoias) and the grove's mixed conifer round them.

    py -3 tools/burn_groves.py --place sequoia        (bake/<prefix>.vbevt; the original kept as .vbevt.pregrove)
"""
import json, os, shutil, struct, sys

import numpy as np
import shapely
from shapely.geometry import shape

from places import P

GROVE_CODE = 9990


def main():
    src = os.path.join(P['dir'], 'bake', P['prefix'] + '.vbevt')
    keep = src + '.pregrove'
    if not os.path.exists(keep):
        shutil.copyfile(src, keep)
    b = open(keep, 'rb').read()
    assert b[:6] == b'VBEVT1'
    w, h = struct.unpack('<ii', b[8:16])
    x0, z0, cell = struct.unpack('<3f', b[16:28])
    grid = np.frombuffer(b[28:28 + 2 * w * h], '<i2').reshape(h, w).copy()
    # (fetched in the place's own UTM zone -- outSR=326<zone>: Sequoia's 11, Calaveras's 10)
    feats = json.load(open(os.path.join(P['dir'], 'groves', 'groves_utm%d.geojson' % P['zone'])))['features']
    groves = [(f['properties'].get('Grove_Name', '?'), shape(f['geometry'])) for f in feats]
    # the cells' middles, world metres -> UTM (world x = E - ce, z = cn - N)
    xs = x0 + (np.arange(w) + 0.5) * cell
    zs = z0 + (np.arange(h) + 0.5) * cell
    E = P['ce'] + xs[None, :].repeat(h, 0)
    N = P['cn'] - zs[:, None].repeat(w, 1)
    total = 0
    for name, g in groves:
        e0, n0, e1, n1 = g.bounds
        sel = (E >= e0 - cell) & (E <= e1 + cell) & (N >= n0 - cell) & (N <= n1 + cell)
        ii = np.nonzero(sel)
        inside = shapely.contains_xy(g, E[ii], N[ii])
        grid[ii[0][inside], ii[1][inside]] = GROVE_CODE
        total += int(inside.sum())
        print('%-24s %6d cells (%.2f km2)' % (name, int(inside.sum()), inside.sum() * cell * cell / 1e6))
    with open(src + '.part', 'wb') as f:
        f.write(b[:28])
        f.write(grid.astype('<i2').tobytes())
    os.replace(src + '.part', src)
    print('wrote %s: %d grove cells (%.2f km2) as EVT %d' % (src, total, total * cell * cell / 1e6, GROVE_CODE))


if __name__ == '__main__':
    main()
