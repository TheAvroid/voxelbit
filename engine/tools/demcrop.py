"""demcrop -- cut a north-south STRIP out of a .vbdem, keeping its full height.

    python engine/tools/demcrop.py <in.vbdem> <out.vbdem> --center-lon <lon> --width-m <metres>

WHY A STRIP. A biome band is 800 world metres wide and runs the whole height of
the window (see VoxelTerrain::kBandW). The arctic band's ground is grafted in
from a second window at load (VoxelTerrain::graftArctic), and only the columns
under the band are ever read -- at --dem-scale 6 that is 4.8 km of a 50 km
window. Shipping the whole window would be 90 MB to use a tenth of it, and the
installer is within 14 MiB of the 512 MiB ceiling Cloudflare will cache.

THE HEADER IS KEPT HONEST: origin longitude moves to the strip's west edge and
min/max are recomputed over what is left, so DemField reads the strip exactly
as it would read any other window -- centred on its own middle, north up.

Stdlib only, like every other tool beside it.
"""
import array
import struct
import sys

HDR = struct.Struct('<8sii6dff8i')   # DemField::Header, packed


def main():
    a = sys.argv[1:]
    if len(a) < 2:
        print(__doc__)
        return 2
    src, dst = a[0], a[1]
    lon = None
    width = None
    i = 2
    while i < len(a):
        if a[i] == '--center-lon':
            lon = float(a[i + 1]); i += 2
        elif a[i] == '--width-m':
            width = float(a[i + 1]); i += 2
        else:
            print('unknown arg', a[i]); return 2
    if lon is None or width is None:
        print('need --center-lon and --width-m'); return 2

    with open(src, 'rb') as f:
        raw = f.read(HDR.size)
        (magic, w, h, olon, olat, slon, slat, mx, my, mn, mxv, *pad) = HDR.unpack(raw)
        grid = array.array('f')
        grid.frombytes(f.read())
    if not magic.startswith(b'VBDEM01'):
        print('bad magic'); return 1
    ci = int(round((lon - olon) / slon - 0.5))
    half = int(round(width * 0.5 / mx))
    c0, c1 = max(0, ci - half), min(w, ci + half)
    nw = c1 - c0
    out = array.array('f')
    for j in range(h):
        out.extend(grid[j * w + c0: j * w + c1])
    lo, hi = min(out), max(out)
    hdr = HDR.pack(magic, nw, h, olon + c0 * slon, olat, slon, slat, mx, my, lo, hi, *pad)
    with open(dst, 'wb') as f:
        f.write(hdr)
        f.write(out.tobytes())
    print('strip   cols %d..%d of %d  (%d wide, %.0f m)' % (c0, c1, w, nw, nw * mx))
    print('lon     %.5f .. %.5f' % (olon + c0 * slon, olon + c1 * slon))
    print('elev    %.1f .. %.1f m' % (lo, hi))
    print('wrote   %s  (%.1f MB)' % (dst, (HDR.size + nw * h * 4) / 1048576.0))
    return 0


if __name__ == '__main__':
    sys.exit(main())
