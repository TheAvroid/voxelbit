"""A CITY'S BUILDINGS FROM ITS LIDAR (user 2026-11-04: "give me a 10kmx10km lidar scanned map of new york city" ->
"keep the buildings"): every roof the survey saw stood up as solid ground at its real height.

    python tools/city_buildings.py --place nyc --km 10

What each window kept before its points went (tools/tahoe100_lidar.py keep_buildings): surface.npz, the highest return
that is not ground, water or noise in every 1 m cell, in 10 cm over the window's ground; buildings.npy, its class-6
(building) returns. A cell is a BUILDING's where
  * the survey classed a building return in it, or
  * the surface stands 3 m or more over the ground and the photograph is not green there (NDVI under ~0.15: not a
    tree's crown) -- the 2014 New York survey's roofs, whatever their class
and is not on water or on ground at the water's level (a bridge's deck over the rivers stays air). The mask is closed
(2 m: a roof's gaps), opened (1 m: poles, wires, cranes' booms) and blobs under 12 m2 dropped. Its height: ground +
the surface (3 x 3 median on the roof; a closed gap takes its neighbours' highest). The block's ground there = the roof
(a heightfield: walls straight down, no overhangs, no insides), its cover ROCK (class 3: the stone family -- grey
masonry and concrete), its NDVI bare; every tree and shrub on a roof dropped; the tiles packed again.
The originals are kept in bake/pre_city/.
"""
import glob, os, shutil, struct, subprocess, sys, time
import numpy as np
from scipy import ndimage

TOOLS = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, TOOLS)
from places import P

KM = int(sys.argv[sys.argv.index('--km') + 1]) if '--km' in sys.argv else P['km']
W = KM * 1000
E0, N1 = float(P['ce']) - W / 2, float(P['cn']) + W / 2
BAKE = P['dir'] + '/bake/%s%d' % (P['prefix'], KM)
KEEP = P['dir'] + '/bake/pre_city'
ROCK_BYTE = 3 << 4
BARE_NDVI = 120
MIN_H = 3.0           # m over the ground: a roof (a parked truck, a wall, a fence are lower)
GREEN = 128 + 19      # NDVI byte over this (~0.15): a crown, not a roof


def log(m):
    print('[%s] %s' % (time.strftime('%H:%M'), m), flush=True)


def keep(ext):
    os.makedirs(KEEP, exist_ok=True)
    dst = os.path.join(KEEP, os.path.basename(BAKE) + ext)
    if os.path.exists(BAKE + ext) and not os.path.exists(dst):
        shutil.copyfile(BAKE + ext, dst)


def main():
    surf = np.zeros((W, W), np.uint16)    # dm over the ground
    cls6 = np.zeros((W, W), bool)
    wins = sorted(glob.glob(P['dir'] + '/trees/win_*'))
    for wd in wins:
        sp = os.path.join(wd, 'surface.npz')
        if os.path.exists(sp):
            z = np.load(sp)
            h, e0w, n1w = z['h'], float(z['e0']), float(z['n1'])
            i0, j0 = int(round(e0w - E0)), int(round(N1 - n1w))
            hh, ww = h.shape
            ja, jb, ia, ib = max(0, j0), min(W, j0 + hh), max(0, i0), min(W, i0 + ww)
            if ja < jb and ia < ib:
                np.maximum(surf[ja:jb, ia:ib], h[ja - j0:jb - j0, ia - i0:ib - i0], out=surf[ja:jb, ia:ib])
        bp = os.path.join(wd, 'buildings.npy')
        if os.path.exists(bp):
            a = np.load(bp, mmap_mode='r')
            for k0 in range(0, len(a), 20_000_000):
                b = np.asarray(a[k0:k0 + 20_000_000])
                i = np.floor(b[:, 0]).astype(np.int64)
                j = np.floor(b[:, 1]).astype(np.int64)
                ok = (i >= 0) & (j >= 0) & (i < W) & (j < W)
                cls6[j[ok], i[ok]] = True
        log('%s: surface + %s' % (os.path.basename(wd), 'building returns' if os.path.exists(bp) else 'no building file'))
    log('class-6 cells: %.2f km2; surface over %.0f m: %.2f km2' % (cls6.sum() / 1e6, MIN_H, (surf >= MIN_H * 10).sum() / 1e6))
    for ext in ('.vbdem', '.vbcov', '.vbndvi', '.vbtrees', '.vbshrubs', '.vbtile'):
        keep(ext)
    dem = np.memmap(BAKE + '.vbdem', np.float32, 'r+', 104, (W, W))
    cov = np.memmap(BAKE + '.vbcov', np.uint8, 'r+', 210, (2, W, W))
    ndv = np.memmap(BAKE + '.vbndvi', np.uint8, 'r+', 16, (W, W))
    level = float(open(BAKE + '.sea.done').read().split()[0]) if os.path.exists(BAKE + '.sea.done') else 0.0
    # the mask
    foot = cls6.copy()
    for j0 in range(0, W, 2000):
        s = slice(j0, j0 + 2000)
        tall = surf[s] >= int(MIN_H * 10)
        notgreen = np.asarray(ndv[s]) <= GREEN
        dry = ((np.asarray(cov[0, s]) >> 4) != 5) & (np.asarray(dem[s]) > level + 1.5)
        foot[s] = (foot[s] | (tall & notgreen)) & dry
    del cls6
    foot = ndimage.binary_closing(foot, structure=np.ones((5, 5), bool))
    foot = ndimage.binary_opening(foot, structure=np.ones((3, 3), bool))
    lab, n = ndimage.label(foot)
    sizes = np.bincount(lab.ravel())
    small = sizes < 12
    small[0] = False
    foot &= ~small[lab]
    del lab
    log('buildings: %.2f km2 of roofs, %d blobs' % (foot.sum() / 1e6, int((sizes >= 12).sum()) - 1))
    # the roof heights: a 3 x 3 median on the roof, the closed gaps their neighbours' highest
    hm = np.zeros((W, W), np.float32)
    for j0 in range(0, W, 2000):
        a0, a1 = max(0, j0 - 4), min(W, j0 + 2004)
        sv = surf[a0:a1].astype(np.float32) * 0.1
        med = ndimage.median_filter(sv, size=3)
        top = ndimage.grey_dilation(sv, size=(5, 5))
        r = np.where(med >= MIN_H, med, top)[j0 - a0:j0 - a0 + min(2000, W - j0)]
        hm[j0:j0 + 2000] = r
    del surf
    tallest = 0.0
    for j0 in range(0, W, 2000):
        s = slice(j0, j0 + 2000)
        f = foot[s] & (hm[s] >= MIN_H * 0.5)
        if not f.any():
            continue
        d = np.array(dem[s]); d[f] = d[f] + hm[s][f]; dem[s] = d
        tallest = max(tallest, float(hm[s][f].max()))
        c0 = np.array(cov[0, s]); c0[f] = np.uint8(ROCK_BYTE) | (c0[f] & 15); cov[0, s] = c0
        nd = np.array(ndv[s]); nd[f] = BARE_NDVI; ndv[s] = nd
    # THE STREETS PAVED (user 2026-11-04, the first Times Square shot: 7th Avenue was a meadow of grass and dirt -- the
    # photograph's classes read asphalt as bare soil or dry meadow): every ground cell that is not a roof, not water and
    # not green in the photograph (NDVI byte <= GREEN: the parks, lawns and street trees' crowns stay theirs) is the
    # stone family too -- grey asphalt, concrete and sidewalk
    paved = 0
    for j0 in range(0, W, 2000):
        s = slice(j0, j0 + 2000)
        c0 = np.array(cov[0, s])
        nb = np.asarray(ndv[s])
        p = ~foot[s] & ((c0 >> 4) != 5) & ((c0 >> 4) != 3) & (nb <= GREEN)
        if p.any():
            c0[p] = np.uint8(ROCK_BYTE) | (c0[p] & 15)
            cov[0, s] = c0
            paved += int(p.sum())
    dem.flush(), cov.flush(), ndv.flush()
    log('streets paved: %.2f km2' % (paved / 1e6))
    log('roofs written into the ground (the tallest %.0f m over its street)' % tallest)
    log('the ground now %.1f .. %.1f m' % dem_range(BAKE + '.vbdem', W))
    # every tree and shrub on a roof
    for ext in ('.vbtrees', '.vbshrubs'):
        b = open(BAKE + ext, 'rb').read()
        nrec = struct.unpack('<i', b[8:12])[0]
        a = np.frombuffer(b[12:12 + 16 * nrec], np.float32).reshape(nrec, 4)
        x = np.clip(a[:, 0].astype(np.int64), 0, W - 1)
        z = np.clip(a[:, 1].astype(np.int64), 0, W - 1)
        on = foot[z, x]
        kept = a[~on]
        with open(BAKE + ext + '.part', 'wb') as f:
            f.write(b[:8] + struct.pack('<i', len(kept)) + kept.tobytes() + b[12 + 16 * nrec:])
        os.replace(BAKE + ext + '.part', BAKE + ext)
        log('%s: %d on roofs dropped, %d kept' % (ext, int(on.sum()), len(kept)))
    if os.path.exists(BAKE + '.vbtile'):
        os.remove(BAKE + '.vbtile')   # (never written through a hard link: a published map shares it)
    r = subprocess.run([os.path.join(TOOLS, 'vbtiles.exe'), BAKE + '.vbdem', BAKE + '.vbcov', BAKE + '.vbtile'],
                       capture_output=True, text=True)
    log('vbtiles exit %d %s' % (r.returncode, (r.stdout.strip().splitlines() or [''])[-1]))
    if r.returncode:
        sys.exit(1)
    open(BAKE + '.city.done', 'w').write('%.2f km2\n' % (foot.sum() / 1e6))
    log('done')


def dem_range(path, W):
    """The .vbdem header's ground range (bytes 64..72: lo, hi) made to hold what was written -- vbtiles reads it."""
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
