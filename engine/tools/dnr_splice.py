"""THE DNR WINDOWS SPLICED INTO THE LIVE dia100 (user 2026-11-30: "yea so go ahead and make everything automatic" -- after
tools/dnr_stage.py has staged bake/dia100DNR.*; the check-before-live rule waived for this one, by the user).

WAITS for dnr/stage.log's "stage: DONE" and for no v1.exe running (the game reads these files), then:
  1. COVER: where the DNR survey has returns (each DNR window's surface.npz, any return in a 50 m cell, grown 150 m),
     inside the DNR windows' cores -- the border windows' Canadian side is NOT covered and keeps what it had
  2. TREES: the live .vbtrees' crowns in the cover (the Meta canopy model's, and meta_seams') out; the DNR lidar crowns in,
     appended (the records outside keep their order: their TreeIds and the lean file stay theirs). The new crowns go
     through the bake's own filters: no tree on water / beach sand / road (cover classes 5, 9, 12 -- meta_seams'), none
     on or within 2 m of a house (osm_buildings.clear_plants'). .vbtrees.lean: the kept records' bytes, 0 (even) for the
     new. .vbtrees.giants-undo.npz (record indices) set aside as .before-dnr -- it no longer matches.
  3. SHRUBS: the same (no Meta shrubs existed; any in the cover go)
  4. BOULDERS: the staged ones (already trunk-filtered) through the same water / sand / road / house filter, appended
  5. OUTCROPS: the staged .vboutcrops despiked (tools/rockspike.exe, as dia100's own on 11-27), its tiles added where the
     live file has none (a tile both have keeps the live one -- counted); same lattice asserted
  6. MOSS: tools/moss_scan.py again (it reads every window's moss.npz -- the DNR windows' are new)
Every live file changed keeps its old self as <file>.before-dnr (a hard link, then the new one put in its place: never a
moment with no file). STOPS, nothing swapped, when a count looks wrong.

    python tools/dnr_splice.py [--now] [--dry]     (--dry: everything but the swaps; log dnr/splice.log)"""
import os, shutil, struct, subprocess, sys, time

sys.argv = [sys.argv[0], '--place', 'diablo', '--km', '100'] + sys.argv[1:]
TOOLS = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, TOOLS)
import numpy as np
import dnr_watch as Wt

DRY = '--dry' in sys.argv
assert not DRY or os.environ.get('V2_DNR_PARTS'), '--dry wants V2_DNR_PARTS (a scratch folder for the parts)'
PLACE = 'C:/voxelbit/source/places/diablo'
LIVE = PLACE + '/bake/dia100'
STAGE = os.environ.get('V2_DNR_STAGE', PLACE + '/bake/dia100DNR')   # (a test: staged files elsewhere)
# --dry: the parts are written to V2_DNR_PARTS (a scratch folder), never beside the live files
PARTS = os.environ.get('V2_DNR_PARTS', '')
W = 100000
E0, N1 = 589400.0, 5447200.0
CORE = 5000
NO_CLASSES = (5, 9, 12)   # water, beach sand, paved road (meta_seams.NO_TREE_CLASSES)
LOG = open(os.path.join(Wt.DNR, 'splice.log'), 'a', buffering=1, encoding='utf-8')


def log(*a):
    s = time.strftime('%H:%M:%S ') + ' '.join(str(x) for x in a)
    print(s, flush=True)
    LOG.write(s + '\n')


def stop(msg):
    log('splice: STOPPED -- ' + msg + ' (nothing live changed after this point)')
    sys.exit(1)


def game_running():
    r = subprocess.run(['tasklist', '/FI', 'IMAGENAME eq v1.exe'], capture_output=True, text=True)
    return 'v1.exe' in r.stdout.lower()


def wait():
    said = set()
    while True:
        s = open(os.path.join(Wt.DNR, 'stage.log'), encoding='utf-8').read() if os.path.exists(os.path.join(Wt.DNR, 'stage.log')) else ''
        if 'stage: FAILED' in s.split('stage: all')[-1]:
            stop('the staging failed (dnr/stage.log)')
        if 'stage: DONE' in s:
            if not game_running():
                return
            if 'game' not in said:
                log('splice: staged; waiting for the game (v1.exe) to close')
                said.add('game')
        elif 'stage' not in said:
            log('splice: waiting for the staging (dnr/stage.log)')
            said.add('stage')
        time.sleep(60)


def load(p, stride):
    b = open(p, 'rb').read()
    n = struct.unpack('<i', b[8:12])[0]
    return b[:8], np.frombuffer(b[12:12 + 4 * stride * n], np.float32).reshape(n, stride).copy(), b[12 + 4 * stride * n:]


def save(p, magic, a, tail=b''):
    with open(p, 'wb') as f:
        f.write(magic + struct.pack('<i', len(a)) + np.ascontiguousarray(a, np.float32).tobytes() + tail)


def part(live):
    return os.path.join(PARTS, os.path.basename(live) + '.part') if DRY else live + '.part'


def swap(live, part):
    """live -> live.before-dnr (a hard link: kept once), then part takes live's name"""
    if DRY:
        log('  (dry) would put %s in place of %s' % (os.path.basename(part), os.path.basename(live)))
        return
    if os.path.exists(live) and not os.path.exists(live + '.before-dnr'):
        os.link(live, live + '.before-dnr')
    os.replace(part, live)


def dnr_windows():
    out = []
    for w, v in Wt.targets().items():
        i, j = map(int, w[4:].split('_'))
        out.append((w, i * 1000 + 400.0, j * 1000 + 200.0))
    return out


def cover_grid(wins):
    """50 m cells over the block (block metres: x = E - E0, z = N1 - N): True where a DNR window's survey has returns"""
    from scipy import ndimage
    g = np.zeros((W // 50, W // 50), bool)
    core = np.zeros_like(g)
    for w, ce, cn in wins:
        sp = os.path.join(Wt.WORK, w, 'surface.npz')
        bx, bz = int(ce - E0) // 50, int(N1 - cn) // 50
        core[bz:bz + CORE // 50, bx:bx + CORE // 50] = True
        if not os.path.exists(sp):
            log('  %s: no surface.npz -- its cells left as they are' % w)
            continue
        z = np.load(sp)
        h, e0, n1 = z['h'], float(z['e0']), float(z['n1'])
        ox, oz = int(round(e0 - E0)), int(round(N1 - n1))
        assert ox % 50 == 0 and oz % 50 == 0 and h.shape[0] % 50 == 0, (w, ox, oz, h.shape)
        k = h.shape[0] // 50
        a = (h > 0).reshape(k, 50, k, 50).any(axis=(1, 3))
        r0, c0 = oz // 50, ox // 50
        rs, cs = slice(max(0, r0), min(g.shape[0], r0 + k)), slice(max(0, c0), min(g.shape[1], c0 + k))
        g[rs, cs] |= a[rs.start - r0:rs.stop - r0, cs.start - c0:cs.stop - c0]
    g = ndimage.binary_dilation(g, iterations=3)   # (150 m: a lake or a bare snowfield inside the survey stays covered at its rim)
    return g & core, core


def in_grid(g, bx, bz):
    i = np.clip((bx // 50).astype(np.int64), 0, g.shape[1] - 1)
    j = np.clip((bz // 50).astype(np.int64), 0, g.shape[0] - 1)
    return g[j, i]


COV = None


def ok_ground(bx, bz):
    """not on water / beach sand / road (the live 1 m cover, after every pass), not on or by a house"""
    global COV
    if COV is None:
        COV = np.memmap(LIVE + '.vbcov', np.uint8, 'r', 210, (2, W, W))
    i = np.clip(bx.astype(np.int64), 0, W - 1)
    j = np.clip(bz.astype(np.int64), 0, W - 1)
    o = np.argsort(j * W + i)   # (row order: the 20 GB file read front to back)
    cls = np.empty(len(i), np.uint8)
    cls[o] = np.asarray(COV[0][j[o], i[o]]) >> 4
    keep = ~np.isin(cls, NO_CLASSES)
    keep &= ~near_house(bx - W / 2, bz - W / 2)
    return keep


HOUSES = None


def near_house(px, pz, clear=2.0):
    global HOUSES
    if HOUSES is None:
        HOUSES = []
        if os.path.exists(LIVE + '.vbhouses'):
            b = open(LIVE + '.vbhouses', 'rb').read()
            n = struct.unpack('<i', b[8:12])[0]
            o = 12
            for _ in range(n):
                npt = struct.unpack('<i', b[o:o + 4])[0]
                o += 32
                p = np.frombuffer(b[o:o + 8 * npt], np.float32).reshape(-1, 2).astype(np.float64)
                o += 8 * npt
                HOUSES.append((p[:, 0], p[:, 1]))
    gone = np.zeros(len(px), bool)
    for x, z in HOUSES:
        c = np.flatnonzero((px >= x.min() - clear) & (px <= x.max() + clear) & (pz >= z.min() - clear) & (pz <= z.max() + clear))
        if not len(c):
            continue
        cx, cz = px[c], pz[c]
        inside = np.zeros(len(c), bool)
        dmin = np.full(len(c), 1e30)
        m = len(x)
        for k in range(m):
            ax, az, bx_, bz_ = x[k], z[k], x[(k + 1) % m], z[(k + 1) % m]
            inside ^= ((az > cz) != (bz_ > cz)) & (cx < (bx_ - ax) * (cz - az) / ((bz_ - az) if bz_ != az else 1e-12) + ax)
            dx, dz = bx_ - ax, bz_ - az
            t = np.clip(((cx - ax) * dx + (cz - az) * dz) / max(dx * dx + dz * dz, 1e-12), 0.0, 1.0)
            dmin = np.minimum(dmin, np.hypot(cx - (ax + dx * t), cz - (az + dz * t)))
        gone[c[inside | (dmin <= clear)]] = True
    return gone


def plants(ext, cov, lean=False):
    """live crowns in the cover out, the staged DNR crowns (filtered) appended"""
    magic, live, tail = load(LIVE + ext, 4)
    _, new, _ = load(STAGE + ext, 4)
    out = in_grid(cov, live[:, 0], live[:, 1])
    k0 = len(new)
    new = new[ok_ground(new[:, 0].astype(np.float64), new[:, 1].astype(np.float64))]
    log('  %s: live %d, %d of them in the DNR cover out; DNR %d, %d on water / sand / road / houses dropped -> %d in'
        % (ext, len(live), int(out.sum()), k0, k0 - len(new), len(new)))
    if len(new) == 0 and ext == '.vbtrees':
        stop('no DNR trees staged')
    if ext == '.vbtrees' and len(new) < 0.3 * out.sum():
        stop('%d lidar trees would replace %d -- too few, looks wrong' % (len(new), int(out.sum())))
    allr = np.concatenate([live[~out], new])
    save(part(LIVE + ext), magic, allr, tail)
    if lean:
        lb = open(LIVE + ext + '.lean', 'rb').read()
        n = struct.unpack('<i', lb[8:12])[0]
        if n != len(live):
            stop('.lean holds %d records, .vbtrees %d' % (n, len(live)))
        la = np.frombuffer(lb[12:12 + n], np.uint8)
        with open(part(LIVE + ext + '.lean'), 'wb') as f:
            f.write(lb[:8] + struct.pack('<i', len(allr)) + la[~out].tobytes() + bytes(len(new)))
    return len(allr)


def rocks_index(f):
    mg = f.read(8)
    hd = f.read(12)
    tc, tx, ty = struct.unpack('<3i', f.read(12))
    n = tx * ty
    off = np.frombuffer(f.read(8 * n), np.uint64).copy()
    ln = np.frombuffer(f.read(4 * n), np.uint32).copy()
    return mg, hd, (tc, tx, ty), off, ln


def outcrops():
    src = STAGE + '.vboutcrops'
    ds = (os.path.join(PARTS, 'despiked.vboutcrops') if DRY else STAGE + '.despiked.vboutcrops')
    if not os.path.exists(ds):
        r = subprocess.run([os.path.join(TOOLS, 'rockspike.exe'), src, ds + '.part'], capture_output=True, text=True)
        log('  rockspike exit %d: %s' % (r.returncode, (r.stdout.strip().splitlines() or ['?'])[-1]))
        if r.returncode != 0:
            stop('rockspike failed on the staged outcrops')
        os.replace(ds + '.part', ds)
    with open(LIVE + '.vboutcrops', 'rb') as fl, open(ds, 'rb') as fn:
        lm, lh, lt, loff, lln = rocks_index(fl)
        nm, nh, nt, noff, nln = rocks_index(fn)
        if lm != nm or lh != nh or lt != nt:
            stop('the staged outcrops are not on the live lattice (%r %r %r / %r %r %r)' % (lm, lh, lt, nm, nh, nt))
        add = np.flatnonzero((loff == 0) & (noff != 0))
        both = int(((loff != 0) & (noff != 0)).sum())
        log('  .vboutcrops: live %d tiles; DNR %d -- %d added, %d where both have one (the live kept)'
            % (int((loff != 0).sum()), int((noff != 0).sum()), len(add), both))
        if len(add) == 0:
            stop('no outcrop tiles to add')
        pp = part(LIVE + '.vboutcrops')
        shutil.copyfile(LIVE + '.vboutcrops', pp)
        with open(pp, 'r+b') as fo:
            fo.seek(0, 2)
            for k in add:
                fn.seek(int(noff[k]))
                blob = fn.read(int(nln[k]))
                loff[k], lln[k] = fo.tell(), len(blob)
                fo.write(blob)
            fo.seek(32)
            fo.write(loff.tobytes())
            fo.write(lln.tobytes())


def main():
    if '--now' not in sys.argv:
        wait()
    if game_running() and not DRY:
        stop('the game is running')
    t0 = time.time()
    log('splice: start%s' % (' (DRY)' if DRY else ''))
    wins = dnr_windows()
    cov, core = cover_grid(wins)
    log('  cover: %.0f km2 of the DNR windows\' %.0f km2 core' % (cov.sum() * 0.0025, core.sum() * 0.0025))
    # build every part first; swap only when all are made
    nt = plants('.vbtrees', cov, lean=True)
    ns = plants('.vbshrubs', cov)
    bm, bl, bt = load(LIVE + '.vbboulders', 8)
    _, bn, _ = load(STAGE + '.vbboulders', 8)
    k0 = len(bn)
    bn = bn[ok_ground(bn[:, 0].astype(np.float64) + W / 2, bn[:, 1].astype(np.float64) + W / 2)]
    log('  .vbboulders: live %d; DNR %d, %d on water / sand / road / houses dropped -> %d in' % (len(bl), k0, k0 - len(bn), len(bn)))
    if len(bn) == 0:
        stop('no DNR boulders staged')
    save(part(LIVE + '.vbboulders'), bm, np.concatenate([bl, bn]), bt)
    outcrops()
    log('splice: parts made in %.0f min -- swapping' % ((time.time() - t0) / 60))
    if game_running() and not DRY:
        stop('the game started meanwhile -- parts left as *.part')
    for ext in ('.vbtrees', '.vbtrees.lean', '.vbshrubs', '.vbboulders', '.vboutcrops'):
        swap(LIVE + ext, part(LIVE + ext))
    gu = LIVE + '.vbtrees.giants-undo.npz'
    if os.path.exists(gu) and not DRY:
        os.replace(gu, gu + '.before-dnr')
    # MOSS: every window's moss.npz again (the DNR windows' are new); the old .vbmoss kept the same way
    if not DRY:
        mo = LIVE + '.vbmoss'
        if os.path.exists(mo) and not os.path.exists(mo + '.before-dnr'):
            os.link(mo, mo + '.before-dnr')
            os.remove(mo)
        r = subprocess.run([sys.executable, os.path.join(TOOLS, 'moss_scan.py'), '--place', 'diablo', '--km', '100'],
                           capture_output=True, text=True)
        log('  moss exit %d: %s' % (r.returncode, (r.stdout.strip().splitlines() or ['?'])[-1]))
        if r.returncode != 0 or not os.path.exists(mo):
            if os.path.exists(mo + '.before-dnr'):
                os.link(mo + '.before-dnr', mo) if not os.path.exists(mo) else None
            log('  moss FAILED -- the old .vbmoss put back')
    log('splice: DONE in %.0f min -- %d trees, %d shrubs live; the old files are *.before-dnr' % ((time.time() - t0) / 60, nt, ns))


if __name__ == '__main__':
    try:
        main()
    except SystemExit:
        raise
    except BaseException as e:
        log('splice: FAILED -- %r (the live files are as they were unless a swap was logged)' % (e,))
        raise
