"""WHERE A SCANNED CAVE GOES (user 2026-10-26: "Use the USGS karst map as the placement rule for where caves can appear" +
"Convert one or two real scans (Elaphes first) into voxels as cave shapes").

    py -3.13 tools/cave_sites.py [--km 70] [--scan elaphes] [--scale 2]

Reads the block's karst grid (tools/cave_karst.py -> <bake>/tahoe70.vbkarst), the block's ground (tahoe70.vbdem, 1 m) and
the scan (tools/cave_scan.py -> game/assets/caves/<scan>.vbcave), and finds where in the CARBONATE karst (kind 1: the
limestone a cave like the Elaphes is dissolved in) the scan fits into a hillside:
  * a MOUTH on karst at the foot of a face: the ground rises 4 m or more in the first 10 m into the hill
  * the scan, SCALE times its size (the real one's passages are 2-2.5 m tall: at 10 cm voxels that is a crawl), laid
    into the hill along the way in -- along one of the map's axes (the game's box of voxels is square to the world), its entry end toward the mouth -- either end, turned half round for the other
    (never mirrored: a real cave keeps its hand) -- U0 metres in, its floor as high as the hill lets it with COVER metres
    of rock over every column of its air
  * a passage from the mouth's shelter to the entry no steeper than SLOPE
The best (the gentlest passage, then the most rock over the cave) is written as one line of
<bake>/tahoe70.vbcaves -- "scan x z dirx dirz u0 yfloor rot180 scale entryx entryy" (world metres x east z south;
yfloor metres over the mouth's ground; entry the scan cell the passage meets) -- which the game reads (world/app_cave.cpp).
"""
import math, os, struct, sys, time
import numpy as np

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
KM = int(sys.argv[sys.argv.index('--km') + 1]) if '--km' in sys.argv else 70
SCAN = sys.argv[sys.argv.index('--scan') + 1] if '--scan' in sys.argv else 'elaphes'
SCALE = float(sys.argv[sys.argv.index('--scale') + 1]) if '--scale' in sys.argv else 1.5
BAKE = os.path.join(ROOT, 'source', 'places', 'tahoe100', 'bake')
DEM = os.path.join(ROOT, 'engine', 'assets', 'dem', 'tahoe%d.vbdem' % KM)
KARST = os.path.join(BAKE, 'tahoe%d.vbkarst' % KM)
VBCAVE = os.path.join(ROOT, 'game', 'assets', 'caves', SCAN + '.vbcave')
OUT = os.path.join(BAKE, 'tahoe%d.vbcaves' % KM)
COVER, SLOPE, FACE = 3.0, 0.35, 4.0
U0S = (16.0, 26.0, 36.0)
HFMT = '<8s2i6d2f8i'


def load_scan():
    d = open(VBCAVE, 'rb').read()
    nx, ny, nz = struct.unpack('<iii', d[8:20])
    cell = struct.unpack('<f', d[20:24])[0]
    npal = struct.unpack('<i', d[36:40])[0]
    cells = np.frombuffer(d[40 + 3 * npal:], np.uint8).reshape(nz, ny, nx)
    return cells == 1, cell


def main():
    t0 = time.time()
    air, cell = load_scan()
    nz, ny, nx = air.shape
    cs = cell * SCALE
    colAir = air.any(0)                                        # (y, x)
    top = np.where(colAir, nz - np.argmax(air[::-1], 0), 0)    # one past the highest air, cells
    # the two ends' entries: the middle of the air in the first slices with any, its floor
    xs = np.nonzero(colAir.any(0))[0]
    ends = []
    for x0, step in ((xs.min(), 1), (xs.max(), -1)):
        sl = [x0 + step * k for k in range(8)]
        a = air[:, :, sl].any(2)                               # (z, y)
        zz, yy = np.nonzero(a)
        ends.append((float(x0), float(yy.mean()), float(zz.min())))
    # the footprint, 2 m blocks: each block's tallest air top
    B = max(1, int(round(2.0 / cs)))
    foot = []
    for y in range(0, ny, B):
        for x in range(0, nx, B):
            blk = top[y:y + B, x:x + B]
            if blk.max() > 0:
                foot.append((x + B / 2.0, y + B / 2.0, float(blk.max())))
    foot = np.array(foot)
    print('cave_sites: %s at %.0fx -- %.0f x %.0f x %.0f m, %d footprint blocks; ends %s' % (
        SCAN, SCALE, nx * cs, ny * cs, nz * cs, len(foot), [(round(e[0]), round(e[1]), round(e[2])) for e in ends]), flush=True)

    kd = open(KARST, 'rb').read()
    kn, kcell, khalf = struct.unpack('<iff', kd[8:20])
    karst = np.frombuffer(kd[20:], np.uint8).reshape(kn, kn)
    hdr = open(DEM, 'rb').read(struct.calcsize(HFMT))
    w, h = struct.unpack(HFMT, hdr)[1:3]
    dem = np.memmap(DEM, dtype='<f4', mode='r', offset=struct.calcsize(HFMT), shape=(h, w))
    half = w / 2.0

    def ground(x, z):   # world metres -> the DEM's 1 m sample (nearest)
        i = np.clip((np.asarray(x) + half).astype(np.int64), 0, w - 1)
        j = np.clip((np.asarray(z) + half).astype(np.int64), 0, h - 1)
        return dem[j, i]

    ks = np.argwhere(karst == 1)
    print('  %d carbonate cells of %.0f m' % (len(ks), kcell), flush=True)
    best = None
    tried = 0
    for (kj, ki) in ks[::2]:   # (every other: 100 m apart -- a face is wider than that)
        mx, mz = -khalf + (ki + 0.5) * kcell, -khalf + (kj + 0.5) * kcell
        for a in range(0, 16, 4):   # (along the map's axes only: the game keeps the cave as a box of voxels square to
            th = a * math.pi / 8.0  #  the world, and a long cave laid at a slant fills one many times its own size)
            ux, uz = math.cos(th), math.sin(th)
            lx, lz = -uz, ux
            h0 = float(ground(mx, mz))
            if not np.isfinite(h0) or h0 < 1000:
                continue
            if float(ground(mx + 10 * ux, mz + 10 * uz)) - h0 < FACE:
                continue   # no face here this way
            for rot in (0, 1):
                ex, ey, ez = ends[rot]
                fx = foot[:, 0] if rot == 0 else (nx - 1 - foot[:, 0])
                fy = foot[:, 1] if rot == 0 else (ny - 1 - foot[:, 1])
                e_x = ex if rot == 0 else nx - 1 - ex
                e_y = ey if rot == 0 else ny - 1 - ey
                for u0 in U0S:
                    tried += 1
                    u = u0 + (fx - e_x) * cs
                    v = (fy - e_y) * cs
                    g = ground(mx + u * ux + v * lx, mz + u * uz + v * lz) - h0
                    yfloor = float(np.min(g - foot[:, 2] * cs)) - COVER       # the scan's cell z 0, over the mouth
                    entry = yfloor + ez * cs                                  # the entry's floor
                    drop = entry - (-0.7 * SCALE / 2.0)
                    run = u0 - 4.0 * SCALE / 2.0
                    if run <= 0 or abs(drop) > SLOPE * run:
                        continue
                    score = (abs(drop) / run, -float(np.min(g - foot[:, 2] * cs - yfloor - foot[:, 2] * 0)))
                    if best is None or score < best[0]:
                        best = (score, dict(x=mx, z=mz, ux=ux, uz=uz, u0=u0, yfloor=yfloor, rot=rot, entry=(ex, ey), drop=drop, run=run))
    if best is None:
        sys.exit('cave_sites: no place in the carbonate karst takes %s at %.0fx (%d tried)' % (SCAN, SCALE, tried))
    b = best[1]
    os.makedirs(os.path.dirname(OUT), exist_ok=True)
    with open(OUT, 'w') as f:
        f.write('%s %.1f %.1f %.6f %.6f %.2f %.2f %d %.2f %.2f %.2f\n' % (SCAN, b['x'], b['z'], b['ux'], b['uz'], b['u0'], b['yfloor'],
                                                                  b['rot'], SCALE, b['entry'][0], b['entry'][1]))
    print('cave_sites: %d placements tried in %.0f s; best: mouth world %.0f %.0f, in toward %.0f deg, %s end first, %.0f m '
          'in, its floor %.1f m from the mouth\'s ground, a passage of %.1f m falling %.1f m -> %s' % (
              tried, time.time() - t0, b['x'], b['z'], math.degrees(math.atan2(b['uz'], b['ux'])), 'the far' if b['rot'] else 'the near',
              b['u0'], b['yfloor'], b['run'], -b['drop'], OUT))


if __name__ == '__main__':
    main()
