"""THE WORLD AS SECTIONS: bake a piece once, add pieces, never bake the whole again (user 2026-10-23: "we want a setup
where we just add onto the existing lidar and terrain, we dont want to rebake the entire terrain everytime we want an
expansion").

    python tools/tahoe_sections.py cut40              tahoe40's shipped ground -> its 64 sections (hand edits and all)
    python tools/tahoe_sections.py bake --km 60       every section of the block with no ground yet: baked (4 at once)
    python tools/tahoe_sections.py assemble --km 60   the block's files from its sections: .vbdem/.vbcov/.vbndvi, .vbtile
                                                      (towns made wild ground: tools/naturalize.py; --keep-towns not)
    python tools/tahoe_sections.py status --km 60

A SECTION is a 5 km square of UTM 10 (its NW corner at E, N, both whole multiples of 5 km), named by that corner in km:
source/places/tahoe100/trees/win_E_N -- the same folder the lidar window of that square bakes into, so a section is
ALL of a square: ground.vbdem (5000 x 5000 m of ASL floats), ground.vbcov (cover + shore bytes), ground.vbndvi, and the
lidar's trees.vbtrees / shrubs.vbtrees / rocks.vbrock / surface.npz. A section is baked once, ever.

A NEW SECTION'S GROUND is geobake over the square and 300 m all round (the shore's distance reaches 255 m, the blur 5,
the water's clean-up 4: the margin makes the square exactly what a bake of any bigger block would make -- strips vs the
whole block were byte-identical), with the WORLD's two fixed numbers: tahoe40's open-ground luminance (113.4) and its
eight photograph colours (--ramp-from tahoe40.vbcov), so every section is classed and shaded by one rule.

A BLOCK (the game's map: tahoe60, tahoe100, ...) is ASSEMBLED, not baked: its sections' rows copied into one file of each
kind, then tools/vbtiles packs the tiles (--align-datum tahoe40's: shared ground rounds to the same voxels). Growing the
world = baking the new ring's sections + assembling: minutes of copying, nothing old touched.
"""
import concurrent.futures, math, os, re, shutil, struct, subprocess, sys, time

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from places import P, TAHOE   # (--place NAME, tools/places.py: its zone, middle, folder, file names)

PLACE = P['dir']
SECT = PLACE + '/trees'
TOOLS = os.path.dirname(os.path.abspath(__file__))
CORE, MARGIN = 5000, 300
CE, CN = P['ce'], P['cn']                      # the world's middle (Tahoe: tahoe40's, UTM 10)
ZONE = P['zone']
T40 = 'C:/voxelbit/engine/assets/dem/tahoe40'   # the shipped 40 km (hand edits in it)
T40_NDVI = 'C:/voxelbit/source/places/tahoe40/bake/tahoe40.vbndvi'
T40_E0, T40_N1, T40_W = 736000, 4351000, 40000
EVT = PLACE + '/bake/tahoe100.vbevt' if TAHOE else PLACE + '/bake/%s.vbevt' % P['prefix']   # (tools/landfire_evt.py)
DEM_HDR, COV_HDR, NDVI_HDR = 104, 210, 16
KM = int(sys.argv[sys.argv.index('--km') + 1]) if '--km' in sys.argv else P['km']
# THE WORLD'S TWO NUMBERS (every section classed and shaded by one rule): Tahoe's are tahoe40's; a new place's are
# MEASURED by its first block, baked whole (`first`), and kept: bake/world.lum, bake/world.vbcov (that bake's header)
WORLD_LUM, WORLD_RAMP = PLACE + '/bake/world.lum', PLACE + '/bake/world.vbcov'


def world():
    """(--lum, --ramp-from) for a section bake."""
    if TAHOE:
        return '113.4', T40 + '.vbcov'
    return open(WORLD_LUM).read().strip(), WORLD_RAMP


def geobake(args, log):
    env = dict(os.environ)
    deps = 'C:/Users/mrwbh/build/vcpkg_installed/x64-windows-release'
    env['PATH'] = deps + '/bin;' + env.get('PATH', '')
    env['GDAL_DATA'], env['PROJ_DATA'] = deps + '/share/gdal', deps + '/share/proj'
    return subprocess.run([os.path.join(TOOLS, 'geobake.exe')] + args, env=env, stdout=open(log, 'w'),
                          stderr=subprocess.STDOUT, creationflags=0x00004000)


def evt_nw():
    hd = open(EVT, 'rb').read(28)
    _, _, x0, z0, _ = struct.unpack('<ii3f', hd[8:28])
    return ['--evt', EVT, '--evt-nw', '%.3f' % (CE + x0), '%.3f' % (CN - z0)]
W = KM * 1000
E0, N1 = CE - W // 2, CN + W // 2


def sections(km=KM):
    w = km * 1000
    e0, n1 = CE - w // 2, CN + w // 2
    return [(e0 + i * CORE, n1 - j * CORE) for j in range(w // CORE) for i in range(w // CORE)]


def sdir(e, n):
    return os.path.join(SECT, 'win_%d_%d' % (e // 1000, n // 1000))


def has_ground(e, n):
    d = sdir(e, n)
    return all(os.path.exists(os.path.join(d, 'ground' + x)) for x in ('.vbdem', '.vbcov', '.vbndvi'))


def crop(src_prefix, src_hdrs, sw, ox, oy, dst_dir):
    """A 5000 x 5000 square at (ox, oy) of a block's three files (sw wide) -> the section's ground files."""
    os.makedirs(dst_dir, exist_ok=True)
    for ext, hdr, planes, bpc, src in (('.vbdem', DEM_HDR, 1, 4, src_prefix[0]), ('.vbcov', COV_HDR, 2, 1, src_prefix[1]),
                                       ('.vbndvi', NDVI_HDR, 1, 1, src_prefix[2])):
        tmp = os.path.join(dst_dir, 'ground' + ext + '.part')
        with open(src, 'rb') as fi, open(tmp, 'wb') as fo:
            h = bytearray(fi.read(hdr))
            h[8:16] = struct.pack('<ii', CORE, CORE)
            fo.write(bytes(h))
            for pl in range(planes):
                for j in range(CORE):
                    fi.seek(hdr + pl * sw * sw * bpc + ((oy + j) * sw + ox) * bpc)
                    fo.write(fi.read(CORE * bpc))
        os.replace(tmp, os.path.join(dst_dir, 'ground' + ext))


def cut40():
    """tahoe40's square as its 64 sections, from the SHIPPED files (the Tahoe Keys filled, the lakes flattened)."""
    n = 0
    for e, nn in sections(40):
        if has_ground(e, nn):
            continue
        crop((T40 + '.vbdem', T40 + '.vbcov', T40_NDVI), None, T40_W, e - T40_E0, T40_N1 - nn, sdir(e, nn))
        open(os.path.join(sdir(e, nn), 'ground.from'), 'w').write('tahoe40 (shipped)\n')
        n += 1
    print('cut40: %d sections cut from tahoe40' % n, flush=True)


def bake_one(e, n):
    d = sdir(e, n)
    os.makedirs(d, exist_ok=True)
    tmp = os.path.join(d, 'gb')
    size = CORE + 2 * MARGIN
    lum, ramp = world()
    args = ['--dem-dir', PLACE + '/dem', '--naip-dir', PLACE + '/naip', '--fill-dir', PLACE + '/fill10',
            '--epsg', str(26900 + ZONE), '--e0', str(e - MARGIN), '--n1', str(n + MARGIN), '--w', str(size), '--h', str(size),
            '--lum', lum, '--ramp-from', ramp] + evt_nw() + ['--out', tmp]
    r = geobake(args, os.path.join(d, 'geobake.log'))
    if r.returncode != 0:
        return 'win_%d_%d: geobake exit %d' % (e // 1000, n // 1000, r.returncode)
    crop((tmp + '.vbdem', tmp + '.vbcov', tmp + '.vbndvi'), None, size, MARGIN, MARGIN, d)
    for x in ('.vbdem', '.vbcov', '.vbndvi'):
        os.remove(tmp + x)
    open(os.path.join(d, 'ground.from'), 'w').write('geobake, %d m margin\n' % MARGIN)
    return None


def sources_in():
    return os.path.exists(PLACE + '/done')


def first():
    """A NEW PLACE'S FIRST BLOCK, baked whole (its 300 m margin round it) so it MEASURES the world's two numbers -- the
    open ground's luminance and the photograph's eight colours -- then cut into its sections. Every later section of
    the place is baked with those numbers (bake): the first block and its rings are one rule."""
    if TAHOE:
        sys.exit('first: Tahoe\'s world numbers are tahoe40\'s')
    os.makedirs(PLACE + '/bake', exist_ok=True)
    tmp = PLACE + '/bake/first%d' % KM
    size = W + 2 * MARGIN
    args = ['--dem-dir', PLACE + '/dem', '--naip-dir', PLACE + '/naip', '--fill-dir', PLACE + '/fill10',
            '--epsg', str(26900 + ZONE), '--e0', str(E0 - MARGIN), '--n1', str(N1 + MARGIN), '--w', str(size),
            '--h', str(size)] + evt_nw() + ['--out', tmp]
    t0 = time.time()
    log = PLACE + '/geobake_first%d.log' % KM
    r = geobake(args, log)
    print('first: geobake exit %d in %.0f min' % (r.returncode, (time.time() - t0) / 60), flush=True)
    if r.returncode != 0:
        sys.exit(1)
    lum = re.search(r'open-ground luminance ([0-9.]+)', open(log).read()).group(1)
    open(WORLD_LUM, 'w').write(lum + '\n')
    with open(tmp + '.vbcov', 'rb') as f:
        open(WORLD_RAMP, 'wb').write(f.read(COV_HDR))
    print('first: the world\'s numbers -- luminance %s, the eight colours in %s' % (lum, WORLD_RAMP), flush=True)
    for e, n in sections():
        if not has_ground(e, n):
            crop((tmp + '.vbdem', tmp + '.vbcov', tmp + '.vbndvi'), None, size, e - E0 + MARGIN, N1 - n + MARGIN, sdir(e, n))
            open(os.path.join(sdir(e, n), 'ground.from'), 'w').write('first%d (the whole block, %d m margin)\n' % (KM, MARGIN))
    for x in ('.vbdem', '.vbcov', '.vbndvi'):
        os.remove(tmp + x)
    open(PLACE + '/bake/sections%d.done' % KM, 'w').write('ok\n')
    print('first: %d sections cut' % len(sections()), flush=True)


def bake(jobs=4):
    todo = [(e, n) for e, n in sections() if not has_ground(e, n)]
    print('bake: %d sections of the %d km block need ground' % (len(todo), KM), flush=True)
    t0 = time.time()
    with concurrent.futures.ThreadPoolExecutor(jobs) as ex:
        for k, err in enumerate(ex.map(lambda s: bake_one(*s), todo)):
            if err:
                print('  ' + err, flush=True)
            if (k + 1) % 10 == 0 or k + 1 == len(todo):
                print('  %d / %d (%.0f min)' % (k + 1, len(todo), (time.time() - t0) / 60), flush=True)
    left = [s for s in sections() if not has_ground(*s)]
    if not left:
        open(PLACE + '/bake/sections%d.done' % KM, 'w').write('ok\n')
    print('bake: %s' % ('every section has ground' if not left else '%d still missing' % len(left)), flush=True)


def utm2ll(x, y, zone=ZONE):
    A, F = 6378137.0, 1 / 298.257222101
    E2 = F * (2 - F)
    k0 = 0.9996
    x -= 500000.0
    mu = y / k0 / (A * (1 - E2 / 4 - 3 * E2 ** 2 / 64 - 5 * E2 ** 3 / 256))
    e1 = (1 - math.sqrt(1 - E2)) / (1 + math.sqrt(1 - E2))
    p = mu + (3 * e1 / 2 - 27 * e1 ** 3 / 32) * math.sin(2 * mu) + (21 * e1 ** 2 / 16 - 55 * e1 ** 4 / 32) * math.sin(4 * mu) \
        + (151 * e1 ** 3 / 96) * math.sin(6 * mu)
    ep2 = E2 / (1 - E2)
    C, T = ep2 * math.cos(p) ** 2, math.tan(p) ** 2
    Nn = A / math.sqrt(1 - E2 * math.sin(p) ** 2)
    R = A * (1 - E2) / (1 - E2 * math.sin(p) ** 2) ** 1.5
    D = x / (Nn * k0)
    lat = p - (Nn * math.tan(p) / R) * (D * D / 2 - (5 + 3 * T + 10 * C - 4 * C * C - 9 * ep2) * D ** 4 / 24
                                       + (61 + 90 * T + 298 * C + 45 * T * T - 252 * ep2 - 3 * C * C) * D ** 6 / 720)
    lon = (D - (1 + 2 * T + C) * D ** 3 / 6 + (5 - 2 * C + 28 * T - 3 * C * C + 8 * ep2 + 24 * T * T) * D ** 5 / 120) / math.cos(p)
    return math.degrees(lat), (zone - 1) * 6 - 180 + 3 + math.degrees(lon)


def assemble():
    """The block's .vbdem / .vbcov / .vbndvi from its sections' rows (geobake's headers), then its packed .vbtile."""
    secs = sections()
    missing = [s for s in secs if not has_ground(*s)]
    if missing:
        sys.exit('assemble: %d sections have no ground yet (bake first)' % len(missing))
    out = PLACE + '/bake/%s%d%s' % (P['prefix'], KM, sys.argv[sys.argv.index('--tag') + 1] if '--tag' in sys.argv else '')   # (--tag: tools/tahoe_finish.py)
    t0 = time.time()
    latNW, lonNW = utm2ll(E0, N1)
    latSE, lonSE = utm2ll(E0 + W, N1 - W)
    geo = struct.pack('<6d', lonNW, latNW, (lonSE - lonNW) / W, (latNW - latSE) / W, 1.0, 1.0)
    ramp = open(world()[1], 'rb').read(COV_HDR)[64:98]   # rampCount + its 30 bytes, the world's (Tahoe: tahoe40's)
    lo, hi = 1e9, -1e9
    with open(out + '.vbdem', 'wb') as fd, open(out + '.vbcov', 'wb') as fc, open(out + '.vbndvi', 'wb') as fn:
        fd.write(b'\0' * DEM_HDR), fc.write(b'\0' * COV_HDR)
        fn.write(b'VBNDVI1\0' + struct.pack('<ii', W, W))
        for e, n in secs:
            d = sdir(e, n)
            ox, oy = e - E0, N1 - n
            sd = open(os.path.join(d, 'ground.vbdem'), 'rb')
            h = sd.read(DEM_HDR)
            a, b = struct.unpack('<2f', h[64:72])
            lo, hi = min(lo, a), max(hi, b)
            sc = open(os.path.join(d, 'ground.vbcov'), 'rb')
            sn = open(os.path.join(d, 'ground.vbndvi'), 'rb')
            sc.seek(COV_HDR), sn.seek(NDVI_HDR)
            for j in range(CORE):
                fd.seek(DEM_HDR + ((oy + j) * W + ox) * 4)
                fd.write(sd.read(CORE * 4))
                fn.seek(NDVI_HDR + (oy + j) * W + ox)
                fn.write(sn.read(CORE))
            for pl in range(2):
                for j in range(CORE):
                    fc.seek(COV_HDR + pl * W * W + (oy + j) * W + ox)
                    fc.write(sc.read(CORE))
            sd.close(), sc.close(), sn.close()
        fd.seek(0)
        fd.write(b'VBDEM01\0' + struct.pack('<ii', W, W) + geo + struct.pack('<2f', lo, hi) + b'\0' * 32)
        fc.seek(0)
        fc.write(b'VBCOV03\0' + struct.pack('<ii', W, W) + geo + ramp + b'\0' * 112)
    print('assemble: %d sections -> %s.vbdem/.vbcov/.vbndvi (%.0f s), ground %.1f .. %.1f m' %
          (len(secs), out, time.time() - t0, lo, hi), flush=True)
    # NO TOWNS (user 2026-10-23: "make it where 60km comes without town/cities from the start"): the block's developed
    # ground made the wild ground round it (tools/naturalize.py) -- on the assembled block, so the sections stay as baked
    # and a town's mix reads land across section edges; --keep-towns leaves them
    # (a CITY place keeps its towns -- New York, 2026-11-04: its streets and blocks are the map)
    if '--keep-towns' not in sys.argv and not P.get('city'):
        sys.path.insert(0, TOOLS)
        import naturalize
        naturalize.run(out, E0, N1)
    # THE RIVER'S WATER ONLY (places.py river_only, m ASL -- the Grand Canyon, 2026-10-30): the cover's water not joined to
    # a river below that height made bare ground (tools/canyon_water.py) -- shadow and road "ponds" in its photograph
    if P.get('river_only'):
        sys.path.insert(0, TOOLS)
        import canyon_water
        canyon_water.main()
    # (Tahoe: --align-datum tahoe40's, its shared ground rounds to the same voxels; a new place sets its own)
    r = subprocess.run([os.path.join(TOOLS, 'vbtiles.exe'), out + '.vbdem', out + '.vbcov', out + '.vbtile'] +
                       (['--align-datum', '1397.275146484375'] if TAHOE else []), capture_output=True, text=True)
    print(r.stdout.strip().splitlines()[-1] if r.stdout.strip() else r.stderr, flush=True)


def status():
    secs = sections()
    g = sum(1 for s in secs if has_ground(*s))
    lid = sum(1 for e, n in secs if os.path.exists(os.path.join(sdir(e, n), 'trees.vbtrees')))
    print('%d km block: %d sections; %d with ground, %d with lidar baked' % (KM, len(secs), g, lid), flush=True)


if __name__ == '__main__':
    cmd = sys.argv[1] if len(sys.argv) > 1 else 'status'
    if cmd == 'cut40':
        cut40()
    elif cmd == 'bake':
        while not sources_in():
            time.sleep(120)
        bake(int(sys.argv[sys.argv.index('--jobs') + 1]) if '--jobs' in sys.argv else 4)
    elif cmd == 'first':   # a new place's first block (its world numbers measured, its sections cut)
        while not sources_in():
            time.sleep(120)
        first()
    elif cmd == 'assemble':
        assemble()
    else:
        status()
