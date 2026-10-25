"""LANDFIRE's existing vegetation for the 100 km block -> its .vbevt (user 2026-10-23, the 100 km block).

    python tools/tahoe100_evt.py OUT.vbevt

tahoe40's way (source/places/tahoe40/landfire/tahoe40_LF2024_EVT.tif: one exportImage over the block's UTM 10 box,
1334 px of ~30 m), but the server caps a request at 2048 px and 100 km at ~30 m is 3334 -- so four quarters of 1667,
read with evt2raw's reader and written as ONE .vbevt: "VBEVT1\\0\\0", int32 w, h, float32 x0, z0, cell, int16 w*h,
north first; x0 = z0 = -50015 (tahoe40's lattice, see CELL). LF 2024, as tahoe40's.
"""
import os, struct, sys, urllib.parse, urllib.request

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from evt2raw import read_evt   # the int16 GeoTIFF reader (strips or tiles, uncompressed)

E0, N1, W = 706000, 4381000, 100000
YEAR = 2024
SVC = 'https://lfps.usgs.gov/arcgis/rest/services/Landfire_LF{y}/LF{y}_EVT_CONUS/ImageServer/exportImage'
# ON tahoe40's OWN LATTICE (its 1334 px over 40 km, 29.985 m): a grid cut fresh at -50000 sat half a cell off it and
# 10% of the 40 km's stands read another species. 1001 of its cells further west and north, 3336 a side.
CELL = 40000.0 / 1334
X0 = -20000.0 - 1001 * CELL   # world metres (-50015.0)
PX = 3336
HALF = PX // 2     # 1668 a quarter
SRC = 'C:/voxelbit/source/places/tahoe100/landfire'


def main():
    out = sys.argv[1]
    os.makedirs(SRC, exist_ok=True)
    cell = CELL
    e0, n1 = E0 + (X0 + W / 2), N1 - (X0 + W / 2)   # the grid's UTM NW corner
    grid = [0] * (PX * PX)
    for qy in range(2):
        for qx in range(2):
            x0, x1 = e0 + qx * HALF * cell, e0 + (qx * HALF + (PX - HALF if qx else HALF)) * cell
            y1, y0 = n1 - qy * HALF * cell, n1 - (qy * HALF + (PX - HALF if qy else HALF)) * cell
            w, h = (PX - HALF if qx else HALF), (PX - HALF if qy else HALF)
            q = {'bbox': '%.3f,%.3f,%.3f,%.3f' % (x0, y0, x1, y1), 'bboxSR': 26910, 'imageSR': 26910,
                 'size': '%d,%d' % (w, h), 'format': 'tiff', 'pixelType': 'S16', 'noData': -9999,
                 'interpolation': 'RSP_NearestNeighbor', 'f': 'image'}
            dst = os.path.join(SRC, 'tahoe100_q%d%d_LF%d_EVT.tif' % (qx, qy, YEAR))
            if not os.path.exists(dst):
                url = SVC.format(y=YEAR) + '?' + urllib.parse.urlencode(q)
                open(dst + '.part', 'wb').write(urllib.request.urlopen(url, timeout=300).read())
                os.replace(dst + '.part', dst)
            tw, th, v = read_evt(dst)
            if (tw, th) != (w, h):
                sys.exit('%s: asked %dx%d, got %dx%d' % (dst, w, h, tw, th))
            for j in range(h):
                row = (qy * HALF + j) * PX + qx * HALF
                grid[row:row + w] = v[j * w:(j + 1) * w]
            nod = sum(1 for p in v if p < 0) / float(len(v))
            print('quarter %d,%d: %dx%d px, nodata %.2f%%' % (qx, qy, w, h, 100 * nod), flush=True)
    with open(out, 'wb') as f:
        f.write(b'VBEVT1\0\0')
        f.write(struct.pack('<ii3f', PX, PX, X0, X0, cell))
        f.write(struct.pack('<%dh' % len(grid), *grid))
    print('wrote %s: %d x %d at %.3f m' % (out, PX, PX, cell), flush=True)


if __name__ == '__main__':
    main()
