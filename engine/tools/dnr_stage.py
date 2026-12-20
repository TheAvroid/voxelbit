"""THE DNR WINDOWS' ROCKS + TREES, STAGED BESIDE dia100 (user 2026-11-30: "could you automatically start this?" -- the
merge of the 64 windows tools/dnr_watch.py baked from WA DNR lidar; see memory dia100-rock-gap-dnr-lidar).

WAITS until every dnr_watch target window is baked, then builds, as bake/dia100DNR.* (NOTHING the game reads):
  1. rocks: tahoe_finish.rocks_place over the DNR windows only -- rock2tiles, the town cells dropped, rock2boulders with
     --max-tall 1.5 (the DNR survey's trunks read as tall "boulders": lake3, 2026-11-30), vbpack
  2. boulders taller than 4 m dropped too (lake3's shape filter: H <= 1.5 x long axis and H <= 4 m)
  3. trees + shrubs: the DNR windows' lidar trees in block metres (tahoe100_lidar.merge_trees' way)
The SPLICE into the live dia100 files (the Meta canopy trees in those windows replaced, the outcrops' packed tiles
added, the later tree passes) is NOT done here: it is checked by hand with the game closed.

    python tools/dnr_stage.py            (log: source/places/diablo/dnr/stage.log)"""
import os, struct, sys, time

sys.argv = [sys.argv[0], '--place', 'diablo', '--km', '100', '--tag', 'DNR']
TOOLS = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, TOOLS)
import dnr_watch as W

LOG = open(os.path.join(W.DNR, 'stage.log'), 'a', buffering=1, encoding='utf-8')


def log(*a):
    s = time.strftime('%H:%M:%S ') + ' '.join(str(x) for x in a)
    print(s, flush=True)
    LOG.write(s + '\n')


def main():
    while True:
        tg = W.targets()
        left = [w for w, v in tg.items() if not v[2]]
        if not left:
            break
        if not hasattr(main, 'said') or main.said != len(left):
            log('stage: waiting for %d windows to bake' % len(left))
            main.said = len(left)
        time.sleep(120)
    log('stage: all %d DNR windows baked -- staging' % len(tg))
    import tahoe_finish as F
    import tahoe100_lidar as L
    import naturalize
    assert F.BAKE.endswith('dia100DNR'), F.BAKE
    wins = set(tg)
    allw = L.windows()
    L.windows = lambda: [w for w in allw if 'win_%d_%d' % (w[0], w[1]) in wins]
    log('stage: %d windows of %d' % (len(L.windows()), len(allw)))
    F.P['max_tall'] = 1.5
    run0 = F.run
    F.run = lambda args, logname: run0(args, 'dnr_' + logname)   # (the November finish's logs kept)
    F.log = log
    live = F.PLACE + '/bake/dia100'
    if not os.path.exists(F.BAKE + '.vbdem'):
        os.link(live + '.vbdem', F.BAKE + '.vbdem')   # (read only: the town mask's ground -- a hard link, no copy)
    t0 = time.time()
    F.rocks_place(naturalize, F.BAKE + '.vbrocks')
    log('stage: rocks in %.0f min' % ((time.time() - t0) / 60))
    # 2. the 4 m cap (VBBOULD1, count, 8 floats: x z len wid yaw hMax hMean area)
    p = F.BAKE + '.vbboulders'
    b = open(p, 'rb').read()
    n = struct.unpack('<i', b[8:12])[0]
    import numpy as np
    r = np.frombuffer(b[12:12 + 32 * n], np.float32).reshape(n, 8)
    keep = (r[:, 5] <= 4.0) & (r[:, 5] <= 1.5 * np.maximum(r[:, 2], r[:, 3]))
    with open(p + '.part', 'wb') as f:
        f.write(b[:8] + struct.pack('<i', int(keep.sum())) + r[keep].tobytes() + b[12 + 32 * n:])
    os.replace(p + '.part', p)
    log('stage: boulders %d -> %d (H <= 4 m, H <= 1.5 x long axis)' % (n, int(keep.sum())))
    # 3. trees + shrubs, block metres
    nt = L.merge_trees('trees.vbtrees', F.BAKE + '.vbtrees')
    ns = L.merge_trees('shrubs.vbtrees', F.BAKE + '.vbshrubs')
    log('stage: %d trees, %d shrubs' % (nt, ns))
    os.remove(F.BAKE + '.vbdem')   # (the hard link only: dia100.vbdem untouched)
    log('stage: DONE -- bake/dia100DNR.* staged, %.0f min; the splice into dia100 waits for a check'
        % ((time.time() - t0) / 60))


if __name__ == '__main__':
    try:
        main()
    except BaseException as e:
        log('stage: FAILED -- %r' % (e,))
        raise
