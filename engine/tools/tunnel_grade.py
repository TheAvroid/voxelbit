"""THE ROAD THROUGH EVERY TUNNEL, LEVEL (user 2026-11-17, a photo from inside SR 20's short tunnel on dia50: "the road doesnt
go through the caves: make sure the road goes all the way through").

    py -3 tools/tunnel_grade.py --place diablo --km 50 [--dry-run]
    py -3 tools/tunnel_grade.py --place diablo --km 50 --undo

The engine digs a tunnel (world/app_tunnel.cpp) on a floor graded between the road just outside its portals (the DEM 8 m
out), but it can only take ground AWAY: where the hill along the line dips BELOW that floor -- SR 20's 37 m tunnel has a
meadow hollow a metre under its road for ~10 m inside the west portal -- the floor had a pit in it, and the portals' open
cuts were dug earth. Here, once, in the bake, along each tunnel's line (between its ends, `width` across):

- ground under the floor is FILLED up to it, with a 1:1 bank either side (kBankM);
- ground over it by less than the bore's roof + kTunnelCoverM (the engine's open cut) is LOWERED to it, a 2:3 cut bank;
- those open columns become road (cover class 12); trees, bushes and boulders on the changed ground go;
- columns under enough hill for a roof are left -- the engine's bore goes through them.

The floor is the engine's: f = DEM 8 m outside each end, linear between. Undo: <bake>.tunnelgrade-undo.npz (cells, old
height, old cover byte); plants kept once as .before-tunnelgrade. Rebuilds the .vbtile. Refuses while v1.exe runs.
"""
import os, shutil, struct, subprocess, sys
import numpy as np

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from places import P, NAME

KM = int(sys.argv[sys.argv.index('--km') + 1]) if '--km' in sys.argv else P['km']
W = KM * 1000
BAKE = P['dir'] + '/bake/%s%d' % (P['prefix'], KM)
TOOLS = os.path.dirname(os.path.abspath(__file__))
UNDO = BAKE + '.tunnelgrade-undo.npz'
kTunnelWallM, kTunnelCoverM = 4.6, 1.6   # (app_tunnel.inl)
kBankM = 8.0


def log(s):
    print(s, flush=True)


def game_running():
    """The map's .vbtile in use -- a game streaming THIS map (another map's game, a shader warm-up, a test: not). Windows
    will not rename a file another process has open, so a rename there and back is the test (user 2026-11-20: "so I cant
    open ui.bat while you keep working?" -- any v1.exe used to stop every pass)"""
    t = BAKE + '.vbtile'
    if not os.path.exists(t):
        return False
    try:
        os.rename(t, t + '.chk')
        os.rename(t + '.chk', t)
        return False
    except PermissionError:
        return True


def tunnels():
    b = open(BAKE + '.vbtunnels', 'rb').read()
    assert b[:7] == b'VBTUNL1'
    n = struct.unpack('<i', b[8:12])[0]
    o, out = 12, []
    for _ in range(n):
        npt, w, h = struct.unpack('<iff', b[o:o + 12])
        o += 12
        p = np.frombuffer(b[o:o + 8 * npt], np.float32).reshape(-1, 2).astype(np.float64)
        o += 8 * npt
        out.append((p, w, h))
    return out


def nearest(p, x, z):
    """distance to the polyline, distance along it, its length -- for arrays of points (x, z)"""
    best = np.full(x.shape, 1e30)
    bestS = np.zeros(x.shape)
    s = 0.0
    for k in range(len(p) - 1):
        a, b = p[k], p[k + 1]
        d = b - a
        L2 = float(d @ d)
        L = np.sqrt(L2)
        t = np.clip(((x - a[0]) * d[0] + (z - a[1]) * d[1]) / max(L2, 1e-9), 0.0, 1.0)
        dist = np.hypot(a[0] + d[0] * t - x, a[1] + d[1] * t - z)
        m = dist < best
        best[m], bestS[m] = dist[m], s + t[m] * L
        s += L
    return best, bestS, s


def main():
    if '--undo' in sys.argv:
        if game_running():
            sys.exit('tunnel_grade: the game is running -- close it first.')
        with np.load(UNDO) as u:
            cells, oh, oc = u['cells'], u['h'], u['c']
        dem = np.memmap(BAKE + '.vbdem', np.float32, 'r+', 104, (W, W)).reshape(-1)
        cov = np.memmap(BAKE + '.vbcov', np.uint8, 'r+', 210, (2, W, W))
        dem[cells] = oh
        cov[0].reshape(-1)[cells] = oc
        dem.flush(), cov.flush()
        del dem, cov
        for ext in ('.vbtrees', '.vbshrubs', '.vbboulders'):
            if os.path.exists(BAKE + ext + '.before-tunnelgrade'):
                os.replace(BAKE + ext + '.before-tunnelgrade', BAKE + ext)
        os.remove(UNDO)
        log('tunnel_grade: undone (%d cells)' % len(cells))
        retile()
        return
    dry = '--dry-run' in sys.argv
    if not dry and game_running():
        sys.exit('tunnel_grade: the game is running -- it streams this map from the .vbtile this rewrites. Close it first.')
    if not dry and os.path.exists(UNDO):
        sys.exit('tunnel_grade: already applied -- --undo first')
    dem = np.memmap(BAKE + '.vbdem', np.float32, 'r' if dry else 'r+', 104, (W, W))
    cov = np.memmap(BAKE + '.vbcov', np.uint8, 'r' if dry else 'r+', 210, (2, W, W))

    def H(x, z):
        return float(dem[int(np.floor(z + W / 2)), int(np.floor(x + W / 2))])

    all_cells, all_h, all_c = [], [], []
    for ti, (p, width, crownH) in enumerate(tunnels()):
        half = 0.5 * width
        crown = max(crownH, kTunnelWallM + 0.5)

        def outside(a, b):
            d = p[b] - p[a]
            d /= max(np.hypot(*d), 1e-6)
            return H(p[b][0] + d[0] * 8.0, p[b][1] + d[1] * 8.0)
        f0, f1 = outside(1, 0), outside(len(p) - 2, len(p) - 1)
        pad = half + kBankM + 1.0
        x0, z0 = p[:, 0].min() - pad, p[:, 1].min() - pad
        x1, z1 = p[:, 0].max() + pad, p[:, 1].max() + pad
        i0, i1 = int(np.floor(x0 + W / 2)), int(np.ceil(x1 + W / 2))
        j0, j1 = int(np.floor(z0 + W / 2)), int(np.ceil(z1 + W / 2))
        ii, jj = np.meshgrid(np.arange(i0, i1), np.arange(j0, j1))
        cx, cz = ii + 0.5 - W / 2, jj + 0.5 - W / 2
        d, s, L = nearest(p, cx, cz)
        inside = (s > 1e-3) & (s < L - 1e-3)
        u = np.clip(s / max(L, 1e-6), 0.0, 1.0)
        floor = f0 + (f1 - f0) * u
        h = np.asarray(dem[j0:j1, i0:i1], np.float64)
        # the centreline's own ground at each column's `s` (open there: fill or cut; else the bore)
        ss = np.linspace(0.0, L, max(2, int(L / 0.5) + 1))
        cum = np.concatenate([[0.0], np.cumsum(np.hypot(*np.diff(p, axis=0).T))])
        px = np.interp(ss, cum, p[:, 0])
        pz = np.interp(ss, cum, p[:, 1])
        hc = np.array([H(a, b) for a, b in zip(px, pz)])
        hcol = np.interp(s, ss, hc)
        e = np.clip(d / half, 0.0, 1.0)
        roof = kTunnelWallM + (crown - kTunnelWallM) * np.sqrt(np.maximum(0.0, 1.0 - e * e))
        road = inside & (d <= half)
        new = h.copy()
        fillC = hcol < floor                                   # (the centre under the road: a fill there)
        cutC = (hcol >= floor) & (hcol < floor + crown + kTunnelCoverM)   # (the centre an open cut)
        # on the road: fill up, or cut down where there is no roof's worth of hill over it
        m_fill = road & (h < floor)
        m_cut = road & (h > floor) & (h < floor + roof + kTunnelCoverM)
        new[m_fill | m_cut] = floor[m_fill | m_cut]
        # the banks
        side = inside & (d > half) & (d <= half + kBankM)
        bank_fill = side & fillC
        new[bank_fill] = np.maximum(h[bank_fill], floor[bank_fill] - (d[bank_fill] - half))
        bank_cut = side & cutC
        new[bank_cut] = np.minimum(new[bank_cut], floor[bank_cut] + 1.5 * (d[bank_cut] - half))
        changed = np.abs(new - h) > 0.02
        paved = road & (new <= floor + 0.05)
        c0 = np.asarray(cov[0, j0:j1, i0:i1])
        touch = changed | paved
        log('tunnel %d: %.0f m, %.1f m wide, floor %.1f -> %.1f m ASL; filled %d cells (most %.1f m), cut %d (most %.1f m), '
            'banks %d, %d made road' % (ti, L, width, f0, f1, int(m_fill.sum()), float((floor - h)[m_fill].max()) if m_fill.any() else 0.0,
                                        int(m_cut.sum()), float((h - floor)[m_cut].max()) if m_cut.any() else 0.0,
                                        int((changed & side).sum()), int(paved.sum())))
        if not touch.any():
            continue
        tj, tii = np.nonzero(touch)
        flat = (tj.astype(np.int64) + j0) * W + (tii.astype(np.int64) + i0)
        all_cells.append(flat)
        all_h.append(h[tj, tii].astype(np.float32))
        all_c.append(c0[tj, tii])
        if not dry:
            nb = c0.copy()
            nb[paved] = np.uint8(12 << 4) | (nb[paved] & 15)
            dem[j0:j1, i0:i1] = new.astype(np.float32)
            cov[0, j0:j1, i0:i1] = nb
    if not all_cells:
        log('tunnel_grade: nothing to change')
        return
    cells = np.concatenate(all_cells)
    if dry:
        log('tunnel_grade: %d cells would change (dry run)' % len(cells))
        return
    np.savez(UNDO, cells=cells, h=np.concatenate(all_h), c=np.concatenate(all_c))
    dem.flush(), cov.flush()
    del dem, cov
    cs = np.sort(cells)

    def on(i, j):
        f = np.clip(j, 0, W - 1).astype(np.int64) * W + np.clip(i, 0, W - 1).astype(np.int64)
        k = np.minimum(np.searchsorted(cs, f), len(cs) - 1)
        return cs[k] == f

    for ext, stride, off in (('.vbtrees', 4, 0.0), ('.vbshrubs', 4, 0.0), ('.vbboulders', 8, W / 2)):
        pth = BAKE + ext
        if not os.path.exists(pth):
            continue
        b = open(pth, 'rb').read()
        n = struct.unpack('<i', b[8:12])[0]
        a = np.frombuffer(b[12:12 + 4 * stride * n], np.float32).reshape(n, stride)
        o = on(np.floor(a[:, 0] + off), np.floor(a[:, 1] + off))
        if not o.any():
            continue
        if not os.path.exists(pth + '.before-tunnelgrade'):
            shutil.copyfile(pth, pth + '.before-tunnelgrade')
        k = a[~o]
        with open(pth + '.part', 'wb') as f:
            f.write(b[:8] + struct.pack('<i', len(k)) + k.tobytes())
        os.replace(pth + '.part', pth)
        log('  %s: %d of %d off the graded road' % (ext, int(o.sum()), n))
    retile()


def retile():
    r = subprocess.run([os.path.join(TOOLS, 'vbtiles.exe'), BAKE + '.vbdem', BAKE + '.vbcov', BAKE + '.vbtile.part'],
                       capture_output=True, text=True)
    log('vbtiles exit %d %s' % (r.returncode, (r.stdout.strip().splitlines() or [''])[-1]))
    if r.returncode:
        sys.exit(r.stderr[-2000:])
    os.replace(BAKE + '.vbtile.part', BAKE + '.vbtile')


if __name__ == '__main__':
    main()
