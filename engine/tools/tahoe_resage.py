"""THE GREAT BASIN'S SHRUBS AND ROCKS, RE-DETECTED (user 2026-10-24: "its like theres no lidar data in the east of the
map? investigate this and fix").

    python tools/tahoe_resage.py --km 60 [--only win_E_N ...]

lpc2trees took a bush's leaves as NDVI >= 0.15 (the Sierra's green brush). The grey big sagebrush east of the Carson
Range reads 0.05-0.15 in the photograph: a Carson Valley window (win_781_4316) had 105,000 bush tops and kept 19,783 --
53,433 of them in 0.05-0.15 -- and everything under 0.15 that stood up was taken for ROCK, so the sagebrush flats grew
boulders. Its windows are fetched again from Amazon (their points were deleted after the first bake) and their shrubs
and rocks re-detected with --min-ndvi 0.05 (bare soil and stone stay under it) and --min-ndvi-rock 0.15 (on Rock cover
the old cut: a boulder there stays a boulder). Their trees are re-made from the same points (unchanged).

THE WINDOWS: every ring window baked from the Nevada surveys whose LANDFIRE is over 30% Great Basin ground (sagebrush,
pinyon-juniper, desert scrub, the valleys' farms and towns) -- 29 of the 38. Afterwards: delete bake/tahoe60_ring.vbrocks
(the ring's rock raster) and rebuild with tools/tahoe_finish.py.
"""
import os, shutil, subprocess, sys, threading, time

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import tahoe100_lidar as L

SAGE = ['win_771_4316', 'win_771_4321', 'win_771_4326', 'win_771_4356', 'win_771_4361', 'win_776_4306', 'win_776_4311',
        'win_776_4316', 'win_776_4321', 'win_776_4326', 'win_776_4331', 'win_776_4336', 'win_776_4341', 'win_776_4346',
        'win_776_4351', 'win_776_4356', 'win_776_4361', 'win_781_4306', 'win_781_4311', 'win_781_4316', 'win_781_4321',
        'win_781_4326', 'win_781_4331', 'win_781_4336', 'win_781_4341', 'win_781_4346', 'win_781_4351', 'win_781_4356',
        'win_781_4361']
NDVI = ['--min-ndvi', '0.05', '--min-ndvi-rock', '0.15']
EXE = os.path.join(L.TOOLS, 'lpc2trees_new.exe')


def done(wd):
    return os.path.exists(os.path.join(wd, 'resage.done'))


def bake(i, j, ce, cn, lasdir):
    """The window's three layers again from `lasdir`, shrubs and rocks with the Great Basin's NDVI cut."""
    name = 'win_%d_%d' % (i, j)
    wd = os.path.join(L.WORK, name)
    e0w, n1w, size = ce - L.PAD, cn + L.PAD, L.CORE + 2 * L.PAD
    L.cut(wd, e0w, n1w, size)
    lat, lon = L.utm2ll(e0w + size / 2, n1w - size / 2)
    env = dict(os.environ)
    env['PATH'] = 'C:/msys64/mingw64/bin;' + env.get('PATH', '')
    base = [EXE, lasdir, os.path.join(wd, 'blk'), '%.6f' % lat, '%.6f' % lon, str(size)]
    tail = ['--src', 'merc', '--utm-block', str(int(e0w)), str(int(n1w)), '--utm-zone', str(L.ZONE), '--fill-tag', L.FILL_TAG,
            '--work', wd, '--force']
    ox, oz = (e0w - L.E0) - L.W / 2, (L.N1 - n1w) - L.W / 2
    for lay, out, extra in (('trees', 'trees.vbtrees', []),
                            ('shrubs', 'shrubs.vbtrees', ['--reuse', '--layer', 'shrubs'] + NDVI),
                            ('rocks', 'rocks.vbrock', ['--reuse', '--layer', 'rocks', '--origin', str(ox), str(oz)] + NDVI)):
        tmp = os.path.join(wd, out + '.new')
        r = subprocess.run(base + [tmp] + tail + extra, env=env, stdout=open(os.path.join(wd, 'lpc2%s.log' % lay), 'w'),
                           stderr=subprocess.STDOUT, creationflags=0x00004000)
        if r.returncode != 0:
            print('%s %s exit %d' % (name, lay, r.returncode), flush=True)
            return False
        os.replace(tmp, os.path.join(wd, out))
    shutil.rmtree(lasdir, ignore_errors=True)
    for f in ('lpc2trees.cache', 'blk.vbdem', 'blk.vbcov', 'blk.vbndvi', 'las.done'):
        try:
            os.remove(os.path.join(wd, f))
        except OSError:
            pass
    open(os.path.join(wd, 'resage.done'), 'w').write('min-ndvi 0.05, rock 0.15\n')
    return True


def main():
    only = [a for a in sys.argv[1:] if a.startswith('win_')]
    want = set(only or SAGE)
    res = L.ept_resources()
    pick = L.gap_pick()
    order = [w for w in L.windows() if 'win_%d_%d' % (w[0], w[1]) in want and not done(os.path.join(L.WORK, 'win_%d_%d' % (w[0], w[1])))]
    print('windows to re-detect: %d' % len(order), flush=True)
    # THE SAME POINTS AS ITS LAST BAKE: each window's surveys (and which were fills) read off the newest log that baked it
    # -- the 60 km run's, or the empty windows' and the holes' re-bakes -- so only the NDVI cut changes
    import glob, re
    used = {}
    for lg in sorted(glob.glob(os.path.join(L.PLACE, '*.log')), key=os.path.getmtime):
        got = {}
        for line in open(lg, errors='replace'):
            m = re.match(r'\s+(win_\d+_\d+) (\S+)( \(fill\))?: \d+ nodes, (\d+) points', line)
            if m and int(m.group(4)) > 0:
                got.setdefault(m.group(1), []).append((m.group(2), bool(m.group(3))))
        used.update(got)
    L.ept_surveys = lambda ce_, cn_, res_, gp_: used.get('win_%d_%d' % (ce_ // 1000, cn_ // 1000), [])
    for i, j, ce, cn in order:
        print('  win_%d_%d: %s' % (i, j, ', '.join(n + (' (fill)' if f else '') for n, f in used.get('win_%d_%d' % (i, j), []))),
              flush=True)
    ready, cv = {}, threading.Condition()
    todo = iter(order)

    def fetcher():
        while True:
            with cv:
                while len(ready) >= 3:
                    cv.wait()
                i, j, ce, cn = next(todo, (None,) * 4)
            if i is None:
                return
            t0 = time.time()
            las = L.ept_prepare(i, j, ce, cn, res, pick)
            with cv:
                ready[(i, j)] = las or 'FAILED'
                cv.notify_all()
            print('[%s] win_%d_%d fetched in %.0f s' % (time.strftime('%H:%M'), i, j, time.time() - t0), flush=True)

    for _ in range(2):
        threading.Thread(target=fetcher, daemon=True).start()
    for n, (i, j, ce, cn) in enumerate(order):
        with cv:
            while (i, j) not in ready:
                cv.wait()
            las = ready.pop((i, j))
            cv.notify_all()
        ok = las != 'FAILED' and bake(i, j, ce, cn, las)
        print('[%s] win_%d_%d %s -- %d of %d left' % (time.strftime('%H:%M'), i, j, 'resaged' if ok else 'FAILED',
                                                     len(order) - n - 1, len(order)), flush=True)
    print('resage done', flush=True)


if __name__ == '__main__':
    main()
