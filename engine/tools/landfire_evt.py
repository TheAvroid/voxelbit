"""LANDFIRE's existing vegetation for a place (tools/places.py --place NAME) -> its .vbevt (user 2026-10-24, Colorado:
"make sure to get new data on the trees in colorado and everything else").

    python tools/landfire_evt.py --place colorado [--km 60]

tahoe100_evt.py's way without Tahoe's lattice: one grid of 30 m cells, --km a side (default 60: every block the place
grows to up to it reads the same file), its NW corner at world (-W/2, -W/2) round the place's middle, in the place's
UTM zone (NAD83, EPSG 269zz); the server caps a request at 2048 px, so a bigger grid comes in quarters. Written as
"VBEVT1\\0\\0", int32 w, h, float32 x0, z0, cell, int16 w*h, north first -> <dir>/bake/<prefix>.vbevt.
"""
import os, struct, sys, urllib.parse, urllib.request

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from evt2raw import read_evt   # the int16 GeoTIFF reader (strips or tiles, uncompressed)
from places import P, NAME

YEAR = int(sys.argv[sys.argv.index("--year") + 1]) if "--year" in sys.argv else 2024   # (--year: 2026-10-28 LF2024's service failed every request; LF2023 answered)
SVC = 'https://lfps.usgs.gov/arcgis/rest/services/Landfire_LF{y}/LF{y}_EVT_CONUS/ImageServer/exportImage'
CELL = 30.0
MAXPX = 2000


def main():
    km = int(sys.argv[sys.argv.index('--km') + 1]) if '--km' in sys.argv else 60
    w_m = km * 1000.0
    px = int(round(w_m / CELL))
    x0 = -w_m / 2   # world metres
    epsg = 26900 + P['zone']
    src = os.path.join(P['dir'], 'landfire')
    os.makedirs(src, exist_ok=True)
    out = os.path.join(P['dir'], 'bake', P['prefix'] + '.vbevt')
    e0, n1 = P['ce'] + x0, P['cn'] - x0   # the grid's UTM NW corner
    parts = (px + MAXPX - 1) // MAXPX
    step = (px + parts - 1) // parts
    grid = [0] * (px * px)
    for qy in range(parts):
        for qx in range(parts):
            c0, c1 = qx * step, min(px, (qx + 1) * step)
            r0, r1 = qy * step, min(px, (qy + 1) * step)
            w, h = c1 - c0, r1 - r0
            q = {'bbox': '%.3f,%.3f,%.3f,%.3f' % (e0 + c0 * CELL, n1 - r1 * CELL, e0 + c1 * CELL, n1 - r0 * CELL),
                 'bboxSR': epsg, 'imageSR': epsg, 'size': '%d,%d' % (w, h), 'format': 'tiff', 'pixelType': 'S16',
                 'noData': -9999, 'interpolation': 'RSP_NearestNeighbor', 'f': 'image'}
            dst = os.path.join(src, '%s_%dkm_q%d%d_LF%d_EVT.tif' % (NAME, km, qx, qy, YEAR))
            if not os.path.exists(dst):
                url = SVC.format(y=YEAR) + '?' + urllib.parse.urlencode(q)
                open(dst + '.part', 'wb').write(urllib.request.urlopen(url, timeout=300).read())
                os.replace(dst + '.part', dst)
            tw, th, v = read_evt(dst)
            if (tw, th) != (w, h):
                sys.exit('%s: asked %dx%d, got %dx%d' % (dst, w, h, tw, th))
            for j in range(h):
                row = (r0 + j) * px + c0
                grid[row:row + w] = v[j * w:(j + 1) * w]
            nod = sum(1 for p in v if p < 0) / float(len(v))
            print('part %d,%d: %dx%d px, nodata %.2f%%' % (qx, qy, w, h, 100 * nod), flush=True)
    with open(out, 'wb') as f:
        f.write(b'VBEVT1\0\0')
        f.write(struct.pack('<ii3f', px, px, x0, x0, CELL))
        f.write(struct.pack('<%dh' % len(grid), *grid))
    print('wrote %s: %d x %d at %.1f m, world NW corner (%.0f, %.0f)' % (out, px, px, CELL, x0, x0), flush=True)


if __name__ == '__main__':
    main()
