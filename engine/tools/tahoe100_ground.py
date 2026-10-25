"""THE BLOCK'S GROUND (60 km first, then 100; --km), once its sources are in (user 2026-10-23, the 100 km block).

    python tools/tahoe100_ground.py

Waits for usfetch's tahoe100/done (the 1 m DEM + NAIP), then:
  1. geobake --strip: tahoe100.vbdem / .vbcov / .vbndvi, 2000 rows a strip, 300 of margin, tahoe40's open-ground
     luminance (113.4) and photograph colours (--ramp-from its .vbcov) so the 40 km inside comes out as it was, the
     LANDFIRE stands from bake/tahoe100.vbevt (tools/tahoe100_evt.py; its UTM NW corner on tahoe40's lattice);
  2. bake/tahoe100.done -- tools/tahoe100_lidar.py's windows start baking on it;
  3. tools/vbtiles: bake/tahoe100.vbtile, packed.
No --bathy: tahoe40.vbbed is in world metres round the same middle and serves the 100 km block as it is.
"""
import os, struct, subprocess, sys, time

PLACE = 'C:/voxelbit/source/places/tahoe100'
TOOLS = os.path.dirname(os.path.abspath(__file__))
# --km SIZE (default 60, user 2026-10-23: "expand it to 60kmx60km? we can do it in steps"): round tahoe40's middle; the
# sources (tahoe100/dem, naip, the .vbevt) cover 100 km and serve every size inside it
KM = int(sys.argv[sys.argv.index('--km') + 1]) if '--km' in sys.argv else 60
W = KM * 1000
E0, N1 = 756000 - W // 2, 4331000 + W // 2
BAKE = PLACE + '/bake/tahoe%d' % KM
EVT = PLACE + '/bake/tahoe100.vbevt'


# -- THE 40 km AS IT IS (user 2026-10-23: "your only expanding from 40 to [60] km? are you rebaking the entire world?") --
# The new block is baked whole (one strip bake, one palette), then tahoe40's OWN ground is laid back over its square:
# its .vbdem heights, its .vbcov cover and shore, its .vbndvi -- the shipped files, with every hand edit in them (the
# Tahoe Keys filled, the lakes flattened). Same 1 m UTM grid, tahoe40 starting (736000 - E0) east and (N1 - 4351000)
# south of this block's corner.
T40 = 'C:/voxelbit/engine/assets/dem/tahoe40'
T40_NDVI = 'C:/voxelbit/source/places/tahoe40/bake/tahoe40.vbndvi'


def paste_inner():
    W40, oi, oj = 40000, 736000 - E0, N1 - 4351000
    if oi < 0 or oj < 0 or oi + W40 > W or oj + W40 > W:
        print('the block does not hold tahoe40 -- nothing pasted', flush=True)
        return
    t0 = time.time()
    for ext, hdr, planes, bpc, src in (('.vbdem', 104, 1, 4, T40 + '.vbdem'), ('.vbcov', 210, 2, 1, T40 + '.vbcov'),
                                       ('.vbndvi', 16, 1, 1, T40_NDVI)):
        with open(src, 'rb') as fi, open(BAKE + ext, 'r+b') as fo:
            for pl in range(planes):
                for j in range(W40):
                    fi.seek(hdr + pl * W40 * W40 * bpc + j * W40 * bpc)
                    row = fi.read(W40 * bpc)
                    fo.seek(hdr + pl * W * W * bpc + ((oj + j) * W + oi) * bpc)
                    fo.write(row)
    # the .vbdem header's lowest/highest must still hold every sample (the pasted 40 km sits inside the block's range,
    # but the hand edits lowered nothing below it -- checked, not assumed)
    import struct
    with open(BAKE + '.vbdem', 'r+b') as f:
        h = f.read(104)
        lo, hi = struct.unpack("<2f", h[64:72])
    with open(T40 + '.vbdem', 'rb') as f:
        lo40, hi40 = struct.unpack("<2f", f.read(104)[64:72])
    if lo40 < lo or hi40 > hi:
        with open(BAKE + '.vbdem', 'r+b') as f:
            f.seek(64)
            f.write(struct.pack('<2f', min(lo, lo40), max(hi, hi40)))
    print('[%s] tahoe40 pasted into its square (%.0f s)' % (time.strftime('%H:%M'), time.time() - t0), flush=True)


def main():
    while not os.path.exists(PLACE + '/done'):
        time.sleep(120)
    print('[%s] sources in' % time.strftime('%H:%M'), flush=True)
    # the stands' grid: its world NW corner (x0) from the .vbevt, as a UTM corner for geobake --evt-nw
    hd = open(EVT, 'rb').read(28)
    w, h, x0, z0, cell = struct.unpack('<ii3f', hd[8:28])
    evtE, evtN = 756000 + x0, 4331000 - z0   # (world 0 is the middle)
    if not os.path.exists(BAKE + '.done'):
        args = [os.path.join(TOOLS, 'geobake.bat'), '--dem-dir', PLACE + '/dem', '--naip-dir', PLACE + '/naip',
                '--fill-dir', PLACE + '/fill10', '--epsg', '26910', '--e0', str(E0), '--n1', str(N1), '--w', str(W),
                '--h', str(W), '--strip', '2000', '--margin', '300', '--lum', '113.4',
                '--ramp-from', 'C:/voxelbit/engine/assets/dem/tahoe40.vbcov', '--evt', EVT,
                '--evt-nw', '%.3f' % evtE, '%.3f' % evtN, '--out', BAKE]
        t0 = time.time()
        r = subprocess.run(['cmd', '/d', '/c'] + args, stdout=open(PLACE + '/geobake%d.log' % KM, 'w'), stderr=subprocess.STDOUT,
                           creationflags=0x00004000)
        print('[%s] geobake exit %d in %.0f min' % (time.strftime('%H:%M'), r.returncode, (time.time() - t0) / 60), flush=True)
        if r.returncode != 0:
            sys.exit(1)
        paste_inner()
        open(BAKE + '.done', 'w').write('ok\n')
    if not os.path.exists(BAKE + '.vbtile'):
        t0 = time.time()
        r = subprocess.run([os.path.join(TOOLS, 'vbtiles.exe'), BAKE + '.vbdem', BAKE + '.vbcov', BAKE + '.vbtile',
                            '--align-datum', '1397.275146484375'],   # tahoe40's: its columns round to the same voxels
                           stdout=open(PLACE + '/vbtiles%d.log' % KM, 'w'), stderr=subprocess.STDOUT, creationflags=0x00004000)
        print('[%s] vbtiles exit %d in %.0f min' % (time.strftime('%H:%M'), r.returncode, (time.time() - t0) / 60), flush=True)
    print('ground done', flush=True)


if __name__ == '__main__':
    main()
