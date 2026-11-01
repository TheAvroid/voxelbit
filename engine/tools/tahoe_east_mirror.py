"""THE EAST'S MOUNTAINS (user 2026-10-31: "on the east. make it have mountains like the rest of the pine forest. not flat
like it currently is").

The east -- the desert tools/tahoe_desert_east.py laid past the Carson Range crest (LANDFIRE 7109 and the oasis 9901 on
the species grid; the Sonoran granite and scrub codes east of world x 3 km) -- takes the WEST's real ground and everything
on it, turned a half turn round the map's middle (world x, z -> -x, -z: the Crystal Range, Desolation, the Rubicon and
the west slope, upside down -- a half turn hides the copy better than a mirror). One move for all of it, so it all still
agrees -- the vegetation-from-lidar rule: no scatter, every tree, shrub, rock, boulder, lake and cave as the lidar and
the survey have them, only somewhere else:
  * the GROUND: the west's heights over HEIGHT_BAND m in from the desert's edge, mixed smoothly with the east's own
    (no cliff at the crest);
  * the COVER (class, the photograph's colour, the shore plane), the TREES and SHRUBS, the OUTCROPS (tools/rockmirror),
    the BOULDERS, the CAVES and the SPECIES: each point the west's or its own in noise patches over MIX_BAND m in from
    the desert's edge, all the west's past it;
  * inside the height band (the ground there is neither side's): no lake (its water a forest floor, the west's beach sand
    too) and no tree or shrub on ground steeper than 38 deg.
The place's `desert 0` turns the cactus biome off.

    py -3 tools/tahoe_east_mirror.py --src tahoe80X --dst tahoe80E [--base tahoe80]

Writes <dst>.vbdem/.vbcov/.vbtrees/.vbshrubs/.vboutcrops/.vbboulders/.vbcavesites/.vbevt/.vbplace; the lake bed is a hard
link. No tiles: tools/island_coast.py runs on it next (or vbtiles).
"""
import os, shutil, struct, subprocess, sys, time
import numpy as np
from scipy import ndimage

TOOLS = os.path.dirname(os.path.abspath(__file__))
DEM_DIR = 'C:/voxelbit/engine/assets/dem'


def arg(name, default=None):
    return sys.argv[sys.argv.index(name) + 1] if name in sys.argv else default


SRC = '%s/%s' % (DEM_DIR, arg('--src', 'tahoe80X'))
DST = '%s/%s' % (DEM_DIR, arg('--dst', 'tahoe80E'))
BASE = '%s/%s' % (DEM_DIR, arg('--base', 'tahoe80'))
DEM_HDR, COV_HDR, EVT_HDR = 104, 210, 28
HEIGHT_BAND = 3000.0   # the ground eases from the east's own to the west's over this, in from the desert's edge
MIX_BAND = 600.0       # everything on it mixes in patches over this
EAST_X = 3000.0
DESERT = (7109, 9901)
DESERT_EAST = (7090, 7091)
MAX_GRAD = np.tan(np.radians(38.0))
STRIP = 200


def log(m):
    print('[%s] %s' % (time.strftime('%H:%M:%S'), m), flush=True)


def width(p):
    return struct.unpack('<i', open(p, 'rb').read(12)[8:12])[0]


W = width(SRC + '.vbdem')
H = W / 2.0


def noise(x, z):
    """0..1, patches of 10..100 m (tools/rockmirror.cpp's, the same numbers)."""
    n = 0.5 + 0.25 * np.sin(x / 83.0 + 1.1) * np.cos(z / 71.0 + 0.3) + 0.15 * np.sin((x - z) / 37.0 + 2.0) \
        + 0.1 * np.sin(x / 13.1) * np.sin(z / 11.7)
    return np.clip(n, 0.0, 1.0)


class Evt:
    def __init__(self, path):
        b = open(path, 'rb').read()
        self.head = b[:EVT_HDR]
        self.w, self.h = struct.unpack('<2i', b[8:16])
        self.x0, self.z0, self.cell = struct.unpack('<3f', b[16:28])
        self.g = np.frombuffer(b[EVT_HDR:], np.int16).reshape(self.h, self.w).copy()

    def at(self, x, z):
        i = np.clip(np.floor((x - self.x0) / self.cell).astype(np.int64), 0, self.w - 1)
        j = np.clip(np.floor((z - self.z0) / self.cell).astype(np.int64), 0, self.h - 1)
        return self.g[j, i]

    def sample(self, grid, x, z):
        return ndimage.map_coordinates(grid, [(z - self.z0) / self.cell - 0.5, (x - self.x0) / self.cell - 0.5], order=1,
                                       mode='constant', cval=0.0)


def smooth(t):
    t = np.clip(t, 0.0, 1.0)
    return t * t * (3 - 2 * t)


def weights(ev):
    xs = ev.x0 + (np.arange(ev.w) + 0.5) * ev.cell
    zs = ev.z0 + (np.arange(ev.h) + 0.5) * ev.cell
    inmap = (np.abs(xs)[None, :] < H) & (np.abs(zs)[:, None] < H)
    M = (np.isin(ev.g, DESERT) | (np.isin(ev.g, DESERT_EAST) & (xs[None, :] > EAST_X))) & inmap
    dist = ndimage.distance_transform_edt(M | ~inmap) * ev.cell   # (the map's edge is no desert edge)
    wh = np.where(M, smooth(dist / HEIGHT_BAND), 0.0).astype(np.float32)
    wv = np.where(M, smooth(dist / MIX_BAND), 0.0).astype(np.float32)
    js, is_ = np.where(M)
    box = (max(0, int(ev.x0 + is_.min() * ev.cell + H) - 60), min(W, int(ev.x0 + (is_.max() + 1) * ev.cell + H) + 60),
           max(0, int(ev.z0 + js.min() * ev.cell + H) - 60), min(W, int(ev.z0 + (js.max() + 1) * ev.cell + H) + 60))
    log('the east: %.0f km2 (block x %d..%d, z %d..%d)' % (M.sum() * ev.cell ** 2 / 1e6, *box))
    with open(DST + '.vbwgt', 'wb') as f:   # (tools/rockmirror's)
        f.write(b'VBWGT1\0\0' + struct.pack('<2i3f', ev.w, ev.h, ev.x0, ev.z0, ev.cell) + wv.tobytes())
    return M, wh, wv, box


def ground(ev, wh, wv, box):
    """The heights, the cover: strip by strip, the west's read turned (block row r, col c <- W-1-r, W-1-c)."""
    t0 = time.time()
    for ext in ('.vbdem', '.vbcov'):
        shutil.copyfile(SRC + ext, DST + ext + '.part')
    log('ground: copied (%.0f s)' % (time.time() - t0))
    sdem = np.memmap(SRC + '.vbdem', np.float32, 'r', DEM_HDR, (W, W))
    scov = np.memmap(SRC + '.vbcov', np.uint8, 'r', COV_HDR, (2, W, W))
    dem = np.memmap(DST + '.vbdem.part', np.float32, 'r+', DEM_HDR, (W, W))
    cov = np.memmap(DST + '.vbcov.part', np.uint8, 'r+', COV_HDR, (2, W, W))
    c0, c1, r0_, r1_ = box
    wx = np.arange(c0, c1) - H + 0.5
    lakes_gone = taken = 0
    for r0 in range(r0_, r1_, STRIP):
        r1 = min(r1_, r0 + STRIP)
        wz = np.arange(r0, r1) - H + 0.5
        X = np.broadcast_to(wx[None, :], (r1 - r0, c1 - c0)).ravel()
        Z = np.broadcast_to(wz[:, None], (r1 - r0, c1 - c0)).ravel()
        a = ev.sample(wh, X, Z).reshape(r1 - r0, c1 - c0)
        b = ev.sample(wv, X, Z).reshape(r1 - r0, c1 - c0)
        if not (a > 0).any() and not (b > 0).any():
            continue
        # the west's, turned
        h_w = np.array(sdem[W - r1:W - r0, W - c1:W - c0])[::-1, ::-1]
        k0_w = np.array(scov[0, W - r1:W - r0, W - c1:W - c0])[::-1, ::-1]
        k1_w = np.array(scov[1, W - r1:W - r0, W - c1:W - c0])[::-1, ::-1]
        h = np.array(dem[r0:r1, c0:c1])
        k0 = np.array(cov[0, r0:r1, c0:c1])
        k1 = np.array(cov[1, r0:r1, c0:c1])
        h = np.where(a > 0, h * (1 - a) + h_w * a, h).astype(np.float32)
        take = (noise(X, Z).reshape(a.shape) < b)
        cls = k0 >> 4
        k0 = np.where((b > 0) & np.isin(cls, (10, 11)), (6 << 4) | (k0 & 15), k0)   # (the east's desert floor left: meadow)
        k0 = np.where(take, k0_w, k0)
        k1 = np.where(take, k1_w, k1)
        # in the height band the ground is neither side's: no lake, no lake sand
        band = (a > 0) & (a < 0.999)
        wet = band & np.isin(k0 >> 4, (5, 9))
        k0 = np.where(wet, (1 << 4) | (k0 & 15), k0)
        k1 = np.where(wet, 0, k1)
        lakes_gone += int(wet.sum())
        taken += int(take.sum())
        dem[r0:r1, c0:c1] = h
        cov[0, r0:r1, c0:c1] = k0.astype(np.uint8)
        cov[1, r0:r1, c0:c1] = k1.astype(np.uint8)
        if (r0 - r0_) % 10000 < STRIP:
            log('ground: row %d km' % (r0 // 1000))
    dem.flush(), cov.flush()
    lo, hi = float('inf'), float('-inf')
    for r0 in range(0, W, 2000):
        s = np.array(dem[r0:r0 + 2000])
        lo, hi = min(lo, float(s.min())), max(hi, float(s.max()))
    del dem, cov
    with open(DST + '.vbdem.part', 'r+b') as f:
        f.seek(64); f.write(struct.pack('<2f', lo, hi))
    for ext in ('.vbdem', '.vbcov'):
        os.replace(DST + ext + '.part', DST + ext)
    log('ground: %.0f km2 laid from the west, %d m2 of water/sand in the height band made forest floor, heights %.1f .. %.1f '
        '(%.0f min)' % (taken / 1e6, lakes_gone, lo, hi, (time.time() - t0) / 60))


def mixed(ev, wv, x, z):
    """The points (world) that take the west's: noise under the mix weight."""
    out = np.zeros(len(x), bool)
    for a in range(0, len(x), 4000000):
        s = slice(a, a + 4000000)
        out[s] = noise(x[s], z[s]) < ev.sample(wv, x[s], z[s])
    return out


def plants(ev, wh, wv, ext):
    b = open(SRC + ext, 'rb').read()
    n = struct.unpack('<i', b[8:12])[0]
    rec = np.frombuffer(b[12:12 + 16 * n], np.float32).reshape(n, 4)
    x = rec[:, 0].astype(np.float64) - H
    z = rec[:, 1].astype(np.float64) - H
    own = rec[~mixed(ev, wv, x, z)]
    west = rec[mixed(ev, wv, -x, -z)].copy()
    west[:, 0] = W - west[:, 0]
    west[:, 1] = W - west[:, 1]
    allr = np.concatenate([own, west])
    # the height band's: off water and sand, off the steep
    x = allr[:, 0].astype(np.float64) - H
    z = allr[:, 1].astype(np.float64) - H
    a = np.zeros(len(allr), np.float32)
    for i in range(0, len(allr), 4000000):
        a[i:i + 4000000] = ev.sample(wh, x[i:i + 4000000], z[i:i + 4000000])
    q = np.where((a > 0) & (a < 0.999))[0]
    bad = np.zeros(len(allr), bool)
    if len(q):
        dem = np.memmap(DST + '.vbdem', np.float32, 'r', DEM_HDR, (W, W))
        cov = np.memmap(DST + '.vbcov', np.uint8, 'r', COV_HDR, (2, W, W))
        q = q[np.argsort(allr[q, 1], kind='stable')]   # (row order: the memmaps' pages)
        for i in range(0, len(q), 2000000):
            s = q[i:i + 2000000]
            c = np.clip(allr[s, 0].astype(np.int64), 2, W - 3)
            r = np.clip(allr[s, 1].astype(np.int64), 2, W - 3)
            gx = (dem[r, c + 2] - dem[r, c - 2]) / 4.0
            gz = (dem[r + 2, c] - dem[r - 2, c]) / 4.0
            bad[s] = (np.hypot(gx, gz) > MAX_GRAD) | np.isin(cov[0, r, c] >> 4, (3, 5, 9))
        del dem, cov
    allr = allr[~bad]
    with open(DST + ext + '.part', 'wb') as f:
        f.write(b[:8] + struct.pack('<i', len(allr)))
        f.write(allr.tobytes())
    os.replace(DST + ext + '.part', DST + ext)
    log('%s: %d of the east\'s own kept, %d of the west\'s laid in, %d in the height band off the steep or wet -> %d' %
        (ext, len(own), len(west), int(bad.sum()), len(allr)))


def boulders(ev, wv):
    b = open(SRC + '.vbboulders', 'rb').read()
    n = struct.unpack('<i', b[8:12])[0]
    rec = np.frombuffer(b[12:12 + 32 * n], np.float32).reshape(n, 8)
    x = rec[:, 0].astype(np.float64); z = rec[:, 1].astype(np.float64)
    own = rec[~mixed(ev, wv, x, z)]
    west = rec[mixed(ev, wv, -x, -z)].copy()
    west[:, 0] = -west[:, 0]
    west[:, 1] = -west[:, 1]   # (the heading, a half turn on, is the same line)
    out = np.concatenate([own, west])
    with open(DST + '.vbboulders.part', 'wb') as f:
        f.write(b'VBBOULD1' + struct.pack('<i', len(out)))
        f.write(out.tobytes())
    os.replace(DST + '.vbboulders.part', DST + '.vbboulders')
    log('.vbboulders: %d own, %d of the west\'s' % (len(own), len(west)))


def caves(ev, wv):
    rows = [l.split() for l in open(SRC + '.vbcavesites') if len(l.split()) >= 2]
    p = np.array([[float(r[0]), float(r[1])] for r in rows])
    own = ~mixed(ev, wv, p[:, 0], p[:, 1])
    west = mixed(ev, wv, -p[:, 0], -p[:, 1])
    out = [' '.join(r) for r, k in zip(rows, own) if k]
    for r, k in zip(rows, west):
        if k:
            t = list(r)
            t[0], t[1] = '%.1f' % -float(t[0]), '%.1f' % -float(t[1])
            for i in (2, 3):
                if len(t) > i:
                    t[i] = '%.6f' % -float(t[i])
            out.append(' '.join(t))
    with open(DST + '.vbcavesites', 'w', newline='\r\n') as f:
        f.write('\n'.join(out) + '\n')
    log('.vbcavesites: %d own, %d of the west\'s' % (int(own.sum()), int(west.sum())))


def species(ev, M, wv):
    js, is_ = np.where(M)
    x = ev.x0 + (is_ + 0.5) * ev.cell
    z = ev.z0 + (js + 0.5) * ev.cell
    g = ev.g.copy()
    g[js, is_] = ev.at(-x, -z)   # (every desert cell: the cactus codes go, the west's woods' come)
    with open(DST + '.vbevt.part', 'wb') as f:
        f.write(ev.head + g.tobytes())
    os.replace(DST + '.vbevt.part', DST + '.vbevt')
    vals, cnt = np.unique(g[js, is_], return_counts=True)
    top = sorted(zip(cnt, vals), reverse=True)[:6]
    log('.vbevt: %d cells the west\'s species (top: %s)' % (len(js), ', '.join('%d x%d' % (v, c) for c, v in top)))


def rocks():
    t0 = time.time()
    r = subprocess.run([os.path.join(TOOLS, 'rockmirror.exe'), SRC + '.vboutcrops', DST + '.vbwgt', DST + '.vboutcrops.part'],
                       capture_output=True, text=True)
    if r.returncode != 0:
        sys.exit('rockmirror failed: ' + (r.stderr or r.stdout))
    os.replace(DST + '.vboutcrops.part', DST + '.vboutcrops')
    log('%s (%.0f s)' % (r.stdout.strip().splitlines()[-1], time.time() - t0))


def links():
    for ext in ('.vbbed', '.vbbed.coarse'):
        src = SRC + ext if os.path.exists(SRC + ext) else BASE + ext
        if os.path.exists(src):
            if os.path.exists(DST + ext):
                os.remove(DST + ext)
            os.link(src, DST + ext)
            log('%s: linked' % ext)


def place():
    lines = []
    for p in (SRC + '.vbplace', BASE + '.vbplace'):
        if os.path.exists(p):
            lines = [l.rstrip('\n') for l in open(p) if not (l.split() and l.split()[0] == 'desert')]
            break
    if not lines:
        lines = ['name tahoe']
    lines.append('desert 0')
    lines.append('# east mountains: tools/tahoe_east_mirror.py --src %s (%s) -- the west\'s ground and all on it, a half '
                 'turn round the middle' % (os.path.basename(SRC), time.strftime('%Y-%m-%d')))
    with open(DST + '.vbplace', 'w', newline='\n') as f:
        f.write('\n'.join(lines) + '\n')
    log('.vbplace written (desert 0)')


def main():
    t0 = time.time()
    ev = Evt(SRC + '.vbevt' if os.path.exists(SRC + '.vbevt') else BASE + '.vbevt')
    M, wh, wv, box = weights(ev)
    rocks()
    ground(ev, wh, wv, box)
    species(ev, M, wv)
    plants(ev, wh, wv, '.vbtrees')
    plants(ev, wh, wv, '.vbshrubs')
    boulders(ev, wv)
    caves(ev, wv)
    links()
    place()
    log('done in %.0f min' % ((time.time() - t0) / 60))


if __name__ == '__main__':
    main()
