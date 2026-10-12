"""The lidar tiles worth fetching over a block with a big lake (Lake Tahoe, 2026-10-10).

    python tools/lake_tiles.py TNM_LPC.json PROJECT BLOCK.vbcov E0 N1 ZONE OUT.txt [--max-water 0.97]

TNM_LPC.json is tools/lpcfetch.py's own answer (written by any run, --list included).
Each tile of PROJECT is looked up in the block's cover (geobake's .vbcov, class << 4 per
1 m cell, 5 = water) over its bounding box; a tile whose sampled cells are more than
--max-water water (or that lies outside the block) is left out -- a lidar tile wholly over
the lake carries no tree, no bush, no rock and no ground the 1 m DEM does not already have.
OUT.txt is the keep-list for lpcfetch --keep.
"""
import json, math, os, struct, sys

A, F = 6378137.0, 1 / 298.257222101
E2 = F * (2 - F)


def ll2utm(lat, lon, zone):
    k0 = 0.9996
    lon0 = math.radians((zone - 1) * 6 - 180 + 3)
    phi, lam = math.radians(lat), math.radians(lon)
    ep2 = E2 / (1 - E2)
    N = A / math.sqrt(1 - E2 * math.sin(phi) ** 2)
    T = math.tan(phi) ** 2
    C = ep2 * math.cos(phi) ** 2
    Aa = math.cos(phi) * (lam - lon0)
    M = A * ((1 - E2 / 4 - 3 * E2 ** 2 / 64 - 5 * E2 ** 3 / 256) * phi - (3 * E2 / 8 + 3 * E2 ** 2 / 32 + 45 * E2 ** 3 / 1024) * math.sin(2 * phi)
             + (15 * E2 ** 2 / 256 + 45 * E2 ** 3 / 1024) * math.sin(4 * phi) - (35 * E2 ** 3 / 3072) * math.sin(6 * phi))
    x = k0 * N * (Aa + (1 - T + C) * Aa ** 3 / 6 + (5 - 18 * T + T * T + 72 * C - 58 * ep2) * Aa ** 5 / 120) + 500000
    y = k0 * (M + N * math.tan(phi) * (Aa * Aa / 2 + (5 - T + 9 * C + 4 * C * C) * Aa ** 4 / 24
                                       + (61 - 58 * T + T * T + 600 * C - 330 * ep2) * Aa ** 6 / 720))
    return x, y


def main():
    js, project, cov, e0, n1, zone, out = sys.argv[1:8]
    e0, n1, zone = float(e0), float(n1), int(zone)
    maxw = float(sys.argv[sys.argv.index('--max-water') + 1]) if '--max-water' in sys.argv else 0.97
    items = json.load(open(js))
    f = open(cov, 'rb')
    hd = f.read(210)
    W, H = struct.unpack('<ii', hd[8:16])

    def cls(i, j):
        f.seek(210 + j * W + i)
        return f.read(1)[0] >> 4

    keep, lake, outside, seen = [], 0, 0, set()
    for it in items:
        url = it['downloadURL']
        name = os.path.basename(url)
        if ('/' + project + '/' not in url and '_' + project + '_' not in url) or name in seen:
            continue
        seen.add(name)
        b = it['boundingBox']
        xs, ys = [], []
        for la in (b['minY'], b['maxY']):
            for lo in (b['minX'], b['maxX']):
                x, y = ll2utm(la, lo, zone)
                xs.append(x), ys.append(y)
        i0, i1 = int(max(0, min(xs) - e0)), int(min(W - 1, max(xs) - e0))
        j0, j1 = int(max(0, n1 - max(ys))), int(min(H - 1, n1 - min(ys)))
        if i1 <= i0 or j1 <= j0:
            outside += 1
            continue
        n = wet = 0
        for j in range(j0, j1 + 1, max(1, (j1 - j0) // 12)):
            for i in range(i0, i1 + 1, max(1, (i1 - i0) // 12)):
                n += 1
                wet += cls(i, j) == 5
        if n and wet / n > maxw:
            lake += 1
            continue
        keep.append(name)
    open(out, 'w').write('\n'.join(keep) + '\n')
    print('%s: %d tiles kept, %d over the lake, %d outside the block -> %s' % (project, len(keep), lake, outside, out))


if __name__ == '__main__':
    main()
