"""WHERE CAVES MAY BE -- the USGS karst map over a place's block (user 2026-10-26: "Use the USGS karst map as the placement
rule for where caves can appear").

    py -3.13 tools/cave_karst.py [--km 70]

Weary & Doctor 2014, "Karst in the United States: A digital map compilation and database", USGS Open-File Report
2014-1156 (public domain), source/caves/karst/USKarstMap.zip: polygons of the rock where karst can form, one shapefile a
kind. Every polygon of every lower-48 kind is taken into the block's UTM (tools/tahoe_sections.py's square: zone 10,
centre E 756000 N 4331000, --km on a side) and burned into a grid of KARST_CELL metres -- each cell the kind it lies in
(0 none) -- written as <place>/bake/<prefix><km>.vbkarst:

    'VBKARST1' | int32 n | float32 cell_m | float32 half_m (the square's half side; world x = -half + (i + .5) * cell,
    world z likewise, x east and z SOUTH of the middle, as the game's) | n*n uint8 kinds, row by row from the NORTH edge

and a line a kind (its cells, its share of the block) printed. The game (world/app_cave.cpp) puts a cave only where a
kind is.
"""
import os, struct, sys, zipfile
import numpy as np
import shapefile
from pyproj import CRS, Transformer
from shapely.geometry import shape, box
from shapely.ops import transform
from rasterio import features
from rasterio.transform import from_origin

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
SRC = os.path.join(ROOT, 'source', 'caves', 'karst')
ZIP = os.path.join(SRC, 'USKarstMap.zip')
KM = int(sys.argv[sys.argv.index('--km') + 1]) if '--km' in sys.argv else 70
CE, CN, ZONE = 756000.0, 4331000.0, 10            # (tools/places.py's tahoe)
OUT = os.path.join(ROOT, 'source', 'places', 'tahoe100', 'bake', 'tahoe%d.vbkarst' % KM)
KARST_CELL = 50.0
# the kinds, in the code they are written with
KINDS = [('Carbonate karst', 'Carbonates'), ('Evaporite karst', 'Evaporites'), ('Sandstone karst', 'Sandstone'),
         ('Volcanic pseudokarst', 'Volcanic'), ('Piping pseudokarst', 'Piping')]


def main():
    if not os.path.exists(ZIP):
        sys.exit('cave_karst: %s is missing (pubs.usgs.gov/of/2014/1156/downloads/USKarstMap.zip)' % ZIP)
    out_dir = os.path.join(SRC, 'shp')
    z = zipfile.ZipFile(ZIP)
    shps = [n for n in z.namelist() if n.startswith('Shapefiles/Continguous48/') and n.lower().endswith('.shp')]
    for n in z.namelist():
        if n.startswith('Shapefiles/Continguous48/') and not n.endswith('/'):
            dst = os.path.join(out_dir, os.path.basename(n))
            if not os.path.exists(dst):
                os.makedirs(out_dir, exist_ok=True)
                with open(dst, 'wb') as f:
                    f.write(z.read(n))
    half = KM * 500.0
    square = box(CE - half, CN - half, CE + half, CN + half)
    n = int(round(2 * half / KARST_CELL))
    grid = np.zeros((n, n), np.uint8)
    tf = from_origin(CE - half, CN + half, KARST_CELL, KARST_CELL)
    print('cave_karst: %d shapefiles; the block %d km, %d x %d cells of %.0f m' % (len(shps), KM, n, n, KARST_CELL))
    for path in sorted(shps):
        base = os.path.join(out_dir, os.path.basename(path))
        name = os.path.basename(path)[:-4]
        code = 0
        for k, (label, key) in enumerate(KINDS):
            if key.lower() in name.lower():
                code = k + 1
        prj = open(base[:-4] + '.prj').read()
        to_utm = Transformer.from_crs(CRS.from_wkt(prj), CRS.from_epsg(26900 + ZONE), always_xy=True).transform
        r = shapefile.Reader(base)
        # the block's square in the shapefile's own coordinates, for a quick bounding-box test
        back = Transformer.from_crs(CRS.from_epsg(26900 + ZONE), CRS.from_wkt(prj), always_xy=True).transform
        sq = transform(back, square)
        bx0, by0, bx1, by1 = sq.bounds
        hits = []
        for si in range(len(r)):
            try:   # (the USGS files hold polygons with no points, which pyshp refuses outright)
                s = r.shape(si)
            except shapefile.ShapefileException:
                continue
            if not s.points:
                continue
            x0, y0, x1, y1 = s.bbox
            if x1 < bx0 or x0 > bx1 or y1 < by0 or y0 > by1:
                continue
            g = transform(to_utm, shape(s.__geo_interface__))
            if g.intersects(square):
                hits.append(g.intersection(square))
        cells = 0
        if hits and code:
            m = features.rasterize([(g, 1) for g in hits], out_shape=(n, n), transform=tf, fill=0, dtype='uint8')
            grid[m > 0] = code
            cells = int((m > 0).sum())
        print('  %-28s kind %d: %4d polygons over the block, %7d cells (%.2f%%)' % (name, code, len(hits), cells, 100.0 * cells / (n * n)))
    os.makedirs(os.path.dirname(OUT), exist_ok=True)
    with open(OUT, 'wb') as f:
        f.write(b'VBKARST1' + struct.pack('<iff', n, KARST_CELL, half))
        f.write(grid.tobytes())
    for k, (label, key) in enumerate(KINDS):
        c = int((grid == k + 1).sum())
        if c:
            print('  -> %-22s %7d cells, %.1f km2' % (label, c, c * KARST_CELL * KARST_CELL / 1e6))
    print('cave_karst: wrote %s' % OUT)


if __name__ == '__main__':
    main()
