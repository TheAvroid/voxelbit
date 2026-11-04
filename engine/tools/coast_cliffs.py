"""THE SEA CLIFFS GIVEN THEIR ANGLES (user 2026-11-04, Big Sur: "I want the cliffs to have more character to them. more
angles", with photographs of McWay Cove and the Julia Pfeiffer Burns coast -- broken grey and tan rock in planes and
ledges, jagged headlands, rock to the waterline).

    python tools/coast_cliffs.py --place bigsur --km 10

The 1 m bare-earth DEM is the lidar's ground, gridded and smoothed: a sea cliff comes out as a steep RAMP. This carves
it into FACETS -- every cell of a steep coastal face takes the plane of its nearest of a jittered lattice of points
(each its own tilt and offset), so the face breaks into flat planes meeting at sharp edges, at two sizes (~7 m blocks,
~2.5 m chips over them), the way jointed rock fractures. Only where it is steep (from ~30 deg, full past ~50) and near
the sea (inside 250 m, full inside 150 m): the cliff tops, the beaches, the meadows and every gentle slope are the
survey's to the centimetre. Up to +-2.5 m, never down to the water. The bare faces (NDVI under ~0.3, or steeper than
55 deg whatever grows on them) take the ROCK cover (class 3), so they read as stone, not as the scrub's green.
Run AFTER coast_sea (it reads the sea from it); the tiles are packed again. Originals: bake/pre_cliffs/.
This is procedural detail on the real cliffs (the scan cannot resolve finer than its 1 m ground), not new data.
"""
import os, shutil, subprocess, sys, time
import numpy as np
from scipy import ndimage
from scipy.spatial import cKDTree

TOOLS = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, TOOLS)
from places import P

KM = int(sys.argv[sys.argv.index('--km') + 1]) if '--km' in sys.argv else P['km']
W = KM * 1000
BAKE = P['dir'] + '/bake/%s%d' % (P['prefix'], KM)
KEEP = P['dir'] + '/bake/pre_cliffs'
WATER_BYTE = 80
ROCK = 3
AMP = 2.5                     # m, the facets' reach
NEAR_FULL, NEAR_OFF = 150.0, 250.0
S0, S1 = np.tan(np.radians(30.0)), np.tan(np.radians(50.0))
BARE_NDVI = 128 + 38          # NDVI byte (~0.3): under this a face is bare rock
ROCK_SLOPE = np.tan(np.radians(55.0))


def log(m):
    print('[%s] %s' % (time.strftime('%H:%M'), m), flush=True)


def smooth01(x, a, b):
    t = np.clip((x - a) / (b - a), 0.0, 1.0)
    return t * t * (3.0 - 2.0 * t)


def u01(ix, iz, salt):
    """A lattice point's own random number, 0..1 -- hashed from its whole-block index, so every strip sees the same."""
    h = (ix.astype(np.uint64) * np.uint64(73856093)) ^ (iz.astype(np.uint64) * np.uint64(19349663)) ^ np.uint64(salt * 83492791)
    h ^= h >> np.uint64(13)
    h *= np.uint64(0x5BD1E995)
    h ^= h >> np.uint64(15)
    return (h & np.uint64(0xFFFFFF)).astype(np.float64) / float(0xFFFFFF)


def facets(xs, zs, spacing, seed):
    """Each (x, z) the height of its nearest lattice point's plane: flat facets, sharp edges, about -1..1. The lattice
    is the whole block's (anchored at 0, 0), each point jittered and tilted by its own hash."""
    ix0, ix1 = int(np.floor(xs.min() / spacing)) - 1, int(np.floor(xs.max() / spacing)) + 2
    iz0, iz1 = int(np.floor(zs.min() / spacing)) - 1, int(np.floor(zs.max() / spacing)) + 2
    IX, IZ = np.meshgrid(np.arange(ix0, ix1), np.arange(iz0, iz1))
    IX, IZ = IX.ravel(), IZ.ravel()
    PX = (IX + 0.5 + 0.9 * (u01(IX, IZ, seed) - 0.5)) * spacing
    PZ = (IZ + 0.5 + 0.9 * (u01(IX, IZ, seed + 1) - 0.5)) * spacing
    tilt_x = 1.1 * (u01(IX, IZ, seed + 2) - 0.5)
    tilt_z = 1.1 * (u01(IX, IZ, seed + 3) - 0.5)
    off = 1.2 * (u01(IX, IZ, seed + 4) - 0.5)
    _, k = cKDTree(np.stack([PX, PZ], 1)).query(np.stack([xs, zs], 1))
    return off[k] + (tilt_x[k] * (xs - PX[k]) + tilt_z[k] * (zs - PZ[k])) / spacing


def main():
    os.makedirs(KEEP, exist_ok=True)
    for ext in ('.vbdem', '.vbcov', '.vbndvi'):
        dst = os.path.join(KEEP, os.path.basename(BAKE) + ext)
        if '--again' in sys.argv and os.path.exists(dst):   # (re-carved from the uncarved ground kept last time)
            shutil.copyfile(dst, BAKE + ext + '.part')
            os.replace(BAKE + ext + '.part', BAKE + ext)
        else:   # (the ground as coast_sea left it -- kept fresh each run, so a sea re-run is never undone by it)
            shutil.copyfile(BAKE + ext, dst)
    level = float(open(BAKE + '.sea.done').read().split()[0])
    dem = np.memmap(BAKE + '.vbdem', np.float32, 'r+', 104, (W, W))
    cov = np.memmap(BAKE + '.vbcov', np.uint8, 'r+', 210, (2, W, W))
    ndv = np.memmap(BAKE + '.vbndvi', np.uint8, 'r', 16, (W, W))
    # the sea, at 2 m, and how far from it
    sea2 = np.asarray(cov[0, ::2, ::2]) == WATER_BYTE
    sea2 &= np.abs(np.asarray(dem[::2, ::2]) - level) < 0.05
    dist2 = ndimage.distance_transform_edt(~sea2) * 2.0
    del sea2
    near_any = dist2 < NEAR_OFF
    rows = np.nonzero(near_any.any(axis=1))[0]
    if rows.size == 0:
        log('no sea near any ground -- nothing to carve')
        return
    STRIP = 1000
    moved = rocked = 0
    big = 0.0
    for j0 in range(int(rows.min()) * 2, min(W, int(rows.max()) * 2 + 2), STRIP):
        j1 = min(W, j0 + STRIP)
        a0, a1 = max(0, j0 - 2), min(W, j1 + 2)
        d = np.array(dem[a0:a1])
        gz, gx = np.gradient(d)
        slope = np.hypot(gx, gz)[j0 - a0:j1 - a0]
        d = d[j0 - a0:j1 - a0]
        dist = np.repeat(np.repeat(dist2[j0 // 2:(j1 + 1) // 2], 2, axis=0), 2, axis=1)[:j1 - j0, :W]
        w = smooth01(slope, S0, S1) * (1.0 - smooth01(dist, NEAR_FULL, NEAR_OFF))
        c0 = np.array(cov[0, j0:j1])
        land = c0 != WATER_BYTE
        w *= land
        m = w > 0.02
        if not m.any():
            continue
        jj, ii = np.nonzero(m)
        xs, zs = ii.astype(np.float64), (jj + j0).astype(np.float64)
        f = 0.75 * facets(xs, zs, 7.0, 1103) + 0.35 * facets(xs, zs, 2.5, 1109)
        delta = (AMP * w[m] * f).astype(np.float32)
        nd = d[m] + delta
        nd = np.maximum(nd, level + 0.3)   # (never down to the water)
        big = max(big, float(np.abs(nd - d[m]).max()))
        d[m] = nd
        dem[j0:j1] = d
        moved += int(m.sum())
        # the bare faces: rock
        nb = np.asarray(ndv[j0:j1])
        rk = land & (w > 0.25) & ((nb < BARE_NDVI) | (slope > ROCK_SLOPE))
        c0[rk] = np.uint8(ROCK << 4) | (c0[rk] & 15)
        cov[0, j0:j1] = c0
        rocked += int(rk.sum())
    dem.flush(), cov.flush()
    log('cliffs: %.3f km2 of coastal faces carved into facets (up to %.1f m), %.3f km2 made rock' %
        (moved / 1e6, big, rocked / 1e6))
    log('the ground now %.1f .. %.1f m' % dem_range(BAKE + '.vbdem', W))
    if os.path.exists(BAKE + '.vbtile'):
        os.remove(BAKE + '.vbtile')   # (never written through a hard link: a published map shares it)
    r = subprocess.run([os.path.join(TOOLS, 'vbtiles.exe'), BAKE + '.vbdem', BAKE + '.vbcov', BAKE + '.vbtile'],
                       capture_output=True, text=True)
    log('vbtiles exit %d %s' % (r.returncode, (r.stdout.strip().splitlines() or [''])[-1]))
    if r.returncode:
        sys.exit(1)
    open(BAKE + '.cliffs.done', 'w').write('%.3f km2\n' % (moved / 1e6))
    log('done')


def dem_range(path, W):
    import struct
    d = np.memmap(path, np.float32, 'r', 104, (W, W))
    lo, hi = 1e9, -1e9
    for j0 in range(0, W, 2000):
        a = np.asarray(d[j0:j0 + 2000])
        lo, hi = min(lo, float(a.min())), max(hi, float(a.max()))
    del d
    with open(path, 'r+b') as f:
        f.seek(64)
        f.write(struct.pack('<2f', lo, hi))
    return lo, hi


if __name__ == '__main__':
    main()
