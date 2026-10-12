"""LANDFIRE EVT GeoTIFF (int16, uncompressed, striped or tiled) -> .vbevt for the
streamed trees' species (world/treestream.cpp, the Kebler prototype 2026-10-10).

    python tools/evt2raw.py IN.tif OUT.vbevt X0 Z0 CELL

X0 Z0: the WORLD metres of the raster's north-west corner (the streamed ground is
the DEM centred on world 0, +x east, +z SOUTH); CELL: metres a pixel (LANDFIRE 30).
For the Kebler block (geobake --e0 300000 --n1 4320000 --w 30000 --h 30000, the EVT
fetched over the same UTM box): X0 = Z0 = -15000.

.vbevt: "VBEVT1\\0\\0", int32 w, int32 h, float32 x0, z0, cell, then int16 w*h, row-major, north first.
"""
import struct
import sys


def read_evt(p):
    b = open(p, 'rb').read()
    if b[:2] != b'II':
        sys.exit('only little-endian TIFFs')
    off = struct.unpack('<I', b[4:8])[0]
    n = struct.unpack('<H', b[off:off + 2])[0]
    tags = {}
    for i in range(n):
        t, ty, c, v = struct.unpack('<HHII', b[off + 2 + 12 * i:off + 14 + 12 * i])
        tags[t] = (ty, c, v)
    if tags.get(259, (0, 0, 1))[2] != 1:
        sys.exit('compressed TIFF -- fetch it with compression none')
    W, H = tags[256][2], tags[257][2]

    def arr(t):
        ty, c, v = tags[t]
        if c == 1:
            return [v]
        size = 4 if ty == 4 else 2
        return list(struct.unpack('<%d%s' % (c, 'I' if ty == 4 else 'H'), b[v:v + size * c]))

    out = [0] * (W * H)
    if 324 in tags:
        tw, th = tags[322][2], tags[323][2]
        tx = (W + tw - 1) // tw
        for k, o in enumerate(arr(324)):
            t = struct.unpack('<%dh' % (tw * th), b[o:o + 2 * tw * th])
            x0, y0 = (k % tx) * tw, (k // tx) * th
            for y in range(th):
                if y0 + y >= H:
                    break
                row = (y0 + y) * W
                for x in range(tw):
                    if x0 + x < W:
                        out[row + x0 + x] = t[y * tw + x]
    else:
        data = b''.join(b[o:o + l] for o, l in zip(arr(273), arr(279)))
        out = list(struct.unpack('<%dh' % (W * H), data[:2 * W * H]))
    return W, H, out


def main():
    src, dst = sys.argv[1], sys.argv[2]
    x0, z0, cell = float(sys.argv[3]), float(sys.argv[4]), float(sys.argv[5])
    W, H, v = read_evt(src)
    with open(dst, 'wb') as f:
        f.write(b'VBEVT1\0\0')
        f.write(struct.pack('<iifff', W, H, x0, z0, cell))
        f.write(struct.pack('<%dh' % (W * H), *v))
    print('wrote %s: %d x %d at %.0f m from world (%.0f, %.0f)' % (dst, W, H, cell, x0, z0))


if __name__ == '__main__':
    main()
