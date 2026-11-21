"""city_gen.py -- A CITY'S BUILDINGS, ROOFS AND STREETS for tools/live_lidar_test.py (user 2026-11-10, Times Square on
earth.bat: "building still do not look that great ... any other improvements we can make?" -> "do all of them").

The data says WHERE and HOW BIG; this draws it:
  * MASSING: NYC's own footprint and official roof height a building (data.cityofnewyork.us 5zhs-2jue), its setbacks
    from the lidar -- clustered into a few tiers, each tier cleaned with 3 m squares and nested in the one under it, so a
    tower steps back in crisp storeys instead of the survey's noise.
  * FACADES with depth: a style a building by height and age -- a glass curtain wall with standing mullions; pre-war
    masonry with punched, recessed windows, piers, floor ledges and a cornice; post-war ribbon windows; brick only low
    and old -- a shopfront at the street, and the voxels in front of the wall (piers, ledges, cornices, billboards)
    really stand out of it, so the light finds their edges.
  * BILLBOARDS: big framed screens standing 0.3 m off the street walls, 5-40 m up, each its own generated graphic
    (a gradient, a disc, lines of "type") -- no real ads, no brands.
  * ROOFS: a parapet round every roof, a mechanical penthouse on the top tier, a timber water tank on an old low one.
  * STREETS: raised sidewalks with a curb, street lights along the curbs, a signal head on every other one.
  * THE EDGE: a ring of plain backdrop buildings round the patch, so a street ends in a wall, not in the sky.
Everything goes into the caller's parts lists (voxel coords, RGB) -- see live_lidar_test.py.
"""
import numpy as np
from scipy import ndimage
from scipy.cluster.vq import kmeans2


def h32(*a):
    x = 2166136261
    for v in a:
        x = ((x ^ (int(v) & 0xFFFFFFFF)) * 16777619) & 0xFFFFFFFF
        x ^= x >> 13
    return x


def fill_nearest(a):
    hole = ~np.isfinite(a)
    if hole.all():
        return np.zeros_like(a)
    _d, (ii, jj) = ndimage.distance_transform_edt(hole, return_indices=True)
    return a[ii, jj]


C = lambda *v: np.array(v, np.float32)   # noqa: E731
GLASS = [C(40, 56, 72), C(44, 64, 68), C(56, 62, 72), C(70, 62, 52), C(50, 70, 94), C(64, 74, 82)]
STONE = [C(206, 198, 182), C(188, 180, 166), C(170, 160, 146), C(214, 208, 196), C(150, 146, 140)]
BRICK = [C(150, 82, 64), C(132, 70, 56), C(166, 104, 80), C(118, 86, 72)]
PANEL = [C(150, 154, 160), C(120, 126, 134), C(176, 172, 164), C(96, 100, 108)]
# THE SCREEN MARKER (user 2026-11-10: "can you animate the bill boards"): a billboard's face and a shop's sign band wear
# this exact colour; the engine makes it one material the tracer animates (World::buildLevelPalette -> Trace.cs.slang
# screenGlow). The caller keeps it out of its colour quantising and its tone curve.
SCREEN = C(1, 1, 254)
BRIGHT = [C(255, 40, 110), C(30, 190, 255), C(255, 214, 40), C(110, 255, 90), C(255, 110, 30), C(180, 70, 255),
          C(255, 255, 255), C(30, 80, 255), C(255, 60, 60), C(20, 230, 200)]


class Ctx:
    """What the caller hands in: the grid (N cells a side, V m), the ground's top voxel a column (gv), zmin, the photo,
    the lidar's highest return a cell (TOPALL, metres ASL), and the parts lists to fill."""

    def __init__(self, **kw):
        self.__dict__.update(kw)

    def add(self, p, c):
        if len(p):
            self.parts_p.append(np.asarray(p, np.int32))
            self.parts_c.append(np.asarray(c, np.float32))


# -------------------------------------------------------------------------------------------------- MASSING
def tiers(mm, lidar, H, cap):
    """Per cell height (m) for the footprint mm: the official roof H on the tallest part, the lidar's setbacks as a few
    clean nested tiers under it."""
    t = np.where(mm & np.isfinite(lidar) & (lidar > 3.0), lidar, np.nan)
    if np.isfinite(t).sum() < 80 or H < 8.0:
        return np.where(mm, min(H, cap), 0.0)
    t = np.clip(ndimage.median_filter(fill_nearest(t), 15), 3.0, H)
    vals = t[mm].astype(np.float64).reshape(-1, 1)
    k = min(3, max(1, len(np.unique(np.round(vals)))))
    cent, _ = kmeans2(vals, k, minit='++', seed=7)
    levels = sorted(set([round(float(H), 1)] + [round(float(c), 1) for c in cent.ravel() if c > 3.0]))
    merged = []
    for L in levels:                       # (two tiers nearer than 4 m are one)
        if merged and L - merged[-1] < 4.0:
            merged[-1] = L
        else:
            merged.append(L)
    out = np.where(mm, merged[0], 0.0)
    prev = mm.copy()
    top_m = None
    for L in merged[1:]:
        m = mm & (t >= L - 2.0)
        m = ndimage.binary_opening(m, np.ones((31, 31)))
        m = ndimage.binary_closing(m, np.ones((21, 21))) & prev
        if m.sum() < 2500:                 # (under 25 m2: noise, not a tier)
            continue
        out[m] = L
        prev, top_m = m, m
    if out[mm].max() < H - 4.0:            # (the survey missed the tower's top: its highest tier IS the roof)
        hi = out == out[mm].max()
        out[hi & mm] = H
    return np.minimum(out, cap)


# -------------------------------------------------------------------------------------------------- ONE BUILDING
def building(ctx, rec, bidx, backdrop=False):
    N, V = ctx.N, ctx.V
    m = rec['mask']
    ix, jx = np.nonzero(m)
    if not len(ix):
        return
    pad = 30
    i0, i1, j0, j1 = max(ix.min() - pad, 0), min(ix.max() + pad + 1, N), max(jx.min() - pad, 0), min(jx.max() + pad + 1, N)
    mm = m[i0:i1, j0:j1]
    gw = ctx.gv[i0:i1, j0:j1]
    Gm = float(np.median(ctx.G[m]))
    baseV = int(round((Gm - ctx.zmin) / V))
    H = float(rec['H'])
    year = int(rec.get('year') or 1950)
    hb = h32(rec.get('bin', bidx), 77)
    lidar = ctx.TOPALL[i0:i1, j0:j1] - Gm
    hm = tiers(mm, lidar, H, ctx.capM) if not backdrop else np.where(mm, H, 0.0)
    topV = np.where(mm, baseV + np.round(hm / V).astype(np.int32), gw)
    # THE STYLE: by height and age
    if backdrop:
        style = 'punched'
    elif H > 100:
        style = 'curtain' if hb % 10 < 7 else 'ribbon'
    elif H > 30:
        style = 'punched' if year < 1946 else ('ribbon' if hb % 2 else 'curtain')
    else:
        style = 'punched'
    is_brick = style == 'punched' and H <= 35 and year < 1940 and hb % 3 != 0
    if style == 'punched':
        wall = BRICK[hb % len(BRICK)] if is_brick else STONE[hb % len(STONE)]
    elif style == 'ribbon':
        wall = PANEL[hb % len(PANEL)]
    else:
        wall = GLASS[hb % len(GLASS)] * 1.1
    glass = GLASS[(hb >> 4) % len(GLASS)]
    FH = 33 + hb % 6                       # a storey, voxels
    WW = 8 + (hb >> 3) % 6                 # a window's width
    WS = WW + 9 + (hb >> 6) % 10           # ...and its pitch
    WH = 15 + (hb >> 9) % 6                # ...and height
    # THE COLUMNS: the outer 0.2 m whole, inside only the exposed part (setback walls) and the roof's top 0.3 m
    nb = np.pad(topV, 1, mode='edge')
    tn = [nb[2:, 1:-1], nb[:-2, 1:-1], nb[1:-1, 2:], nb[1:-1, :-2]]          # +i, -i, +j, -j
    nmin = np.minimum.reduce(tn)
    dd = ndimage.distance_transform_edt(mm)
    ci, cj = np.nonzero(mm)
    lo = gw[ci, cj] + 1
    hi = topV[ci, cj]
    zs = np.where(dd[ci, cj] <= 2, lo, np.maximum(lo, np.minimum(nmin[ci, cj] - 1, hi - 2)))
    n = np.maximum(hi - zs + 1, 0)
    rep = np.repeat(np.arange(len(ci)), n)
    z = zs[rep] + (np.arange(int(n.sum())) - np.repeat(np.cumsum(n) - n, n))
    gi, gj = ci[rep] + i0, cj[rep] + j0
    # facing: the first neighbour lower than this voxel, its direction the wall's outward normal
    t0, t1, t2, t3 = (t[ci, cj][rep] for t in tn)
    face = z > nmin[ci, cj][rep]
    di = np.select([t0 < z, t1 < z], [1, -1], 0)
    dj = np.where(di == 0, np.select([t2 < z, t3 < z], [1, -1], 0), 0)
    along = np.where(di != 0, gj, gi)
    zr = z - baseV
    fl, f = zr // FH, zr % FH
    street = (nmin[ci, cj][rep] <= gw[ci, cj][rep] + 3)                       # (onto the street, not a setback roof)
    top = z == hi[rep]
    col = np.tile(wall, (len(z), 1))
    out_p, out_c = [], []                  # protrusions: (offset k, mask, colour)

    def bump(mask, k, colour):
        if mask.any():
            out_p.append(np.stack([gi[mask] + di[mask] * k, gj[mask] + dj[mask] * k, z[mask]], 1))
            out_c.append(np.broadcast_to(colour, (int(mask.sum()), 3)) if np.ndim(colour) == 1 else colour[mask])

    a = along % WS
    above = zr >= FH + 8                   # (above the ground floor)
    if style == 'curtain':
        win = face & above & (f >= 3)
        col = np.where(win[:, None], glass * (0.92 + 0.16 * ((((along // 15) * 7 + fl * 3) % 5) == 0))[:, None], col)
        col = np.where((face & above & (f < 3))[:, None], glass * 0.7, col)                     # spandrel band
        bump(face & above & (along % 15 == 0), 1, C(176, 180, 188))                             # mullions
        bump(face & above & (f == 0), 1, C(150, 154, 160))
    elif style == 'ribbon':
        win = face & above & (f >= 10) & (f < 10 + WH + 4) & ((along % 12) != 0)
        col = np.where(win[:, None], glass, col)
        bump(face & above & (f == 9), 1, wall * 1.08)                                           # sill ledge
    else:
        win = face & above & (f >= 10) & (f < 10 + WH) & (a >= 4) & (a < 4 + WW)
        frame = face & above & ~win & (f >= 9) & (f <= 10 + WH) & (a >= 3) & (a <= 4 + WW)
        if is_brick:
            col = col * np.where((z % 3 == 0) | (((along + 3 * ((z // 3) % 2)) % 6) == 0), 1.18, 1.0)[:, None]
        col = np.where(frame[:, None], C(226, 222, 212), col)
        # the glass sits a voxel back: the wall voxel there is glass, and the pier between stands a voxel out
        col = np.where(win[:, None], glass * (0.85 + 0.3 * ((h32(hb) + fl * 13 + along // WS * 7) % 4 == 0))[:, None], col)
        bump(face & above & ~win & ~frame & ((a < 3) | (a > 4 + WW)) & (f >= 6), 1, wall * 1.06)   # piers
        bump(face & above & (f < 3), 1, wall * 1.1)                                                  # floor ledges
        corn = face & (z >= hi[rep] - 6) & (z <= hi[rep] - 2)
        bump(corn, 1, wall * 1.15)
        bump(corn & (z >= hi[rep] - 5) & (z <= hi[rep] - 3), 2, wall * 1.2)                          # the cornice
    # THE STREET FRONT: shop glass in dark frames, a sign band over it
    sf = face & street & (zr < FH + 8)
    shop = sf & (zr >= 3) & (zr < FH - 4) & ((along % 42) >= 4)
    col = np.where(sf[:, None], C(34, 34, 38), col)
    col = np.where(shop[:, None], C(96, 118, 132), col)
    col = np.where((sf & (zr >= FH - 2) & (zr < FH + 6))[:, None], SCREEN if ctx.signs else BRIGHT[(hb >> 2) % len(BRIGHT)] * 0.8, col)
    # THE ROOF: a slab, and a parapet round its edge
    col = np.where(top[:, None], C(92, 92, 96), col)
    ctx.add(np.stack([gi, gj, z], 1), col)
    edge_top = top & face
    if edge_top.any():
        pz = z[edge_top]
        for k in range(1, 9):
            ctx.add(np.stack([gi[edge_top], gj[edge_top], pz + k], 1), np.tile(wall * 0.95, (len(pz), 1)))
    for p_, c_ in zip(out_p, out_c):
        ctx.add(p_, c_)
    if backdrop:
        return
    # THE BILLBOARDS: framed screens 0.3 m off the street walls, 5-40 m up
    if ctx.signs:
        PW = 90 + hb % 110
        PH = 70 + (hb >> 5) % 90
        zb = zr - 50
        pid = (along // PW) * 31 + np.maximum(zb, 0) // PH
        sel = face & street & (zb >= 0) & (zr < 400) & ((pid * 2654435761 + hb) % 100 < 55)
        n0 = len(out_p)
        if sel.any():
            pa, pz_ = along % PW, zb % PH
            gut = (pa < 4) | (pa >= PW - 4) | (pz_ < 3) | (pz_ >= PH - 3)
            on = sel & ~gut
            rim = on & ((pa < 7) | (pa >= PW - 7) | (pz_ < 6) | (pz_ >= PH - 6))
            k1 = (pid * 40503 + hb) % len(BRIGHT)
            k2 = (pid * 69069 + hb * 3 + 1) % len(BRIGHT)
            k3 = (pid * 2246822519 + hb * 5 + 2) % len(BRIGHT)
            B = np.stack(BRIGHT)
            u = (pz_ / max(PH - 1, 1))[:, None]
            g = B[k1] * (1 - u) + B[k2] * u
            cx, cy, r = PW * (0.3 + 0.4 * ((pid % 3) / 2.0)), PH * 0.6, 0.27 * min(PW, PH)
            disc = (pa - cx) ** 2 + (pz_ - cy) ** 2 < r * r
            g = np.where(disc[:, None], B[k3], g)
            txt = (((pz_ > PH * 0.1) & (pz_ < PH * 0.17)) | ((pz_ > PH * 0.21) & (pz_ < PH * 0.26))) & \
                  (pa > PW * 0.12) & (pa < PW * 0.82) & ((pa % 7) < 5)
            g = np.where(txt[:, None], C(255, 255, 255), g)
            if getattr(ctx, 'animate', True):   # (the face the tracer draws, moving -- the still picture above its fallback)
                g = np.broadcast_to(SCREEN, g.shape).copy()
            g = np.where(rim[:, None], C(16, 16, 18), g)
            bump(on, 3, g)
            bump(rim, 1, C(30, 30, 32))
            bump(rim, 2, C(30, 30, 32))
            for p_, c_ in zip(out_p[n0:], out_c[n0:]):
                ctx.add(p_, c_)
    # THE ROOFTOP: a mechanical penthouse on the top tier; a timber water tank on an old, low one
    toptier = mm & (topV == topV[mm].max())
    ti, tj = np.nonzero(toptier)
    if len(ti) > 400:
        w_i, w_j = ti.max() - ti.min(), tj.max() - tj.min()
        a0, a1 = ti.min() + int(w_i * 0.3), ti.max() - int(w_i * 0.3)
        b0, b1 = tj.min() + int(w_j * 0.3), tj.max() - int(w_j * 0.3)
        roofz = int(topV[mm].max())
        if a1 - a0 > 20 and b1 - b0 > 20:
            ph = 40 + hb % 25
            II, JJ = np.meshgrid(np.arange(a0, a1), np.arange(b0, b1), indexing='ij')
            ring = (II == a0) | (II == a1 - 1) | (JJ == b0) | (JJ == b1 - 1)
            zz_ = np.arange(roofz + 1, roofz + ph + 1)
            ri, rj = II[ring], JJ[ring]
            P = np.stack([np.repeat(ri, len(zz_)) + i0, np.repeat(rj, len(zz_)) + j0, np.tile(zz_, len(ri))], 1)
            cc = np.where((P[:, 2] % 4 == 0)[:, None], C(110, 112, 116), C(150, 152, 156))
            ctx.add(P, cc)
            ctx.add(np.stack([II.ravel() + i0, JJ.ravel() + j0, np.full(II.size, roofz + ph + 1)], 1),
                    np.tile(C(96, 96, 100), (II.size, 1)))
        if H < 120 and year < 1965:
            tc_i, tc_j = ti.min() + 25, tj.min() + 25
            if toptier[min(tc_i, mm.shape[0] - 1), min(tc_j, mm.shape[1] - 1)]:
                r = 17
                pts, cols = [], []
                for li, lj in ((-11, -11), (-11, 11), (11, -11), (11, 11)):          # the legs
                    for k in range(1, 26):
                        pts.append((tc_i + li, tc_j + lj, roofz + k))
                        cols.append((70, 66, 62))
                yy, xx = np.mgrid[-r:r + 1, -r:r + 1]
                rr = np.hypot(yy, xx)
                shell = (rr <= r) & (rr > r - 1.5)
                disk = rr <= r
                for k in range(26, 66):                                               # the staves, the hoops
                    sel = shell if k < 65 else disk
                    c_ = (58, 44, 34) if k % 10 == 0 else (118, 86, 58)
                    for (u, v_) in zip(yy[sel].ravel(), xx[sel].ravel()):
                        pts.append((tc_i + u, tc_j + v_, roofz + k))
                        cols.append(c_)
                for k in range(66, 76):                                               # the cone
                    rk = r * (76 - k) / 10.0
                    sel = rr <= rk
                    for (u, v_) in zip(yy[sel].ravel(), xx[sel].ravel()):
                        pts.append((tc_i + u, tc_j + v_, roofz + k))
                        cols.append((84, 70, 58))
                P = np.array(pts)
                P[:, 0] += i0
                P[:, 1] += j0
                ctx.add(P, np.array(cols, np.float32))


# -------------------------------------------------------------------------------------------------- THE STREETS
def streets(ctx, footU):
    N, gv = ctx.N, ctx.gv
    dist = ndimage.distance_transform_edt(~footU)
    side = ~footU & (dist <= 45)
    ii, jj = np.nonzero(side)
    curb = dist[ii, jj] > 42
    conc = np.where((((ii % 15) == 0) | ((jj % 15) == 0))[:, None], C(150, 148, 144), C(176, 174, 168))
    conc = np.where(curb[:, None], C(132, 130, 128), conc)
    for k in (1, 2):
        ctx.add(np.stack([ii, jj, gv[ii, jj] + k], 1), conc)
    # street lights along the curb, 22 m apart; a signal head on every other one
    cand = np.nonzero(side & (dist >= 39) & (dist <= 41))
    order = np.argsort([h32(a, b) for a, b in zip(*cand)])
    taken = []
    gi_, gj_ = np.gradient(dist)
    nlight = 0
    for o in order:
        a, b = int(cand[0][o]), int(cand[1][o])
        if any((a - x) ** 2 + (b - y) ** 2 < 220 ** 2 for x, y in taken):
            continue
        taken.append((a, b))
        g0 = int(gv[a, b]) + 3
        pts = [(a + u, b + v, g0 + k) for u in (0, 1) for v in (0, 1) for k in range(86)]
        cols = [(58, 62, 64)] * len(pts)
        sa, sb = gi_[a, b], gj_[a, b]
        if abs(sa) > abs(sb):
            du, dv = (1 if sa > 0 else -1), 0
        else:
            du, dv = 0, (1 if sb > 0 else -1)
        for k in range(18):                                                       # the arm, out over the road
            pts.append((a + du * k, b + dv * k, g0 + 84))
            cols.append((58, 62, 64))
        for u in range(-2, 3):                                                    # the lamp
            for k in range(0, 3):
                pts.append((a + du * 18 + (u if dv else 0), b + dv * 18 + (u if du else 0), g0 + 81 + k))
                cols.append((246, 240, 214))
        if nlight % 2 == 0:                                                       # a signal head
            for u in range(4):
                for v in range(4):
                    for k in range(10):
                        lit = (k in (1, 2) and u in (1, 2) and v == 0)
                        pts.append((a + du * 6 + u - 1, b + dv * 6 + v - 1, g0 + 60 + k))
                        cols.append((255, 50, 40) if lit else (220, 180, 20))
        ctx.add(np.array(pts), np.array(cols, np.float32))
        nlight += 1
    return nlight


# -------------------------------------------------------------------------------------------------- THE EDGE
def backdrop(ctx, footU, bidx0):
    """Plain buildings in the outer 5 m round the patch where nothing stands -- 20 m stretches, 25-70 m tall."""
    N = ctx.N
    band = np.zeros((N, N), bool)
    band[:50, :] = band[-50:, :] = True
    band[:, :50] = band[:, -50:] = True
    band &= ~ndimage.binary_dilation(footU, iterations=4)
    lab, n = ndimage.label(band)
    made = 0
    for k in range(1, n + 1):
        comp = lab == k
        ci, cj = np.nonzero(comp)
        seg = (ci // 200) * 1000 + (cj // 200)
        for s in np.unique(seg):
            m = np.zeros((N, N), bool)
            sel = seg == s
            m[ci[sel], cj[sel]] = True
            if m.sum() < 300:
                continue
            Hh = 25.0 + (h32(s, k) % 46)
            building(ctx, dict(mask=m, H=Hh, year=1930, bin=h32(s, k, 5)), bidx0 + made, backdrop=True)
            made += 1
    return made
