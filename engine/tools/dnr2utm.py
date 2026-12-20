"""WA DNR LIDAR PORTAL TILES -> one lidar window's UTM LAS (user 2026-11-30: "where the rocks?" -> the 124 dia100
windows baked with no lidar -- see memory dia100-rock-gap-dnr-lidar). The portal's point clouds (e.g. "Cascades North
Wali 2023", downloaded by the user in a browser -- the portal forbids scripts) come in NAD83(HARN) / Washington South
(ftUS, EPSG:2927) with NAVD88 feet. This writes them as the bake's own main tiles: UTM 10 metres, LAS 1.2 / format 1 with
the 'UTM zone NN' WKT lpc2trees reads, clipped to the window and its pad, into <WORK>/win_i_j/laz/DNR_<tile>.laz (compressed).

    python tools/dnr2utm.py <folder of .laz> <i> <j> [--procs 6]

Classes: withheld, noise (7, 18) dropped; DNR's 21 / 22 (snow and ice on the ground: at the ground's height, bright,
where there is no class 2 -- measured 2026-11-30) made ground (2), so a snowfield is not read as rocks and shrubs."""
import concurrent.futures, glob, os, sys

FT = 1200.0 / 3937.0   # US survey foot
CORE, PAD = 5000, 100
E0, N1 = 589400.0, 5447200.0   # dia100's block (places.py diablo: ce 639400, cn 5397200, 100 km)
WORK = 'C:/voxelbit/source/places/diablo/trees'


def job(a):
    src, out, box = a
    import numpy as np
    import laspy
    from pyproj import CRS, Transformer
    tr = Transformer.from_crs(2927, 32610, always_xy=True)
    x0, x1, y0, y1 = box
    hdr = laspy.LasHeader(point_format=1, version='1.2')
    hdr.scales = np.array([0.01, 0.01, 0.01])
    hdr.offsets = np.array([x0, y0, 0.0])
    hdr.vlrs.append(laspy.vlrs.known.WktCoordinateSystemVlr(CRS.from_epsg(32610).to_wkt('WKT1_GDAL')))
    n = 0
    wr = None
    with laspy.open(src, laz_backend=laspy.LazBackend.Lazrs) as r:
        for pts in r.chunk_iterator(2_000_000):
            c = np.asarray(pts.classification)
            keep = ~np.asarray(pts.withheld, bool) & (c != 7) & (c != 18)
            x, y = tr.transform(np.asarray(pts.x)[keep], np.asarray(pts.y)[keep])
            x, y = np.asarray(x), np.asarray(y)
            ins = (x >= x0) & (x < x1) & (y >= y0) & (y < y1)
            if not ins.any():
                continue
            sel = np.flatnonzero(keep)[ins]
            cl = c[sel].copy()
            cl[(cl == 21) | (cl == 22)] = 2
            rec = laspy.ScaleAwarePointRecord.zeros(len(sel), header=hdr)
            rec.x, rec.y, rec.z = x[ins], y[ins], np.asarray(pts.z)[sel] * FT
            rec.intensity = np.asarray(pts.intensity)[sel]
            rec.classification = np.minimum(cl, 31)
            rec.return_number = np.clip(np.asarray(pts.return_number)[sel], 0, 7)
            rec.number_of_returns = np.clip(np.asarray(pts.number_of_returns)[sel], 0, 7)
            rec.point_source_id = np.asarray(pts.point_source_id)[sel]
            rec.gps_time = np.asarray(pts.gps_time)[sel]
            if wr is None:
                wr = laspy.open(out + '.part', mode='w', header=hdr, do_compress=True, laz_backend=laspy.LazBackend.Lazrs)   # (LAZ: ~4 GB a window, not ~19 -- 2026-11-30, the disk at 87 GB free with 33 zips queued; lpc2trees pipes .laz through laz2las)
            wr.write_points(rec)
            n += len(sel)
    if wr is not None:
        wr.close()
        os.replace(out + '.part', out)
    return os.path.basename(src), n


if __name__ == '__main__':
    src_dir, i, j = sys.argv[1], int(sys.argv[2]), int(sys.argv[3])
    procs = int(sys.argv[sys.argv.index('--procs') + 1]) if '--procs' in sys.argv else 6
    ce, cn = i * 1000 + (E0 % 1000), j * 1000 + (N1 % 1000)   # (a window is named by its NW corner's km)
    box = (ce - PAD - 50, ce + CORE + PAD + 50, cn - CORE - PAD - 50, cn + PAD + 50)
    lz = os.path.join(WORK, 'win_%d_%d' % (i, j), 'laz')
    os.makedirs(lz, exist_ok=True)
    files = sorted(glob.glob(os.path.join(src_dir, '**', '*.laz'), recursive=True))
    print('dnr2utm: %d tiles -> %s, box E %.0f..%.0f N %.0f..%.0f' % (len(files), lz, *box), flush=True)
    tot = 0
    with concurrent.futures.ProcessPoolExecutor(procs) as pool:
        for name, n in pool.map(job, [(f, os.path.join(lz, 'DNR_' + os.path.basename(f)[:-4] + '.laz'), box) for f in files]):
            tot += n
            print('  %s: %d points' % (name, n), flush=True)
    print('dnr2utm: %d points in the window' % tot, flush=True)
