"""lodge_gen.py -- A REAL PLACE AS A SHOOTER MAP: the buildings you can go into, the cover, the lake (user 2026-11-10:
"what about somewhere in the pine forest?" -> Tallac Historic Site, South Lake Tahoe -> "yes").

Called by tools/live_lidar_test.py for a place with fps=True (tallac). Everything here is made on the lidar's ground
(ctx.gv, a column's top voxel) and goes into ctx.parts_p / ctx.parts_c like the rest of that script's voxels.

  building()  an OSM outline (or the lidar's own roof) HOLLOW: walls 0.3 m, a floor a storey (3 m), windows OPEN (to
              shoot through) in trim frames, doorways on its long sides (and the ends when long), a stone stoop to each,
              a partition with doorways inside a big one, straight stairs between storeys, a hip roof with an attic
              under it and eaves out over the walls, a porch on the lake side of a big one. Wall styles: log (the
              Baldwin house), shingle (the Pope house), board and batten (the rest) -- one look a building.
  firewood    stacked against a wall without a door
  props()     the cover on the open ground, by where it is: by the buildings picnic tables, log piles, boulders; on the
              beach upturned rowboats, driftwood, boulders; in the wood fallen trunks, granite boulders, log piles
  fence()     a split-rail fence a little inside the land's edge -- the map's edge, said
  lake()      the shore's water: one voxel of WATER_RGB at the lake's own level over a bed that shelves away from the
              shore; the engine makes that colour mat::WATER (World::loadLevel) and the body wades and swims in it
              (player.h levelLakeAt)
"""
import math

import numpy as np
from scipy import ndimage

WATER_RGB = (2, 104, 200)          # (World::loadLevel's water sentinel -- kept out of the colour k-means)


class Ctx:
    def __init__(self, N, V, gv, parts_p, parts_c, seed=7):
        self.N, self.V, self.gv = N, V, gv
        self.parts_p, self.parts_c = parts_p, parts_c
        self.rng = np.random.default_rng(seed)


def emit(ctx, pts, cols):
    pts = np.asarray(pts, np.int64)
    if len(pts) == 0:
        return
    ok = (pts[:, 0] >= 0) & (pts[:, 0] < ctx.N) & (pts[:, 1] >= 0)
    ctx.parts_p.append(pts[ok].astype(np.int32))
    ctx.parts_c.append(np.asarray(cols, np.float32)[ok])


def C(*rgb):
    return np.array(rgb, np.float32)


# ------------------------------------------------------------------------------------------------------- the looks
STYLES = {
    #          outer wall        trim            roof            inner wall
    'log':     (C(112, 78, 48), C(64, 84, 60), C(64, 56, 50), C(176, 140, 96)),
    'shingle': (C(84, 58, 40), C(58, 86, 62), C(72, 64, 58), C(184, 156, 112)),
    'board':   (C(96, 68, 44), C(62, 80, 58), C(88, 80, 72), C(170, 136, 96)),
}
FLOOR, STAIR, STONE = C(124, 90, 58), C(106, 76, 50), C(122, 118, 110)
CHINK = C(186, 170, 138)
# codes in a building's own volume
AIR, WALL, FLR, TRIM, ROOF, INW, STR, DECK, POST, RAIL, FIRE = range(11)


def plan_floor(m, gv):
    """The ground floor's slab voxel for an outline, and the ground under it cut down to sit beneath it (in place)."""
    floorV = int(np.percentile(gv[m], 60)) + 1
    cut = m & (gv > floorV - 1)
    gv[cut] = floorV - 1
    return floorV


def building(ctx, m, name, bidx, eave, ridge, floorV, style, porch=False):
    """One building, hollow, at its outline m (N x N bool), its slab at voxel floorV. eave/ridge: metres over the
    ground. Returns the number of voxels made."""
    N, gv = ctx.N, ctx.gv
    ix, jx = np.nonzero(m)
    MG = 26 if porch else 8
    i0, i1 = max(int(ix.min()) - MG, 0), min(int(ix.max()) + MG + 1, N)
    j0, j1 = max(int(jx.min()) - MG, 0), min(int(jx.max()) + MG + 1, N)
    mm = m[i0:i1, j0:j1]
    ni, nj = mm.shape
    din = ndimage.distance_transform_edt(mm)
    dout = ndimage.distance_transform_edt(~mm)
    II, JJ = np.meshgrid(np.arange(ni), np.arange(nj), indexing='ij')
    # STOREYS: 3 m each, from the eave's height; one storey under 4.2 m
    nst = int(np.clip(round((eave - 0.6) / 3.0), 1, 3))
    hs = 30 if nst > 1 else int(np.clip(round(eave / ctx.V), 26, 32))
    wallTop = nst * hs
    rise = float(np.clip(ridge - eave, 0.0, din.max() * ctx.V * 0.85))
    pitched = rise > 0.8
    slope = rise / max(float(din.max()) * ctx.V, 0.5)
    nz = wallTop + int(rise / ctx.V) + 12
    L = np.zeros((ni, nj, nz), np.uint8)
    wall2d = mm & (din <= 3)
    inner2d = mm & (din > 3)
    L[wall2d, 0:wallTop] = WALL
    L[mm, 0] = FLR
    for k in range(1, nst):
        L[inner2d, k * hs - 1:k * hs + 1] = FLR
    L[inner2d, wallTop - 1:wallTop + 1] = FLR                              # the top storey's ceiling, the attic's floor
    # which way each wall cell faces (out = down the distance's slope), where along its wall it is, and the corners
    gi, gj = ndimage.sobel(din, 0), ndimage.sobel(din, 1)
    facesI = np.abs(gi) >= np.abs(gj)                                     # normal along i: the wall runs along j
    along = np.where(facesI, JJ + j0, II + i0)
    cornerish = ndimage.uniform_filter((~mm).astype(np.float32), 15) > 0.6
    # WINDOWS, OPEN, a storey's band 0.9-2.0 m over its floor, 1.1 m wide every 3.2 m, in trim frames
    win2d = wall2d & ~cornerish & ((along % 32) >= 10) & ((along % 32) < 21)
    ring2d = wall2d & ~win2d & ndimage.binary_dilation(win2d, np.ones((3, 3), bool))
    for k in range(nst):
        zs = k * hs
        lo, hi = zs + 9, min(zs + 21, zs + hs - 4)
        L[ring2d, lo - 1:hi + 1] = TRIM
        L[win2d, lo - 1] = TRIM
        L[win2d, hi] = TRIM
        L[win2d, lo:hi] = AIR
    # DOORWAYS: the middle of each long side (and of each end, when the building is long), 1.2 m by 2.2 m
    doors = []
    sides = [(True, 1), (True, -1), (False, 1), (False, -1)]               # (normal along i?, outward sign)
    ext_i, ext_j = ix.max() - ix.min(), jx.max() - jx.min()
    for fI, sgn in sides:
        span = ext_j if fI else ext_i                                     # the length of a wall facing this way
        longside = span >= min(ext_i, ext_j)
        if not longside and max(ext_i, ext_j) < 120:
            continue
        g = gi if fI else gj
        cand = wall2d & ~cornerish & (facesI == fI) & ((-g * sgn) > 0)
        if cand.sum() < 20:
            continue
        ci_, cj_ = np.nonzero(cand)
        a_ = (cj_ + j0) if fI else (ci_ + i0)
        k_ = int(np.argmin(np.abs(a_ - np.median(a_))))
        dc, da = (ci_[k_], cj_[k_]), int(a_[k_])
        perp = II if fI else JJ
        pc = dc[0] if fI else dc[1]
        dmask = wall2d & (facesI == fI) & (np.abs(along - da) <= 6) & (np.abs(perp - pc) <= 5)
        fmask = wall2d & (np.abs(along - da) == 7) & (np.abs(perp - pc) <= 5)
        L[dmask, 1:23] = AIR
        L[dmask, 23] = TRIM
        L[fmask, 1:24] = TRIM
        doors.append((fI, sgn, da, pc))
        # the stoop: stone from the ground to the slab, 1.4 m wide, 1 m out
        alongw = (JJ + j0) if fI else (II + i0)                             # (outside, along the door's own wall)
        out = ~mm & (dout <= 10) & (np.abs(alongw - da) <= 7) & (np.abs(perp - pc) <= 14)
        if fI:
            out &= np.sign(II - pc) == sgn
        else:
            out &= np.sign(JJ - pc) == sgn
        si, sj = np.nonzero(out)
        for a, b in zip(si, sj):
            g0 = int(gv[i0 + a, j0 + b]) + 1
            if g0 < floorV + 1:
                zz = np.arange(g0, floorV + 1)
                emit(ctx, np.stack([np.full(len(zz), i0 + a), np.full(len(zz), j0 + b), zz], 1),
                     np.tile(STONE * (0.94 if (a + b) % 3 else 1.04), (len(zz), 1)))
    # A PARTITION down a big one's long way, a doorway every 5 m; and across a long one
    longI = ext_i >= ext_j
    part2d = np.zeros_like(mm)
    inn = np.nonzero(inner2d)
    if len(inn[0]):
        li0, li1, lj0, lj1 = inn[0].min(), inn[0].max(), inn[1].min(), inn[1].max()
        for k in range(nst):
            zs = k * hs
            if min(li1 - li0, lj1 - lj0) > 70:
                if longI:
                    pm = inner2d & (np.abs(JJ - (lj0 + lj1) // 2) <= 1) & ~(((II + i0) % 50 >= 20) & ((II + i0) % 50 < 32))
                else:
                    pm = inner2d & (np.abs(II - (li0 + li1) // 2) <= 1) & ~(((JJ + j0) % 50 >= 20) & ((JJ + j0) % 50 < 32))
                L[pm, zs + 1:zs + hs - 1] = INW
                part2d |= inner2d & (np.abs(JJ - (lj0 + lj1) // 2) <= 1) if longI else inner2d & (np.abs(II - (li0 + li1) // 2) <= 1)
            if max(li1 - li0, lj1 - lj0) > 140:
                if longI:
                    pm = inner2d & (np.abs(II - (li0 + li1) // 2) <= 1) & ~(((JJ + j0) % 40 >= 14) & ((JJ + j0) % 40 < 26))
                else:
                    pm = inner2d & (np.abs(JJ - (lj0 + lj1) // 2) <= 1) & ~(((II + i0) % 40 >= 14) & ((II + i0) % 40 < 26))
                L[pm, zs + 1:zs + hs - 1] = INW
                part2d |= inner2d & (np.abs(II - (li0 + li1) // 2) <= 1) if longI else inner2d & (np.abs(JJ - (lj0 + lj1) // 2) <= 1)
        # STAIRS, a straight flight a storey along the long way, against alternate long walls; the floor above open
        # over it, headroom cleared
        for k in range(nst - 1):
            zs = k * hs
            longlen = (li1 - li0) if longI else (lj1 - lj0)
            rr = 2 if longlen >= 2 * hs + 10 else 1
            run = hs * rr
            if longlen < run + 4:
                continue
            for r in range(run):
                ztop = zs + 1 + r // rr
                if longI:
                    a = li0 + 3 + r
                    band = (np.arange(lj0, lj0 + 10) if k % 2 == 0 else np.arange(lj1 - 9, lj1 + 1))
                    sel = [(a, b) for b in band if inner2d[a, b]]
                else:
                    b = lj0 + 3 + r
                    band = (np.arange(li0, li0 + 10) if k % 2 == 0 else np.arange(li1 - 9, li1 + 1))
                    sel = [(a, b) for a in band if inner2d[a, b]]
                for (a, b) in sel:
                    L[a, b, zs + 1:ztop + 1] = STR
                    L[a, b, ztop + 1:min(ztop + 23, nz)] = np.where(L[a, b, ztop + 1:min(ztop + 23, nz)] == WALL, WALL, AIR)
    # THE ROOF: a hip over the outline (rising with the distance in), two voxels of shell, the attic hollow under it;
    # eaves 0.4 m out and down; flat: a slab and a parapet
    if pitched:
        rt = wallTop + np.round(din * slope).astype(np.int32)
        for d in (0, 1):
            zz = rt - d
            sel = mm & (zz >= wallTop - 1)
            L[II[sel], JJ[sel], np.clip(zz[sel], 0, nz - 1)] = ROOF
        ring = (dout > 0) & (dout <= 4)
        rt2 = wallTop - np.round(dout * slope).astype(np.int32)
        for d in (0, 1):
            L[II[ring], JJ[ring], np.clip(rt2[ring] - d, 0, nz - 1)] = ROOF
        # (the gable-less hip's attic is closed: walls of roof down to the attic floor at its edge)
        L[wall2d, wallTop:wallTop + 2] = ROOF
    else:
        L[mm, wallTop - 1:wallTop + 1] = ROOF
        L[mm & (din <= 2), wallTop + 1:wallTop + 7] = WALL
    # A PORCH on the lake side (+j): the deck at the floor, posts every 2.5 m, a rail 0.9 m, a roof at the storey
    if porch:
        cols_ = np.nonzero(mm.any(1))[0]
        jtop = np.array([np.nonzero(mm[a])[0].max() if mm[a].any() else -1 for a in range(ni)])
        jmain = jtop[cols_].max()
        deckm = np.zeros_like(mm)
        for a in cols_:
            if jtop[a] >= jmain - 3:
                deckm[a, jtop[a] + 1:min(jtop[a] + 21, nj)] = True
        deckm &= ~mm
        if deckm.any():
            L[deckm, 0] = DECK
            di_, dj_ = np.nonzero(deckm)
            edge = deckm & ~ndimage.binary_erosion(deckm, np.ones((3, 3), bool), border_value=0) & ~ndimage.binary_dilation(mm, np.ones((3, 3), bool))
            midA = (di_.min() + di_.max()) // 2
            gap = np.abs(II - midA) <= 6
            L[edge & ~gap, 8:10] = RAIL
            posts = edge & (((II + i0) % 25) < 2)
            L[posts, 1:hs - 1] = POST
            L[deckm, hs - 2:hs] = ROOF
            # (its foundation: stone from the ground up)
            for a, b in zip(di_, dj_):
                g0 = int(gv[i0 + a, j0 + b]) + 1
                if g0 < floorV:
                    zz = np.arange(g0, floorV)
                    emit(ctx, np.stack([np.full(len(zz), i0 + a), np.full(len(zz), j0 + b), zz], 1), np.tile(STONE, (len(zz), 1)))
    # FIREWOOD against the side with no door (the +i or -i end), 1.2 m high, 0.5 m deep
    doorsides = {(fI, s) for fI, s, _a, _p in doors}
    for fI, sgn in ((True, 1), (True, -1)):
        if (fI, sgn) in doorsides:
            continue
        cand = ~mm & (dout > 0) & (dout <= 5) & (np.sign(II - (ix.mean() - i0)) == sgn)
        span = np.nonzero(mm.any(0))[0]
        if len(span) < 30:
            break
        jm = (span.min() + span.max()) // 2
        cand &= (np.abs(JJ - jm) <= min(15, (span.max() - span.min()) // 3))
        fi_, fj_ = np.nonzero(cand)
        for a, b in zip(fi_, fj_):
            g0 = int(gv[i0 + a, j0 + b]) + 1
            zz = np.arange(g0, g0 + 12)
            c = np.where(((zz // 2 + b // 2 + a) % 3 == 0)[:, None], C(176, 136, 90), C(148, 108, 70))
            emit(ctx, np.stack([np.full(len(zz), i0 + a), np.full(len(zz), j0 + b), zz], 1), c)
        break
    # THE STONE FOUNDATION under the slab (the ground was cut to the slab inside: this fills a slope's low side)
    fi_, fj_ = np.nonzero(mm)
    columns(ctx, fi_ + i0, fj_ + j0, gv[fi_ + i0, fj_ + j0] + 1, np.full(len(fi_), floorV - 1), STONE * 0.92)
    # THE COLOURS
    outer, trim, roof, innerc = STYLES[style]
    li, lj, lz = np.nonzero(L)
    code = L[li, lj, lz]
    dd = din[li, lj]
    al = along[li, lj]
    col = np.zeros((len(li), 3), np.float32)
    w = code == WALL
    innerface = w & (dd > 2.0)
    outerface = w & ~innerface
    if style == 'log':
        cw = np.where(((lz % 3) == 0)[:, None], CHINK, outer * (0.9 + 0.1 * (((al // 7 + lz // 3) % 3) == 0))[:, None])
    elif style == 'shingle':
        cw = outer * np.where(((lz + (al // 3) % 2) % 2 == 0), 0.86, 1.0)[:, None]
    else:
        cw = outer * np.where((al % 5) == 0, 0.72, 1.0)[:, None]
    col[outerface] = cw[outerface]
    col[innerface] = innerc
    col[code == INW] = innerc * 0.96
    col[code == TRIM] = trim
    col[code == FLR] = FLOOR * np.where(((li + i0 + lj + j0) // 3 % 2) == 0, 1.0, 0.9)[code == FLR][:, None]
    col[code == STR] = STAIR
    col[code == ROOF] = roof * np.where((lz % 2) == 0, 0.86, 1.0)[code == ROOF][:, None]
    col[code == DECK] = FLOOR * 1.05
    col[code == POST] = trim
    col[code == RAIL] = trim
    emit(ctx, np.stack([li + i0, lj + j0, lz + floorV], 1), col)
    # A LAMP A ROOM A STOREY (the rooms are lit only through their windows, and the tracer's rooms came out black): the
    # cell of each room nearest its middle, 2.6 m over each storey's floor -- (i, j, z) voxels, for <name>.bulbs
    bulbs = []
    rooms, nr = ndimage.label(inner2d & ~ndimage.binary_dilation(part2d, iterations=3))
    for r_ in range(1, nr + 1):
        ri, rj = np.nonzero(rooms == r_)
        if len(ri) < 300:
            continue
        k_ = int(np.argmin((ri - ri.mean()) ** 2 + (rj - rj.mean()) ** 2))
        for k in range(nst):
            bulbs.append((int(ri[k_] + i0), int(rj[k_] + j0), floorV + k * hs + 26))
    return len(li), nst, len(doors), bulbs


# ------------------------------------------------------------------------------------------------------- the cover
def _cyl(cx, cy, cz, length, r, ang, follow=None):
    """A log lying along ang (radians in the i-j plane) from (cx, cy), its axis at height cz (voxels) -- or, follow =
    gv, at that ground + r + 1 under each slice. Returns (pts, t along, radial)."""
    ca, sa = math.cos(ang), math.sin(ang)
    t = np.arange(0, length, 0.5)
    u = np.arange(-r, r + 0.5, 0.5)
    T, U, W = np.meshgrid(t, u, u, indexing='ij')
    keep = U * U + W * W <= r * r + 0.5
    T, U, W = T[keep], U[keep], W[keep]
    x = np.round(cx + T * ca - U * sa).astype(np.int64)
    y = np.round(cy + T * sa + U * ca).astype(np.int64)
    if follow is not None:
        gi = np.clip(x, 0, follow.shape[0] - 1)
        gj = np.clip(y, 0, follow.shape[1] - 1)
        base = follow[gi, gj] + 1 + r - max(1, r // 3)
    else:
        base = cz
    z = np.round(base + W).astype(np.int64)
    pts = np.stack([x, y, z], 1)
    pts, ix = np.unique(pts, axis=0, return_index=True)
    return pts, T[ix], np.sqrt(U[ix] ** 2 + W[ix] ** 2)


def _bark(n, rng, base=(78, 58, 42)):
    return C(*base)[None, :] * (0.85 + 0.25 * rng.random((n, 1)))


def log_pile(ctx, i, j, ang):
    rng, gv = ctx.rng, ctx.gv
    length = int(rng.integers(38, 60))
    r = 2.5
    z0 = int(gv[max(i - 6, 0):i + 6, max(j - 6, 0):j + 6].max()) + 1
    n = 0
    for row, count in enumerate((3, 2, 1)):
        for k in range(count):
            off = (k - (count - 1) / 2) * 5.2
            cx = i - off * math.sin(ang)
            cy = j + off * math.cos(ang)
            pts, t, rad = _cyl(cx, cy, z0 + 2.5 + row * 4.4, length, r, ang)
            c = _bark(len(pts), rng)
            ends = (t < 0.6) | (t > length - 1.1)
            c[ends] = np.where((rad[ends] % 2 < 1)[:, None], C(184, 146, 98), C(160, 120, 78))
            emit(ctx, pts, c)
            n += 1
    return n


def fallen_log(ctx, i, j, ang):
    rng = ctx.rng
    length = int(rng.integers(60, 150))
    r = float(rng.uniform(3.0, 5.5))
    pts, t, rad = _cyl(i, j, 0, length, r, ang, follow=ctx.gv)
    c = _bark(len(pts), rng, (70, 56, 44))
    ends = (t < 0.6) | (t > length - 1.1)
    c[ends] = C(150, 116, 80)
    emit(ctx, pts, c)


def boulder(ctx, i, j):
    rng, gv = ctx.rng, ctx.gv
    a, b, h = rng.uniform(6, 14), rng.uniform(5, 12), rng.uniform(5, 11)
    R = int(max(a, b)) + 2
    x, y, z = np.meshgrid(np.arange(-R, R + 1), np.arange(-R, R + 1), np.arange(-int(h) - 1, int(h) + 2), indexing='ij')
    ph = rng.uniform(0, 6.28, 3)
    nse = 0.12 * np.sin(x * 0.7 + ph[0]) * np.sin(y * 0.6 + ph[1]) + 0.08 * np.sin(z * 0.9 + ph[2])
    keep = (x / a) ** 2 + (y / b) ** 2 + (z / h) ** 2 <= 1.0 + nse
    x, y, z = x[keep], y[keep], z[keep]
    gx, gy = np.clip(i + x, 0, ctx.N - 1), np.clip(j + y, 0, ctx.N - 1)
    base = int(gv[gx, gy].min()) + int(h * 0.45)
    pts = np.stack([i + x, j + y, base + z], 1)
    v = rng.random(len(pts))
    c = np.where((v < 0.12)[:, None], C(92, 90, 88), np.where((v > 0.9)[:, None], C(190, 186, 178), C(148, 146, 140)))
    emit(ctx, pts, c * (0.92 + 0.12 * (z / max(h, 1)))[:, None])


def picnic_table(ctx, i, j, ang):
    gv = ctx.gv
    z0 = int(gv[max(i - 5, 0):i + 5, max(j - 5, 0):j + 5].max()) + 1
    ca, sa = math.cos(ang), math.sin(ang)
    pts = []
    for t in np.arange(-9, 9.5, 0.5):
        for u in np.arange(-3.5, 4.0, 0.5):
            pts.append((t, u, 7)), pts.append((t, u, 8))                 # the top
        for u in np.arange(5.5, 8.0, 0.5):
            pts.append((t, u, 4)), pts.append((t, -u, 4))               # the benches
    for t in (-7, 7):
        for u in np.arange(-7.5, 8.0, 0.5):
            pts.append((t, u, 3))                                       # the cross bars
        for z in range(0, 8):
            for u in (-2.5 + z * 0.0, 2.5):
                pts.append((t, u, z))
    p = np.array(pts)
    x = np.round(i + p[:, 0] * ca - p[:, 1] * sa).astype(np.int64)
    y = np.round(j + p[:, 0] * sa + p[:, 1] * ca).astype(np.int64)
    P = np.unique(np.stack([x, y, z0 + p[:, 2].astype(np.int64)], 1), axis=0)
    emit(ctx, P, np.tile(C(140, 102, 66), (len(P), 1)) * (0.9 + 0.1 * ((P[:, 2] % 2) == 0))[:, None])


def rowboat(ctx, i, j, ang):
    rng, gv = ctx.rng, ctx.gv
    a, b, h = 17.0, 6.0, 6.0
    ca, sa = math.cos(ang), math.sin(ang)
    T, U, Z = np.meshgrid(np.arange(-a, a + 0.5, 0.5), np.arange(-b, b + 0.5, 0.5), np.arange(0, h + 1), indexing='ij')
    plan = (T / a) ** 2 + (U / b) ** 2
    top = h * np.sqrt(np.clip(1 - plan, 0, 1))                             # (upturned: the keel on top)
    keep = (plan <= 1) & (Z <= top)
    T, U, Z = T[keep], U[keep], Z[keep]
    x = np.round(i + T * ca - U * sa).astype(np.int64)
    y = np.round(j + T * sa + U * ca).astype(np.int64)
    z0 = int(gv[np.clip(x, 0, ctx.N - 1), np.clip(y, 0, ctx.N - 1)].max()) + 1
    P, ix = np.unique(np.stack([x, y, z0 + Z.astype(np.int64)], 1), axis=0, return_index=True)
    paint = [C(58, 96, 72), C(206, 202, 192), C(150, 54, 44), C(60, 82, 120)][int(rng.integers(0, 4))]
    keel = np.abs(U[ix]) < 0.8
    c = np.where(keel[:, None], C(70, 52, 38), paint)
    emit(ctx, P, c)


def props(ctx, foot, water, trunks, edge=40, spacing=70, most=130):
    """The cover, placed: at most `most` pieces, `spacing` voxels apart, never within 2.5 m of a wall, in water, or on a
    trunk; each kind by where it lands. Returns {kind: count}."""
    rng, N = ctx.rng, ctx.N
    bd = ndimage.distance_transform_edt(~foot) if foot.any() else np.full((N, N), 1e9)
    wd = ndimage.distance_transform_edt(~water) if water.any() else np.full((N, N), 1e9)
    ok = (bd > 25) & ~water & ~trunks
    ok[:edge, :] = ok[-edge:, :] = False
    ok[:, :edge] = ok[:, -edge:] = False
    cand = np.argwhere(ok)
    if not len(cand):
        return {}
    pick = cand[rng.choice(len(cand), min(len(cand), 20000), replace=False)]
    placed = []
    made = {}
    for i, j in pick:
        if len(placed) >= most:
            break
        if placed and (((np.array(placed) - (i, j)) ** 2).sum(1) < spacing * spacing).any():
            continue
        placed.append((i, j))
        ang = float(rng.uniform(0, math.pi))
        v = rng.random()
        if wd[i, j] < 140:                                                  # the beach
            kind = 'rowboat' if v < 0.4 else 'boulder' if v < 0.7 else 'driftwood'
        elif bd[i, j] < 90:                                                 # by the buildings
            kind = 'picnic table' if v < 0.35 else 'log pile' if v < 0.7 else 'boulder'
        else:                                                               # the wood
            kind = 'fallen log' if v < 0.4 else 'boulder' if v < 0.8 else 'log pile'
        if kind == 'rowboat':
            rowboat(ctx, i, j, ang)
        elif kind == 'boulder':
            boulder(ctx, i, j)
        elif kind in ('driftwood', 'fallen log'):
            fallen_log(ctx, i, j, ang)
        elif kind == 'picnic table':
            picnic_table(ctx, i, j, ang)
        else:
            log_pile(ctx, i, j, ang)
        made[kind] = made.get(kind, 0) + 1
    return made


def columns(ctx, ii, jj, lo, hi, rgb):
    """Every column (ii, jj) filled from lo to hi voxels inclusive, one colour."""
    n = np.maximum(np.asarray(hi) - np.asarray(lo) + 1, 0)
    if n.sum() == 0:
        return
    rep = np.repeat(np.arange(len(n)), n)
    z = np.asarray(lo)[rep] + (np.arange(n.sum()) - np.repeat(np.cumsum(n) - n, n))
    emit(ctx, np.stack([np.asarray(ii)[rep], np.asarray(jj)[rep], z], 1), np.tile(rgb, (len(z), 1)))


def fence(ctx, keepout, inset=15):
    """A split-rail fence round the map, `inset` voxels in from the grid's edges -- not through the water, a building,
    or anything in keepout (N x N bool) -- posts every 2.5 m, two rails."""
    N, gv = ctx.N, ctx.gv
    line = np.zeros((N, N), bool)
    line[inset, inset:N - inset] = line[N - 1 - inset, inset:N - inset] = True
    line[inset:N - inset, inset] = line[inset:N - inset, N - 1 - inset] = True
    line &= ~keepout
    li, lj = np.nonzero(line)
    n = 0
    for a, b in zip(li, lj):
        g0 = int(gv[a, b]) + 1
        post = ((a // 2 + b // 2) % 12) == 0
        zz = np.arange(g0, g0 + 12) if post else np.array([g0 + 5, g0 + 6, g0 + 10])
        emit(ctx, np.stack([np.full(len(zz), a), np.full(len(zz), b), zz], 1),
             np.tile(C(112, 92, 70) if post else C(128, 104, 78), (len(zz), 1)))
        n += 1
    return n


def lake(ctx, water, lakeV, bedV, ext=0, extBed=None):
    """The water: one WATER_RGB voxel at lakeV over every water cell whose bed (bedV, its top voxel) is under it; and
    `ext` rows more of open lake past the grid's +j edge (bed extBed). Returns voxels."""
    wi, wj = np.nonzero(water & (bedV < lakeV))
    emit(ctx, np.stack([wi, wj, np.full(len(wi), lakeV)], 1), np.tile(C(*WATER_RGB), (len(wi), 1)))
    n = len(wi)
    if ext:
        N = ctx.N
        I, J = np.meshgrid(np.arange(N), np.arange(N, N + ext), indexing='ij')
        I, J = I.ravel(), J.ravel()
        for z, c in ((lakeV, C(*WATER_RGB)), (extBed, C(120, 112, 92))):
            emit(ctx, np.stack([I, J, np.full(len(I), z)], 1), np.tile(c, (len(I), 1)))
        n += 2 * len(I)
    return n
