"""WATCH DOWNLOADS FOR WA DNR LIDAR ZIPS AND BAKE EACH WINDOW (user 2026-11-30: the 63 US windows of dia100 that had no
lidar -- see memory dia100-rock-gap-dnr-lidar. The user clicks the links in source/places/diablo/dnr/downloads.html, one
window each, saved as custom_download*.zip; "you can delete each batch zip after youve baked it").

For each finished zip in Downloads:
  1. moved to dnr/incoming/, its tiles read for their extent -> the window whose middle is nearest (each link is one
     window's square + 150 m), unzipped to dnr/tiles/<window>/
  2. tools/dnr2utm.py's conversion into trees/<window>/laz/, then tools/dnr_bake_window.py (trees, shrubs, rocks)
  3. on success the zip and its unzipped tiles are DELETED (the user's OK above); on failure kept, and logged
One window at a time (a bake wants ~8-10 GB of RAM), below normal priority (the bake's own).
ENDS by itself: when every target window is baked, or after IDLE_H hours with no new zip.

    python tools/dnr_watch.py            (log: source/places/diablo/dnr/watch.log)"""
import glob, json, math, os, shutil, subprocess, sys, time, zipfile

DNR = 'C:/voxelbit/source/places/diablo/dnr'
WORK = 'C:/voxelbit/source/places/diablo/trees'
DL = os.path.expanduser('~/Downloads')
TOOLS = os.path.dirname(os.path.abspath(__file__))
IDLE_H = 3.0
LOG = open(os.path.join(DNR, 'watch.log'), 'a', buffering=1, encoding='utf-8')


def log(*a):
    s = time.strftime('%H:%M:%S ') + ' '.join(str(x) for x in a)
    print(s, flush=True)
    LOG.write(s + '\n')


def targets():
    """the empty windows (no lidar trees) with any part south of 49 N -- the links' windows"""
    from pyproj import Transformer
    t = Transformer.from_crs('EPSG:32610', 'EPSG:4326', always_xy=True)
    out = {}
    for d in sorted(os.listdir(WORK)):
        if not d.startswith('win_'):
            continue
        i, j = map(int, d[4:].split('_'))
        tv = os.path.join(WORK, d, 'trees.vbtrees')
        # DONE = the bake FINISHED, not just its trees written (2026-11-30: a watcher called it done with win_614_5427's rocks
        # still baking, and the staging nearly started on it): the window's last files in (moss.npz, surface.npz, rocks), its
        # laz/ dropped (bake_window's last step) and no unzipped tiles of it waiting
        wd = os.path.join(WORK, d)
        done = (os.path.exists(os.path.join(wd, 'empty-before-dnr')) and os.path.exists(tv) and os.path.getsize(tv) > 12
                and all(os.path.exists(os.path.join(wd, f)) for f in ('shrubs.vbtrees', 'rocks.vbrock', 'surface.npz', 'moss.npz'))
                and not os.path.isdir(os.path.join(wd, 'laz')) and not os.path.isdir(os.path.join(DNR, 'tiles', d)))
        if not os.path.exists(os.path.join(WORK, d, 'empty-before-dnr')) and (not os.path.exists(tv) or os.path.getsize(tv) > 12):
            continue   # (a lidar window from November)
        lats = [t.transform(x, y)[1] for x in (i * 1000 + 400, i * 1000 + 5400) for y in (j * 1000 - 4800, j * 1000 + 200)]
        if min(lats) >= 49.0:
            continue   # (wholly Canada: DNR has nothing)
        out[d] = (i * 1000 + 2900.0, j * 1000 - 2300.0, done)   # (its middle, UTM; baked already?)
    return out


def window_of(zpath, tg):
    """the target window whose middle is nearest the zip's tiles' middle (state plane ft -> UTM)"""
    import laspy
    from pyproj import Transformer
    tr = Transformer.from_crs(2927, 32610, always_xy=True)
    z = zipfile.ZipFile(zpath)
    xs, ys = [], []
    tmp = os.path.join(DNR, 'probe')
    os.makedirs(tmp, exist_ok=True)
    names = [n for n in z.namelist() if n.lower().endswith('.laz')]
    for n in names[:: max(1, len(names) // 12)]:   # (a dozen tiles' headers are enough)
        p = z.extract(n, tmp)
        with laspy.open(p) as f:
            h = f.header
            for x in (h.mins[0], h.maxs[0]):
                for y in (h.mins[1], h.maxs[1]):
                    e, nn = tr.transform(x, y)
                    xs.append(e), ys.append(nn)
        os.remove(p)
    shutil.rmtree(tmp, ignore_errors=True)
    # THE WINDOW ITS TILES LIE MOST IN (2026-11-30: the border windows' links stop at 49 N, so their tiles' middle is
    # ~1.8 km from the window's -- the nearest-middle rule threw two away): the overlap of the tiles' box with each
    # window's 5 km square; the share of the tiles' box inside that square is returned in place of a distance
    x0, x1, y0, y1 = min(xs), max(xs), min(ys), max(ys)
    def inside(kv):
        mx, my = kv[1][0], kv[1][1]
        ox = max(0.0, min(x1, mx + 2500) - max(x0, mx - 2500))
        oy = max(0.0, min(y1, my + 2500) - max(y0, my - 2500))
        return ox * oy / max(1.0, (x1 - x0) * (y1 - y0))
    best = max(tg.items(), key=inside)
    return best[0], inside(best), len(names)


def main():
    os.makedirs(os.path.join(DNR, 'incoming'), exist_ok=True)
    tg = targets()
    log('watch: %d target windows, %d baked already; watching %s' % (len(tg), sum(v[2] for v in tg.values()), DL))
    last = time.time()
    while True:
        tg = targets()
        if all(v[2] for v in tg.values()):
            log('watch: every target window is baked -- done')
            return
        if time.time() - last > IDLE_H * 3600:
            log('watch: no new zip for %.0f h -- stopping (run tools/dnr_watch.py again to go on)' % IDLE_H)
            return
        zs = sorted(glob.glob(os.path.join(DL, 'custom_download*.zip')), key=os.path.getmtime)
        if not zs:
            time.sleep(15)
            continue
        z = zs[0]
        s0 = os.path.getsize(z)
        time.sleep(10)
        if os.path.getsize(z) != s0:
            continue   # (still being written)
        last = time.time()
        inc = os.path.join(DNR, 'incoming', 'dl_%d_%d.zip' % (int(time.time()), os.getpid()))
        try:   # (TWO WATCHERS AT ONCE -- user 2026-11-30: "can you bake multiple at once? in paralel?": the other may take it first)
            os.rename(z, inc)
        except OSError:
            time.sleep(2)
            continue
        try:
            w, off, n = window_of(inc, tg)
        except Exception as e:
            log('watch: %s unreadable (%s) -- kept as %s' % (os.path.basename(z), e, inc))
            continue
        if off < 0.3:
            log('watch: %s (%d tiles) is only %.0f%% inside its best window %s -- not a window\'s download, kept as %s' % (os.path.basename(z), n, off * 100, w, inc))
            continue
        if tg[w][2]:
            log('watch: %s is %s again (baked already) -- deleted' % (os.path.basename(z), w))
            os.remove(inc)
            continue
        i, j = map(int, w[4:].split('_'))
        td = os.path.join(DNR, 'tiles', w)
        log('watch: %s = %s (%d tiles, %.0f%% of them inside it): unzipping' % (os.path.basename(z), w, n, off * 100))
        zipfile.ZipFile(inc).extractall(td)
        t0 = time.time()
        r1 = subprocess.run([sys.executable, os.path.join(TOOLS, 'dnr2utm.py'), td, str(i), str(j), '--procs', '6'],
                            capture_output=True, text=True)
        log('  convert exit %d: %s' % (r1.returncode, (r1.stdout.strip().splitlines() or ['?'])[-1]))
        ok = r1.returncode == 0
        if ok:
            r2 = subprocess.run([sys.executable, os.path.join(TOOLS, 'dnr_bake_window.py'), str(i), str(j)],
                                capture_output=True, text=True)
            log('  bake exit %d: %s' % (r2.returncode, ' | '.join(r2.stdout.strip().splitlines()[-4:])))
            ok = r2.returncode == 0
        if ok:
            os.remove(inc)
            shutil.rmtree(td, ignore_errors=True)
            log('  %s baked in %.0f min; its zip and tiles deleted' % (w, (time.time() - t0) / 60))
        else:
            log('  %s FAILED -- zip kept (%s), tiles kept (%s)' % (w, inc, td))


if __name__ == '__main__':
    main()
