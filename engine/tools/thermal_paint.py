"""THE HOT GROUND (user 2026-11-17, Yellowstone 50 km: "will there be orange colors in the terrain?" -> "implement 1 and 2").

    py -3 tools/thermal_paint.py --place yellowstone --km 50 [--dry-run]
    py -3 tools/thermal_paint.py --place yellowstone --km 50 --undo

The geyser basins' bare ground -- the white-grey sinter crust, the orange and yellow bacterial mats round the hot pools and
down their runoff channels, the brown and olive mats further out -- was the cover's "bare" (class 6) or "rock" (3), which
the engine draws as stone and grass. Here it becomes a class of its own, 13 (THE HOT GROUND), only where the USGS / NPS
map of Yellowstone's thermal areas says the ground is hot:

    Vaughan, Hungerford, Hunter (2024), "Map of Yellowstone's Thermal Areas: Updated 2023-12-31", USGS data release,
    doi:10.5066/P1457JVI -- public domain; fetched to <place>/thermal/Thermal_Areas_2023_12a/ (UTM 12N NAD83, the map's
    own zone: NAD83 and WGS84 agree to ~1 m here)

Inside a thermal area polygon, a cell is HOT GROUND when it is not water, road or snow and it is bare -- the cover's bare,
rock or dry-meadow classes, or anything whose NDVI is under kBareNdvi (the lodgepoles standing in a thermal area keep
their floor). Its kind, in the cover's low two bits (ClipGround::texelAt reads them; TraceGround.slang colours them):
    1 SINTER       white-grey to cream crust, grey where wet, the odd sulfur-yellow speck (and all of an ACID area's
                   ground but its pools' rims: Norris, Mud Volcano -- no orange mats where the water is acid)
    2 ORANGE MATS  yellow-orange to orange to rust: within kRimM of hot water, and along the runoff further out
    3 BROWN MATS   brown and olive-green, the outer runoff and the cooled flats
by the distance to the nearest water cell (the cover's class 5 -- the pools, the hot springs, the Firehole) inside the
area, broken by ~6 m noise so the bands follow channels rather than rings. Undo: <bake>.thermal-undo.npz; the .vbtile
rebuilt (the water-aware pyramid, tools/vbtiles.exe). Refuses while v1.exe runs.
"""
import os, subprocess, sys
import numpy as np

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from places import P, NAME

KM = int(sys.argv[sys.argv.index('--km') + 1]) if '--km' in sys.argv else P['km']
W = KM * 1000
BAKE = P['dir'] + '/bake/%s%d' % (P['prefix'], KM)
TOOLS = os.path.dirname(os.path.abspath(__file__))
UNDO = BAKE + '.thermal-undo.npz'
SHP = P['dir'] + '/thermal/Thermal_Areas_2023_12a/Thermal_Areas_2023_12a.shp'
E0, N1 = float(P['ce']) - W / 2, float(P['cn']) + W / 2
kHot = 13
kBareNdvi = 0.18       # under this, the ground is bare (lodgepole stands and meadows read 0.3-0.7)
kBareClasses = (3, 6, 7)
kRimM = 6.0            # orange mats this close to hot water
kRunM = 35.0           # ...and runoff mats (orange / brown) to this far
kPad = 60              # metres of water looked for round an area's box


def log(s):
    print(s, flush=True)


def game_running():
    return 'v1.exe' in subprocess.run(['tasklist', '/FI', 'IMAGENAME eq v1.exe'], capture_output=True, text=True).stdout.lower()


def retile():
    r = subprocess.run([os.path.join(TOOLS, 'vbtiles.exe'), BAKE + '.vbdem', BAKE + '.vbcov', BAKE + '.vbtile.part'],
                       capture_output=True, text=True)
    log('vbtiles exit %d %s' % (r.returncode, (r.stdout.strip().splitlines() or [''])[-1]))
    if r.returncode:
        sys.exit(r.stderr[-2000:])
    os.replace(BAKE + '.vbtile.part', BAKE + '.vbtile')


def noise(ii, jj, cell, salt):
    """Smooth value noise on a cell lattice, -0.5..0.5 (cell in metres; ii, jj integer metre grids)."""
    def h(a, b):
        x = (a.astype(np.int64) * 374761393 + b.astype(np.int64) * 668265263 + salt * 2246822519) & 0xFFFFFFFF
        x = ((x ^ (x >> 13)) * 1274126177) & 0xFFFFFFFF
        return ((x ^ (x >> 16)) & 1023) / 1023.0
    fx, fz = ii / cell, jj / cell
    ix, iz = np.floor(fx).astype(np.int64), np.floor(fz).astype(np.int64)
    tx, tz = fx - ix, fz - iz
    sx, sz = tx * tx * (3 - 2 * tx), tz * tz * (3 - 2 * tz)
    a = h(ix, iz) + (h(ix + 1, iz) - h(ix, iz)) * sx
    b = h(ix, iz + 1) + (h(ix + 1, iz + 1) - h(ix, iz + 1)) * sx
    return a + (b - a) * sz - 0.5


def main():
    from scipy import ndimage
    from matplotlib.path import Path
    import shapefile
    dry = '--dry-run' in sys.argv
    if '--undo' in sys.argv:
        if game_running():
            sys.exit('thermal_paint: the game is running -- close it first.')
        with np.load(UNDO) as u:
            cells, old = u['cells'], u['old']
        cov = np.memmap(BAKE + '.vbcov', np.uint8, 'r+', 210, (2, W, W))
        cov[0].reshape(-1)[cells] = old
        cov.flush()
        del cov
        os.remove(UNDO)
        log('thermal_paint: undone (%d cells)' % len(cells))
        retile()
        return
    if os.path.exists(UNDO):
        sys.exit('thermal_paint: already painted (%s) -- --undo first to paint again' % UNDO)
    if not dry and game_running():
        sys.exit('thermal_paint: the game is running -- close it first.')
    if not os.path.exists(SHP):
        sys.exit('thermal_paint: no thermal-area map at %s' % SHP)
    cov = np.memmap(BAKE + '.vbcov', np.uint8, 'r' if dry else 'r+', 210, (2, W, W))
    ndv = np.memmap(BAKE + '.vbndvi', np.uint8, 'r', 16, (W, W))
    sf = shapefile.Reader(SHP)
    fields = [f[0] for f in sf.fields[1:]]
    allCells, allOld = [], []
    count = np.zeros(4, np.int64)
    areas = 0
    for sr in sf.iterShapeRecords():
        rec = dict(zip(fields, sr.record))
        chem = str(rec.get('Chem_Type', '') or '')
        if 'Water Body' in chem:   # (a thermal lake or pond: the cover's water already)
            continue
        shp = sr.shape
        if not shp.points:
            continue
        pts = np.asarray(shp.points, np.float64)
        x0, x1 = pts[:, 0].min(), pts[:, 0].max()
        y0, y1 = pts[:, 1].min(), pts[:, 1].max()
        # the area's box in the map's grid (i east from E0, j south from N1), padded for the water nearby
        i0 = int(np.floor(x0 - E0)) - kPad
        i1 = int(np.ceil(x1 - E0)) + kPad
        j0 = int(np.floor(N1 - y1)) - kPad
        j1 = int(np.ceil(N1 - y0)) + kPad
        if i1 <= 0 or j1 <= 0 or i0 >= W or j0 >= W:
            continue
        i0, j0, i1, j1 = max(0, i0), max(0, j0), min(W, i1), min(W, j1)
        areas += 1
        jj, ii = np.mgrid[j0:j1, i0:i1]
        cx, cy = E0 + ii + 0.5, N1 - jj - 0.5
        # inside the polygon: every ring, even-odd (a ring inside another is a hole)
        parts = list(shp.parts) + [len(pts)]
        inside = np.zeros(ii.shape, bool)
        xy = np.column_stack([cx.ravel(), cy.ravel()])
        for a, b in zip(parts[:-1], parts[1:]):
            ring = pts[a:b]
            if len(ring) < 3:
                continue
            inside ^= Path(ring).contains_points(xy).reshape(ii.shape)
        if not inside.any():
            continue
        c0 = np.asarray(cov[0, j0:j1, i0:i1])
        cls = c0 >> 4
        nd = np.asarray(ndv[j0:j1, i0:i1]).astype(np.float32) / 127.5 - 1.0
        water = cls == 5
        hot = inside & ~water & (cls != 12) & (cls != 4) & (cls != kHot) & (np.isin(cls, kBareClasses) | (nd < kBareNdvi))
        if not hot.any():
            continue
        d = ndimage.distance_transform_edt(~water) if water.any() else np.full(ii.shape, 1e9, np.float32)
        n6 = noise(ii, jj, 6.0, 1301)
        n2 = noise(ii, jj, 2.0, 1307)
        acid = chem.startswith('Acid') and 'Neutral' not in chem and 'Basic' not in chem
        kind = np.ones(ii.shape, np.uint8)   # sinter
        rim = d <= kRimM + 2.0 * n2
        run = (d <= kRunM + 10.0 * n6) & ~rim
        if acid:
            kind[rim] = 3   # (an acid pool's rim: grey-brown clay, no orange)
        else:
            kind[rim] = 2
            chan = n6 + 0.4 * n2   # runoff channels: bands of orange and brown out from the pools
            kind[run & (chan > 0.05)] = 2
            kind[run & (chan <= 0.05) & (chan > -0.25)] = 3
        kind[~rim & ~run & (n6 > 0.32)] = 3   # cooled brown patches on the flats
        new = (kHot << 4) | kind
        sel = np.nonzero(hot)
        flat = (jj[sel].astype(np.int64) * W + ii[sel]).astype(np.int64)
        allCells.append(flat)
        allOld.append(c0[sel])
        for k in (1, 2, 3):
            count[k] += int(((kind == k) & hot).sum())
        if not dry:
            c0 = c0.copy()
            c0[sel] = new[sel]
            cov[0, j0:j1, i0:i1] = c0
        log('  %-40s %-22s %8d hot cells' % (str(rec.get('NAME', '?'))[:40], chem[:22], int(hot.sum())))
    if not allCells:
        log('thermal_paint: no thermal ground inside the map')
        return
    cells = np.concatenate(allCells)
    old = np.concatenate(allOld)
    log('thermal_paint: %d areas in the map, %d cells (%.2f km2) of hot ground -- sinter %d, orange mats %d, brown mats %d%s' % (
        areas, len(cells), len(cells) / 1e6, count[1], count[2], count[3], ' (dry run: nothing written)' if dry else ''))
    if dry:
        return
    cov.flush()
    del cov
    np.savez_compressed(UNDO, cells=cells, old=old)
    retile()
    log('thermal_paint: done (undo: --undo)')


if __name__ == '__main__':
    main()
