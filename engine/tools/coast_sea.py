"""THE REAL SEA ON A COAST PLACE (user 2026-11-04, Big Sur: "lets do a 10kmx10km of big sur california"): the Pacific
where the 1 m lidar DEM has no ground, at the coast's own water level.

    python tools/coast_sea.py --place bigsur --km 10 [--edge west] [--level M]

The USGS 1 m DEM stops at the shoreline (its water hydro-flattened near the shore, NO DATA beyond), and geobake fills
its holes with the neighbour to the left -- so out at sea every row carried a sea stack's height east to the coast, a
streak. This reads the DEM tiles' own no-data mask (rasterio, dem/*.tif) onto the block's 1 m grid and makes the SEA:
  1. every no-data cell connected to the --edge side (west: the Pacific), plus the hydro-flattened water touching it
     (ground within 0.15 m of the level); the level = the median of the valid ground on the sea's edge (the lidar's
     flattened shore water), unless --level
  2. those cells: ground = the level, cover = water (byte 80, the lakes'), NDVI 128, the shore byte = the distance to
     land (capped 255 -- the engine's depth where no bed was surveyed, ClipGround::waterDepthM's bowl)
  3. sand on the low land within 10-35 m of it (no more than 4 m over the water: the cliffs stay rock and scrub)
  4. every tree, shrub and rock cell in the sea (and on its sand) gone; boulders, outcrops and tiles re-made
The originals are kept in bake/pre_sea/ (hard links where the file is replaced whole, copies where it is edited).
Sea stacks stand: they have ground in the lidar, so they are land.
"""
import glob, os, shutil, struct, subprocess, sys, time
import numpy as np
from scipy import ndimage

TOOLS = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, TOOLS)
from places import P

KM = int(sys.argv[sys.argv.index('--km') + 1]) if '--km' in sys.argv else P['km']
EDGE = sys.argv[sys.argv.index('--edge') + 1] if '--edge' in sys.argv else 'west'
W = KM * 1000
E0, N1 = float(P['ce']) - W / 2, float(P['cn']) + W / 2
BAKE = P['dir'] + '/bake/%s%d' % (P['prefix'], KM)
KEEP = P['dir'] + '/bake/pre_sea'
WATER_BYTE, WATER_NDVI = 80, 128
BEACH, BEACH_NDVI = 9, 112
BEACH_MIN, BEACH_MAX, BEACH_HIGH = 10.0, 35.0, 4.0
STRIP, MARGIN = 2000, 260


def log(m):
    print('[%s] %s' % (time.strftime('%H:%M'), m), flush=True)


def valid_mask():
    """True where a 1 m DEM tile has ground (rasterio, the tiles' own no-data)."""
    import rasterio
    from rasterio.windows import from_bounds
    ok = np.zeros((W, W), bool)
    tifs = sorted(glob.glob(P['dir'] + '/dem/*.tif'))
    for t in tifs:
        with rasterio.open(t) as src:
            l, b, r, tp = src.bounds
            e0, e1, n0, n1 = max(l, E0), min(r, E0 + W), max(b, N1 - W), min(tp, N1)
            if e0 >= e1 or n0 >= n1:
                continue
            win = from_bounds(e0, n0, e1, n1, src.transform).round_offsets().round_lengths()
            m = src.read_masks(1, window=win) > 0
            a = src.read(1, window=win)
            if src.nodata is not None:
                m &= a != src.nodata
            m &= (a > -500) & (a < 9000)
            tr = src.window_transform(win)
            i0, j0 = int(round(tr.c - E0)), int(round(N1 - tr.f))
            hh, ww = m.shape
            ja, jb, ia, ib = max(0, j0), min(W, j0 + hh), max(0, i0), min(W, i0 + ww)
            ok[ja:jb, ia:ib] |= m[ja - j0:jb - j0, ia - i0:ib - i0]
        log('dem %s: %.1f%% of the block has ground so far' % (os.path.basename(t), 100.0 * ok.mean()))
    return ok


def keep(ext, copy):
    os.makedirs(KEEP, exist_ok=True)
    dst = os.path.join(KEEP, os.path.basename(BAKE) + ext)
    if os.path.exists(dst) or not os.path.exists(BAKE + ext):
        return
    if copy:
        shutil.copyfile(BAKE + ext, dst)
    else:
        os.link(BAKE + ext, dst)


def main():
    if '--again' in sys.argv:   # (made again from the originals kept the first time -- bake/pre_sea)
        for ext in ('.vbdem', '.vbcov', '.vbndvi'):
            src = os.path.join(KEEP, os.path.basename(BAKE) + ext)
            if os.path.exists(src):
                shutil.copyfile(src, BAKE + ext + '.part')
                os.replace(BAKE + ext + '.part', BAKE + ext)
        log('--again: the ground, cover and NDVI back from %s' % KEEP)
    ok = valid_mask()
    hole = ~ok
    del ok
    lab, k = ndimage.label(hole)
    # (--edge any: every edge -- New York's rivers and harbour run through the block, 2026-11-04)
    side = np.concatenate([lab[:, 0], lab[:, -1], lab[0, :], lab[-1, :]]) if EDGE == 'any' else \
        {'west': lab[:, 0], 'east': lab[:, -1], 'north': lab[0, :], 'south': lab[-1, :]}[EDGE]
    ids = np.unique(side[side > 0])
    sea0 = np.isin(lab, ids)
    del lab, hole
    log('the sea (no ground, from the %s edge): %.2f km2' % (EDGE, sea0.sum() / 1e6))
    if sea0.sum() < 0.001 * W * W:
        # (NO NO-DATA SEA -- a DEM that flattened its rivers to their surface, New York's: the photograph's WATER joined
        #  to the edge seeds it, the level its ground's median there)
        cv = np.memmap(BAKE + '.vbcov', np.uint8, 'r', 210, (2, W, W))
        wat = np.zeros((W, W), bool)
        for j0 in range(0, W, STRIP):
            wat[j0:j0 + STRIP] = (np.asarray(cv[0, j0:j0 + STRIP]) >> 4) == 5
        del cv
        lab, k = ndimage.label(wat)
        side = np.concatenate([lab[:, 0], lab[:, -1], lab[0, :], lab[-1, :]]) if EDGE == 'any' else \
            {'west': lab[:, 0], 'east': lab[:, -1], 'north': lab[0, :], 'south': lab[-1, :]}[EDGE]
        sea0 = np.isin(lab, np.unique(side[side > 0]))
        del lab, wat
        log('...none: the photograph\'s water from the %s edge instead: %.2f km2' % (EDGE, sea0.sum() / 1e6))
        if '--level' not in sys.argv:
            d0 = np.memmap(BAKE + '.vbdem', np.float32, 'r', 104, (W, W))
            v = np.asarray(d0)[sea0]
            v = v[(v > -5) & (v < 5)]
            sys.argv += ['--level', '%.3f' % (float(np.median(v)) if v.size else 0.0)]
            del d0
    for ext, cp in (('.vbdem', True), ('.vbcov', True), ('.vbndvi', True), ('.vbtrees', False), ('.vbshrubs', False),
                    ('.vbrocks', False), ('.vbboulders', False), ('.vbbshapes', False), ('.vboutcrops', False),
                    ('.vbtile', False), ('.vbmoss', False), ('.vbcavesites', False)):
        keep(ext, cp)
    # (the files made again whole are hard links to the kept originals: unlink them first, never write through a link --
    #  the tiles here, the moss and cave sites by moss_scan / cave_spread after this)
    for ext in ('.vbtile', '.vbmoss', '.vbcavesites'):
        if os.path.exists(BAKE + ext):
            os.remove(BAKE + ext)
    dem = np.memmap(BAKE + '.vbdem', np.float32, 'r+', 104, (W, W))
    cov = np.memmap(BAKE + '.vbcov', np.uint8, 'r+', 210, (2, W, W))
    ndv = np.memmap(BAKE + '.vbndvi', np.uint8, 'r+', 16, (W, W))
    # THE LEVEL: the lidar's own flattened water on the sea's edge -- the PHOTOGRAPH'S water there (user 2026-11-04, Big
    # Sur: "the ocean is artifacting"): the 25th percentile of every valid cell round the no-data sea took the beaches'
    # wet sand, 0.61 m, under the DEM's hydro-flattened sea at 1.10 m -- two waters half a metre apart, and the engine
    # drew their seam 1-2 km out as a SHORE, a turquoise ribbon of surf across the open ocean
    ring = ndimage.binary_dilation(sea0, iterations=30) & ~sea0
    if '--level' in sys.argv:
        level = float(sys.argv[sys.argv.index('--level') + 1])
    else:
        v = np.zeros(0, np.float32)
        for j0 in range(0, W, STRIP):
            r = ring[j0:j0 + STRIP]
            wcov = (np.asarray(cov[0, j0:j0 + STRIP]) >> 4) == 5
            dd = np.asarray(dem[j0:j0 + STRIP])
            v = np.concatenate([v, dd[r & wcov]])
        v = v[(v > -5) & (v < 5)]
        if v.size < 1000:   # (no photographed water on the edge: the old rule)
            v = np.asarray(dem)[ring]
            v = v[(v > -5) & (v < 5)]
            level = float(np.clip(np.percentile(v, 25) if v.size else 0.0, -1.0, 2.0))
        else:
            level = float(np.clip(np.median(v), -1.0, 3.0))
    log('the water level: %.2f m' % level)
    # ...and every water touching it: flat at the level, or the photograph's water within 0.6 m of it
    flat = np.zeros((W, W), bool)
    for j0 in range(0, W, STRIP):
        dd = np.asarray(dem[j0:j0 + STRIP])
        wcov = (np.asarray(cov[0, j0:j0 + STRIP]) >> 4) == 5
        flat[j0:j0 + STRIP] = (np.abs(dd - level) < 0.15) | (wcov & (np.abs(dd - level) < 0.6))
    lab, _ = ndimage.label(flat | sea0)
    sea = np.isin(lab, np.unique(lab[sea0]))
    del lab, flat, ring, sea0
    # ...AND NO RIBBONS: a strip of "land" under 5 m wide and under 4 m over the water, out in the sea (the seam of two
    # surveys' water, a hydro-flattening edge) is sea; a sea stack stands taller than that and stays
    land = ~sea
    nearsea = ndimage.binary_dilation(sea, iterations=6)
    thin = land & nearsea & ~ndimage.binary_opening(land, structure=np.ones((5, 5), bool))
    for j0 in range(0, W, STRIP):
        t = thin[j0:j0 + STRIP]
        t &= np.asarray(dem[j0:j0 + STRIP]) < level + 4.0
    lab, n = ndimage.label(land & ~thin)
    sizes = np.bincount(lab.ravel())
    tiny = (sizes < 25) & (np.arange(len(sizes)) > 0)
    islet = tiny[lab] & land
    del lab
    for j0 in range(0, W, STRIP):
        islet[j0:j0 + STRIP] &= np.asarray(dem[j0:j0 + STRIP]) < level + 4.0
    gone = thin | islet
    log('ribbons and specks made sea: %.4f km2' % (gone.sum() / 1e6))
    sea |= gone
    del land, nearsea, thin, islet, gone
    log('the sea at 1 m: %.2f km2 at %.2f m' % (sea.sum() / 1e6, level))
    for j0 in range(0, W, STRIP):
        s = sea[j0:j0 + STRIP]
        if not s.any():
            continue
        d = np.array(dem[j0:j0 + STRIP]); d[s] = level; dem[j0:j0 + STRIP] = d
        c0 = np.array(cov[0, j0:j0 + STRIP]); c0[s] = WATER_BYTE; cov[0, j0:j0 + STRIP] = c0
        nd = np.array(ndv[j0:j0 + STRIP]); nd[s] = WATER_NDVI; ndv[j0:j0 + STRIP] = nd
        a0, a1 = max(0, j0 - MARGIN), min(W, j0 + STRIP + MARGIN)
        wat = (np.asarray(cov[0, a0:a1]) >> 4) == 5
        dist = ndimage.distance_transform_edt(wat)[j0 - a0:j0 - a0 + s.shape[0]]
        sh = np.array(cov[1, j0:j0 + STRIP]); sh[s] = np.minimum(255, np.rint(dist[s])).astype(np.uint8)
        cov[1, j0:j0 + STRIP] = sh
    dem.flush(), cov.flush(), ndv.flush()
    log('the sea written (ground, cover, NDVI, shore distance)')
    log('the ground now %.1f .. %.1f m' % dem_range(BAKE + '.vbdem', W))
    if P.get('city'):   # (a CITY's shore is bulkheads, piers and parks -- no sand strip, New York 2026-11-04)
        log('beaches: none (a city)')
    else:
        beaches(dem, cov, ndv, sea, level)
    del sea
    plants(cov)
    rocks(cov)
    r = subprocess.run([os.path.join(TOOLS, 'vbtiles.exe'), BAKE + '.vbdem', BAKE + '.vbcov', BAKE + '.vbtile'],
                       capture_output=True, text=True)
    log('vbtiles exit %d %s' % (r.returncode, (r.stdout.strip().splitlines() or [''])[-1]))
    if r.returncode:
        sys.exit(1)
    open(BAKE + '.sea.done', 'w').write('%.3f\n' % level)
    # ...AND THE ENGINE TOLD IT IS A SEA (world/place.h `sea`, the islands' key): the open water's own depth (to 40 m off
    # the shore distance, ClipGround::waterDepthHere -- not a lake's bowl) and the water carried on past the map's edge
    pp = BAKE + '.vbplace'
    if os.path.exists(pp):   # (any level: the engine's hasSea -- New York's rivers are at -1.24 m)
        lines = [l for l in open(pp).read().splitlines() if not l.startswith('sea ')]
        lines.append('sea       %.3f' % level)
        open(pp, 'w').write('\n'.join(lines) + '\n')
        log('.vbplace: sea %.3f' % level)
    log('done')


def beaches(dem, cov, ndv, sea, level):
    sys.path.insert(0, TOOLS)
    import naturalize   # (its value noise)
    total = 0
    for j0 in range(0, W, STRIP):
        j1 = min(W, j0 + STRIP)
        a0, a1 = max(0, j0 - 60), min(W, j1 + 60)
        s = sea[a0:a1]
        if not s.any():
            continue
        dist = ndimage.distance_transform_edt(~s)[j0 - a0:j1 - a0]
        d = np.asarray(dem[j0:j1])
        c = np.asarray(cov[0, j0:j1]) >> 4
        zz = np.arange(j0, j1, 4, dtype=np.float64)
        xx = np.arange(0, W, 4, dtype=np.float64)
        Z, X = np.meshgrid(zz, xx, indexing='ij')
        u = np.clip(0.5 + naturalize.fbm(X, Z, 120.0, 91), 0.0, 1.0)
        u = np.repeat(np.repeat(u, 4, axis=0), 4, axis=1)[:j1 - j0, :W]
        width = BEACH_MIN + (BEACH_MAX - BEACH_MIN) * u
        b = (c != 5) & (c != 3) & (dist > 0) & (dist <= width) & (d - level <= BEACH_HIGH)
        if not b.any():
            continue
        cb = np.array(cov[0, j0:j1]); cb[b] = np.uint8(BEACH << 4) | (cb[b] & 15); cov[0, j0:j1] = cb
        nb = np.array(ndv[j0:j1]); nb[b] = BEACH_NDVI; ndv[j0:j1] = nb
        total += int(b.sum())
    cov.flush(), ndv.flush()
    log('beaches: %.3f km2 of sand along the sea' % (total / 1e6))


def plants(cov):
    for ext in ('.vbtrees', '.vbshrubs'):
        src = os.path.join(KEEP, os.path.basename(BAKE) + ext)
        b = open(src, 'rb').read()
        nrec = struct.unpack('<i', b[8:12])[0]
        a = np.frombuffer(b[12:12 + 16 * nrec], np.float32).reshape(nrec, 4)
        x = np.clip(a[:, 0].astype(np.int64), 0, W - 1)
        z = np.clip(a[:, 1].astype(np.int64), 0, W - 1)
        cz = np.asarray(cov[0][z, x])
        wet = (cz == WATER_BYTE) | ((cz >> 4) == BEACH)
        keepr = a[~wet]
        os.remove(BAKE + ext)   # (the hard link to the kept original: write a new file, never through the link)
        with open(BAKE + ext + '.part', 'wb') as f:
            f.write(b[:8] + struct.pack('<i', len(keepr)) + keepr.tobytes() + b[12 + 16 * nrec:])
        os.replace(BAKE + ext + '.part', BAKE + ext)
        log('%s: %d in the sea or on its sand dropped, %d kept' % (ext, int(wet.sum()), len(keepr)))


def rocks(cov):
    """The rock raster's cells in the sea emptied, then rock2boulders and vbpack as tahoe_finish's rocks_place."""
    src = os.path.join(KEEP, os.path.basename(BAKE) + '.vbrocks')
    f = open(src, 'rb')
    h = f.read(32)
    x0, z0, cell, tc, tx, ty = struct.unpack('<3f3i', h[8:32])
    offs = np.frombuffer(f.read(8 * tx * ty), np.int64)
    out = BAKE + '.vbrocks'
    os.remove(out)
    newOff = np.zeros(tx * ty, np.int64)
    gone = 0
    TM = tc * cell
    c0 = cov[0]
    with open(out + '.part', 'wb') as fo:
        fo.write(h)
        fo.write(b'\0' * (8 * tx * ty))
        for k in np.nonzero(offs)[0]:
            f.seek(int(offs[k]))
            b = f.read(tc * tc * 3)
            hh = np.frombuffer(b[:tc * tc * 2], np.uint16).reshape(tc, tc).copy()
            ee = np.frombuffer(b[tc * tc * 2:], np.uint8).reshape(tc, tc).copy()
            j0, i0 = divmod(int(k), tx)
            wz = z0 + j0 * TM + (np.arange(tc) + 0.5) * cell + W / 2
            wx = x0 + i0 * TM + (np.arange(tc) + 0.5) * cell + W / 2
            zi = np.clip(wz.astype(np.int64), 0, W - 1)
            xi = np.clip(wx.astype(np.int64), 0, W - 1)
            cc = np.asarray(c0[np.ix_(zi, xi)])
            wet = (cc == WATER_BYTE) | ((cc >> 4) == BEACH)
            m = wet & (hh > 0)
            if m.any():
                gone += int(m.sum())
                hh[m], ee[m] = 0, 0
            if not hh.any():
                continue
            newOff[k] = fo.tell()
            fo.write(hh.tobytes())
            fo.write(ee.tobytes())
        fo.seek(32)
        fo.write(newOff.tobytes())
    f.close()
    os.replace(out + '.part', out)
    log('rocks: %d rock cells in the sea emptied' % gone)
    extra = ['--shapes', '360', '--slab-len', '14', '--slab-area', '100', '--slab-h', '1.5'] if P.get('rock_cell') else []
    for ext in ('.vbboulders', '.vbbshapes', '.vboutcrops'):
        if os.path.exists(BAKE + ext):
            os.remove(BAKE + ext)
    r = subprocess.run([os.path.join(TOOLS, 'rock2boulders.exe'), out, BAKE + '_split'] + extra, capture_output=True, text=True)
    log('rock2boulders exit %d' % r.returncode)
    os.replace(BAKE + '_split.vbboulders', BAKE + '.vbboulders')
    if os.path.exists(BAKE + '_split.vbbshapes'):
        os.replace(BAKE + '_split.vbbshapes', BAKE + '.vbbshapes')
    r = subprocess.run([os.path.join(TOOLS, 'vbpack.exe'), BAKE + '_split.vboutcrops', BAKE + '.vboutcrops'], capture_output=True, text=True)
    log('vbpack exit %d' % r.returncode)
    os.remove(BAKE + '_split.vboutcrops')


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
