"""THE BLOCK'S LIDAR (60 km first, then 100) -- fetched, baked and thrown away window by window (user 2026-10-23: "lets just choost to
increase the map size to 100kmx100km" -> "go ahead and build out the entire thing").

    python tools/tahoe100_lidar.py plan              what it would fetch: tiles and GB by survey
    python tools/tahoe100_lidar.py run [--jobs N]    fetch + bake + delete until every window is baked (resumes)
    python tools/tahoe100_lidar.py status            windows baked / ready / waiting, LAZ on disk
    python tools/tahoe100_lidar.py merge             the baked windows' trees, shrubs and rocks into the block's files

tahoe_lidar.py's way for the 40 km block, grown: THE BLOCK is geobake's tahoe100 (UTM 10N, E 706000..806000,
N 4281000..4381000, the same middle as tahoe40), cut into 20 x 20 windows of 5 km (100 m of pad).

ONE SURVEY A PLACE, as before -- by the km: CA_SierraNevada_B22 wherever it flew (6,645 of the 10,000 km), and where it
did not, the first of NV_USFSR4_D23, NV_WestCentral_EarthMRI_2020_D20, NV_Reno_Carson_Urban_Lidar_2017_B17 that did
(1,849 / 1,229 / 277 km); only that survey's tiles are fetched there. lpc2trees --fill-tag _NV_ lets the Nevada
tiles fill only the 1 m cells B22 left with no return (Mt Rose's half-flown tile, 2026-10-14). The dense 2019
Eldorado survey (1 TB here) is never fetched: B22 flew all of it.

THE DISK CANNOT HOLD IT (~1.1 TB of LAZ, ~1 TB free): tiles come in nearest-the-spawn window first, at most
--budget GB on disk (default 250), and a tile is deleted the moment every window that needs it is baked. tahoe40's
1,358 tiles are hard-linked in (tahoe40 keeps its own links), not fetched again.

rockyweb THROTTLES EACH CONNECTION (~155 KB/s, lpcfetch's note), so --jobs (default 64) fetch at once.
A window bakes once its tiles are in AND the ground is (bake/tahoe100.vbdem/.vbcov/.vbndvi, geobake --strip).
"""
import collections, concurrent.futures, json, math, os, shutil, struct, subprocess, sys, threading, time, urllib.request

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from places import P, TAHOE   # (--place NAME: tools/places.py -- the block's zone, middle, folders and surveys)

# THE BLOCK'S SIZE, km a side (--km, default 60 -- user 2026-10-23: "can you just expand it to 60kmx60km? we can do
# it in steps"): always round tahoe40's middle (UTM 10 E 756000, N 4331000), so every size holds the last one.
KM = int(sys.argv[sys.argv.index('--km') + 1]) if '--km' in sys.argv else P['km']
W = KM * 1000
ZONE = P['zone']
E0, N1 = float(P['ce']) - W / 2, float(P['cn']) + W / 2
CORE, PAD = 5000, 100
NW = W // CORE
PLACE = P['dir']
OLD = 'C:/voxelbit/source/places/tahoe40'
BAKE = PLACE + '/bake/%s%d' % (P['prefix'], KM)
WORK = PLACE + '/trees'
SECTIONS = WORK   # (the windows' ground sections -- tahoe_sections.py's; read from here even when WORK is moved)
# V2_LIDAR_WORK: the windows' bake folder somewhere else (fill-one's test, 2026-11-20 -- the place's own trees/ untouched)
WORK = os.environ.get('V2_LIDAR_WORK', WORK)
LAZ = PLACE + '/lpc/laz'
ASSETS = 'C:/voxelbit/engine/assets/dem'
TOOLS = os.path.dirname(os.path.abspath(__file__))
INVENTORY = PLACE + '/tnm_lpc_100km.json'
SPAWN = P['spawn']   # world x, z the windows are baked nearest-first from (Tahoe's: /home 2)
# (the TNM surveys -- a place's own: Yosemite's park survey, 2026-10-29, is on rockyweb only, not Amazon's copy)
MAIN = P.get('tnm_main', 'CA_SierraNevada_B22')
# (a place's shrub_min_multi -- Diablo 2026-11-12, user: "I dont see any bushes": its QL1 2016 survey gives the low
#  brush almost no second returns, so lpc2trees' hard-surface test threw out ~162k of ~185k bushes; the NAIP NDVI
#  gate already tells a bush from a boulder, so there the multi-return test is off for the SHRUBS layer only)
SHRUB_MULTI = (['--min-multi', str(P['shrub_min_multi']), '--min-multi-steep', str(P['shrub_min_multi'])]
               if 'shrub_min_multi' in P else [])
# ...AND THE TREES' (the Smokies 2026-11-13: a 95%-canopy hardwood forest where a crown's multi-return share runs 0.16-0.5 --
#  the < 0.10 test threw out 507k real tops over four windows, 221k of 231k in the Clingmans Dome one). Only --min-multi:
#  the steep-rock test (--min-multi-steep) stays
TREE_MULTI = ['--min-multi', str(P['tree_min_multi'])] if 'tree_min_multi' in P else []
# THE BAKE'S SPEED (2026-11-12, user: "anyway we can speed this up?" -> "implement all 5"): --keep-lidar keeps a baked window's
# tiles and cache; V2_BAKE_PRIORITY=normal runs lpc2trees at normal priority (below normal keeps the PC usable while the user
# plays -- the default); --bake-jobs N bakes N windows at once in `run` (the CPU idles under one: the disk and one core are it)
KEEP_LIDAR = '--keep-lidar' in sys.argv
BAKE_PRIORITY = 0x00000020 if os.environ.get('V2_BAKE_PRIORITY', '').lower() == 'normal' else 0x00004000
RUN_BAKERS = int(sys.argv[sys.argv.index('--bake-jobs') + 1]) if '--bake-jobs' in sys.argv else 1
FILLERS = list(P.get('tnm_fillers', ['NV_USFSR4_D23', 'NV_WestCentral_EarthMRI_2020_D20', 'NV_Reno_Carson_Urban_Lidar_2017_B17']))
FILL_TAG = P['fill_tag']   # every filler's file name has it, the main survey's never does (lpc2trees --fill-tag is a substring)
# FILLERS FROM AMAZON, CLIPPED (Diablo 100 km, 2026-11-20, user: "impelement all useful and valid surveys you can"): a
# place's tnm_ept names the TNM fillers whose points come from Amazon's EPT (by EPT name prefix) -- their TNM tiles are
# only footprints for the km pick, never fetched. A place with tnm_ept has EVERY filler made into its own UTM LAS per
# window (prepare_fill): only the points in the km that filler was picked for, named FILL_<survey>.las (fill_tag 'FILL_'),
# so one km is never filled by two surveys and lpc2trees fills only the 1 m cells the main survey left empty.
TNM_EPT = dict(P.get('tnm_ept', {}))
CLIP_FILL = bool(TNM_EPT)

A, F = 6378137.0, 1 / 298.257222101
E2 = F * (2 - F)


def ll2utm(lat, lon, zone=None):
    zone = zone or ZONE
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


def utm2ll(x, y, zone=None):
    zone = zone or ZONE
    k0 = 0.9996
    x -= 500000.0
    m = y / k0
    mu = m / (A * (1 - E2 / 4 - 3 * E2 ** 2 / 64 - 5 * E2 ** 3 / 256))
    e1 = (1 - math.sqrt(1 - E2)) / (1 + math.sqrt(1 - E2))
    p = mu + (3 * e1 / 2 - 27 * e1 ** 3 / 32) * math.sin(2 * mu) + (21 * e1 ** 2 / 16 - 55 * e1 ** 4 / 32) * math.sin(4 * mu) \
        + (151 * e1 ** 3 / 96) * math.sin(6 * mu)
    ep2 = E2 / (1 - E2)
    C = ep2 * math.cos(p) ** 2
    T = math.tan(p) ** 2
    Nn = A / math.sqrt(1 - E2 * math.sin(p) ** 2)
    R = A * (1 - E2) / (1 - E2 * math.sin(p) ** 2) ** 1.5
    D = x / (Nn * k0)
    lat = p - (Nn * math.tan(p) / R) * (D * D / 2 - (5 + 3 * T + 10 * C - 4 * C * C - 9 * ep2) * D ** 4 / 24
                                       + (61 + 90 * T + 298 * C + 45 * T * T - 252 * ep2 - 3 * C * C) * D ** 6 / 720)
    lon = (D - (1 + 2 * T + C) * D ** 3 / 6 + (5 - 2 * C + 28 * T - 3 * C * C + 8 * ep2 + 24 * T * T) * D ** 5 / 120) / math.cos(p)
    return math.degrees(lat), (zone - 1) * 6 - 180 + 3 + math.degrees(lon)


# -- THE 40 km STAYS AS IT IS (user 2026-10-23: "your only expanding from 40 to [60] km? are you rebaking the entire
#    world?") -- a window wholly inside tahoe40's square (UTM E 736000..776000, N 4311000..4351000) is not baked again:
#    its trees, shrubs and rocks are tahoe40's own (engine/assets/dem/tahoe40.*, every hand edit in them), laid into the
#    block by merge; only the ring outside is fetched and baked.
T40 = 'C:/voxelbit/engine/assets/dem/tahoe40'
T40_E0, T40_N1, T40_W = 736000.0, 4351000.0, 40000


# ...AND --keep-km K: a window wholly inside the K km square round the same middle is not baked either (user 2026-10-30:
# "can you run also run a lake taho expansion 10km all the way around" -- the 80 km's windows were deleted with
# tahoe100/trees, and the middle comes back whole from the installed tahoe80N by tahoe_paste_inner; only the ring past
# it is fetched). merge_trees skips them too (they have no files; the paste lays the inner map's plants in).
KEEP_KM = int(sys.argv[sys.argv.index('--keep-km') + 1]) if '--keep-km' in sys.argv else 0


def inner(ce, cn):
    if not TAHOE:   # (another place has no tahoe40 square in it)
        return False
    if KEEP_KM:
        h = KEEP_KM * 500
        e0, n1 = 756000 - h, 4331000 + h
        if ce >= e0 and ce + CORE <= e0 + 2 * h and cn <= n1 and cn - CORE >= n1 - 2 * h:
            return True
    return ce >= T40_E0 and ce + CORE <= T40_E0 + T40_W and cn <= T40_N1 and cn - CORE >= T40_N1 - T40_W


def windows():
    out = []
    for j in range(NW):
        for i in range(NW):
            ce, cn = E0 + i * CORE, N1 - j * CORE
            wx, wz = ce - E0 + CORE / 2 - W / 2, N1 - cn + CORE / 2 - W / 2
            # A WINDOW IS NAMED BY ITS UTM km (its NW corner), not its place in the block: a window baked for the 60 km
            # block is the same window in the 100 km one (its trees are kept window-local, its rocks world-placed)
            out.append((math.hypot(wx - SPAWN[0], wz - SPAWN[1]), int(ce // 1000), int(cn // 1000), ce, cn))
    out.sort()
    return [(i, j, ce, cn) for _, i, j, ce, cn in out]


def survey(title):
    return title.replace('USGS Lidar Point Cloud ', '').rsplit(' ', 1)[0]


def tile_index():
    """The tiles to use: name -> (url, survey, e0, e1, n0, n1 in UTM 10, bytes). B22 everywhere it flew; the first
    filler that flew a km B22 did not, only there."""
    items = json.load(open(INVENTORY))
    boxes = []
    for it in items:
        s = survey(it['title'])
        if s != MAIN and s not in FILLERS:
            continue
        b = it['boundingBox']
        xs, ys = [], []
        for la in (b['minY'], b['maxY']):
            for lo in (b['minX'], b['maxX']):
                x, y = ll2utm(la, lo)
                xs.append(x), ys.append(y)
        boxes.append((os.path.basename(it['downloadURL']), it['downloadURL'], s, min(xs), max(xs), min(ys), max(ys),
                      int(it.get('sizeInBytes') or 0)))
    # which surveys cover each km's middle
    cov = collections.defaultdict(set)
    for t, url, s, x0, x1, y0, y1, n in boxes:
        for i in range(max(0, int((x0 - E0) // 1000)), min(KM, int((x1 - E0) // 1000) + 1)):
            for j in range(max(0, int((N1 - y1) // 1000)), min(KM, int((N1 - y0) // 1000) + 1)):
                cx, cy = E0 + i * 1000 + 500, N1 - j * 1000 - 500
                if x0 <= cx <= x1 and y0 <= cy <= y1:
                    cov[(i, j)].add(s)
    pick = {}
    for c, ss in cov.items():
        if MAIN in ss:
            continue
        pick[c] = next((s for s in FILLERS if s in ss), None)
    FILL_PICK.clear()
    FILL_PICK.update({c: s for c, s in pick.items() if s})
    idx = {}
    for t, url, s, x0, x1, y0, y1, n in boxes:
        if s in TNM_EPT:   # (Amazon's points, by the window -- prepare_fill; the tile was its footprint)
            continue
        if s != MAIN:
            # a filler's tile only where it is that km's chosen filler
            km = [(i, j) for i in range(max(0, int((x0 - E0) // 1000)), min(KM, int((x1 - E0) // 1000) + 1))
                  for j in range(max(0, int((N1 - y1) // 1000)), min(KM, int((N1 - y0) // 1000) + 1))]
            if not any(pick.get(c) == s for c in km):
                continue
        if t not in idx:
            idx[t] = (url, s, x0, x1, y0, y1, n)
            TILE_SURVEY[t] = s
    return idx


FILL_PICK = {}   # (i, j) block km -> the filler picked there (a km the main survey did not fly); set by tile_index


def fill_plan(ce, cn):
    """{filler: set of block km} the window (with its pad) meets -- CLIP_FILL places only; tile_index first."""
    if not CLIP_FILL:
        return {}
    e0, e1, n0, n1 = ce - PAD - 50, ce + CORE + PAD + 50, cn - CORE - PAD - 50, cn + PAD + 50
    out = collections.defaultdict(set)
    for i in range(max(0, int((e0 - E0) // 1000)), min(KM, int((e1 - E0) // 1000) + 1)):
        for j in range(max(0, int((N1 - n1) // 1000)), min(KM, int((N1 - n0) // 1000) + 1)):
            s = FILL_PICK.get((i, j))
            if s:
                out[s].add((i, j))
    return dict(out)


def need(idx, ce, cn):
    e0, e1, n0, n1 = ce - PAD - 50, ce + CORE + PAD + 50, cn - CORE - PAD - 50, cn + PAD + 50
    return [t for t, v in idx.items() if v[3] > e0 and v[2] < e1 and v[5] > n0 and v[4] < n1]


def path(t):
    return os.path.join(LAZ, t)


def have(idx, t):
    p = path(t)
    return os.path.exists(p) and (not idx[t][6] or os.path.getsize(p) == idx[t][6])


def baked(i, j):
    wd = os.path.join(WORK, 'win_%d_%d' % (i, j))
    return all(os.path.exists(os.path.join(wd, f)) for f in ('trees.vbtrees', 'shrubs.vbtrees', 'rocks.vbrock'))


def ground_ready():
    """Every section of the block has its ground (tools/tahoe_sections.py bake writes the marker)."""
    return os.path.exists(PLACE + '/bake/sections%d.done' % KM)


def link_old():
    """tahoe40's tiles, hard-linked in (the same names): never fetched twice."""
    os.makedirs(LAZ, exist_ok=True)
    n = 0
    if not TAHOE:
        return n
    for d in (OLD + '/lpc/laz', OLD + '/lpc_nv/laz'):
        if not os.path.isdir(d):
            continue
        for f in os.listdir(d):
            if f.endswith('.laz') and not os.path.exists(path(f)):
                os.link(os.path.join(d, f), path(f))
                n += 1
    return n


def fetch(url, dst, want):
    if os.path.exists(dst) and (not want or os.path.getsize(dst) == want):
        return 0
    tmp = dst + '.part'
    # (rockyweb's HTTP 429 -- "too many requests" -- is not a failure, it is a queue: Yosemite's park survey, 2026-11-17, is
    #  on rockyweb alone, which serves ~4 connections at ~0.11 MB/s each and refuses the rest. A refused or dropped fetch
    #  waits and resumes -- up to a minute and a half between tries, a few hours in all -- before the tile is given up on)
    for attempt in range(200):
        try:
            have_b = os.path.getsize(tmp) if os.path.exists(tmp) else 0
            hdr = {'Range': 'bytes=%d-' % have_b} if have_b else {}
            hdr['User-Agent'] = 'lidar-fetch/1.0'
            with urllib.request.urlopen(urllib.request.Request(url, headers=hdr), timeout=300) as r:
                mode = 'ab' if have_b and r.status == 206 else 'wb'
                with open(tmp, mode) as f:
                    while True:
                        b = r.read(1 << 20)
                        if not b:
                            break
                        f.write(b)
            if want and os.path.getsize(tmp) != want:
                raise IOError('%d bytes, TNM says %d' % (os.path.getsize(tmp), want))
            os.replace(tmp, dst)
            return want or os.path.getsize(dst)
        except Exception as e:   # a dropped connection: resume from what came
            if attempt < 3 or attempt % 20 == 0:
                print('  retry %s (%s)' % (os.path.basename(dst), e), flush=True)
            time.sleep(min(90, 5 * (attempt + 1)))
    return -1


def laz_bytes():
    # (a .part renamed between the listing and its size: 2026-11-20 chain100, 9 of 24 fetch threads died of it)
    if not os.path.isdir(LAZ):
        return 0
    n = 0
    for f in os.listdir(LAZ):
        try:
            n += os.path.getsize(os.path.join(LAZ, f))
        except OSError:
            pass
    return n


def avail_gb():
    """The memory a new job can still take, GB: the smaller of free RAM and free commit (Windows' GlobalMemoryStatusEx).
    (2026-11-20 chain100: three bakes + two fill preps of 8 processes ran a 32 GB PC out -- rocks exit 3, MemoryError)"""
    import ctypes

    class MS(ctypes.Structure):
        _fields_ = [('dwLength', ctypes.c_ulong), ('dwMemoryLoad', ctypes.c_ulong), ('ullTotalPhys', ctypes.c_ulonglong),
                    ('ullAvailPhys', ctypes.c_ulonglong), ('ullTotalPageFile', ctypes.c_ulonglong),
                    ('ullAvailPageFile', ctypes.c_ulonglong), ('ullTotalVirtual', ctypes.c_ulonglong),
                    ('ullAvailVirtual', ctypes.c_ulonglong), ('ullAvailExtendedVirtual', ctypes.c_ulonglong)]
    m = MS()
    m.dwLength = ctypes.sizeof(MS)
    if not ctypes.windll.kernel32.GlobalMemoryStatusEx(ctypes.byref(m)):
        return 64.0
    return min(m.ullAvailPhys, m.ullAvailPageFile) / 1e9


def cut(wd, e0w, n1w, size):
    """The window's ground, cover and NDVI -- FROM THE SECTIONS (tools/tahoe_sections.py, user 2026-10-23: "we dont want
    to rebake the entire terrain everytime we want an expansion"): the window's own square and its 100 m of pad read from
    the eight round it; a neighbour with no ground (the world's edge) gives its own edge row/column again."""
    return cut_sections(wd, e0w, n1w, size)


def cut_sections(wd, e0w, n1w, size):
    def sec(e, n):
        d = os.path.join(SECTIONS, 'win_%d_%d' % (e // 1000, n // 1000))
        return d if os.path.exists(os.path.join(d, 'ground.vbdem')) else None
    ce, cn = int(e0w + PAD), int(n1w - PAD)
    outs = []
    for ext, hdr, planes, bpc, fill in (('.vbdem', 104, 1, 4, b'\0\0\0\0'), ('.vbcov', 210, 2, 1, b'\0'), ('.vbndvi', 16, 1, 1, b'\x7f')):
        files = {}
        head = None
        for dj in (-1, 0, 1):
            for di in (-1, 0, 1):
                d = sec(ce + di * CORE, cn - dj * CORE)
                if d:
                    files[(di, dj)] = open(os.path.join(d, 'ground' + ext), 'rb')
                    if (di, dj) == (0, 0):
                        head = bytearray(files[(di, dj)].read(hdr))
        planes_out = []
        for pl in range(planes):
            out = bytearray(fill * (size * size))
            for j in range(size):
                yy = j - PAD                       # metres south of the window's own NW corner
                dj = -1 if yy < 0 else (1 if yy >= CORE else 0)
                ry = yy - dj * CORE
                for (di, xa, xb) in ((-1, 0, PAD), (0, PAD, PAD + CORE), (1, PAD + CORE, size)):
                    f = files.get((di, dj)) or files.get((0, dj)) or files.get((0, 0))
                    # missing neighbour: the nearest section's own edge, repeated
                    src_di = di if (di, dj) in files else 0
                    src_dj = dj if (di if (di, dj) in files else 0, dj) in files else 0
                    f = files[(src_di, src_dj)]
                    rr = ry if src_dj == dj else (0 if yy < 0 else CORE - 1)
                    xs = [x - PAD - src_di * CORE for x in range(xa, xb)]
                    if src_di == di:
                        c0 = xa - PAD - di * CORE
                        f.seek(hdr + pl * CORE * CORE * bpc + (rr * CORE + c0) * bpc)
                        out[(j * size + xa) * bpc:(j * size + xb) * bpc] = f.read((xb - xa) * bpc)
                    else:   # (the edge column of the section that is there, once per sample)
                        cx = 0 if di < 0 else CORE - 1
                        f.seek(hdr + pl * CORE * CORE * bpc + (rr * CORE + cx) * bpc)
                        v = f.read(bpc)
                        out[(j * size + xa) * bpc:(j * size + xb) * bpc] = v * (xb - xa)
            planes_out.append(out)
        for f in files.values():
            f.close()
        head[8:16] = struct.pack('<ii', size, size)
        if ext == '.vbndvi':
            open(os.path.join(wd, 'blk.vbndvi'), 'wb').write(b'VBNDVI1\0' + struct.pack('<ii', size, size) + bytes(planes_out[0]))
        else:
            open(os.path.join(wd, 'blk' + ext), 'wb').write(bytes(head) + b''.join(bytes(p) for p in planes_out))


def cut_block(wd, e0w, n1w, size):
    """The window's ground, cover and NDVI, cut from the block bake's rows (tahoe_lidar.py's)."""
    i0, j0 = int(e0w - E0), int(N1 - n1w)

    def rows(src, hdr, bpc, planes, fill):
        with open(src, 'rb') as f:
            h = f.read(hdr)
            bw, bh = struct.unpack('<ii', h[8:16])
            outs = []
            for pl in range(planes):
                out = bytearray(fill * (size * size))
                for j in range(size):
                    bj = min(max(j0 + j, 0), bh - 1)
                    a, b = max(0, i0), min(bw, i0 + size)
                    f.seek(hdr + pl * bw * bh * bpc + (bj * bw + a) * bpc)
                    out[(j * size + (a - i0)) * bpc:(j * size + (b - i0)) * bpc] = f.read((b - a) * bpc)
                outs.append(out)
            return h, outs
    h, (dem,) = rows(BAKE + '.vbdem', 104, 4, 1, b'\0\0\0\0')
    hd = bytearray(h)
    hd[8:16] = struct.pack('<ii', size, size)
    open(os.path.join(wd, 'blk.vbdem'), 'wb').write(bytes(hd) + bytes(dem))
    h, (cov, shore) = rows(BAKE + '.vbcov', 210, 1, 2, b'\0')
    hc = bytearray(h)
    hc[8:16] = struct.pack('<ii', size, size)
    open(os.path.join(wd, 'blk.vbcov'), 'wb').write(bytes(hc) + bytes(cov) + bytes(shore))
    h, (nd,) = rows(BAKE + '.vbndvi', 16, 1, 1, b'\x7f')
    open(os.path.join(wd, 'blk.vbndvi'), 'wb').write(b'VBNDVI1\0' + struct.pack('<ii', size, size) + bytes(nd))


TILE_SURVEY = {}   # tile name -> its survey (tile_index's), for bake_window's main / filler split
FILL_FREE_GB = float(sys.argv[sys.argv.index('--fill-free-gb') + 1]) if '--fill-free-gb' in sys.argv else 90.0
FILL_PREPS = int(sys.argv[sys.argv.index('--fill-preps') + 1]) if '--fill-preps' in sys.argv else 2
FILL_AHEAD = int(sys.argv[sys.argv.index('--fill-ahead') + 1]) if '--fill-ahead' in sys.argv else 4
# (the free memory, GB, a new fill make / a second or third bake waits for -- avail_gb)
PREP_MEM_GB = float(sys.argv[sys.argv.index('--prep-mem-gb') + 1]) if '--prep-mem-gb' in sys.argv else 14.0
BAKE_MEM_GB = float(sys.argv[sys.argv.index('--bake-mem-gb') + 1]) if '--bake-mem-gb' in sys.argv else 10.0
# (--fill-procs: the worker processes that make a window's FILL parts -- below normal, like the bakes)
FILL_PROCS = int(sys.argv[sys.argv.index('--fill-procs') + 1]) if '--fill-procs' in sys.argv else 8


def _fill_init():
    """A fill worker process: below normal, as lpc2trees runs (unless V2_BAKE_PRIORITY=normal)."""
    if os.environ.get('V2_BAKE_PRIORITY', '').lower() != 'normal':
        import ctypes
        k = ctypes.windll.kernel32
        k.SetPriorityClass(k.GetCurrentProcess(), 0x00004000)


def _fill_job(job):
    """ONE FILL WORKER'S SHARE (a process: lazrs holds Python's lock, so threads gave ~3 M points/s at any count,
    2026-11-20): read its files, keep the points in its filler's km (and the window's box), write them as one UTM LAS
    1.2 / format 1 with the 'UTM zone NN' WKT. Returns (points kept, bytes read)."""
    files, out, cells, box, utm, epsg, wkt, e0, n1, w_, km, delete = job
    import numpy as np
    import laspy
    from pyproj import Transformer
    tr = None if utm else Transformer.from_crs(3857, epsg, always_xy=True)
    mask = np.zeros((km, km), bool)
    for a, b in cells:
        mask[a, b] = True
    ux0, ux1, uy0, uy1 = box
    hdr = laspy.LasHeader(point_format=1, version='1.2')
    hdr.scales = np.array([0.01, 0.01, 0.01])
    hdr.offsets = np.array([e0, n1 - w_, 0.0])
    hdr.vlrs.append(laspy.vlrs.known.WktCoordinateSystemVlr(wkt))
    n = src = 0
    wr = None
    try:
        for f in files:
            src += os.path.getsize(f)
            with laspy.open(f, laz_backend=laspy.LazBackend.Lazrs) as r:
                for pts in r.chunk_iterator(2_000_000):
                    x, y = np.asarray(pts.x), np.asarray(pts.y)
                    if tr is not None:
                        x, y = tr.transform(x, y)
                        x, y = np.asarray(x), np.asarray(y)
                    ia = np.floor((x - e0) / 1000).astype(np.int64)
                    jb = np.floor((n1 - y) / 1000).astype(np.int64)
                    keep = (x >= ux0) & (x < ux1) & (y >= uy0) & (y < uy1) & (ia >= 0) & (ia < km) & (jb >= 0) & (jb < km)
                    keep &= ~np.asarray(pts.withheld, bool)
                    sel = np.flatnonzero(keep)
                    if len(sel):
                        sel = sel[mask[ia[sel], jb[sel]]]
                    if not len(sel):
                        continue
                    rec = laspy.ScaleAwarePointRecord.zeros(len(sel), header=hdr)
                    rec.x, rec.y, rec.z = x[sel], y[sel], np.asarray(pts.z)[sel]
                    rec.intensity = np.asarray(pts.intensity)[sel]
                    rec.classification = np.minimum(np.asarray(pts.classification)[sel], 31)
                    rec.return_number = np.clip(np.asarray(pts.return_number)[sel], 0, 7)
                    rec.number_of_returns = np.clip(np.asarray(pts.number_of_returns)[sel], 0, 7)
                    rec.user_data = np.asarray(pts.user_data)[sel]
                    rec.point_source_id = np.asarray(pts.point_source_id)[sel]
                    rec.gps_time = np.asarray(pts.gps_time)[sel]
                    if wr is None:
                        wr = laspy.open(out + '.part', mode='w', header=hdr)
                    wr.write_points(rec)
                    n += len(sel)
            if delete:
                os.remove(f)
    finally:
        if wr is not None:
            wr.close()
    if wr is not None:
        os.replace(out + '.part', out)
    return n, src


def prepare_fill(i, j, ce, cn, wd, fill):
    """THE WINDOW'S FILLERS, CLIPPED (CLIP_FILL places): each filler's points in the km it was picked for (and inside the
    window's pad), as UTM LAS 1.2 / format 1 parts with a 'UTM zone NN' WKT (lpc2trees takes the zone from it),
    laz/FILL_<survey>.<g>.<k>.las -- from Amazon's EPT nodes (EPSG:3857, turned into UTM here) for a tnm_ept survey, else
    from its TNM / NOAA tiles linked into fillsrc/ (UTM already). Withheld points are dropped (lpc2trees drops them too).
    --fill-procs worker processes (8) make the parts; lpc2trees reads every FILL_* file into its fill grid.
    Returns False if a download failed (the window waits for the next run)."""
    import glob
    from pyproj import CRS
    lz = os.path.join(wd, 'laz')
    os.makedirs(lz, exist_ok=True)
    ready = os.path.join(wd, 'fill.ready')   # (not in laz/: keep_buildings and lpc2trees read every file there)
    if os.path.exists(ready):
        return True
    for f in glob.glob(os.path.join(lz, 'FILL_*')):   # (parts made before a stop: made again whole)
        os.remove(f)
    e0w, n1w, size = ce - PAD, cn + PAD, CORE + 2 * PAD
    bx0, bx1, by0, by1 = e0w - 50, e0w + size + 50, n1w - size - 50, n1w + 50
    epsg = 32600 + ZONE
    wkt = CRS.from_epsg(epsg).to_wkt('WKT1_GDAL')   # ('PROJCS["WGS 84 / UTM zone 10N",...')
    res = ept_resources() if TNM_EPT else {}
    lines = []
    t0 = time.time()
    procs = max(2, min(FILL_PROCS, int((avail_gb() - 6) // 1.5)))
    with concurrent.futures.ProcessPoolExecutor(procs, initializer=_fill_init) as pool:
        for s, kms in sorted(fill.items()):
            # the picked km's box, inside the window's (what is fetched from Amazon)
            ka0, ka1 = min(a for a, _ in kms), max(a for a, _ in kms)
            kb0, kb1 = min(b for _, b in kms), max(b for _, b in kms)
            ux0, ux1 = max(bx0, E0 + ka0 * 1000), min(bx1, E0 + (ka1 + 1) * 1000)
            uy0, uy1 = max(by0, N1 - (kb1 + 1) * 1000), min(by1, N1 - kb0 * 1000)
            ubox = (ux0, ux1, uy0, uy1)
            cells = sorted(kms)
            groups = []   # (files, utm, delete after, label)
            if s in TNM_EPT:
                ll = [utm2ll(e, nn) for e in (ux0, ux1) for nn in (uy0, uy1)]
                mm = [merc(la, lo) for la, lo in ll]
                box = (min(m[0] for m in mm) - 20, max(m[0] for m in mm) + 20, min(m[1] for m in mm) - 20, max(m[1] for m in mm) + 20)
                lo0, lo1 = min(l[1] for l in ll), max(l[1] for l in ll)
                la0, la1 = min(l[0] for l in ll), max(l[0] for l in ll)
                for name, (url, x0, x1, y0, y1) in sorted(res.items()):
                    if not (name.startswith(TNM_EPT[s]) and x1 > lo0 and x0 < lo1 and y1 > la0 and y0 < la1):
                        continue
                    nodes = ept_nodes(name, url, box)
                    if not nodes:
                        continue
                    nd = os.path.join(wd, 'ept', name)
                    os.makedirs(nd, exist_ok=True)
                    # (NOT ON A FULL DISK: a dense window's filler is ~20-28 GB of LAS -- Eastern Cascades 11-20 -- and
                    #  several windows are made at once; it waits for --fill-free-gb (90) free)
                    while shutil.disk_usage(PLACE).free < FILL_FREE_GB * 1e9:
                        time.sleep(30)
                    with concurrent.futures.ThreadPoolExecutor(CONN) as ex:
                        got = list(ex.map(lambda kc: ept_fetch_node(url, kc[0], os.path.join(nd, kc[0] + '.laz')), nodes))
                    if any(g < 0 for g in got):
                        print('win_%d_%d: %d nodes of %s did not come -- tried again next run' % (i, j, sum(g < 0 for g in got), name), flush=True)
                        return False
                    groups.append(([os.path.join(nd, kc[0] + '.laz') for kc in nodes], False, True, 'EPT %s: %d nodes' % (name, len(nodes))))
            else:
                fs_ = os.path.join(wd, 'fillsrc')
                tl = [os.path.join(fs_, f) for f in sorted(os.listdir(fs_)) if TILE_SURVEY.get(f) == s] if os.path.isdir(fs_) else []
                groups.append((tl, True, False, 'tiles: %d' % len(tl)))
            n = src = 0
            for files, utm, delete, label in groups:
                # the files dealt out by size (largest first, round robin) to ~3 jobs a process
                files = sorted(files, key=os.path.getsize, reverse=True)
                nj = max(1, min(len(files), FILL_PROCS * 3))
                jobs = [(files[k::nj], os.path.join(lz, 'FILL_%s.%d.%d.las' % (s, len(lines), k)), cells, ubox, utm, epsg, wkt,
                         E0, N1, W, KM, delete) for k in range(nj)]
                for a_, b_ in pool.map(_fill_job, jobs):
                    n += a_
                    src += b_
                lines.append('%s <- %s' % (s, label))
            shutil.rmtree(os.path.join(wd, 'ept'), ignore_errors=True)
            lines.append('  %s: %d km, %d points kept (%.1f GB read)' % (s, len(kms), n, src / 1e9))
            print('  win_%d_%d FILL %s: %d km, %.1f M points' % (i, j, s, len(kms), n / 1e6), flush=True)
    lines.append('made in %.0f s' % (time.time() - t0))
    open(ready, 'w').write('\n'.join(lines) + '\n')
    return True


def bake_window(i, j, ce, cn, tiles):
    name = 'win_%d_%d' % (i, j)
    wd = os.path.join(WORK, name)
    os.makedirs(os.path.join(wd, 'laz'), exist_ok=True)
    fill = fill_plan(ce, cn)
    for t in tiles:
        # (CLIP_FILL: a filler's tiles go to fillsrc/, read by prepare_fill -- only the main survey's are read whole)
        sub = 'fillsrc' if CLIP_FILL and TILE_SURVEY.get(t, MAIN) != MAIN else 'laz'
        os.makedirs(os.path.join(wd, sub), exist_ok=True)
        dst = os.path.join(wd, sub, t)
        if not os.path.exists(dst):
            try:
                os.link(path(t), dst)
            except FileExistsError:   # (a preparer linked it a moment ago)
                pass
    if fill and not prepare_fill(i, j, ce, cn, wd, fill):
        return False
    e0w, n1w, size = ce - PAD, cn + PAD, CORE + 2 * PAD
    cut(wd, e0w, n1w, size)
    lat, lon = utm2ll(e0w + size / 2, n1w - size / 2)
    env = dict(os.environ)
    env['PATH'] = 'C:/msys64/mingw64/bin;' + env.get('PATH', '')
    base = [os.path.join(TOOLS, 'lpc2trees.exe'), os.path.join(wd, 'laz'), os.path.join(wd, 'blk'), '%.6f' % lat, '%.6f' % lon, str(size)]
    tail = ['--src', 'utm', '--utm-block', str(int(e0w)), str(int(n1w)), '--utm-zone', str(ZONE), '--fill-tag', FILL_TAG, '--work', wd, '--force']
    if P.get('max_chm'):   # (a place's tallest trees: Sequoia's giants stand 75-95 m -- over the 60 m cliff-face cut)
        tail += ['--max-chm', str(P['max_chm'])]
    if 'min_ndvi' in P:   # (a place's grey scrub: the desert's creosote reads below the 0.15 default -- the new exe's flag)
        base[0] = os.path.join(TOOLS, 'lpc2trees_new.exe')
        tail += ['--min-ndvi', str(P['min_ndvi']), '--min-ndvi-rock', str(P.get('min_ndvi_rock', P['min_ndvi']))]   # (min_ndvi_rock: the rocks' own -- Diablo 11-12 keeps 0.15)
    ox, oz = (e0w - E0) - W / 2, (N1 - n1w) - W / 2
    ok = True
    # (a place's rock_cell -- Sequoia's 0.25 m, user 2026-10-29: "implement all 3 bullet points for the rocks": the rocks
    #  read the points again at their own finer cell, after the shrubs, so the 0.5 m cache the trees made is not reused)
    rockArgs = ['--reuse', '--layer', 'rocks', '--origin', str(ox), str(oz)]
    if P.get('rock_cell'):
        rockArgs = ['--layer', 'rocks', '--cell', str(P['rock_cell']), '--origin', str(ox), str(oz)]
    if 'rock_max_slope' in P:   # (Diablo's cliffs as rock, 2026-11-12 -- lpc2trees_new.exe's --rock-max-slope)
        base[0] = os.path.join(TOOLS, 'lpc2trees_new.exe')
        rockArgs = rockArgs + ['--rock-max-slope', str(P['rock_max_slope'])]
    for lay, out, extra in (('trees', 'trees.vbtrees', TREE_MULTI),
                            ('shrubs', 'shrubs.vbtrees', ['--reuse', '--layer', 'shrubs'] + SHRUB_MULTI),
                            ('rocks', 'rocks.vbrock', rockArgs)):
        dst = os.path.join(wd, out)
        if os.path.exists(dst):
            continue
        if lay != 'trees' and not os.path.exists(os.path.join(wd, 'lpc2trees.cache')):
            ok = False
            break
        r = subprocess.run(base + [dst] + tail + extra, env=env, stdout=open(os.path.join(wd, 'lpc2%s.log' % lay), 'w'),
                           stderr=subprocess.STDOUT, creationflags=BAKE_PRIORITY)   # BELOW_NORMAL unless V2_BAKE_PRIORITY=normal
        print('%s %s exit %d' % (name, lay, r.returncode), flush=True)
        if r.returncode != 0:
            ok = False
            break
    # THE RAW LIDAR GOES as soon as the window is baked: its links here, and (in run) every tile no window still needs.
    # The cache (~750 MB a window) goes too: the shrubs and rocks are made, and a re-bake fetches again.
    # ...ITS BUILDINGS KEPT FIRST (keep_buildings): the cities are made from them later
    # ...UNLESS --keep-lidar (2026-11-12: Diablo's bushes needed a second look after the bake had thrown its points away --
    #  another 18 GB): the window's laz links and its cache stay, so a layer can be made again without a download
    if ok and fill:   # (the fillers it was baked with -- refill() leaves such a window alone)
        open(os.path.join(wd, 'fill.baked'), 'w').write(''.join('%s %d\n' % (s, len(k)) for s, k in sorted(fill.items())))
        try:
            os.remove(os.path.join(wd, 'nofill', 'rocks.vbrock'))   # (refill's old rocks: ~0.9 GB, the new ones are in)
        except OSError:
            pass
    if ok and KEEP_LIDAR:
        lz = os.path.join(wd, 'laz')
        if not os.path.exists(os.path.join(wd, 'buildings.npy')):
            nb = keep_buildings([os.path.join(lz, f) for f in sorted(os.listdir(lz))], os.path.join(wd, 'buildings.npy'), wd, e0w, n1w, size)
            print('%s buildings: %d returns kept (lidar KEPT: --keep-lidar)' % (name, nb), flush=True)
        return ok
    if ok:
        lz = os.path.join(wd, 'laz')
        nb = keep_buildings([os.path.join(lz, f) for f in sorted(os.listdir(lz))], os.path.join(wd, 'buildings.npy'), wd, e0w, n1w, size)
        print('%s buildings: %d returns kept' % (name, nb), flush=True)
        shutil.rmtree(os.path.join(wd, 'laz'), ignore_errors=True)
        shutil.rmtree(os.path.join(wd, 'fillsrc'), ignore_errors=True)
        for f in ('lpc2trees.cache', 'blk.vbdem', 'blk.vbcov', 'blk.vbndvi', 'fill.ready'):
            try:
                os.remove(os.path.join(wd, f))
            except OSError:
                pass
    return ok


REFILL_FILES = ('trees.vbtrees', 'shrubs.vbtrees', 'rocks.vbrock', 'buildings.npy', 'moss.npz', 'surface.npz',
                'lpc2trees.log', 'lpc2shrubs.log', 'lpc2rocks.log')


def refill(order, plans, apply):
    """A window baked BEFORE its fillers were (Diablo's 80 km: B16 alone) is baked again with them: --refill moves its
    layers to nofill/ (bake_window deletes the old rocks there once the new are in -- ~0.9 GB a window), so `run` bakes
    it like a new one (its main tiles come again). Without --refill it only says how many."""
    todo = [(i, j) for i, j, ce, cn in order if plans[(i, j)] and baked(i, j)
            and not os.path.exists(os.path.join(WORK, 'win_%d_%d' % (i, j), 'fill.baked'))]
    if not todo:
        return 0
    if not apply:
        print('%d baked windows have fillers they were not baked with -- run with --refill to bake them again' % len(todo), flush=True)
        return len(todo)
    for i, j in todo:
        wd = os.path.join(WORK, 'win_%d_%d' % (i, j))
        os.makedirs(os.path.join(wd, 'nofill'), exist_ok=True)
        for f in REFILL_FILES:
            if os.path.exists(os.path.join(wd, f)):
                os.replace(os.path.join(wd, f), os.path.join(wd, 'nofill', f))
    print('refill: %d windows moved to nofill/ and baked again with their fillers' % len(todo), flush=True)
    return len(todo)


def empty_window(i, j):
    wd = os.path.join(WORK, 'win_%d_%d' % (i, j))
    os.makedirs(wd, exist_ok=True)
    for f in ('trees.vbtrees', 'shrubs.vbtrees'):
        open(os.path.join(wd, f), 'wb').write(b'VBTREE1\0' + struct.pack('<i', 0))
    open(os.path.join(wd, 'rocks.vbrock'), 'wb').write(b'')


def plan():
    idx = tile_index()
    by = collections.Counter()
    gb = collections.Counter()
    for t, v in idx.items():
        by[v[1]] += 1
        gb[v[1]] += v[6]
    linked = sum(1 for t in idx if os.path.exists(path(t)))
    for s in [MAIN] + FILLERS:
        print('%-45s %6d tiles %7.0f GB' % (s, by[s], gb[s] / 1e9))
    print('total %d tiles, %.0f GB; %d already here' % (len(idx), sum(gb.values()) / 1e9, linked))


def status():
    idx = tile_index()
    b = r = w = 0
    for i, j, ce, cn in windows():
        if baked(i, j):
            b += 1
            continue
        tiles = need(idx, ce, cn)
        if all(have(idx, t) for t in tiles):
            r += 1
        else:
            w += 1
    print('windows: %d baked, %d ready, %d waiting (of %d); LAZ on disk %.0f GB; ground %s' %
          (b, r, w, NW * NW, laz_bytes() / 1e9, 'ready' if ground_ready() else 'NOT baked yet'), flush=True)


def run(jobs, budget_gb):
    print('linked from tahoe40: %d tiles' % link_old(), flush=True)
    idx = tile_index()
    order = windows()
    plans = {(i, j): fill_plan(ce, cn) for i, j, ce, cn in order}
    refill(order, plans, '--refill' in sys.argv)
    needs = {(i, j): need(idx, ce, cn) for i, j, ce, cn in order}
    users = collections.Counter()
    for (i, j), ts in needs.items():
        if not baked(i, j):
            for t in ts:
                users[t] += 1
    # every tile in window order (nearest the spawn first), each once
    queue, seen = [], set()
    for i, j, ce, cn in order:
        if baked(i, j):
            continue
        for t in needs[(i, j)]:
            if t not in seen and not have(idx, t):
                seen.add(t)
                queue.append(t)
    print('to fetch: %d tiles, %.0f GB (budget %d GB on disk at once)' %
          (len(queue), sum(idx[t][6] for t in queue) / 1e9, budget_gb), flush=True)
    lock = threading.Lock()
    pending = collections.deque(queue)
    stop = threading.Event()

    def worker():
        while not stop.is_set():
            with lock:
                if not pending:
                    return
                if laz_bytes() > budget_gb * 1e9 or shutil.disk_usage(PLACE).free < 120e9:
                    t = None
                else:
                    t = pending.popleft()
            if t is None:
                time.sleep(20)   # the disk is full of tiles: wait for a bake to free some
                continue
            got = fetch(idx[t][0], path(t), idx[t][6])
            if got < 0:
                print('  GAVE UP on %s (next run tries again)' % t, flush=True)

    pool = [threading.Thread(target=worker, daemon=True) for _ in range(jobs)]
    for th in pool:
        th.start()
    # THE BAKERS (--bake-jobs, 1 as ever): each the nearest window whose tiles are in and no other baker has, once the
    # ground is (2026-11-12: one bake used a core and the disk while 19 cores idled)
    left = [(i, j, ce, cn) for i, j, ce, cn in order if not baked(i, j)]
    blk = threading.Lock()
    busy = set()
    prepping, prepFailed = set(), set()

    def fillReady(w_):
        return not plans[(w_[0], w_[1])] or os.path.exists(os.path.join(WORK, 'win_%d_%d' % (w_[0], w_[1]), 'fill.ready'))

    def preparable(w_):   # (a preparer can make its fillers now: its tiled fillers' tiles are in)
        return (plans[(w_[0], w_[1])] and w_ not in prepFailed and w_ not in prepping and w_ not in busy and not fillReady(w_)
                and all(have(idx, t) for t in needs[(w_[0], w_[1])] if TILE_SURVEY.get(t, MAIN) != MAIN))

    # THE FILLERS MADE AHEAD (user 2026-11-20: "anyway to speed this up?" -> "do 1, 4, 5"): a baker made its window's
    # FILL parts itself -- ~12 min of Amazon download + conversion -- and only then baked (~4 min), so the bakers' cores
    # sat idle most of the time. --fill-preps threads (2) make them ahead, in window order, up to --fill-ahead (4) made
    # and not yet taken -- and they start AT ONCE, while the bakers still wait for the ground sections. A window whose
    # make failed goes to a baker as before (bake_window makes it again itself).
    def preparer():
        while True:
            take = None
            with blk:
                if not left:
                    return
                made = sum(1 for w_ in left if plans[(w_[0], w_[1])] and w_ not in busy and fillReady(w_))
                if made < FILL_AHEAD and avail_gb() >= PREP_MEM_GB:
                    take = next((w_ for w_ in left if preparable(w_)), None)
                    if take is not None:
                        prepping.add(take)
                if take is None and not any(plans[(w_[0], w_[1])] and not fillReady(w_) and w_ not in prepFailed for w_ in left):
                    return   # (every window's fillers made, or failed)
            if take is None:
                time.sleep(15)
                continue
            i, j, ce, cn = take
            wd = os.path.join(WORK, 'win_%d_%d' % (i, j))
            ok = False
            try:
                for t in needs[(i, j)]:
                    if TILE_SURVEY.get(t, MAIN) != MAIN:
                        os.makedirs(os.path.join(wd, 'fillsrc'), exist_ok=True)
                        dst = os.path.join(wd, 'fillsrc', t)
                        if not os.path.exists(dst):
                            os.link(path(t), dst)
                t0 = time.time()
                ok = prepare_fill(i, j, ce, cn, wd, plans[(i, j)])
                print('[%s] win_%d_%d fillers made in %.0f s' % (time.strftime('%H:%M'), i, j, time.time() - t0), flush=True)
            except Exception as e:
                print('win_%d_%d fillers died: %r -- its baker makes them' % (i, j, e), flush=True)
            with blk:
                prepping.discard(take)
                if not ok:
                    prepFailed.add(take)

    preps = [threading.Thread(target=preparer, daemon=True) for _ in range(FILL_PREPS if CLIP_FILL else 0)]
    for th in preps:
        th.start()

    def baker():
        while True:
            if not ground_ready():
                time.sleep(60)
                continue
            take = None
            if busy and avail_gb() < BAKE_MEM_GB:   # (a rocks pass at 0.25 m wants ~8 GB: wait for one to end)
                time.sleep(15)
                continue
            with blk:
                if not left:
                    return
                for w_ in left:
                    if w_ in busy or w_ in prepping:
                        continue
                    if not (fillReady(w_) or w_ in prepFailed or not preps):
                        continue   # (its fillers are still to be made: a preparer has it, or will)
                    ts = needs[(w_[0], w_[1])]
                    if not ts or all(have(idx, t) for t in ts):
                        take = w_
                        busy.add(w_)
                        break
                if take is None and not busy and not prepping and not any(th.is_alive() for th in pool) and not pending \
                        and not any(preparable(w_) for w_ in left):
                    print('nothing more can be fetched: %d windows wait on tiles that failed' % len(left), flush=True)
                    left.clear()
                    return
            if take is None:
                time.sleep(15)
                continue
            i, j, ce, cn = take
            ts = needs[(i, j)]
            ok = True
            if not ts and not plans[(i, j)]:   # (CLIP_FILL: a window with only Amazon fillers has no tiles, but lidar)
                empty_window(i, j)
            else:
                ok = bake_window(i, j, ce, cn, ts)
            with blk:
                busy.discard(take)
                if take in left:
                    left.remove(take)
                if not ok:
                    print('win_%d_%d FAILED -- left for the next run' % (i, j), flush=True)
                    continue
                for t in ts:   # a tile no window still needs goes (unless --keep-lidar)
                    users[t] -= 1
                    if users[t] <= 0 and os.path.exists(path(t)) and not KEEP_LIDAR:
                        os.remove(path(t))
                print('[%s] win_%d_%d baked -- %d windows left, %d baking, LAZ on disk %.0f GB' %
                      (time.strftime('%H:%M'), i, j, len(left), len(busy), laz_bytes() / 1e9), flush=True)

    bakers = [threading.Thread(target=baker) for _ in range(max(1, RUN_BAKERS))]
    for th in bakers:
        th.start()
    for th in bakers:
        th.join()
    stop.set()
    print('run done', flush=True)


# -- THE SAME SURVEYS FROM AMAZON (user 2026-10-23: "switch to amazons public lidar copy") -----------------------------
# rockyweb gives a connection ~120 KB/s and refuses (HTTP 429) past ~24 of them: ~1.8 MB/s, ~6 days for the block.
# USGS's Entwine copy (s3 usgs-lidar-public, EPT: an octree of small LAZ nodes in EPSG:3857, LAS format 1 + one extra
# byte) is not throttled. The names differ -- B22 is CA_SierraNevada_1..14, D23 NV_USFSR4_1/2_D23, D20
# NV_WestCentralEarthMRI_1..6_2020, B17 USGS_LPC_NV_Reno_Carson_QL1/QL2_2017_LAS_2018 -- and a window takes every node
# that meets it, at every depth (the full density, as the TNM tiles hold).
EPT_BASE = 'https://s3-us-west-2.amazonaws.com/usgs-lidar-public/'
EPT_DIR = PLACE + '/ept'
EPT_OF = {MAIN: ('CA_SierraNevada_',), 'NV_USFSR4_D23': ('NV_USFSR4_',), 'NV_WestCentral_EarthMRI_2020_D20':
          ('NV_WestCentralEarthMRI_',), 'NV_Reno_Carson_Urban_Lidar_2017_B17': ('USGS_LPC_NV_Reno_Carson_',)}
MERC_R = 6378137.0


def merc(lat, lon):
    return math.radians(lon) * MERC_R, math.log(math.tan(math.pi / 4 + math.radians(lat) / 2)) * MERC_R


def ept_resources():
    g = json.load(open(EPT_DIR + '/resources.geojson'))
    out = {}
    for f in g['features']:
        p = f['properties']
        xs, ys = [], []

        def walk(c):
            if isinstance(c[0], (int, float)):
                xs.append(c[0]), ys.append(c[1])
            else:
                for q in c:
                    walk(q)
        walk(f['geometry']['coordinates'])
        out[p['name']] = (p['url'].rsplit('/', 1)[0] + '/', min(xs), max(xs), min(ys), max(ys))   # lon/lat box
    return out


def window_box(ce, cn):
    """The window (with its pad) as an EPSG:3857 box, and as a lon/lat box."""
    e0w, n1w, size = ce - PAD, cn + PAD, CORE + 2 * PAD
    ll = [utm2ll(e, n) for e in (e0w, e0w + size) for n in (n1w - size, n1w)]
    mm = [merc(la, lo) for la, lo in ll]
    return (min(m[0] for m in mm) - 20, max(m[0] for m in mm) + 20, min(m[1] for m in mm) - 20, max(m[1] for m in mm) + 20), \
           (min(l[1] for l in ll), max(l[1] for l in ll), min(l[0] for l in ll), max(l[0] for l in ll))


def ept_surveys(ce, cn, res, gapPick):
    """(EPT name, is a filler) for the window: B22's parts where B22 flew any of its km, the chosen fillers' where not."""
    _, (lo0, lo1, la0, la1) = window_box(ce, cn)
    if not TAHOE:   # another place: its main surveys where they meet the window, its fillers (fill only) as well
        return sorted(set((name, not name.startswith(P['main'])) for name, (url, x0, x1, y0, y1) in res.items()
                          if name.startswith(P['main'] + P['fillers']) and x1 > lo0 and x0 < lo1 and y1 > la0 and y0 < la1))
    i0, j0 = int((ce - E0) // 1000), int((N1 - cn) // 1000)
    kms = [(i, j) for i in range(i0, i0 + CORE // 1000) for j in range(j0, j0 + CORE // 1000)]
    tnm = set()
    for c in kms:
        if c in gapPick:
            tnm.add(gapPick[c])
        else:   # (no tile listed: every survey whose box meets the window -- B22 first, the rest fill what it left)
            tnm.update((MAIN,) + tuple(FILLERS))
    tnm.discard(None)
    out = []
    for s in tnm:
        for name, (url, x0, x1, y0, y1) in res.items():
            if name.startswith(EPT_OF[s]) and x1 > lo0 and x0 < lo1 and y1 > la0 and y0 < la1:
                out.append((name, s != MAIN))
    return sorted(set(out))


_hcache_lock = threading.Lock()


def ept_info(name, url):
    d = os.path.join(EPT_DIR, name)
    os.makedirs(os.path.join(d, 'h'), exist_ok=True)
    p = os.path.join(d, 'ept.json')
    with _hcache_lock:   # (2026-10-28: four fetchers wrote it at once and one read it half-written -- empty JSON)
        if not os.path.exists(p):
            open(p + '.part', 'wb').write(urllib.request.urlopen(url + 'ept.json', timeout=120).read())
            os.replace(p + '.part', p)
    return json.load(open(p))


def ept_page(name, url, key):
    p = os.path.join(EPT_DIR, name, 'h', key + '.json')
    # (an EMPTY page is no page: Yellowstone 2026-11-17's full disk left five 0-byte pages, and every window under
    #  them died "JSONDecodeError" run after run)
    if not os.path.exists(p) or os.path.getsize(p) == 0:
        # (2026-10-31: two windows wrote the same page's .part at once and the replace died "Permission denied" -- the
        #  part is the thread's own now, and a page another thread already put down is taken as it is)
        part = '%s.%d.part' % (p, threading.get_ident())
        for attempt in range(6):
            try:
                data = urllib.request.urlopen(url + 'ept-hierarchy/' + key + '.json', timeout=120).read()
                open(part, 'wb').write(data)
                os.replace(part, p)
                break
            except Exception:
                if os.path.exists(p):
                    break
                time.sleep(3 * (attempt + 1))
    for attempt in range(6):
        try:
            return json.load(open(p))
        except PermissionError:
            time.sleep(1 + attempt)
    return json.load(open(p))


def ept_nodes(name, url, box):
    """Every node of the survey that meets the 3857 box and holds points: [(key, count)]. The hierarchy's pages are
    read only where the box reaches (a whole survey's index is thousands of pages), several at a time."""
    info = ept_info(name, url)
    b = info['bounds']
    root = b[3] - b[0]
    H = dict(ept_page(name, url, '0-0-0-0'))
    found, frontier = [], ['0-0-0-0']
    with concurrent.futures.ThreadPoolExecutor(16) as ex:
        while frontier:
            # the pages under this level's sub-page keys, fetched together
            need_p = [k for k in frontier if H.get(k) == -1]
            for k, page in zip(need_p, ex.map(lambda k: ept_page(name, url, k), need_p)):
                H.update(page)
            nxt = []
            for k in frontier:
                d, x, y, z = map(int, k.split('-'))
                s = root / (1 << d)
                nx0, ny0 = b[0] + x * s, b[1] + y * s
                if nx0 > box[1] or nx0 + s < box[0] or ny0 > box[3] or ny0 + s < box[2]:
                    continue
                c = H.get(k, 0)
                if c > 0:
                    found.append((k, c))
                for dx in (0, 1):
                    for dy in (0, 1):
                        for dz in (0, 1):
                            ck = '%d-%d-%d-%d' % (d + 1, 2 * x + dx, 2 * y + dy, 2 * z + dz)
                            if ck in H:
                                nxt.append(ck)
            frontier = nxt
    return found


def ept_fetch_node(url, key, dst):
    if os.path.exists(dst) and os.path.getsize(dst) > 0:
        return 0
    for attempt in range(8):
        try:
            data = urllib.request.urlopen(url + 'ept-data/' + key + '.laz', timeout=120).read()
            open(dst + '.part', 'wb').write(data)
            os.replace(dst + '.part', dst)
            return len(data)
        except Exception:
            time.sleep(2 * (attempt + 1))
    return -1


def ept_to_las(nodes, out):
    """The nodes' points as one plain LAS 1.2, point format 1 (lpc2trees reads it; its LAZ reader dies on EPT's extra
    byte), every format-1 field copied by name -- the survey's own scale and offset, which every node shares."""
    import numpy as np
    import laspy
    hdr = None
    w = None
    n = 0
    for f in nodes:
        with laspy.open(f, laz_backend=laspy.LazBackend.Lazrs) as r:
            if hdr is None:
                hdr = laspy.LasHeader(point_format=1, version='1.2')
                hdr.scales, hdr.offsets = r.header.scales.copy(), r.header.offsets.copy()
                w = laspy.open(out + '.part', mode='w', header=hdr)
            same = np.allclose(r.header.scales, hdr.scales) and np.allclose(r.header.offsets, hdr.offsets)
            for pts in r.chunk_iterator(2_000_000):
                rec = laspy.ScaleAwarePointRecord.zeros(len(pts), header=hdr)
                for nm in rec.array.dtype.names:
                    if nm in ('X', 'Y', 'Z') and not same:
                        continue
                    rec.array[nm] = pts.array[nm]
                if not same:
                    rec.x, rec.y, rec.z = pts.x, pts.y, pts.z
                w.write_points(rec)
                n += len(pts)
    if w is None:
        return 0
    w.close()
    os.replace(out + '.part', out)
    return n


# Amazon connections a window's nodes come down on (--conn; user 2026-10-23: "raise the parallel connection to amazon")
CONN = int(sys.argv[sys.argv.index('--conn') + 1]) if '--conn' in sys.argv else 96
# a window's fetch waits for this much free disk (GB) -- run_ept's fetcher
MIN_FREE_GB = float(sys.argv[sys.argv.index('--min-free-gb') + 1]) if '--min-free-gb' in sys.argv else 60.0
# ...plus this much for each other fetch still in flight (they grow after the check; 0 = the old guard)
FETCH_RESERVE_GB = float(sys.argv[sys.argv.index('--fetch-reserve-gb') + 1]) if '--fetch-reserve-gb' in sys.argv else 0.0


def ept_prepare(i, j, ce, cn, res, gapPick):
    """Fetch the window's nodes and make its LAS (one file a survey, a filler's named so --fill-tag _NV_ finds it).
    Returns the LAS dir, or None if nothing came."""
    wd = os.path.join(WORK, 'win_%d_%d' % (i, j))
    las = os.path.join(wd, 'las')
    if os.path.exists(os.path.join(wd, 'las.done')):
        return las
    os.makedirs(las, exist_ok=True)
    box, _ = window_box(ce, cn)
    total = 0
    for name, filler in ept_surveys(ce, cn, res, gapPick):
        url = res[name][0]
        nodes = ept_nodes(name, url, box)
        if not nodes:
            continue
        nd = os.path.join(wd, 'ept', name)
        os.makedirs(nd, exist_ok=True)
        with concurrent.futures.ThreadPoolExecutor(CONN) as ex:
            got = list(ex.map(lambda kc: ept_fetch_node(url, kc[0], os.path.join(nd, kc[0] + '.laz')), nodes))
        if any(g < 0 for g in got):
            print('win_%d_%d: %d nodes of %s did not come -- tried again next run' % (i, j, sum(g < 0 for g in got), name), flush=True)
            return None
        files = [os.path.join(nd, kc[0] + '.laz') for kc in nodes]
        total += sum(os.path.getsize(f) for f in files)
        n = ept_to_las(files, os.path.join(las, 'ept_%s.las' % name))
        shutil.rmtree(nd, ignore_errors=True)   # the nodes, once their points are in the LAS
        print('  win_%d_%d %s%s: %d nodes, %d points' % (i, j, name, ' (fill)' if filler else '', len(nodes), n), flush=True)
    shutil.rmtree(os.path.join(wd, 'ept'), ignore_errors=True)
    open(os.path.join(wd, 'las.done'), 'w').write('%d\n' % total)
    return las


def bake_window_ept(i, j, ce, cn, lasdir):
    """bake_window for Amazon's points: the same three layers, --src merc (EPSG:3857), the window's ground cut first."""
    name = 'win_%d_%d' % (i, j)
    wd = os.path.join(WORK, name)
    e0w, n1w, size = ce - PAD, cn + PAD, CORE + 2 * PAD
    cut(wd, e0w, n1w, size)
    lat, lon = utm2ll(e0w + size / 2, n1w - size / 2)
    env = dict(os.environ)
    env['PATH'] = 'C:/msys64/mingw64/bin;' + env.get('PATH', '')
    base = [os.path.join(TOOLS, 'lpc2trees.exe'), lasdir, os.path.join(wd, 'blk'), '%.6f' % lat, '%.6f' % lon, str(size)]
    tail = ['--src', 'merc', '--utm-block', str(int(e0w)), str(int(n1w)), '--utm-zone', str(ZONE), '--fill-tag', FILL_TAG, '--work', wd, '--force']
    if P.get('max_chm'):   # (a place's tallest trees: Sequoia's giants stand 75-95 m -- over the 60 m cliff-face cut)
        tail += ['--max-chm', str(P['max_chm'])]
    if 'min_ndvi' in P:   # (a place's grey scrub: the desert's creosote reads below the 0.15 default -- the new exe's flag)
        base[0] = os.path.join(TOOLS, 'lpc2trees_new.exe')
        tail += ['--min-ndvi', str(P['min_ndvi']), '--min-ndvi-rock', str(P.get('min_ndvi_rock', P['min_ndvi']))]   # (min_ndvi_rock: the rocks' own -- Diablo 11-12 keeps 0.15)
    ox, oz = (e0w - E0) - W / 2, (N1 - n1w) - W / 2
    ok = True
    # (a place's rock_cell -- Sequoia's 0.25 m, user 2026-10-29: "implement all 3 bullet points for the rocks": the rocks
    #  read the points again at their own finer cell, after the shrubs, so the 0.5 m cache the trees made is not reused)
    rockArgs = ['--reuse', '--layer', 'rocks', '--origin', str(ox), str(oz)]
    if P.get('rock_cell'):
        rockArgs = ['--layer', 'rocks', '--cell', str(P['rock_cell']), '--origin', str(ox), str(oz)]
    if 'rock_max_slope' in P:   # (Diablo's cliffs as rock, 2026-11-12 -- lpc2trees_new.exe's --rock-max-slope)
        base[0] = os.path.join(TOOLS, 'lpc2trees_new.exe')
        rockArgs = rockArgs + ['--rock-max-slope', str(P['rock_max_slope'])]
    for lay, out, extra in (('trees', 'trees.vbtrees', TREE_MULTI),
                            ('shrubs', 'shrubs.vbtrees', ['--reuse', '--layer', 'shrubs'] + SHRUB_MULTI),
                            ('rocks', 'rocks.vbrock', rockArgs)):
        dst = os.path.join(wd, out)
        if os.path.exists(dst):
            continue
        r = subprocess.run(base + [dst] + tail + extra, env=env, stdout=open(os.path.join(wd, 'lpc2%s.log' % lay), 'w'),
                           stderr=subprocess.STDOUT, creationflags=BAKE_PRIORITY)
        print('%s %s exit %d' % (name, lay, r.returncode), flush=True)
        if r.returncode != 0:
            ok = False
            break
    if ok:   # (its buildings kept first -- see bake_window)
        nb = keep_buildings([os.path.join(lasdir, f) for f in sorted(os.listdir(lasdir))], os.path.join(wd, 'buildings.npy'), wd, e0w, n1w, size)
        print('%s buildings: %d returns kept' % (name, nb), flush=True)
        shutil.rmtree(lasdir, ignore_errors=True)
        for f in ('lpc2trees.cache', 'blk.vbdem', 'blk.vbcov', 'blk.vbndvi', 'las.done'):
            try:
                os.remove(os.path.join(wd, f))
            except OSError:
                pass
    return ok


# -- THE CITIES' BUILDINGS, KEPT BEFORE THE POINTS GO (user 2026-10-23: "include the cities") ---------------------------
# The lidar classes a roof's returns 6 (building). A window's raw points are deleted the moment it is baked, so its
# building returns are kept first: buildings.npy, float32 [east - E0, N1 - north, z] (UTM 10 metres, z the survey's
# metres), every class-6 return -- what the cities are built from later, with no second download.
def src_of(f):
    """A file's projection by its name: Amazon's are EPSG:3857; TNM's B22 tiles UTM 10 or 11 (their USNG zone), D23's
    Conus Albers (EPSG:5070) -- as lpc2trees reads them."""
    b = os.path.basename(f)
    if b.startswith('ept_'):
        return 'merc'
    if 'NV_USFSR4_D23' in b:
        return 'albers'
    return 'utm11' if '_11S' in b else 'utm10'


def keep_buildings(files, out, wd=None, e0w=0.0, n1w=0.0, size=0):
    """...AND THE SURFACE'S HEIGHT (B22 does not class its roofs -- South Lake Tahoe's tile 11SQD6113: classes 1, 2, 7,
    17, 18, 20 only, the roofs in 1 with the trees): with `wd`, every 1 m cell of the window's highest return that is
    not ground, water or noise, above the window's ground (its blk.vbdem), in 10 cm (uint16, 0 none) -> surface.npz.
    A building's footprint (a city's outlines) reads its roof's height from it."""
    import numpy as np
    import laspy
    parts = []
    surf = None
    # ...AND THE FLOOR'S MOSS, SCANNED (user 2026-10-28: "try to scan for moss on the ground and create moss on the
    # ground"): no survey names moss, but the laser is near-infrared (1064 nm), where a living moss mat is bright and
    # needle litter, bare soil and dry grass are dull -- and it reaches the floor under the crowns, which no photograph
    # does. Every 2 m cell: its ground returns' intensity (sum, count), its herb/shrub layer (non-ground returns
    # 0.15-1 m up: moss is flat), and its canopy (first returns over 2 m, of all first returns: the shade moss grows in)
    # -> moss.npz, the raw counts -- tools/moss_scan.py scores them into the block's .vbmoss (tuned without the points)
    ms = size // 2
    if wd:
        with open(os.path.join(wd, 'blk.vbdem'), 'rb') as f:
            f.seek(104)
            ground = np.frombuffer(f.read(size * size * 4), np.float32).reshape(size, size)
        surf = np.zeros((size, size), np.uint16)
        mI = np.zeros(ms * ms, np.float64)
        mG, mLow, mCan, mFirst = (np.zeros(ms * ms, np.int64) for _ in range(4))
    for f in files:
        src = src_of(f)
        try:
            with laspy.open(f, laz_backend=laspy.LazBackend.Lazrs) as r:
                for pts in r.chunk_iterator(4_000_000):
                    cl = np.asarray(pts.classification)
                    if surf is not None:   # (the moss's counts: every return but noise)
                        k = ~np.isin(cl, (7, 18))
                        ax, ay, az = np.asarray(pts.x)[k], np.asarray(pts.y)[k], np.asarray(pts.z)[k]
                        acl = cl[k]
                        ain = np.asarray(pts.intensity)[k].astype(np.float64)
                        afirst = np.asarray(pts.return_number)[k] == 1
                        if src == 'merc':
                            lon = np.degrees(ax / MERC_R)
                            lat = np.degrees(2 * np.arctan(np.exp(ay / MERC_R)) - np.pi / 2)
                            ax, ay = ll2utm_np(lat, lon)
                        elif src == 'utm11':
                            la, lo = utm2ll_np(ax, ay, 11)
                            ax, ay = ll2utm_np(la, lo)
                        elif src == 'albers':
                            la, lo = albers2ll_np(ax, ay)
                            ax, ay = ll2utm_np(la, lo)
                        ci = np.floor(ax - e0w).astype(np.int64)
                        cj = np.floor(n1w - ay).astype(np.int64)
                        ok = (ci >= 0) & (cj >= 0) & (ci < size) & (cj < size)
                        ci, cj, az, acl, ain, afirst = ci[ok], cj[ok], az[ok], acl[ok], ain[ok], afirst[ok]
                        hag = az - ground[cj, ci]
                        cell = (cj // 2) * ms + ci // 2
                        cell = np.minimum(cell, ms * ms - 1)
                        g = acl == 2
                        mI += np.bincount(cell[g], weights=ain[g], minlength=ms * ms)
                        mG += np.bincount(cell[g], minlength=ms * ms)
                        lo_ = ~g & (acl != 9) & (hag > 0.15) & (hag < 1.0)
                        mLow += np.bincount(cell[lo_], minlength=ms * ms)
                        mFirst += np.bincount(cell[afirst], minlength=ms * ms)
                        mCan += np.bincount(cell[afirst & (hag > 2.0) & (hag < 120.0)], minlength=ms * ms)
                    if surf is not None:
                        k = ~np.isin(cl, (2, 7, 9, 18))
                        if k.any():
                            sx, sy, sz = np.asarray(pts.x)[k], np.asarray(pts.y)[k], np.asarray(pts.z)[k]
                            if src == 'merc':
                                lon = np.degrees(sx / MERC_R)
                                lat = np.degrees(2 * np.arctan(np.exp(sy / MERC_R)) - np.pi / 2)
                                sx, sy = ll2utm_np(lat, lon)
                            elif src == 'utm11':
                                la, lo = utm2ll_np(sx, sy, 11)
                                sx, sy = ll2utm_np(la, lo)
                            elif src == 'albers':
                                la, lo = albers2ll_np(sx, sy)
                                sx, sy = ll2utm_np(la, lo)
                            ci = np.floor(sx - e0w).astype(np.int64)
                            cj = np.floor(n1w - sy).astype(np.int64)
                            ok = (ci >= 0) & (cj >= 0) & (ci < size) & (cj < size)
                            ci, cj, sz = ci[ok], cj[ok], sz[ok]
                            hv = np.clip(np.rint((sz - ground[cj, ci]) * 10.0), 0, 65535).astype(np.uint16)
                            sky = hv <= 1200   # (over 120 m is air the survey left unclassed -- birds, haze: 2.5 km seen)
                            np.maximum.at(surf, (cj[sky], ci[sky]), hv[sky])
                    m = cl == 6
                    if not m.any():
                        continue
                    x, y, z = np.asarray(pts.x)[m], np.asarray(pts.y)[m], np.asarray(pts.z)[m]
                    if src == 'merc':   # EPSG:3857 -> lon/lat -> UTM 10
                        lon = np.degrees(x / MERC_R)
                        lat = np.degrees(2 * np.arctan(np.exp(y / MERC_R)) - np.pi / 2)
                        x, y = ll2utm_np(lat, lon)
                    elif src == 'utm11':
                        lat, lon = utm2ll_np(x, y, 11)
                        x, y = ll2utm_np(lat, lon)
                    elif src == 'albers':
                        lat, lon = albers2ll_np(x, y)
                        x, y = ll2utm_np(lat, lon)
                    parts.append(np.stack([x - E0, N1 - y, z], axis=1).astype(np.float32))
        except Exception as e:
            print('  buildings: %s unreadable (%s)' % (os.path.basename(f), e), flush=True)
    a = np.concatenate(parts) if parts else np.zeros((0, 3), np.float32)
    np.save(out, a)
    if surf is not None:   # the window's NW corner (UTM) rides along, so it needs no block to be read
        np.savez_compressed(os.path.join(wd, 'surface.npz'), h=surf, e0=np.float64(e0w), n1=np.float64(n1w))
        sh = (ms, ms)
        np.savez_compressed(os.path.join(wd, 'moss.npz'), i=(mI / np.maximum(mG, 1)).astype(np.float32).reshape(sh),
                            g=np.minimum(mG, 65535).astype(np.uint16).reshape(sh),
                            low=np.minimum(mLow, 65535).astype(np.uint16).reshape(sh),
                            can=np.minimum(mCan, 65535).astype(np.uint16).reshape(sh),
                            first=np.minimum(mFirst, 65535).astype(np.uint16).reshape(sh),
                            e0=np.float64(e0w), n1=np.float64(n1w), cell=np.float64(2.0))
    return len(a)


def ll2utm_np(lat, lon, zone=None):
    import numpy as np
    zone = zone or ZONE
    k0 = 0.9996
    lon0 = np.radians((zone - 1) * 6 - 180 + 3)
    phi, lam = np.radians(lat), np.radians(lon)
    ep2 = E2 / (1 - E2)
    N = A / np.sqrt(1 - E2 * np.sin(phi) ** 2)
    T = np.tan(phi) ** 2
    C = ep2 * np.cos(phi) ** 2
    Aa = np.cos(phi) * (lam - lon0)
    M = A * ((1 - E2 / 4 - 3 * E2 ** 2 / 64 - 5 * E2 ** 3 / 256) * phi - (3 * E2 / 8 + 3 * E2 ** 2 / 32 + 45 * E2 ** 3 / 1024) * np.sin(2 * phi)
             + (15 * E2 ** 2 / 256 + 45 * E2 ** 3 / 1024) * np.sin(4 * phi) - (35 * E2 ** 3 / 3072) * np.sin(6 * phi))
    x = k0 * N * (Aa + (1 - T + C) * Aa ** 3 / 6 + (5 - 18 * T + T * T + 72 * C - 58 * ep2) * Aa ** 5 / 120) + 500000
    y = k0 * (M + N * np.tan(phi) * (Aa * Aa / 2 + (5 - T + 9 * C + 4 * C * C) * Aa ** 4 / 24
                                     + (61 - 58 * T + T * T + 600 * C - 330 * ep2) * Aa ** 6 / 720))
    return x, y


def albers2ll_np(x, y):
    """EPSG:5070 (NAD83 / Conus Albers: standard parallels 29.5 and 45.5, origin 23 N 96 W) -> lat, lon (Snyder 14)."""
    import numpy as np
    e = math.sqrt(E2)
    p1, p2, p0, l0 = map(math.radians, (29.5, 45.5, 23.0, -96.0))

    def m(p):
        return math.cos(p) / math.sqrt(1 - E2 * math.sin(p) ** 2)

    def q(p):
        s = math.sin(p)
        return (1 - E2) * (s / (1 - E2 * s * s) - (1 / (2 * e)) * math.log((1 - e * s) / (1 + e * s)))
    n = (m(p1) ** 2 - m(p2) ** 2) / (q(p2) - q(p1))
    Cc = m(p1) ** 2 + n * q(p1)
    rho0 = A * math.sqrt(Cc - n * q(p0)) / n
    rho = np.sqrt(x * x + (rho0 - y) ** 2)
    th = np.arctan2(x, rho0 - y)
    qq = (Cc - (rho * n / A) ** 2) / n
    phi = np.arcsin(qq / 2)
    for _ in range(6):   # the iteration for the latitude
        s = np.sin(phi)
        phi = phi + (1 - E2 * s * s) ** 2 / (2 * np.cos(phi)) * (qq / (1 - E2) - s / (1 - E2 * s * s) +
                                                                  (1 / (2 * e)) * np.log((1 - e * s) / (1 + e * s)))
    return np.degrees(phi), np.degrees(l0 + th / n)


def utm2ll_np(x, y, zone):
    import numpy as np
    k0 = 0.9996
    x = x - 500000.0
    m = y / k0
    mu = m / (A * (1 - E2 / 4 - 3 * E2 ** 2 / 64 - 5 * E2 ** 3 / 256))
    e1 = (1 - math.sqrt(1 - E2)) / (1 + math.sqrt(1 - E2))
    p = mu + (3 * e1 / 2 - 27 * e1 ** 3 / 32) * np.sin(2 * mu) + (21 * e1 ** 2 / 16 - 55 * e1 ** 4 / 32) * np.sin(4 * mu) \
        + (151 * e1 ** 3 / 96) * np.sin(6 * mu)
    ep2 = E2 / (1 - E2)
    C = ep2 * np.cos(p) ** 2
    T = np.tan(p) ** 2
    Nn = A / np.sqrt(1 - E2 * np.sin(p) ** 2)
    R = A * (1 - E2) / (1 - E2 * np.sin(p) ** 2) ** 1.5
    D = x / (Nn * k0)
    lat = p - (Nn * np.tan(p) / R) * (D * D / 2 - (5 + 3 * T + 10 * C - 4 * C * C - 9 * ep2) * D ** 4 / 24
                                     + (61 + 90 * T + 298 * C + 45 * T * T - 252 * ep2 - 3 * C * C) * D ** 6 / 720)
    lon = (D - (1 + 2 * T + C) * D ** 3 / 6 + (5 - 2 * C + 28 * T - 3 * C * C + 8 * ep2 + 24 * T * T) * D ** 5 / 120) / np.cos(p)
    return np.degrees(lat), (zone - 1) * 6 - 180 + 3 + np.degrees(lon)


def gap_pick():
    """km -> MAIN where B22 flew it, else the TNM filler chosen there (tile_index's rule; None: none of ours). A km the
    inventory lists NO tile for is left out -- ept_surveys takes every survey there (the 60 km's empty Nevada windows,
    10-24: such a km fell back to B22, whose EPT boxes reach into Nevada with no points)."""
    items = json.load(open(INVENTORY))
    cov = collections.defaultdict(set)
    for it in items:
        s = survey(it['title'])
        if s != MAIN and s not in FILLERS:
            continue
        b = it['boundingBox']
        pts = [ll2utm(la, lo) for la in (b['minY'], b['maxY']) for lo in (b['minX'], b['maxX'])]
        x0, x1 = min(p[0] for p in pts), max(p[0] for p in pts)
        y0, y1 = min(p[1] for p in pts), max(p[1] for p in pts)
        for i in range(max(0, int((x0 - E0) // 1000)), min(KM, int((x1 - E0) // 1000) + 1)):
            for j in range(max(0, int((N1 - y1) // 1000)), min(KM, int((N1 - y0) // 1000) + 1)):
                cx, cy = E0 + i * 1000 + 500, N1 - j * 1000 - 500
                if x0 <= cx <= x1 and y0 <= cy <= y1:
                    cov[(i, j)].add(s)
    return {c: MAIN if MAIN in ss else next((s for s in FILLERS if s in ss), None) for c, ss in cov.items()}


def footprint_windows(order, res):
    """(windows a main survey's footprint polygon meets at all -- 0.5% of the window or more --, the rest)"""
    from shapely.geometry import shape, box as sbox
    from shapely.ops import unary_union
    g = json.load(open(EPT_DIR + '/resources.geojson'))
    polys = [shape(f['geometry']) for f in g['features'] if f['properties']['name'].startswith(P['main'] + P['fillers'])]
    cover = unary_union(polys)
    keep, skip = [], []
    for w_ in order:
        _, (lo0, lo1, la0, la1) = window_box(w_[2], w_[3])
        b = sbox(lo0, la0, lo1, la1)
        (keep if cover.intersection(b).area >= 0.005 * b.area else skip).append(w_)
    return keep, skip


def run_ept(ahead, fetchers=3, bakers=2):
    """Every window: from the TNM tiles already here (tahoe40's) when it has them all, else from Amazon. `fetchers`
    threads prepare up to `ahead` windows (nodes -> LAS) while `bakers` threads bake, nearest the spawn first.
    ...SEVERAL AT ONCE BOTH WAYS (user 2026-10-25: "could we also download more lidar data in paralel to speed it up?"
    -> "yes"): Organ Pipe's 18 windows took ~4.5 min each -- a fetch 7-9 min with two at once, a bake ~3 min one at a
    time, its single big LAS read on one core. --fetchers N (3) and --bake-jobs N (2): two bakes are ~2 x 5 GB of RAM
    and two windows' LAS on the disk beside the fetched ones (--ahead)."""
    link_old()
    idx = tile_index() if TAHOE else {}   # (TNM's tiles and gap picks: Tahoe's inventory; another place is all Amazon)
    res = ept_resources()
    pick = gap_pick() if TAHOE else {}
    order = [w_ for w_ in windows() if not baked(w_[0], w_[1]) and not inner(w_[2], w_[3])]
    if P.get('ept_footprint'):   # (Yosemite 50 km, 2026-11-17: the 2022 surveys skip the park -- ~79% of the square. A
        # window none of the main surveys' real FOOTPRINTS meets is no lidar at all; the boxes say every window, and EPT's
        # coarse nodes span the whole survey, so the fetch alone cannot tell. Those windows are left out -- Meta's canopy
        # draws their trees -- and listed in WORK/nolidar.txt)
        order, skipped = footprint_windows(order, res)
        os.makedirs(WORK, exist_ok=True)
        open(os.path.join(WORK, 'nolidar.txt'), 'w').write(''.join('win_%d_%d\n' % (i, j) for i, j, _, _ in skipped))
        print('footprints: %d windows have lidar, %d none (nolidar.txt)' % (len(order), len(skipped)), flush=True)
    local = {(i, j) for i, j, ce, cn in order if need(idx, ce, cn) and all(have(idx, t) for t in need(idx, ce, cn))}
    print('windows to bake: %d (%d from the tiles already here, %d from Amazon); %d inside tahoe40 kept as they are' %
          (len(order), len(local), len(order) - len(local), sum(1 for w_ in windows() if inner(w_[2], w_[3]))), flush=True)
    ready = {}
    cv = threading.Condition()

    todo = iter([w_ for w_ in order if (w_[0], w_[1]) not in local])
    inflight = [0]

    def fetcher():   # two of them, taking the windows in order: one converts its nodes while the other downloads
        while True:
            with cv:
                while len(ready) >= ahead:
                    cv.wait()
                i, j, ce, cn = next(todo, (None,) * 4)
            if i is None:
                return
            # ...NOT ON A FULL DISK (Yellowstone 2026-11-17: ~1 billion points a window, ~30 GB of LAS each -- 12
            # fetchers filled the C: drive and every window after died "No space left on device"): a new window's
            # fetch waits while the disk has under --min-free-gb (60) free; the bakes in flight free it as they finish
            # (2026-11-18, 8 fetchers: the other fetches IN FLIGHT still grow -- each holds back --fetch-reserve-gb more)
            # (the place's own disk -- a new place has no trees/ folder yet when the fetchers start: Bryce 2026-11-20,
            #  every fetcher died "path not found" and the run hung waiting on them)
            while shutil.disk_usage(PLACE).free < (MIN_FREE_GB + FETCH_RESERVE_GB * inflight[0]) * 1e9:
                time.sleep(30)
            with cv:
                inflight[0] += 1
            t0 = time.time()
            # (2026-10-31: a fetch that threw killed its thread and never marked its window -- the baker waited on it
            #  for ever; it is FAILED now, tried again next run)
            try:
                las = ept_prepare(i, j, ce, cn, res, pick)
            except Exception as e:
                print('win_%d_%d fetch died: %r -- tried again next run' % (i, j, e), flush=True)
                las = None
            with cv:
                inflight[0] -= 1
                ready[(i, j)] = las if las else 'FAILED'
                cv.notify_all()
            if las:
                print('[%s] win_%d_%d fetched in %.0f s' % (time.strftime('%H:%M'), i, j, time.time() - t0), flush=True)

    for _ in range(max(1, fetchers)):
        threading.Thread(target=fetcher, daemon=True).start()
    remaining = list(order)
    done = [0]
    qlock = threading.Lock()

    def baker():   # takes the nearest window that is READY, whichever it is
        # (2026-11-18 Yellowstone: the bakers took the windows strictly in order, so a fetched window sat in `ready` while
        #  both bakers waited on slower fetches of earlier ones -- and, sitting there, it held every fetcher back (`ahead`).
        #  A local window is always ready; an Amazon one once its fetch is in `ready`)
        while True:
            while not ground_ready():
                time.sleep(60)
            with cv:
                while True:
                    if not remaining:
                        return
                    w_ = next((w for w in remaining if (w[0], w[1]) in local or (w[0], w[1]) in ready), None)
                    if w_ is not None:
                        break
                    cv.wait(60)
                remaining.remove(w_)
                i, j, ce, cn = w_
                las = None if (i, j) in local else ready.pop((i, j))
                cv.notify_all()
            if (i, j) in local:
                ok = bake_window(i, j, ce, cn, need(idx, ce, cn))
            else:
                if las == 'FAILED':
                    print('win_%d_%d skipped (fetch failed) -- the next run tries again' % (i, j), flush=True)
                    continue
                ok = bake_window_ept(i, j, ce, cn, las)
            with qlock:
                done[0] += 1
                left = len(order) - done[0]
            print('[%s] win_%d_%d %s -- %d of %d left' % (time.strftime('%H:%M'), i, j, 'baked' if ok else 'FAILED', left,
                                                           len(order)), flush=True)

    bt = [threading.Thread(target=baker) for _ in range(max(1, bakers))]
    for t in bt:
        t.start()
    for t in bt:
        t.join()
    print('run done', flush=True)


def merge_trees(fname, dst, t40=None):
    recs = []
    if t40 and os.path.exists(t40):   # tahoe40's own, as shipped: block metres from ITS corner -> from this block's
        b = open(t40, 'rb').read()
        n = struct.unpack('<i', b[8:12])[0]
        ox, oz = T40_E0 - E0, N1 - T40_N1
        for k in range(n):
            x, z, h, r = struct.unpack('<4f', b[12 + 16 * k:28 + 16 * k])
            recs.append((x + ox, z + oz, h, r))
        print('  %s: %d from tahoe40' % (fname, n), flush=True)
    for i, j, ce, cn in windows():
        if inner(ce, cn):
            continue
        p = os.path.join(WORK, 'win_%d_%d' % (i, j), fname)
        if not os.path.exists(p):
            continue
        b = open(p, 'rb').read()
        n = struct.unpack('<i', b[8:12])[0]
        ox, oz = (ce - PAD) - E0, N1 - (cn + PAD)
        for k in range(n):
            x, z, h, r = struct.unpack('<4f', b[12 + 16 * k:28 + 16 * k])
            bx, bz = x + ox, z + oz
            if ce - E0 <= bx < ce - E0 + CORE and N1 - cn <= bz < N1 - cn + CORE:
                recs.append((bx, bz, h, r))
    with open(dst, 'wb') as f:
        f.write(b'VBTREE1\0')
        f.write(struct.pack('<i', len(recs)))
        f.write(b''.join(struct.pack('<4f', *r) for r in recs))
    return len(recs)


def merge():
    os.makedirs(PLACE + '/bake', exist_ok=True)
    nt = merge_trees('trees.vbtrees', BAKE + '.vbtrees', T40 + '.vbtrees')
    ns = merge_trees('shrubs.vbtrees', BAKE + '.vbshrubs', T40 + '.vbshrubs')
    nb = sum(1 for i, j, ce, cn in windows() if baked(i, j))
    print('merged: %d trees, %d shrubs from %d of %d windows' % (nt, ns, nb, NW * NW), flush=True)
    rocks = [os.path.join(WORK, 'win_%d_%d' % (i, j), 'rocks.vbrock') for i, j, ce, cn in windows()]
    rocks = [p for p in rocks if os.path.exists(p) and os.path.getsize(p) > 28]
    if rocks:
        r = subprocess.run([os.path.join(TOOLS, 'rock2tiles.exe'), BAKE + '.vbrocks', '0', '0', str(-W / 2), str(-W / 2), str(W),
                            str(CORE)] + rocks, capture_output=True, text=True)
        print('rocks: %d windows -> exit %d %s' % (len(rocks), r.returncode,
                                                   r.stdout.strip().splitlines()[-1] if r.stdout.strip() else ''), flush=True)


if __name__ == '__main__':
    cmd = sys.argv[1] if len(sys.argv) > 1 else 'status'
    jobs = int(sys.argv[sys.argv.index('--jobs') + 1]) if '--jobs' in sys.argv else 64
    budget = int(sys.argv[sys.argv.index('--budget') + 1]) if '--budget' in sys.argv else 250
    if cmd == 'plan':
        plan()
    elif cmd == 'status':
        status()
    elif cmd == 'run':
        run(jobs, budget)
    elif cmd == 'ept':   # Amazon's copy (the default since 2026-10-23); --ahead N windows prepared at once
        run_ept(int(sys.argv[sys.argv.index('--ahead') + 1]) if '--ahead' in sys.argv else 6,
                int(sys.argv[sys.argv.index('--fetchers') + 1]) if '--fetchers' in sys.argv else 3,
                int(sys.argv[sys.argv.index('--bake-jobs') + 1]) if '--bake-jobs' in sys.argv else 2)
    elif cmd == 'ept-one':   # a test: fetch + convert one window's points, I J
        i_, j_ = int(sys.argv[2]), int(sys.argv[3])
        ce_, cn_ = i_ * 1000.0, j_ * 1000.0   # (the window's UTM km, as named)
        print(ept_prepare(i_, j_, ce_, cn_, ept_resources(), gap_pick() if TAHOE else {}))
    elif cmd == 'fill-plan':   # CLIP_FILL: which filler each km took, the windows they reach, what refill would bake
        idx_ = tile_index()
        kmc = collections.Counter(FILL_PICK.values())
        main_km = sum(1 for i_ in range(KM) for j_ in range(KM)) - len(FILL_PICK)
        wins = collections.Counter()
        order_ = windows()
        plans_ = {(w_[0], w_[1]): fill_plan(w_[2], w_[3]) for w_ in order_}
        for p_ in plans_.values():
            for s_ in p_:
                wins[s_] += 1
        for s_ in FILLERS:
            print('  %-34s %5d km, %4d windows (%s)' % (s_, kmc[s_], wins[s_], 'Amazon EPT' if s_ in TNM_EPT else 'tiles'))
        print('main or no lidar: %d km; windows with a filler %d of %d; tiles to fetch (main + tiled fillers) %d, %.0f GB'
              % (main_km, sum(1 for p_ in plans_.values() if p_), len(order_), len(idx_), sum(v[6] for v in idx_.values()) / 1e9))
        refill(order_, plans_, False)
    elif cmd == 'fill-one':   # a test, I J (the window's UTM km): its tiles fetched, its fillers made; --bake bakes it too
        i_, j_ = int(sys.argv[2]), int(sys.argv[3])
        # (the window's real corner: a block's windows need not sit on whole km -- Diablo's are E ...400, N ...200)
        ce_, cn_ = next((w_[2], w_[3]) for w_ in windows() if (w_[0], w_[1]) == (i_, j_))
        idx_ = tile_index()
        ts_ = need(idx_, ce_, cn_)
        print('win_%d_%d: %d tiles (%s), fillers %s' % (i_, j_, len(ts_), dict(collections.Counter(TILE_SURVEY[t] for t in ts_)),
                                                       {s: len(k) for s, k in fill_plan(ce_, cn_).items()}), flush=True)
        os.makedirs(LAZ, exist_ok=True)
        with concurrent.futures.ThreadPoolExecutor(8) as ex_:
            print('fetched', list(ex_.map(lambda t: fetch(idx_[t][0], path(t), idx_[t][6]), [t for t in ts_ if not have(idx_, t)])), flush=True)
        if '--bake' in sys.argv:
            print('baked' if bake_window(i_, j_, ce_, cn_, ts_) else 'FAILED', flush=True)
        else:
            wd_ = os.path.join(WORK, 'win_%d_%d' % (i_, j_))
            for t in ts_:
                sub = 'fillsrc' if TILE_SURVEY.get(t, MAIN) != MAIN else 'laz'
                os.makedirs(os.path.join(wd_, sub), exist_ok=True)
                if not os.path.exists(os.path.join(wd_, sub, t)):
                    os.link(path(t), os.path.join(wd_, sub, t))
            print(prepare_fill(i_, j_, ce_, cn_, wd_, fill_plan(ce_, cn_)))
    elif cmd == 'merge':
        merge()
