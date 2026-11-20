"""THE ROAD ON DIABLO DAM (user 2026-11-19, earth.bat, standing on the dam: "FIX THE ROAD on the damn in north cascades").

    py -3.13 tools/dam_road.py --place diablo --km 50 [--dry-run] [--preview out.png]
    py -3.13 tools/dam_road.py --place diablo --km 50 --undo

The crest in the 1 m lidar ground is a strip ~4 m wide at the road's height with a RAGGED edge each side: downstream the
cells 2 m off the centreline read anywhere from 299 to 372 m (the face's lidar holes), so the road's edge was a saw and
the face under it hung in dark "drips"; on the lake side lumps 1-5 m over the water (the upstream face's points). The
road itself (osm_roads.py) was left as the lidar had it there -- its grade refuses any move over 1.5 m (the dam crests).

This makes the crest what it is: one level deck kHalf either side of OSM's Diablo Dam Road, at the road's own height
(the median of its centreline), paved (cover class 12). The lake side goes straight down into the water: the lumps
between the deck's edge and the lake become lake (class 5, the lake's own level and cover byte). The downstream face is
smoothed ALONG the arch (a gaussian over the crest's length, none across it), so it reads as one poured face rather
than 1 m lidar teeth -- never above the deck. Plants standing on the deck are taken out.

NOT a dam model (11-18 the user had the built dams reverted): the ground only, as the lidar has it, made clean.
Every change is kept to undo: <bake>.damroad-undo.npz (cells, old height, old cover byte) and the plant files'
.before-damroad copies; --undo puts them back and rebuilds the .vbtile.
Refuses to run while v1.exe runs (the game streams its ground from the .vbtile this rewrites).
"""
import json, os, shutil, struct, subprocess, sys
import numpy as np

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from places import P, NAME

KM = int(sys.argv[sys.argv.index('--km') + 1]) if '--km' in sys.argv else P['km']
W = KM * 1000
BAKE = P['dir'] + '/bake/%s%d' % (P['prefix'], KM)
TOOLS = os.path.dirname(os.path.abspath(__file__))
UNDO = BAKE + '.damroad-undo.npz'
# the crest: OSM way 5253516 (Diablo Dam Road), its part over the dam -- WORLD m (x = E - ce, z = cn - N), from the cached
# osm_roads.json; the ends are where the lidar's downstream drop begins and ends
kWay = 5253516
kSpan = ((-2017.8, 10.3), (-2034.5, -260.1))   # (the first and last of the way's points ON the dam)
kHalf = 4.5          # the deck, either side of the centreline (the road paints 3 m; 1.5 m walkway each side)
kLakeReach = 10.0    # lake-side lumps out to this from the centreline become lake
kFaceM = 40.0        # the downstream face smoothed this far out from the deck's edge
kSigmaS = 3.0        # ...along the arch, metres
kEndTaper = 6.0      # the deck eases into the abutments' own road over this past each end


def log(s):
    print(s, flush=True)


def game_running():
    """The map's .vbtile in use -- a game streaming THIS map (another map's game, a shader warm-up, a test: not). Windows
    will not rename a file another process has open, so a rename there and back is the test (user 2026-11-20: "so I cant
    open ui.bat while you keep working?" -- any v1.exe used to stop every pass)"""
    t = BAKE + '.vbtile'
    if not os.path.exists(t):
        return False
    try:
        os.rename(t, t + '.chk')
        os.rename(t + '.chk', t)
        return False
    except PermissionError:
        return True


def load_pts(path, stride):
    b = open(path, 'rb').read()
    n = struct.unpack('<i', b[8:12])[0]
    return b, np.frombuffer(b[12:12 + 4 * stride * n], np.float32).reshape(n, stride)


def crest_line():
    from pyproj import Transformer
    T = Transformer.from_crs('EPSG:4326', 'EPSG:32610', always_xy=True)
    d = json.load(open(P['dir'] + '/osm_roads.json', encoding='utf-8'))
    w = [e for e in d['elements'] if e.get('id') == kWay][0]
    pts = np.array([(x - P['ce'], P['cn'] - y) for x, y in (T.transform(p['lon'], p['lat']) for p in w['geometry'])])
    a = int(np.argmin(np.hypot(pts[:, 0] - kSpan[0][0], pts[:, 1] - kSpan[0][1])))
    b = int(np.argmin(np.hypot(pts[:, 0] - kSpan[1][0], pts[:, 1] - kSpan[1][1])))
    lo, hi = min(a, b), max(a, b)
    pts = pts[lo:hi + 1]
    # SMOOTHED AND 1 m APART (the way's corners made wedges of the face where the measure along it jumped -- radial
    # streaks in the first preview): Chaikin's corner cutting, ends kept, then resampled every metre
    for _ in range(4):
        q = [pts[0]]
        for p0, p1 in zip(pts[:-1], pts[1:]):
            q += [0.75 * p0 + 0.25 * p1, 0.25 * p0 + 0.75 * p1]
        q.append(pts[-1])
        pts = np.array(q)
    d = np.concatenate([[0.0], np.cumsum(np.hypot(*np.diff(pts, axis=0).T))])
    t = np.linspace(0.0, d[-1], int(np.ceil(d[-1])) + 1)
    return np.stack([np.interp(t, d, pts[:, 0]), np.interp(t, d, pts[:, 1])], 1)


def project(line, X, Z):
    """each point -> (s along the line, u signed across: + to the left of the way's direction, the distance)"""
    best = np.full(X.shape, np.inf)
    S = np.zeros(X.shape)
    U = np.zeros(X.shape)
    s0 = 0.0
    nseg = len(line) - 1
    for q, ((x1, z1), (x2, z2)) in enumerate(zip(line[:-1], line[1:])):
        dx, dz = x2 - x1, z2 - z1
        L = np.hypot(dx, dz)
        t = ((X - x1) * dx + (Z - z1) * dz) / (L * L)
        tc = np.clip(t, 0.0, 1.0)
        qx, qz = x1 + dx * tc, z1 + dz * tc
        dd = np.hypot(X - qx, Z - qz)
        u = ((X - x1) * -dz + (Z - z1) * dx) / L
        take = dd < best
        best[take] = dd[take]
        # (clamped, so it is continuous round the corners -- but past the line's two ends it runs on, so the ends can be told)
        ts = np.clip(t, -np.inf if q == 0 else 0.0, np.inf if q == nseg - 1 else 1.0)
        S[take] = (s0 + ts * L)[take]
        U[take] = u[take]
        s0 += L
    return S, U, s0


def plan():
    dem = np.memmap(BAKE + '.vbdem', np.float32, 'r', 104, (W, W))
    cov = np.memmap(BAKE + '.vbcov', np.uint8, 'r', 210, (2, W, W))
    line = crest_line()
    pad = kFaceM + kHalf + 20
    x0 = int(np.floor(line[:, 0].min() - pad + W / 2)); x1 = int(np.ceil(line[:, 0].max() + pad + W / 2))
    z0 = int(np.floor(line[:, 1].min() - pad + W / 2)); z1 = int(np.ceil(line[:, 1].max() + pad + W / 2))
    h0 = np.array(dem[z0:z1, x0:x1], np.float64)
    c0 = np.array(cov[0, z0:z1, x0:x1])
    X, Z = np.meshgrid(np.arange(x0, x1) + 0.5 - W / 2, np.arange(z0, z1) + 0.5 - W / 2)
    S, U, Ltot = project(line, X, Z)
    water = (c0 >> 4) == 5
    # which side is the lake: the side with the water near the line
    near = (np.abs(U) < kLakeReach) & (S > 0) & (S < Ltot)
    lakeSign = 1.0 if (water & near & (U > 0)).sum() >= (water & near & (U < 0)).sum() else -1.0
    Ul = U * lakeSign   # + lake side, - downstream
    onSpan = (S >= -kEndTaper) & (S <= Ltot + kEndTaper)
    centre = (np.abs(Ul) < 0.75) & (S > 0) & (S < Ltot) & ~water
    H = float(np.median(h0[centre]))
    lakeLvl = float(np.median(h0[water & near]))
    log('dam_road: crest %.0f m long, deck %.2f m ASL (median of %d centreline cells), the lake %.2f m; lake side %s' % (
        Ltot, H, int(centre.sum()), lakeLvl, '+' if lakeSign > 0 else '-'))
    h1 = h0.copy()
    c1 = c0.copy()
    # 1. THE DECK: level, paved, eased into the ends (past an end the deck's weight falls to 0 over kEndTaper)
    endW = np.clip(1.0 - np.maximum(-S, S - Ltot) / kEndTaper, 0.0, 1.0)
    deck = (np.abs(Ul) <= kHalf) & onSpan & ~water
    h1[deck] = h0[deck] + (H - h0[deck]) * endW[deck]
    full = deck & (endW >= 1.0)
    c1[full] = np.uint8(12 << 4) | (c0[full] & 15)
    # 2. THE LAKE SIDE straight down: dry cells between the deck's edge and the water (only where water lies out there)
    lake = (Ul > kHalf) & (Ul <= kLakeReach) & (S > 0) & (S < Ltot) & ~water & (h0 > lakeLvl - 0.5)
    from scipy import ndimage
    if water.any():
        jj, ii = ndimage.distance_transform_edt(~water, return_distances=False, return_indices=True)
        wb = c0[jj, ii]
    else:
        wb = c0
    # (only lumps that are part of the dam's lake-side strip, not the abutments' banks: under 6 m over the water)
    lake &= h0 < lakeLvl + 6.0
    h1[lake] = lakeLvl
    c1[lake] = wb[lake]
    # 3. THE DOWNSTREAM FACE smoothed along the arch: face cells (under the deck) within kFaceM of the deck's edge
    face = (Ul < -kHalf) & (Ul >= -kHalf - kFaceM) & (S > 0) & (S < Ltot) & (h0 < H - 0.5) & ~water
    fj, fi = np.nonzero(face)
    fs, fu, fh = S[face], Ul[face], h0[face]
    sm = np.empty_like(fh)
    order = np.argsort(fs)
    fs_o = fs[order]
    for k in range(len(fh)):
        a = np.searchsorted(fs_o, fs[k] - 3 * kSigmaS)
        b = np.searchsorted(fs_o, fs[k] + 3 * kSigmaS)
        idx = order[a:b]
        m = np.abs(fu[idx] - fu[k]) < 0.75
        idx = idx[m]
        w = np.exp(-0.5 * ((fs[idx] - fs[k]) / kSigmaS) ** 2)
        sm[k] = float((fh[idx] * w).sum() / w.sum())
    h1[fj, fi] = np.minimum(sm, H - 0.3)
    ch = np.abs(h1 - h0) > 1e-4
    cc = c1 != c0
    log('dam_road: deck %d cells (%d paved), lake side %d cells to the lake, face %d cells smoothed (moved median %.2f m, max %.1f m)' % (
        int(deck.sum()), int(full.sum()), int(lake.sum()), int(face.sum()),
        float(np.median(np.abs(h1 - h0)[face])) if face.any() else 0.0, float(np.abs(h1 - h0)[face].max()) if face.any() else 0.0))
    return dict(x0=x0, z0=z0, h0=h0, h1=h1, c0=c0, c1=c1, mask=ch | cc, deck=deck, H=H, line=line)


def preview(p, path):
    from PIL import Image
    def shade(h):
        gz, gx = np.gradient(h)
        n = np.stack([-gx, np.ones_like(h), -gz], -1)
        n /= np.linalg.norm(n, axis=-1, keepdims=True)
        l = np.array([-0.5, 0.7, -0.5]); l /= np.linalg.norm(l)
        v = np.clip((n * l).sum(-1), 0, 1)
        return v
    def img(h, c):
        v = shade(h)
        rgb = np.stack([v, v, v], -1) * 220
        w = (c >> 4) == 5
        rgb[w] = (40, 90, 130)
        r = (c >> 4) == 12
        rgb[r] = rgb[r] * 0.5 + np.array([60, 60, 60]) * 0.5
        return rgb.astype(np.uint8)
    a, b = img(p['h0'], p['c0']), img(p['h1'], p['c1'])
    out = np.concatenate([a, np.full((a.shape[0], 6, 3), 255, np.uint8), b], 1)
    im = Image.fromarray(out)
    im = im.resize((im.width * 2, im.height * 2), Image.NEAREST)
    im.save(path)
    log('preview -> %s' % path)


def retile():
    r = subprocess.run([os.path.join(TOOLS, 'vbtiles.exe'), BAKE + '.vbdem', BAKE + '.vbcov', BAKE + '.vbtile.part'],
                       capture_output=True, text=True)
    log('vbtiles exit %d %s' % (r.returncode, (r.stdout.strip().splitlines() or [''])[-1]))
    if r.returncode:
        sys.exit(r.stderr[-2000:])
    os.replace(BAKE + '.vbtile.part', BAKE + '.vbtile')


def apply(p):
    if game_running():
        sys.exit('dam_road: the game is running -- it streams this map from the .vbtile this rewrites. Close it first.')
    if os.path.exists(UNDO):
        sys.exit('dam_road: already applied (%s) -- --undo first to run it again' % UNDO)
    jj, ii = np.nonzero(p['mask'])
    gj, gi = jj + p['z0'], ii + p['x0']
    np.savez(UNDO, j=gj, i=gi, h=p['h0'][jj, ii].astype(np.float32), c=p['c0'][jj, ii])
    dem = np.memmap(BAKE + '.vbdem', np.float32, 'r+', 104, (W, W))
    cov = np.memmap(BAKE + '.vbcov', np.uint8, 'r+', 210, (2, W, W))
    dem[gj, gi] = p['h1'][jj, ii].astype(np.float32)
    cov[0, gj, gi] = p['c1'][jj, ii]
    dem.flush(); cov.flush()
    del dem, cov
    log('dam_road: %d cells written' % len(gj))
    # plants on the deck: out (trees/shrubs in the map's frame, boulders in WORLD m)
    deckF = set((p['z0'] + np.nonzero(p['deck'])[0]).astype(np.int64) * W + (p['x0'] + np.nonzero(p['deck'])[1]))
    for ext, stride, offset in (('.vbtrees', 4, 0.0), ('.vbshrubs', 4, 0.0), ('.vbboulders', 8, W / 2)):
        path = BAKE + ext
        if not os.path.exists(path):
            continue
        b, a = load_pts(path, stride)
        f = np.floor(a[:, 1] + offset).astype(np.int64) * W + np.floor(a[:, 0] + offset).astype(np.int64)
        on = np.array([v in deckF for v in f]) if len(f) < 2_000_000 else np.isin(f, np.fromiter(deckF, np.int64))
        if not on.any():
            continue
        shutil.copyfile(path, path + '.before-damroad')
        k = a[~on]
        with open(path + '.part', 'wb') as fo:
            fo.write(b[:8] + struct.pack('<i', len(k)) + k.tobytes())
        os.replace(path + '.part', path)
        log('  %s: %d off the deck' % (ext, int(on.sum())))
    retile()


def undo():
    if game_running():
        sys.exit('dam_road: the game is running -- close it first.')
    with np.load(UNDO) as u:
        j, i, h, c = u['j'], u['i'], u['h'], u['c']
    dem = np.memmap(BAKE + '.vbdem', np.float32, 'r+', 104, (W, W))
    cov = np.memmap(BAKE + '.vbcov', np.uint8, 'r+', 210, (2, W, W))
    dem[j, i] = h
    cov[0, j, i] = c
    dem.flush(); cov.flush()
    del dem, cov
    for ext in ('.vbtrees', '.vbshrubs', '.vbboulders'):
        if os.path.exists(BAKE + ext + '.before-damroad'):
            os.replace(BAKE + ext + '.before-damroad', BAKE + ext)
    os.remove(UNDO)
    log('dam_road: undone (%d cells back)' % len(j))
    retile()


if __name__ == '__main__':
    if '--undo' in sys.argv:
        undo()
        sys.exit(0)
    pl = plan()
    if '--preview' in sys.argv:
        preview(pl, sys.argv[sys.argv.index('--preview') + 1])
    if '--dry-run' not in sys.argv:
        apply(pl)
