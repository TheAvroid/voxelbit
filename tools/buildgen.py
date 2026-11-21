"""buildgen.py -- ten original, detailed buildings at 10 cm voxels for building.bat (user 2026-11-09: "create 10
buildings that are highly detailed using 10cm voxels. give me alot of variety. let me cycle through them using the , .
keys").

Every building is generated voxel by voxel here -- no outside models -- and written as MagicaVoxel blocks (<= 256 a
side) plus a tree.txt in source/buildings/<NN_name>/, the 1 cm deck's format with `cell 0.1` (ForestApp::loadDeck1cmList
reads it; building.bat opens the deck on that folder inside the asset editor's room). source/ is never packaged.

  py -3 tools/buildgen.py                 every building
  py -3 tools/buildgen.py --only 4 9      just those (1-based)

Axes as .vox: x, y across, z UP. 10 voxels = 1 m.
"""
import argparse
import math
import os
import struct
import sys
import time

import numpy as np

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))


def h3(a, b, c, salt=0):
    """an integer hash of three integer arrays (broadcast)"""
    a = np.asarray(a, np.int64)
    b = np.asarray(b, np.int64)
    c = np.asarray(c, np.int64)
    v = (a * 73856093) ^ (b * 19349663) ^ (c * 83492791) ^ (salt * 2654435761)
    v = (v ^ (v >> 13)) * 1274126177
    return (v ^ (v >> 16)) & 0x7FFFFFFF


# ---------------------------------------------------------------------------------------------------- patterns
# each takes the voxel coordinate arrays and the material's shade count and returns a shade index per voxel
def noise(X, Y, Z, n):
    return h3(X, Y, Z) % n


def streaks(X, Y, Z, n):           # vertical grain: bark, thatch, weathered boards
    return h3(X, Y, Z // 3, 5) % n


def bricks(bw=6, bh=3):            # shade 0 = mortar
    def f(X, Y, Z, n):
        a = X + Y
        c = Z // bh
        u = a + (c % 2) * (bw // 2)
        mortar = (Z % bh == 0) | (u % bw == 0)
        return np.where(mortar, 0, 1 + h3(u // bw, c, 0, 7) % (n - 1))
    return f


def rubble(X, Y, Z, n):            # irregular field stone: cells of a coarse hash grid, mortar between
    a = X + Y
    c = (Z + (h3(a // 5, 0, 0, 3) % 3)) // 4
    u = (a + (c % 3) * 2) // 5
    edge = ((Z + (h3(a // 5, 0, 0, 3) % 3)) % 4 == 0) | ((a + (c % 3) * 2) % 5 == 0)
    return np.where(edge, 0, 1 + h3(u, c, 0, 11) % (n - 1))


def logs(h=4):                     # shade 0 = the groove between logs
    def f(X, Y, Z, n):
        row = Z // h
        return np.where(Z % h == 0, 0, 1 + h3(row, (X + Y) // 18, 0, 13) % (n - 1))
    return f


def vboards(w=4):                  # vertical boards, shade 0 = the gap / batten
    def f(X, Y, Z, n):
        a = X + Y
        return np.where(a % w == 0, 0, 1 + h3(a // w, Z // 9, 0, 17) % (n - 1))
    return f


def hboards(h=3):
    def f(X, Y, Z, n):
        return np.where(Z % h == 0, 0, 1 + h3(Z // h, (X + Y) // 14, 0, 19) % (n - 1))
    return f


def shingles(h=3, w=4):            # staggered courses, shade 0 = the shadow line
    def f(X, Y, Z, n):
        row = Z // h
        u = (X + Y + (row % 2) * (w // 2)) // w
        return np.where(Z % h == 0, 0, 1 + h3(u, row, 0, 23) % (n - 1))
    return f


def seams(w=6, axis=0):            # standing seam metal, shade 0 = the seam
    def f(X, Y, Z, n):
        a = X if axis == 0 else Y
        return np.where(a % w == 0, 0, 1 + h3(a // w, 0, Z // 20, 29) % (n - 1))
    return f


def bands(h, k=0):                 # alternate shades in horizontal bands (no noise)
    def f(X, Y, Z, n):
        return ((Z // h) + k) % n
    return f


# ---------------------------------------------------------------------------------------------------- the canvas
class Building:
    def __init__(self, key, label, X, Y, Z):
        self.key, self.label = key, label
        self.X, self.Y, self.Z = X, Y, Z
        self.V = np.zeros((X, Y, Z), np.uint8)
        self.pal = []
        self.mats = {}

    def mat(self, key, *rgbs):
        if key not in self.mats:
            idx = []
            for c in rgbs:
                self.pal.append(tuple(int(v) for v in c))
                idx.append(len(self.pal))
            assert len(self.pal) <= 255, 'palette full'
            self.mats[key] = np.array(idx, np.uint8)
        return key

    def _box(self, x0, x1, y0, y1, z0, z1):
        x0, x1 = max(0, int(math.floor(x0))), min(self.X, int(math.ceil(x1)))
        y0, y1 = max(0, int(math.floor(y0))), min(self.Y, int(math.ceil(y1)))
        z0, z1 = max(0, int(math.floor(z0))), min(self.Z, int(math.ceil(z1)))
        if x0 >= x1 or y0 >= y1 or z0 >= z1:
            return None
        X = np.arange(x0, x1)[:, None, None]
        Y = np.arange(y0, y1)[None, :, None]
        Z = np.arange(z0, z1)[None, None, :]
        return (x0, x1, y0, y1, z0, z1), X, Y, Z

    def put(self, x0, x1, y0, y1, z0, z1, mat, mask=None, pat=None, empty_only=False):
        b = self._box(x0, x1, y0, y1, z0, z1)
        if b is None:
            return
        (bx0, bx1, by0, by1, bz0, bz1), X, Y, Z = b
        shape = (bx1 - bx0, by1 - by0, bz1 - bz0)
        m = np.ones(shape, bool) if mask is None else np.broadcast_to(mask(X, Y, Z), shape).copy()
        sub = self.V[bx0:bx1, by0:by1, bz0:bz1]
        if empty_only:
            m &= sub == 0
        if not m.any():
            return
        sh = self.mats[mat]
        k = np.broadcast_to((pat or noise)(X, Y, Z, len(sh)), shape)
        sub[m] = sh[k[m] % len(sh)]

    def carve(self, x0, x1, y0, y1, z0, z1, mask=None):
        b = self._box(x0, x1, y0, y1, z0, z1)
        if b is None:
            return
        (bx0, bx1, by0, by1, bz0, bz1), X, Y, Z = b
        shape = (bx1 - bx0, by1 - by0, bz1 - bz0)
        m = np.ones(shape, bool) if mask is None else np.broadcast_to(mask(X, Y, Z), shape)
        self.V[bx0:bx1, by0:by1, bz0:bz1][m] = 0

    # ---- solids
    def shell(self, x0, x1, y0, y1, z0, z1, t, mat, pat=None):
        self.put(x0, x1, y0, y1, z0, z1, mat, pat=pat,
                 mask=lambda X, Y, Z: (X < x0 + t) | (X >= x1 - t) | (Y < y0 + t) | (Y >= y1 - t))

    def cyl(self, cx, cy, r, z0, z1, mat, rin=None, pat=None, r1=None, rin1=None, oct=False):
        """a vertical cylinder (oct: an octagon), radius r at z0 tapering to r1 at z1; rin: hollow"""
        R = max(r, r1 or r) + 1

        def rad(Z, a, b):
            return a + (b - a) * ((Z - z0) / max(1, z1 - z0))

        def dist(X, Y):
            dx, dy = np.abs(X + 0.5 - cx), np.abs(Y + 0.5 - cy)
            if oct:
                return np.maximum(np.maximum(dx, dy), (dx + dy) / 1.414)
            return np.sqrt(dx * dx + dy * dy)

        def m(X, Y, Z):
            d = dist(X, Y)
            ok = d <= rad(Z, r, r1 if r1 is not None else r)
            if rin is not None:
                ok &= d > rad(Z, rin, rin1 if rin1 is not None else rin)
            return ok
        self.put(cx - R, cx + R, cy - R, cy + R, z0, z1, mat, mask=m, pat=pat)

    def ball(self, cx, cy, cz, r, mat, pat=None, fill=1.0, squash=1.0, rough=0.0):
        def m(X, Y, Z):
            d = np.sqrt((X + 0.5 - cx) ** 2 + (Y + 0.5 - cy) ** 2 + ((Z + 0.5 - cz) / squash) ** 2)
            lim = r * (1.0 - rough * (h3(X // 2, Y // 2, Z // 2, 41) % 100) / 100.0)
            ok = d <= lim
            if fill < 1.0:
                ok &= (h3(X, Y, Z, 43) % 1000) < fill * 1000
            return ok
        R = r + 1
        self.put(cx - R, cx + R, cy - R, cy + R, cz - R * squash, cz + R * squash, mat, mask=m, pat=pat)

    def beam(self, p0, p1, r, mat, pat=None, r1=None, square=False):
        """a round (or square) rod from p0 to p1, radius r (tapering to r1)"""
        p0, p1 = np.array(p0, float), np.array(p1, float)
        rr = max(r, r1 if r1 is not None else r) + 1
        lo, hi = np.minimum(p0, p1) - rr, np.maximum(p0, p1) + rr
        d = p1 - p0
        L2 = max(1e-6, float(d @ d))

        def m(X, Y, Z):
            px, py, pz = X + 0.5 - p0[0], Y + 0.5 - p0[1], Z + 0.5 - p0[2]
            t = np.clip((px * d[0] + py * d[1] + pz * d[2]) / L2, 0, 1)
            qx, qy, qz = px - t * d[0], py - t * d[1], pz - t * d[2]
            rad = r + ((r1 if r1 is not None else r) - r) * t
            if square:
                return (np.abs(qx) <= rad) & (np.abs(qy) <= rad) & (np.abs(qz) <= rad)
            return qx * qx + qy * qy + qz * qz <= rad * rad
        self.put(lo[0], hi[0] + 1, lo[1], hi[1] + 1, lo[2], hi[2] + 1, mat, mask=m, pat=pat)

    # ---- roofs (ridge along x unless axis=1)
    def gable(self, x0, x1, y0, y1, z0, pitch, t, mat, pat=None, axis=0, ov=3, end_mat=None, end_pat=None, end_t=3, ridge=None):
        a0, a1, b0, b1 = (x0, x1, y0, y1) if axis == 0 else (y0, y1, x0, x1)
        bc, hw = (b0 + b1) / 2.0, (b1 - b0) / 2.0 + ov
        top = z0 + hw * pitch + 2
        tv = max(1.0, t * math.sqrt(1 + pitch * pitch))

        def roof(X, Y, Z):
            B = Y if axis == 0 else X
            s = z0 + (hw - np.abs(B + 0.5 - bc)) * pitch
            return (Z + 0.5 <= s) & (Z + 0.5 > s - tv)
        if axis == 0:
            self.put(x0 - ov, x1 + ov, y0 - ov, y1 + ov, z0 - tv, top, mat, mask=roof, pat=pat)
        else:
            self.put(x0 - ov, x1 + ov, y0 - ov, y1 + ov, z0 - tv, top, mat, mask=roof, pat=pat)
        if end_mat:   # the gable ends filled under it
            hw0 = (b1 - b0) / 2.0

            def wall(X, Y, Z):
                B = Y if axis == 0 else X
                return (Z + 0.5 <= z0 + (hw0 - np.abs(B + 0.5 - bc)) * pitch - tv * 0.5)
            for e0, e1 in ((a0, a0 + end_t), (a1 - end_t, a1)):
                if axis == 0:
                    self.put(e0, e1, y0, y1, z0, top, end_mat, mask=wall, pat=end_pat)
                else:
                    self.put(x0, x1, e0, e1, z0, top, end_mat, mask=wall, pat=end_pat)
        if ridge:
            rz = int(z0 + hw * pitch)
            if axis == 0:
                self.put(x0 - ov, x1 + ov, bc - 1.5, bc + 1.5, rz - 1, rz + 2, ridge)
            else:
                self.put(bc - 1.5, bc + 1.5, y0 - ov, y1 + ov, rz - 1, rz + 2, ridge)

    def hip(self, x0, x1, y0, y1, z0, pitch, t, mat, pat=None, ov=3, peak=None):
        cx, cy = (x0 + x1) / 2.0, (y0 + y1) / 2.0
        hx, hy = (x1 - x0) / 2.0 + ov, (y1 - y0) / 2.0 + ov
        tv = max(1.0, t * math.sqrt(1 + pitch * pitch))

        def m(X, Y, Z):
            s = z0 + np.minimum(hx - np.abs(X + 0.5 - cx), hy - np.abs(Y + 0.5 - cy)) * pitch
            if peak is not None:
                s = np.minimum(s, peak)
            return (Z + 0.5 <= s) & (Z + 0.5 > s - tv)
        self.put(x0 - ov, x1 + ov, y0 - ov, y1 + ov, z0 - tv, z0 + min(hx, hy) * pitch + 2, mat, mask=m, pat=pat)

    def cone(self, cx, cy, r, z0, pitch, t, mat, pat=None, oct=False):
        tv = max(1.0, t * math.sqrt(1 + pitch * pitch))

        def m(X, Y, Z):
            dx, dy = np.abs(X + 0.5 - cx), np.abs(Y + 0.5 - cy)
            d = np.maximum(np.maximum(dx, dy), (dx + dy) / 1.414) if oct else np.sqrt(dx * dx + dy * dy)
            s = z0 + (r - d) * pitch
            return (Z + 0.5 <= s) & (Z + 0.5 > s - tv)
        self.put(cx - r - 1, cx + r + 1, cy - r - 1, cy + r + 1, z0 - tv, z0 + r * pitch + 2, mat, mask=m, pat=pat)

    def gambrel(self, x0, x1, y0, y1, z0, p_low, p_up, knee, t, mat, pat=None, ov=3, end_mat=None, end_pat=None, end_t=3):
        bc, hw = (y0 + y1) / 2.0, (y1 - y0) / 2.0 + ov
        tv = max(1.0, t * math.sqrt(1 + p_low * p_low))

        def surf(e):
            return z0 + np.where(e < knee, e * p_low, knee * p_low + (e - knee) * p_up)

        def roof(X, Y, Z):
            s = surf(hw - np.abs(Y + 0.5 - bc))
            return (Z + 0.5 <= s) & (Z + 0.5 > s - tv)
        top = z0 + knee * p_low + (hw - knee) * p_up + 2
        self.put(x0 - ov, x1 + ov, y0 - ov, y1 + ov, z0 - tv, top, mat, mask=roof, pat=pat)
        if end_mat:
            def wall(X, Y, Z):
                return Z + 0.5 <= surf(hw - np.abs(Y + 0.5 - bc)) - tv * 0.6
            for e0, e1 in ((x0, x0 + end_t), (x1 - end_t, x1)):
                self.put(e0, e1, y0, y1, z0, top, end_mat, mask=wall, pat=end_pat)

    # ---- openings in a wall face. face: '-x' '+x' '-y' '+y'; a: the outer layer's coordinate; depth d measured INTO
    # the building from it (d 0 = the outer layer, negative = outside); u along the wall; z up
    def slab(self, face, a, d0, d1, u0, u1, z0, z1, mat=None, pat=None, mask=None, carve=False):
        inward = 1 if face[0] == '-' else -1
        w0, w1 = (a + d0, a + d1) if inward > 0 else (a - d1 + 1, a - d0 + 1)
        um = None
        if mask is not None:
            if face[1] == 'y':
                um = lambda X, Y, Z: mask(X, Z)
            else:
                um = lambda X, Y, Z: mask(Y, Z)
        if face[1] == 'y':
            box = (u0, u1, w0, w1, z0, z1)
        else:
            box = (w0, w1, u0, u1, z0, z1)
        if carve:
            self.carve(*box, mask=um)
        else:
            self.put(*box, mat, mask=um, pat=pat)

    def window(self, face, a, t, u0, u1, z0, z1, glass, frame, mull=True, sill=None, shutters=None, arch=None, lit=0.0,
               warm=None, panes=None):
        """an opening through a wall t thick, a frame at the face, glass one voxel in, mullions, a sill, shutters"""
        uc = (u0 + u1) / 2.0
        if arch == 'round':
            r = (u1 - u0) / 2.0
            zs = z1 - r
            shape = lambda U, Z: (Z + 0.5 <= zs) | ((U + 0.5 - uc) ** 2 + (Z + 0.5 - zs) ** 2 <= r * r)
        elif arch == 'point':
            r = (u1 - u0) / 2.0
            zs = z1 - r * 1.6
            shape = lambda U, Z: (Z + 0.5 <= zs) | (np.abs(U + 0.5 - uc) <= r * np.sqrt(np.clip(1 - (Z + 0.5 - zs) / (r * 1.6), 0, 1)))
        else:
            shape = None
        self.slab(face, a, 0, t, u0, u1, z0, z1, mask=shape, carve=True)
        inner = None
        if shape is not None:
            inner = lambda U, Z: shape(U, Z) & (U >= u0 + 1) & (U < u1 - 1) & (Z >= z0 + 1) & shape(U - 1, Z) & shape(U + 1, Z) & shape(U, Z + 1)
        g = (lambda U, Z: inner(U, Z)) if inner is not None else (lambda U, Z: (U >= u0 + 1) & (U < u1 - 1) & (Z >= z0 + 1) & (Z < z1 - 1))
        # the glass, one voxel in (or a coloured pane pattern: panes = material for stained glass)
        gm = panes or glass
        self.slab(face, a, 1, 2, u0, u1, z0, z1, gm, mask=g)
        if warm and lit > 0:   # some windows lit warm from inside
            self.slab(face, a, 1, 2, u0, u1, z0, z1, warm,
                      mask=lambda U, Z: g(U, Z) & ((h3(U // 3, Z // 4, int(u0), 51) % 100) < lit * 100))
        # the frame round it, flush with the face
        if shape is None:
            fr = lambda U, Z: ((U == u0) | (U == u1 - 1) | (Z == z0) | (Z == z1 - 1))
        else:
            fr = lambda U, Z: shape(U, Z) & ~g(U, Z) & (U >= u0) & (U < u1)
        self.slab(face, a, 0, 1, u0, u1, z0, z1, frame, mask=fr)
        if mull:
            mz = (z0 + z1) // 2 if shape is None else (z0 + int(zs)) // 2 + 1
            self.slab(face, a, 0, 1, int(uc), int(uc) + 1, z0, z1, frame, mask=lambda U, Z: g(U, Z))
            self.slab(face, a, 0, 1, u0, u1, mz, mz + 1, frame, mask=lambda U, Z: g(U, Z))
        if sill:
            self.slab(face, a, -2, 1, u0 - 1, u1 + 1, z0 - 1, z0, sill)
        if shutters:
            w = (u1 - u0) // 2
            for s0, s1 in ((u0 - w - 1, u0 - 1), (u1 + 1, u1 + w + 1)):
                self.slab(face, a, -1, 0, s0, s1, z0, z1, shutters, pat=vboards(3))

    def door(self, face, a, t, u0, u1, z0, z1, leaf, frame, pat=None, arch=None, knob=None, step=None):
        self.window(face, a, t, u0, u1, z0, z1 + (0 if arch is None else 0), leaf, frame, mull=False, arch=arch)
        # the leaf fills the glass's place, two voxels in, boards
        self.slab(face, a, 2, 3, u0 + 1, u1 - 1, z0, z1 - 1, leaf, pat=pat or vboards(3),
                  mask=None if arch is None else (lambda U, Z: Z < z1 - (u1 - u0) // 2))
        self.slab(face, a, 1, 2, u0 + 1, u1 - 1, z0, z1, None, carve=True)
        if arch:   # the arched head filled with the leaf too
            r = (u1 - u0) / 2.0
            zs = z1 - r * (1.6 if arch == 'point' else 1.0)
            uc = (u0 + u1) / 2.0
            self.slab(face, a, 2, 3, u0 + 1, u1 - 1, z0, z1 - 1, leaf, pat=pat or vboards(3),
                      mask=lambda U, Z: (Z + 0.5 > zs - 1) & (np.abs(U + 0.5 - uc) < (r - 1) * np.sqrt(np.clip(1 - (Z + 0.5 - zs) / (r * (1.6 if arch == 'point' else 1.0)), 0, 1))))
        if knob:
            self.slab(face, a, 1, 2, u1 - 4, u1 - 3, (z0 + z1) // 2, (z0 + z1) // 2 + 1, knob)
        if step:
            self.slab(face, a, -4, 0, u0 - 2, u1 + 2, z0 - 2, z0, step)

    # ---- small things
    def fence(self, x0, x1, y0, y1, z0, h, mat, gap=6, gate=None):
        def run(axis, fixed, a0, a1):
            for p in range(int(a0), int(a1) + 1, gap):
                if gate and gate[0] == axis and gate[1] <= p <= gate[2]:
                    continue
                if axis == 0:
                    self.put(p, p + 2, fixed, fixed + 2, z0, z0 + h + 1, mat)
                else:
                    self.put(fixed, fixed + 2, p, p + 2, z0, z0 + h + 1, mat)
            for zz in (z0 + h // 3, z0 + 2 * h // 3):
                if axis == 0:
                    self.put(a0, a1 + 2, fixed, fixed + 1, zz, zz + 1, mat,
                             mask=(lambda X, Y, Z: ~((X >= gate[1]) & (X <= gate[2] + 1))) if gate and gate[0] == 0 and gate[3] == fixed else None)
                else:
                    self.put(fixed, fixed + 1, a0, a1 + 2, zz, zz + 1, mat,
                             mask=(lambda X, Y, Z: ~((Y >= gate[1]) & (Y <= gate[2] + 1))) if gate and gate[0] == 1 and gate[3] == fixed else None)
        run(0, y0, x0, x1)
        run(0, y1, x0, x1)
        run(1, x0, y0, y1)
        run(1, x1, y0, y1)

    def railing(self, pts, z0, h, mat, gap=6, post=None):
        for (ax, ay), (bx, by) in zip(pts[:-1], pts[1:]):
            L = max(abs(bx - ax), abs(by - ay))
            for k in range(0, int(L) + 1, gap):
                px, py = ax + (bx - ax) * k / max(1, L), ay + (by - ay) * k / max(1, L)
                self.put(px, px + 1, py, py + 1, z0, z0 + h, post or mat)
            self.beam((ax + 0.5, ay + 0.5, z0 + h - 0.5), (bx + 0.5, by + 0.5, z0 + h - 0.5), 0.6, mat, square=True)
            self.beam((ax + 0.5, ay + 0.5, z0 + h // 2), (bx + 0.5, by + 0.5, z0 + h // 2), 0.5, mat, square=True)

    def ground(self, x0, x1, y0, y1, mat, z1=2, pat=None, round_=False):
        if round_:
            cx, cy, rx, ry = (x0 + x1) / 2, (y0 + y1) / 2, (x1 - x0) / 2, (y1 - y0) / 2
            m = lambda X, Y, Z: ((X + 0.5 - cx) / rx) ** 2 + ((Y + 0.5 - cy) / ry) ** 2 <= 1 - 0.15 * (h3(X // 6, Y // 6, 0, 61) % 100) / 100
            self.put(x0, x1, y0, y1, 0, z1, mat, mask=m, pat=pat)
        else:
            self.put(x0, x1, y0, y1, 0, z1, mat, pat=pat)

    def flowers(self, x0, x1, y0, y1, z, mats, density=0.35):
        for i, m in enumerate(mats):
            self.put(x0, x1, y0, y1, z, z + 1, m, empty_only=True,
                     mask=lambda X, Y, Z, i=i: (h3(X, Y, 0, 70 + i) % 1000) < density * 1000 / len(mats))
        self.put(x0, x1, y0, y1, z - 1, z, 'leaf', empty_only=True)


# ---------------------------------------------------------------------------------------------------- materials
def common(b):
    b.mat('grass', (86, 140, 58), (98, 152, 62), (74, 124, 50), (110, 162, 70), (92, 134, 54))
    b.mat('dirt', (128, 100, 70), (140, 112, 80), (116, 90, 62), (132, 106, 74))
    b.mat('gravel', (150, 146, 138), (130, 126, 120), (165, 160, 150), (140, 136, 128))
    b.mat('stone', (118, 114, 106), (150, 145, 135), (132, 128, 120), (165, 160, 148), (110, 106, 100), (145, 138, 125))
    b.mat('rock', (112, 110, 106), (128, 126, 120), (98, 96, 92), (140, 136, 128))
    b.mat('dkwood', (66, 44, 28), (92, 62, 40), (104, 72, 46), (84, 56, 36))
    b.mat('wood', (120, 86, 54), (160, 120, 80), (150, 110, 72), (172, 132, 88), (140, 102, 66))
    b.mat('glass', (52, 70, 90), (62, 82, 104), (58, 76, 98))
    b.mat('warm', (232, 196, 120), (220, 180, 104))
    b.mat('white', (238, 236, 228), (228, 226, 218))
    b.mat('iron', (52, 54, 58), (64, 66, 70))
    b.mat('brass', (196, 156, 64), (210, 172, 80))
    b.mat('leaf', (60, 110, 40), (72, 124, 48), (50, 96, 34), (84, 136, 56))
    b.mat('red', (200, 40, 40), (180, 30, 36))
    b.mat('yellow', (232, 200, 56), (240, 214, 80))
    b.mat('purple', (140, 80, 172), (160, 100, 190))
    b.mat('petal', (244, 242, 236),)
    b.mat('rope', (176, 150, 104), (160, 136, 92))


# ---------------------------------------------------------------------------------------------------- 1 stone cottage
def stone_cottage():
    b = Building('01_stone_cottage', 'Stone cottage', 150, 120, 96)
    common(b)
    b.mat('thatch', (176, 146, 88), (160, 130, 76), (190, 160, 100), (150, 120, 70), (184, 152, 92))
    b.mat('thatchdk', (128, 104, 60), (118, 96, 56))
    b.mat('green', (58, 98, 64), (66, 110, 72))
    b.mat('chimtop', (90, 86, 80),)
    b.ground(0, 150, 0, 120, 'grass', 2)
    b.put(70, 82, 0, 32, 1, 2, 'gravel')                     # the path to the door
    x0, x1, y0, y1, z0 = 30, 120, 32, 92, 2
    b.put(x0 - 2, x1 + 2, y0 - 2, y1 + 2, z0, z0 + 5, 'stone', pat=rubble)   # the plinth
    b.shell(x0, x1, y0, y1, z0 + 5, z0 + 36, 3, 'stone', pat=rubble)
    b.put(x0, x1, y0, y1, z0 + 4, z0 + 5, 'wood', pat=hboards(3))           # the floor
    b.gable(x0, x1, y0, y1, z0 + 36, 0.95, 6, 'thatch', pat=streaks, ov=6, end_mat='stone', end_pat=rubble, ridge='thatchdk')
    # the chimney on the east gable
    b.put(x1 - 4, x1 + 8, 56, 68, z0, z0 + 86, 'stone', pat=rubble)
    b.put(x1 - 5, x1 + 9, 55, 69, z0 + 82, z0 + 84, 'chimtop')
    b.carve(x1 - 1, x1 + 5, 59, 65, z0 + 80, z0 + 86)
    # the door + its canopy
    b.door('-y', y0, 3, 70, 82, z0 + 5, z0 + 27, 'dkwood', 'wood', arch='round', knob='brass', step='stone')
    b.put(66, 86, y0 - 6, y0, z0 + 29, z0 + 31, 'thatch', pat=streaks)
    b.beam((67, y0 - 5, z0 + 5), (67, y0 - 5, z0 + 29), 0.8, 'dkwood', square=True)
    b.beam((85, y0 - 5, z0 + 5), (85, y0 - 5, z0 + 29), 0.8, 'dkwood', square=True)
    # the windows: shuttered, a flower box under each
    for u in (40, 96):
        b.window('-y', y0, 3, u, u + 14, z0 + 14, z0 + 28, 'glass', 'white', sill='wood', shutters='green', warm='warm', lit=0.4)
        b.slab('-y', y0, -4, 0, u - 1, u + 15, z0 + 10, z0 + 13, 'dkwood')
        b.flowers(u - 1, u + 15, y0 - 4, y0, z0 + 13, ['red', 'yellow', 'petal'], 0.55)
    for u in (44, 74, 100):
        b.window('+y', y1 - 1, 3, u, u + 12, z0 + 14, z0 + 28, 'glass', 'white', sill='wood', warm='warm', lit=0.3)
    b.window('-x', x0, 3, 54, 68, z0 + 14, z0 + 28, 'glass', 'white', sill='wood', shutters='green')
    b.window('-x', x0, 3, 56, 66, z0 + 44, z0 + 54, 'glass', 'white', arch='round')   # the loft
    # the picket fence + the garden beds
    b.fence(6, 142, 6, 112, 2, 9, 'white', gap=4, gate=(0, 66, 84, 6))
    for gx in (14, 112):
        b.put(gx, gx + 26, 12, 26, 2, 3, 'dirt')
        b.flowers(gx + 1, gx + 25, 13, 25, 3, ['red', 'purple', 'yellow', 'petal'], 0.5)
    for k, (cx, cy) in enumerate(((18, 100), (132, 100), (140, 40))):   # boulders by the fence
        b.ball(cx, cy, 3, 4 + k % 2, 'rock', rough=0.3)
    return b


# ---------------------------------------------------------------------------------------------------- 2 red barn
def red_barn():
    b = Building('02_red_barn', 'Red barn', 190, 150, 132)
    common(b)
    b.mat('barn', (110, 28, 22), (150, 40, 32), (138, 36, 30), (160, 46, 36), (144, 40, 30))
    b.mat('trim', (238, 234, 222), (228, 224, 212))
    b.mat('roof', (52, 54, 60), (70, 74, 82), (60, 64, 72), (80, 84, 92))
    b.mat('hay', (214, 180, 96), (200, 166, 84), (226, 194, 110))
    b.ground(0, 190, 0, 150, 'grass', 2)
    b.put(0, 190, 60, 90, 1, 2, 'dirt', pat=noise)                           # the track to the doors
    x0, x1, y0, y1, z0 = 40, 160, 35, 115, 2
    b.put(x0 - 1, x1 + 1, y0 - 1, y1 + 1, z0, z0 + 5, 'stone', pat=bricks(8, 4))
    b.shell(x0, x1, y0, y1, z0 + 5, z0 + 52, 2, 'barn', pat=vboards(5))
    b.put(x0, x1, y0, y1, z0 + 50, z0 + 52, 'trim', mask=lambda X, Y, Z: (X < x0 + 2) | (X >= x1 - 2) | (Y < y0 + 2) | (Y >= y1 - 2))
    for cx in (x0, x1 - 2):                                                    # corner trim boards
        for cy in (y0, y1 - 2):
            b.put(cx, cx + 2, cy, cy + 2, z0 + 5, z0 + 52, 'trim')
    b.gambrel(x0, x1, y0, y1, z0 + 52, 2.2, 0.55, 16, 3, 'roof', pat=shingles(3, 5), ov=4, end_mat='barn', end_pat=vboards(5))
    # the big doors on the west gable: X-braced in white
    yc = (y0 + y1) // 2
    b.slab('-x', x0, 0, 2, yc - 26, yc + 26, z0 + 5, z0 + 46, carve=True)
    for s0, s1 in ((yc - 25, yc), (yc, yc + 25)):
        b.slab('-x', x0, 0, 1, s0, s1, z0 + 5, z0 + 45, 'barn', pat=vboards(5))
        b.slab('-x', x0, -1, 0, s0, s1, z0 + 5, z0 + 45, 'trim', mask=lambda U, Z, s0=s0, s1=s1: (U == s0) | (U == s1 - 1) | (Z == z0 + 5) | (Z == z0 + 44)
               | (np.abs((U - s0) / (s1 - s0) - (Z - z0 - 5) / 40.0) < 0.035) | (np.abs((U - s0) / (s1 - s0) + (Z - z0 - 5) / 40.0 - 1) < 0.035))
    b.put(x0 - 2, x0, yc - 30, yc + 30, z0 + 46, z0 + 48, 'iron')               # the door track
    # the hayloft door + the hoist beam
    b.slab('-x', x0, 0, 2, yc - 9, yc + 9, z0 + 58, z0 + 76, carve=True)
    b.slab('-x', x0, 1, 2, yc - 8, yc + 8, z0 + 58, z0 + 75, 'barn', pat=vboards(4))
    b.slab('-x', x0, 0, 1, yc - 9, yc + 9, z0 + 58, z0 + 76, 'trim', mask=lambda U, Z: (U == yc - 9) | (U == yc + 8) | (Z == z0 + 58) | (Z == z0 + 75))
    b.beam((x0 - 14, yc + 0.5, z0 + 86), (x0 + 6, yc + 0.5, z0 + 86), 1.2, 'dkwood', square=True)
    b.beam((x0 - 12, yc + 0.5, z0 + 86), (x0 - 12, yc + 0.5, z0 + 66), 0.4, 'rope')
    b.put(x0 - 13, x0 - 10, yc - 1, yc + 2, z0 + 64, z0 + 67, 'iron')
    # windows along the sides, white frames, 4-pane
    for u in range(x0 + 14, x1 - 14, 24):
        for face, a in (('-y', y0), ('+y', y1 - 1)):
            b.window(face, a, 2, u, u + 11, z0 + 24, z0 + 38, 'glass', 'trim', sill='trim')
    # the cupola on the ridge, louvred, a weathervane over it
    rz = int(z0 + 52 + 16 * 2.2 + (44 - 16) * 0.55)
    cx, cy = (x0 + x1) // 2, yc
    b.put(cx - 9, cx + 9, cy - 9, cy + 9, rz - 6, rz + 12, 'trim')
    b.put(cx - 8, cx + 8, cy - 9.5, cy + 9.5, rz - 2, rz + 9, 'barn', mask=lambda X, Y, Z: (Z % 2 == 0))
    b.put(cx - 9.5, cx + 9.5, cy - 8, cy + 8, rz - 2, rz + 9, 'barn', mask=lambda X, Y, Z: (Z % 2 == 0))
    b.hip(cx - 9, cx + 9, cy - 9, cy + 9, rz + 12, 1.1, 2, 'roof', ov=2)
    b.beam((cx, cy, rz + 22), (cx, cy, rz + 40), 0.6, 'iron')
    b.beam((cx - 9, cy, rz + 34), (cx + 9, cy, rz + 34), 0.5, 'iron')
    b.put(cx + 7, cx + 11, cy - 3, cy + 3, rz + 33, rz + 36, 'iron', mask=lambda X, Y, Z: np.abs(Y + 0.5 - cy) <= (cx + 11 - X) * 0.8)
    b.put(cx - 11, cx - 7, cy - 0.5, cy + 0.5, rz + 32, rz + 37, 'iron')
    # hay bales round the yard
    for k, (hx, hy) in enumerate(((14, 20), (24, 22), (18, 30), (172, 128), (162, 132), (176, 18))):
        b.beam((hx - 5, hy, 7), (hx + 5, hy, 7), 5.5, 'hay', pat=streaks)
        b.beam((hx - 5.5, hy, 7), (hx + 5.5, hy, 7), 1.5, 'hay', pat=streaks)
    b.fence(4, 186, 4, 146, 2, 10, 'dkwood', gap=12, gate=(0, 55, 95, 4))
    return b


# ---------------------------------------------------------------------------------------------------- 3 A-frame chalet
def aframe():
    b = Building('03_aframe_chalet', 'A-frame chalet', 170, 120, 118)
    common(b)
    b.mat('metal', (40, 42, 46), (50, 52, 56), (46, 48, 52))
    b.mat('cedar', (150, 96, 60), (164, 108, 68), (140, 88, 54), (176, 118, 74))
    b.ground(0, 170, 0, 120, 'grass', 2, round_=True)
    b.put(0, 40, 54, 66, 1, 2, 'gravel')
    x0, x1, y0, y1, z0 = 60, 150, 20, 100, 10
    b.put(x0 - 4, x1 + 4, y0 - 2, y1 + 2, 1, z0, 'stone', pat=bricks(7, 3))        # the plinth
    pitch, hw = 2.3, (y1 - y0) / 2.0
    yc = (y0 + y1) / 2.0
    b.gable(x0, x1, y0, y1, z0, pitch, 4, 'metal', pat=seams(5, 0), ov=4, ridge='metal')
    # the underside of the roof planes in cedar boards (what you see through the glass)
    b.gable(x0 + 1, x1 - 1, y0 + 2, y1 - 2, z0, pitch, 2, 'cedar', pat=hboards(3), ov=0)
    # the two glazed gables: a grid of timber mullions
    top = lambda Y: z0 + (hw - np.abs(Y + 0.5 - yc)) * pitch
    for face, a in (('-x', x0), ('+x', x1 - 1)):
        b.slab(face, a, 0, 2, y0, y1, z0, z0 + 120, 'glass', mask=lambda U, Z: Z + 0.5 < top(U) - 4)
        b.slab(face, a, -1, 0, y0, y1, z0, z0 + 120, 'cedar',
               mask=lambda U, Z: (Z + 0.5 < top(U) - 3) & (((U - y0) % 10 == 0) | ((Z - z0) % 14 == 0) | (Z + 0.5 >= top(U) - 6)))
        b.slab(face, a, -1, 0, y0, y1, z0, z0 + 120, 'warm', mask=lambda U, Z: (Z > z0 + 4) & (Z < z0 + 26) & ((U - y0) % 10 != 0)
               & ((Z - z0) % 14 != 0) & (h3(U // 10, Z // 14, 0, 5) % 100 < 40))
    # the front door in the glass
    b.slab('-x', x0, -1, 2, yc - 6, yc + 6, z0, z0 + 24, 'cedar', pat=vboards(3))
    b.slab('-x', x0, -2, -1, yc + 3, yc + 4, z0 + 11, z0 + 13, 'brass')
    # the deck out front, its railing and stairs
    b.put(x0 - 40, x0, y0 - 6, y1 + 6, z0 - 2, z0, 'wood', pat=lambda X, Y, Z, n: np.where(X % 4 == 0, 0, 1 + h3(X // 4, Y // 30, 0, 3) % (n - 1)))
    for px in range(x0 - 40, x0, 13):
        for py in (y0 - 6, y1 + 5):
            b.put(px, px + 2, py, py + 1, 1, z0, 'dkwood')
    b.railing([(x0, y0 - 6), (x0 - 40, y0 - 6), (x0 - 40, yc - 8)], z0, 10, 'dkwood', gap=4)
    b.railing([(x0 - 40, yc + 8), (x0 - 40, y1 + 5), (x0, y1 + 5)], z0, 10, 'dkwood', gap=4)
    for k in range(4):
        b.put(x0 - 44 - k * 3, x0 - 40 - k * 3, yc - 8, yc + 8, 1, z0 - 2 - k * 2, 'wood', pat=hboards(2))
    # the chimney through the south roof plane
    b.put(x0 + 50, x0 + 60, y0 + 10, y0 + 20, 1, z0 + 92, 'stone', pat=bricks(5, 3))
    b.put(x0 + 49, x0 + 61, y0 + 9, y0 + 21, z0 + 90, z0 + 92, 'iron')
    b.carve(x0 + 52, x0 + 58, y0 + 12, y0 + 18, z0 + 86, z0 + 92)
    # firewood stack + pines-in-pots by the deck
    b.put(x1 + 6, x1 + 12, y0 + 4, y0 + 40, 2, 14, 'wood', pat=lambda X, Y, Z, n: h3(Y // 2, Z // 2, 0, 9) % n)
    for (cx, cy) in ((x0 - 46, y0 - 2), (x0 - 46, y1 + 2)):
        b.cyl(cx, cy, 4, 2, 9, 'dkwood')
        b.cone(cx, cy, 6, 9, 3.0, 6, 'leaf')
    return b


# ---------------------------------------------------------------------------------------------------- 4 lighthouse
def lighthouse():
    b = Building('04_lighthouse', 'Lighthouse', 170, 150, 256)
    common(b)
    b.mat('lred', (180, 40, 36), (170, 36, 32))
    b.mat('lwhite', (236, 234, 228), (228, 226, 220))
    b.mat('lamp', (255, 236, 170), (255, 244, 200))
    b.mat('dome', (60, 64, 70), (70, 74, 80))
    b.mat('roofred', (150, 50, 40), (136, 44, 36), (160, 56, 44))
    b.mat('sea', (40, 90, 120), (36, 82, 112), (48, 100, 130))
    b.ground(0, 170, 0, 150, 'sea', 2)
    # the rock it stands on
    for k in range(26):
        rx, ry = 60 + (h3(k, 1, 0) % 70), 40 + (h3(k, 2, 0) % 70)
        b.ball(rx, ry, 2, 10 + h3(k, 3, 0) % 10, 'rock', rough=0.35, squash=0.7)
    b.ball(85, 75, -10, 52, 'rock', rough=0.2, squash=0.55)
    b.put(30, 140, 30, 120, 2, 3, 'grass', empty_only=False, mask=lambda X, Y, Z: (b.V[X.clip(0, 169), Y.clip(0, 149), Z.clip(0, 291) - 1] != 0) if False else ((X - 85) ** 2 / 2500 + (Y - 75) ** 2 / 2000 < 1))
    cx, cy, zb = 70.0, 75.0, 14
    b.put(20, 150, 25, 125, 2, zb, 'rock', mask=lambda X, Y, Z: (X + 0.5 - 85) ** 2 / 3600 + (Y + 0.5 - 75) ** 2 / 2600 + ((Z - 2) / 14.0) ** 2 < 1, pat=rubble)
    b.put(20, 150, 25, 125, zb - 1, zb, 'grass', mask=lambda X, Y, Z: (X + 0.5 - 85) ** 2 / 3200 + (Y + 0.5 - 75) ** 2 / 2300 < 1)
    # the tower: tapering, red and white bands, a stone base course
    H = 185   # (one 256-voxel block tall with the lantern and dome: the room's orbit frames one block)
    b.cyl(cx, cy, 24, zb, zb + 12, 'stone', rin=20, pat=bricks(6, 3))
    for k, z in enumerate(range(zb + 12, zb + H, 30)):
        b.cyl(cx, cy, 23 - 8 * (z - zb) / H, z, min(z + 30, zb + H), 'lred' if k % 2 else 'lwhite', rin=20 - 8 * (z - zb) / H,
              r1=23 - 8 * (min(z + 30, zb + H) - zb) / H, rin1=20 - 8 * (min(z + 30, zb + H) - zb) / H)
    zt = zb + H
    # windows spiralling up, the door at the foot
    for k, z in enumerate(range(zb + 40, zt - 20, 34)):
        a = k * 1.9
        r = 23 - 8 * (z - zb) / H
        wx, wy = cx + math.cos(a) * r, cy + math.sin(a) * r
        b.carve(wx - 2, wx + 2, wy - 2, wy + 2, z, z + 9)
        b.ball(wx, wy, z + 4, 2.2, 'glass')
    b.door('-x', int(cx - 24), 5, int(cy) - 6, int(cy) + 6, zb, zb + 22, 'dkwood', 'lwhite', arch='round', knob='brass')
    # the gallery: a ring deck, brackets under it, a railing round it
    b.cyl(cx, cy, 22, zt, zt + 3, 'iron')
    for k in range(16):
        a = k * math.pi / 8
        b.beam((cx + math.cos(a) * 14, cy + math.sin(a) * 14, zt - 12), (cx + math.cos(a) * 21, cy + math.sin(a) * 21, zt), 0.8, 'iron')
        b.beam((cx + math.cos(a) * 21, cy + math.sin(a) * 21, zt + 3), (cx + math.cos(a) * 21, cy + math.sin(a) * 21, zt + 12), 0.6, 'iron')
    b.cyl(cx, cy, 21.6, zt + 11, zt + 12, 'iron', rin=20.6)
    b.cyl(cx, cy, 21.6, zt + 7, zt + 8, 'iron', rin=20.6)
    # the lantern room: glazed, iron astragals, the lamp inside, a dome + ventilator ball on top
    b.cyl(cx, cy, 13, zt + 3, zt + 6, 'iron')
    b.cyl(cx, cy, 12, zt + 6, zt + 32, 'glass', rin=11)
    for k in range(10):
        a = k * math.pi / 5
        b.beam((cx + math.cos(a) * 12, cy + math.sin(a) * 12, zt + 6), (cx + math.cos(a) * 12, cy + math.sin(a) * 12, zt + 32), 0.7, 'iron')
    b.cyl(cx, cy, 12.6, zt + 18, zt + 19, 'iron', rin=11.2)
    b.cyl(cx, cy, 5, zt + 6, zt + 12, 'brass')
    b.ball(cx, cy, zt + 18, 5.5, 'lamp')
    b.cyl(cx, cy, 13, zt + 32, zt + 34, 'iron')
    # the dome: the upper half of a squashed ball sat on the lantern's cornice (a whole ball, carved, cut the glazing)
    b.put(cx - 14, cx + 14, cy - 14, cy + 14, zt + 34, zt + 46, 'dome',
          mask=lambda X, Y, Z: (X + 0.5 - cx) ** 2 + (Y + 0.5 - cy) ** 2 + ((Z + 0.5 - (zt + 34)) / 0.8) ** 2 <= 13 * 13)
    b.beam((cx, cy, zt + 44), (cx, cy, zt + 50), 0.8, 'iron')
    b.ball(cx, cy, zt + 52, 3, 'dome')
    # the keeper's cottage
    kx0, kx1, ky0, ky1 = 92, 146, 50, 96
    b.put(kx0 - 2, kx1 + 2, ky0 - 2, ky1 + 2, 2, zb, 'stone', pat=rubble)
    b.put(kx0 - 8, kx0, ky0 + 10, ky0 + 36, 2, zb, 'stone', pat=rubble)
    b.shell(kx0, kx1, ky0, ky1, zb, zb + 28, 3, 'lwhite')
    b.hip(kx0, kx1, ky0, ky1, zb + 28, 0.8, 3, 'roofred', pat=shingles(3, 5), ov=4)
    b.put(kx1 - 14, kx1 - 6, ky0 + 6, ky0 + 14, zb + 20, zb + 56, 'stone', pat=bricks(4, 3))
    for u in (kx0 + 8, kx0 + 30):
        b.window('-y', ky0, 3, u, u + 12, zb + 10, zb + 23, 'glass', 'iron', sill='lwhite', warm='warm', lit=0.5)
    b.door('+x', kx1 - 1, 3, ky0 + 16, ky0 + 28, zb, zb + 21, 'lred', 'lwhite', knob='brass', step='stone')
    b.put(kx0 - 6, kx0, ky0 + 12, ky0 + 34, zb, zb + 18, 'lwhite')           # the link to the tower
    return b


# ---------------------------------------------------------------------------------------------------- 5 windmill
def windmill():
    b = Building('05_windmill', 'Windmill', 200, 160, 230)
    common(b)
    b.mat('shingle', (92, 74, 58), (104, 84, 64), (84, 66, 52), (112, 92, 70))
    b.mat('cap', (70, 52, 38), (80, 60, 44), (62, 46, 34))
    b.mat('sail', (226, 220, 204), (214, 208, 190), (232, 228, 214))
    b.ground(0, 200, 0, 160, 'grass', 2, round_=True)
    b.put(96, 104, 0, 50, 1, 2, 'dirt')
    cx, cy, z0 = 100.0, 90.0, 2
    b.cyl(cx, cy, 30, z0, z0 + 42, 'stone', rin=26, pat=rubble, oct=True, r1=28, rin1=24)
    b.cyl(cx, cy, 27.5, z0 + 42, z0 + 128, 'shingle', rin=24, pat=shingles(3, 4), oct=True, r1=18, rin1=15)
    # the stage round the waist, on brackets, railed
    b.cyl(cx, cy, 36, z0 + 42, z0 + 45, 'wood', rin=27, oct=True, pat=lambda X, Y, Z, n: h3(X // 3, Y // 3, 0, 4) % n)
    for k in range(16):
        a = k * math.pi / 8
        b.beam((cx + math.cos(a) * 27, cy + math.sin(a) * 27, z0 + 30), (cx + math.cos(a) * 35, cy + math.sin(a) * 35, z0 + 42), 0.8, 'dkwood')
        b.beam((cx + math.cos(a) * 35, cy + math.sin(a) * 35, z0 + 45), (cx + math.cos(a) * 35, cy + math.sin(a) * 35, z0 + 55), 0.6, 'dkwood')
    b.cyl(cx, cy, 35.6, z0 + 54, z0 + 55, 'dkwood', rin=34.6, oct=True)
    # door + windows
    b.door('-y', int(cy - 30), 4, int(cx) - 6, int(cx) + 6, z0, z0 + 22, 'dkwood', 'white', arch='round', knob='brass', step='stone')
    for z, a in ((z0 + 62, 0.0), (z0 + 88, 2.1), (z0 + 108, 4.2)):
        r = 27.5 - 9.5 * (z - z0 - 42) / 86
        wx, wy = cx + math.cos(a) * r, cy + math.sin(a) * r
        b.carve(wx - 3, wx + 3, wy - 3, wy + 3, z, z + 10)
        b.ball(wx, wy, z + 5, 2.5, 'glass')
        b.beam((wx, wy, z - 1), (wx, wy, z - 1), 3.2, 'white', square=True)
        b.carve(wx - 2, wx + 2, wy - 2, wy + 2, z, z + 9)
    # the cap: a boat-shaped hood
    zc = z0 + 128
    b.put(cx - 22, cx + 22, cy - 26, cy + 22, zc, zc + 26, 'cap', pat=hboards(3),
          mask=lambda X, Y, Z: ((X + 0.5 - cx) / 21.0) ** 2 + (np.maximum(0, Z + 0.5 - zc) / 24.0) ** 2 <= 1)
    b.put(cx - 23, cx + 23, cy - 27, cy + 23, zc - 2, zc, 'white')
    # the windshaft out the front + the hub
    hub = (cx, cy - 34, zc + 12)
    b.beam((cx, cy - 20, zc + 12), hub, 3.0, 'dkwood')
    b.ball(*hub, 4.5, 'iron')
    # four lattice sails in an X
    for k in range(4):
        a = math.pi / 4 + k * math.pi / 2
        ux, uz = math.cos(a), math.sin(a)
        tip = (cx + ux * 92, hub[1], hub[2] + uz * 92)
        b.beam(hub, tip, 1.6, 'dkwood', square=True)
        px, pz = -uz, ux                                    # across the stock
        for s in range(18, 93, 6):                          # the bars
            p = (cx + ux * s, hub[1] - 1, hub[2] + uz * s)
            b.beam((p[0] - px * 1, p[1], p[2] - pz * 1), (p[0] + px * 14, p[1], p[2] + pz * 14), 0.5, 'dkwood', square=True)
        b.beam((cx + ux * 18 + px * 14, hub[1] - 1, hub[2] + uz * 18 + pz * 14), (tip[0] + px * 14, hub[1] - 1, tip[2] + pz * 14), 0.6, 'dkwood', square=True)
        # the cloth on the inner half of the lattice
        for s in range(20, 70):
            p0 = (cx + ux * s + px * 1.5, hub[1] - 0.2, hub[2] + uz * s + pz * 1.5)
            p1 = (cx + ux * s + px * 12.5, hub[1] - 0.2, hub[2] + uz * s + pz * 12.5)
            b.beam(p0, p1, 0.55, 'sail', pat=noise)
    # sacks by the door, a cart
    for k, (sx, sy) in enumerate(((84, 52), (88, 50), (115, 52))):
        b.ball(sx, sy, 6, 4.5, 'rope', squash=1.3)
    b.put(126, 146, 40, 52, 8, 10, 'wood', pat=hboards(2))
    b.put(126, 146, 40, 41, 10, 14, 'wood')
    b.put(126, 146, 51, 52, 10, 14, 'wood')
    for wx in (130, 142):
        b.beam((wx, 39, 6), (wx, 53, 6), 4.0, 'dkwood')
    b.beam((126, 46, 9), (110, 46, 9), 0.7, 'dkwood')
    return b


# ---------------------------------------------------------------------------------------------------- 6 ranger station
def ranger_station():
    b = Building('06_ranger_station', 'Log ranger station', 170, 140, 100)
    common(b)
    b.mat('log', (60, 40, 26), (126, 88, 56), (112, 78, 48), (138, 98, 62), (118, 82, 50))
    b.mat('logend', (176, 142, 100), (160, 124, 86))
    b.mat('roof', (44, 78, 54), (56, 92, 64), (50, 86, 58))
    b.mat('flag', (40, 90, 160), (220, 220, 220), (190, 40, 40))
    b.ground(0, 170, 0, 140, 'grass', 2)
    b.put(70, 100, 0, 34, 1, 2, 'gravel')
    x0, x1, y0, y1, z0 = 35, 135, 50, 120, 2
    b.put(x0, x1, y0, y1, z0, z0 + 6, 'stone', pat=rubble)
    # the walls: logs laid level, their ends crossing out past the corners
    zt = z0 + 40
    b.shell(x0, x1, y0, y1, z0 + 6, zt, 4, 'log', pat=logs(4))
    for cx, cy in ((x0, y0), (x0, y1), (x1, y0), (x1, y1)):
        for z in range(z0 + 6, zt, 8):
            b.beam((cx - 6, cy, z + 2), (cx + 6, cy, z + 2), 2.0, 'log')
            b.beam((cx, cy - 6, z + 6), (cx, cy + 6, z + 6), 2.0, 'log')
        for z in range(z0 + 6, zt, 8):
            for ex, ey in ((cx - 7, cy), (cx + 6, cy)):
                b.put(ex, ex + 1, ey - 2, ey + 2, z, z + 4, 'logend')
    b.gable(x0, x1, y0, y1, zt, 0.75, 3, 'roof', pat=seams(6, 0), ov=7, end_mat='log', end_pat=logs(4), ridge='roof')
    # the porch: a deck the width of the front, posts, a lean-to roof, railing, steps
    py0 = y0 - 22
    b.put(x0 - 4, x1 + 4, py0, y0, z0 + 4, z0 + 6, 'wood', pat=lambda X, Y, Z, n: np.where(X % 4 == 0, 0, 1 + h3(X // 4, 0, 0, 2) % (n - 1)))
    lean = lambda Y: zt - 1 - (y0 - (Y + 0.5)) * 0.35   # the porch's lean-to, falling away from the wall
    for px in range(x0 - 3, x1 + 4, 20):
        b.put(px, px + 3, py0, py0 + 3, z0 + 6, int(lean(py0)), 'log')
    b.put(x0 - 6, x1 + 6, py0 - 6, y0, zt - 12, zt + 1, 'roof', pat=seams(6, 0), mask=lambda X, Y, Z: np.abs(Z + 0.5 - lean(Y)) < 1.3)
    b.railing([(x0 - 3, py0), (78, py0)], z0 + 6, 10, 'log', gap=5)
    b.railing([(92, py0), (x1 + 3, py0)], z0 + 6, 10, 'log', gap=5)
    for k in range(3):
        b.put(78 - 2, 92 + 2, py0 - 4 - k * 4, py0 - k * 4, z0, z0 + 4 - k, 'wood', pat=hboards(2))
    b.door('-y', y0, 4, 79, 91, z0 + 6, z0 + 30, 'dkwood', 'logend', knob='brass')
    for u in (48, 104):
        b.window('-y', y0, 4, u, u + 16, z0 + 16, z0 + 30, 'glass', 'logend', sill='logend', warm='warm', lit=0.5)
    for u in (56, 96):
        b.window('+y', y1 - 1, 4, u, u + 14, z0 + 16, z0 + 30, 'glass', 'logend', sill='logend')
    b.window('+x', x1 - 1, 4, 78, 92, z0 + 16, z0 + 30, 'glass', 'logend', sill='logend')
    # the stone chimney on the west end
    b.put(x0 - 10, x0 + 2, 78, 92, z0, zt + 42, 'stone', pat=rubble)
    b.put(x0 - 11, x0 + 3, 77, 93, zt + 40, zt + 42, 'iron')
    b.carve(x0 - 7, x0 - 1, 81, 89, zt + 36, zt + 42)
    # the sign over the door (blank board), the flagpole, the firewood
    b.put(76, 94, py0 + 2, py0 + 3, zt - 8, zt - 3, 'logend')
    b.beam((150, 30, 2), (150, 30, 92), 0.9, 'white')
    b.ball(150, 30, 93, 1.6, 'brass')
    b.put(151, 152, 30, 31, 70, 89, 'flag', pat=lambda X, Y, Z, n: np.where(Z >= 82, 0, 1 + (Z // 2) % 2))
    b.put(151, 175, 30, 31, 70, 89, 'flag', pat=lambda X, Y, Z, n: np.where((Z >= 82) & (X < 160), 0, 1 + (Z // 2) % 2))
    b.put(x1 + 6, x1 + 14, y0 + 8, y0 + 50, z0, z0 + 14, 'logend', pat=lambda X, Y, Z, n: h3(Y // 3, Z // 3, 0, 3) % n)
    b.put(x1 + 5, x1 + 15, y0 + 7, y0 + 51, z0 + 14, z0 + 16, 'roof')
    return b


# ---------------------------------------------------------------------------------------------------- 7 stilt boathouse
def boathouse():
    b = Building('07_boathouse', 'Stilt boathouse', 220, 170, 96)
    common(b)
    b.mat('water', (40, 92, 118), (36, 84, 110), (46, 100, 126), (52, 108, 132))
    b.mat('grey', (110, 106, 98), (128, 124, 114), (96, 92, 86), (138, 132, 122))
    b.mat('tin', (148, 150, 154), (126, 128, 132), (160, 162, 166))
    b.mat('hull', (46, 82, 112), (232, 230, 222), (60, 96, 128))
    b.mat('barrel', (110, 76, 46), (52, 50, 48))
    b.mat('sand', (196, 180, 140), (184, 168, 128), (206, 190, 150))
    b.ground(0, 220, 0, 170, 'water', 3, pat=lambda X, Y, Z, n: h3(X // 3, Y // 2, 0, 1) % n)
    b.put(0, 220, 0, 40, 0, 6, 'sand', mask=lambda X, Y, Z: Y < 26 + 8 * np.sin(X / 17.0))   # the shore
    b.put(0, 220, 0, 40, 6, 7, 'grass', mask=lambda X, Y, Z: Y < 18 + 6 * np.sin(X / 17.0))
    for k in range(10):
        b.ball(10 + k * 22 + h3(k, 0, 0) % 9, 22 + h3(k, 1, 0) % 10, 4, 4 + h3(k, 2, 0) % 4, 'rock', rough=0.3)
    x0, x1, y0, y1, zf = 70, 160, 70, 140, 30
    # the piles
    for px in range(x0, x1 + 1, 15):
        for py in range(y0, y1 + 1, 14):
            b.cyl(px, py, 2.2, 0, zf, 'grey', pat=streaks)
    b.put(x0 - 2, x1 + 2, y0 - 2, y1 + 2, zf, zf + 3, 'grey', pat=hboards(1))
    b.shell(x0, x1, y0, y1, zf + 3, zf + 34, 2, 'grey', pat=vboards(4))
    b.gable(x0, x1, y0, y1, zf + 34, 0.6, 2, 'tin', pat=seams(3, 0), ov=6, end_mat='grey', end_pat=vboards(4), axis=1)
    # the boat door on the water side + a lifting hatch
    b.slab('+y', y1 - 1, 0, 2, 92, 138, zf - 22, zf + 26, carve=True)
    b.slab('+y', y1 - 1, -1, 0, 92, 138, zf + 26, zf + 28, 'dkwood')
    b.put(90, 140, y1 + 1, y1 + 2, zf + 20, zf + 22, 'grey')
    # windows, door to the dock
    for u in (78, 126):
        b.window('-y', y0, 2, u, u + 12, zf + 14, zf + 26, 'glass', 'white', sill='grey', warm='warm', lit=0.4)
    b.window('-x', x0, 2, y0 + 30, y0 + 44, zf + 14, zf + 26, 'glass', 'white', sill='grey')
    b.door('-x', x0, 2, y0 + 8, y0 + 20, zf + 3, zf + 25, 'dkwood', 'white', knob='brass')
    # the dock: from the shore out past the house, posts and cleats
    b.put(x0 - 18, x0 - 2, 10, y1 + 30, zf - 2, zf + 1, 'wood', pat=lambda X, Y, Z, n: np.where(Y % 4 == 0, 0, 1 + h3(Y // 4, X // 8, 0, 6) % (n - 1)))
    for py in range(14, y1 + 30, 16):
        for px in (x0 - 18, x0 - 3):
            b.cyl(px + 0.5, py, 1.6, 0, zf + 6, 'grey')
    b.put(x0 - 2, x0, 40, y0, zf - 2, zf + 1, 'wood')
    # a rowboat tied alongside
    bx, by, bz = 40, 150, 3

    def hull(X, Y, Z):
        u = (X + 0.5 - bx) / 22.0
        w = 7.0 * np.sqrt(np.clip(1 - u * u, 0, 1))
        return (np.abs(Y + 0.5 - by) <= w * (0.55 + 0.45 * (Z - bz) / 6.0)) & (np.abs(u) <= 1)
    b.put(bx - 23, bx + 23, by - 8, by + 8, bz, bz + 6, 'hull', mask=hull,
          pat=lambda X, Y, Z, n: np.where(Z >= bz + 5, 1, np.where(Z >= bz + 4, 2, 0)))
    b.put(bx - 20, bx + 20, by - 6, by + 6, bz + 2, bz + 6, 'hull', mask=lambda X, Y, Z: hull(X, Y, Z + 1) & hull(X - 1, Y, Z) & hull(X + 1, Y, Z), pat=lambda X, Y, Z, n: 2)
    b.carve(bx - 19, bx + 19, by - 5, by + 5, bz + 2, bz + 7, mask=lambda X, Y, Z: hull(X, Y - 1, Z) & hull(X, Y + 1, Z) & hull(X - 1, Y, Z) & hull(X + 1, Y, Z))
    for sx in (bx - 6, bx + 6):
        b.put(sx, sx + 2, by - 5, by + 5, bz + 3, bz + 4, 'wood')
    b.beam((bx + 18, by, bz + 5), (x0 - 18, by - 10, zf), 0.4, 'rope')
    b.beam((bx - 4, by - 4, bz + 5), (bx + 16, by + 12, bz + 4), 0.6, 'wood')
    # barrels + a coil of rope on the dock
    for k, (cx, cy) in enumerate(((x0 - 14, 54), (x0 - 9, 56), (x0 - 12, 62))):
        b.cyl(cx, cy, 3.2, zf + 1, zf + 10, 'barrel', pat=lambda X, Y, Z, n: np.where((Z - zf) % 4 == 2, 1, 0))
    b.cyl(x0 - 8, y1 + 14, 3, zf + 1, zf + 3, 'rope', rin=1.2)
    b.beam((x0 - 3, y1 + 28, zf + 1), (x0 - 3, y1 + 28, zf + 16), 0.5, 'iron')
    b.ball(x0 - 3, y1 + 28, zf + 17, 1.8, 'warm')
    return b


# ---------------------------------------------------------------------------------------------------- 8 stone chapel
def chapel():
    b = Building('08_stone_chapel', 'Stone chapel', 190, 120, 196)
    common(b)
    b.mat('ashlar', (128, 124, 116), (176, 170, 158), (166, 160, 148), (186, 180, 168), (158, 152, 140))
    b.mat('slate', (58, 62, 70), (68, 72, 80), (52, 56, 64), (76, 80, 88))
    b.mat('stained', (40, 70, 160), (170, 40, 50), (220, 180, 60), (50, 130, 80), (120, 60, 150), (60, 120, 180))
    b.mat('lead', (46, 48, 52),)
    b.mat('copper', (78, 140, 122), (88, 152, 132), (70, 128, 112))
    b.ground(0, 190, 0, 120, 'grass', 2)
    b.put(0, 50, 52, 68, 1, 2, 'gravel')
    x0, x1, y0, y1, z0 = 70, 176, 32, 88, 2
    zt = z0 + 50
    b.put(x0 - 2, x1 + 2, y0 - 2, y1 + 2, z0, z0 + 4, 'stone', pat=bricks(8, 4))
    b.shell(x0, x1, y0, y1, z0 + 4, zt, 4, 'ashlar', pat=bricks(8, 4))
    b.gable(x0, x1, y0, y1, zt, 1.35, 4, 'slate', pat=shingles(3, 4), ov=4, end_mat='ashlar', end_pat=bricks(8, 4), ridge='lead')
    # buttresses between tall pointed windows of stained glass
    for u in range(x0 + 8, x1 - 8, 22):
        for face, a in (('-y', y0), ('+y', y1 - 1)):
            b.window(face, a, 4, u, u + 10, z0 + 14, z0 + 44, 'glass', 'lead', mull=True, arch='point', sill='stone', panes='stained')
    for u in range(x0 + 2, x1 - 2, 22):
        for face, a in (('-y', y0), ('+y', y1 - 1)):
            b.slab(face, a, -7, 0, u, u + 5, z0, zt - 6, 'ashlar', pat=bricks(8, 4),
                   mask=lambda U, Z: Z < zt - 6 - np.maximum(0, (Z - z0 - 30)) * 0)
            b.slab(face, a, -5, 0, u, u + 5, zt - 6, zt - 1, 'ashlar', pat=bricks(8, 4))
    # the rose window in the east gable
    rc, rz, R = (y0 + y1) / 2.0, zt + 18, 12

    def rose(U, Z):
        return (U + 0.5 - rc) ** 2 + (Z + 0.5 - rz) ** 2 <= R * R
    b.slab('+x', x1 - 1, 0, 4, y0, y1, rz - R - 1, rz + R + 1, carve=True, mask=rose)
    b.slab('+x', x1 - 1, 1, 2, y0, y1, rz - R - 1, rz + R + 1, 'stained', mask=rose)
    b.slab('+x', x1 - 1, 0, 1, y0, y1, rz - R - 1, rz + R + 1, 'lead', mask=lambda U, Z: rose(U, Z) & (
        (np.abs((U + 0.5 - rc) ** 2 + (Z + 0.5 - rz) ** 2 - (R - 0.5) ** 2) < R) | (np.abs((U + 0.5 - rc) ** 2 + (Z + 0.5 - rz) ** 2 - 25) < 6)
        | (np.abs(np.arctan2(Z + 0.5 - rz, U + 0.5 - rc) * 4 / math.pi - np.round(np.arctan2(Z + 0.5 - rz, U + 0.5 - rc) * 4 / math.pi)) < 0.08)))
    b.slab('+x', x1 - 1, -1, 0, y0, y1, rz - R - 2, rz + R + 2, 'ashlar', mask=lambda U, Z: np.abs(np.sqrt((U + 0.5 - rc) ** 2 + (Z + 0.5 - rz) ** 2) - R - 1) < 1)
    # the bell tower at the west end, a spire over it
    tx0, tx1, ty0, ty1 = 34, 72, 41, 79
    tt = z0 + 112
    b.shell(tx0, tx1, ty0, ty1, z0, tt, 5, 'ashlar', pat=bricks(8, 4))
    for cx, cy in ((tx0, ty0), (tx0, ty1), (tx1, ty0), (tx1, ty1)):   # corner buttresses, stepped
        b.put(cx - 4, cx + 4, cy - 4, cy + 4, z0, z0 + 60, 'ashlar', pat=bricks(8, 4))
        b.put(cx - 3, cx + 3, cy - 3, cy + 3, z0 + 60, z0 + 90, 'ashlar', pat=bricks(8, 4))
    b.door('-x', tx0, 5, 52, 68, z0 + 4, z0 + 34, 'dkwood', 'ashlar', arch='point', knob='iron', step='stone')
    b.window('-x', tx0, 5, 55, 65, z0 + 50, z0 + 70, 'glass', 'lead', arch='point', panes='stained')
    for face, a, lo, hi in (('-x', tx0, ty0, ty1), ('+x', tx1 - 1, ty0, ty1), ('-y', ty0, tx0, tx1), ('+y', ty1 - 1, tx0, tx1)):
        m = (lo + hi) // 2
        for u in (m - 14, m + 2):
            b.window(face, a, 5, u, u + 12, z0 + 84, z0 + 106, 'glass', 'ashlar', mull=False, arch='point', sill='stone')
            b.slab(face, a, 1, 2, u, u + 12, z0 + 84, z0 + 106, carve=True)
    b.put(tx0 + 5, tx1 - 5, ty0 + 5, ty1 - 5, z0 + 80, z0 + 82, 'dkwood')
    b.ball((tx0 + tx1) / 2, (ty0 + ty1) / 2, z0 + 96, 7, 'brass', squash=1.2)
    b.carve(tx0 + 6, tx1 - 6, ty0 + 6, ty1 - 6, z0 + 88, z0 + 98, mask=lambda X, Y, Z: (X + 0.5 - (tx0 + tx1) / 2) ** 2 + (Y + 0.5 - (ty0 + ty1) / 2) ** 2 < (5 - (Z - z0 - 88) * 0.3) ** 2)
    b.put(tx0 - 1, tx1 + 1, ty0 - 1, ty1 + 1, tt, tt + 4, 'stone', pat=bricks(8, 4))
    b.put(tx0 - 1, tx1 + 1, ty0 - 1, ty1 + 1, tt + 4, tt + 8, 'stone', mask=lambda X, Y, Z: ((X + Y) // 3) % 2 == 0)
    b.cone((tx0 + tx1) / 2, (ty0 + ty1) / 2, 18, tt + 2, 3.6, 3, 'copper', pat=shingles(3, 3), oct=True)
    b.beam(((tx0 + tx1) / 2, (ty0 + ty1) / 2, tt + 64), ((tx0 + tx1) / 2, (ty0 + ty1) / 2, tt + 76), 0.8, 'brass')
    b.ball((tx0 + tx1) / 2, (ty0 + ty1) / 2, tt + 78, 2.2, 'brass')
    # a churchyard wall + old trees
    b.put(4, 186, 4, 7, 2, 8, 'stone', pat=rubble, mask=lambda X, Y, Z: (X < 42) | (X > 58))
    b.put(4, 186, 113, 116, 2, 8, 'stone', pat=rubble)
    b.put(183, 186, 4, 116, 2, 8, 'stone', pat=rubble)
    for (cx, cy) in ((20, 22), (24, 98)):
        b.cyl(cx, cy, 3, 2, 40, 'dkwood', pat=streaks)
        b.ball(cx, cy, 48, 15, 'leaf', fill=0.8, rough=0.25)
    return b


# ---------------------------------------------------------------------------------------------------- 9 treehouse
def treehouse():
    b = Building('09_treehouse', 'Treehouse', 220, 200, 196)
    common(b)
    b.mat('bark', (70, 52, 38), (90, 66, 48), (78, 56, 40), (100, 74, 54), (84, 62, 44))
    b.mat('moss', (78, 110, 50), (90, 124, 58))
    b.mat('roof', (110, 70, 44), (124, 80, 50), (96, 62, 40))
    b.ground(0, 220, 0, 200, 'grass', 2, round_=True)
    cx, cy = 110.0, 100.0
    # the trunk, flaring at the foot, roots out across the ground
    b.cyl(cx, cy, 14, 2, 150, 'bark', pat=streaks, r1=9)
    b.cyl(cx, cy, 19, 2, 12, 'bark', pat=streaks, r1=14)
    for k in range(9):
        a = k * 2 * math.pi / 9 + 0.3
        b.beam((cx + math.cos(a) * 10, cy + math.sin(a) * 10, 8), (cx + math.cos(a) * 40, cy + math.sin(a) * 40, 2), 4.0, 'bark', r1=1.5, pat=streaks)
    b.put(cx - 20, cx + 20, cy - 20, cy + 20, 14, 30, 'moss', empty_only=False, mask=lambda X, Y, Z: (b.V[X, Y, Z] != 0) & (h3(X, Y, Z, 9) % 100 < 18) if False else ((X + Y + Z) % 7 == 0) & (((X + 0.5 - cx) ** 2 + (Y + 0.5 - cy) ** 2) < 14.5 ** 2) & (((X + 0.5 - cx) ** 2 + (Y + 0.5 - cy) ** 2) > 12 ** 2))
    # the limbs, then the crown in clumps
    limbs = []
    rng = np.random.default_rng(9)
    for k in range(9):
        a = k * 2 * math.pi / 9 + rng.uniform(-0.3, 0.3)
        z = 90 + rng.uniform(0, 50)
        L = rng.uniform(45, 70)
        end = (cx + math.cos(a) * L, cy + math.sin(a) * L, z + rng.uniform(20, 40))
        b.beam((cx, cy, z), end, 5.0, 'bark', r1=1.8, pat=streaks)
        limbs.append(end)
    b.beam((cx, cy, 140), (cx + 4, cy - 2, 178), 8, 'bark', r1=2.5, pat=streaks)
    limbs.append((cx + 4, cy - 2, 178))
    for e in limbs:
        b.ball(e[0], e[1], e[2] + 4, 18 + rng.uniform(0, 8), 'leaf', fill=0.62, rough=0.25, squash=0.75)
    for k in range(10):
        a = rng.uniform(0, 2 * math.pi)
        b.ball(cx + math.cos(a) * rng.uniform(10, 40), cy + math.sin(a) * rng.uniform(10, 40), rng.uniform(150, 175), 20, 'leaf', fill=0.55, rough=0.3, squash=0.7)
    # the platform round the trunk at 6 m, on knee braces
    pz = 62
    px0, px1, py0, py1 = cx - 42, cx + 42, cy - 36, cy + 36
    isleaf = lambda X, Y, Z: np.isin(b.V[X, Y, Z], b.mats['leaf'])
    b.carve(px0, px1, py0, py1, pz - 30, pz + 40, mask=isleaf)
    b.put(px0, px1, py0, py1, pz, pz + 2, 'wood', pat=lambda X, Y, Z, n: np.where(X % 4 == 0, 0, 1 + h3(X // 4, Y // 24, 0, 4) % (n - 1)))
    for (ex, ey) in ((px0 + 2, py0 + 2), (px1 - 2, py0 + 2), (px0 + 2, py1 - 2), (px1 - 2, py1 - 2)):
        b.beam((ex, ey, pz), (cx + (ex - cx) * 0.25, cy + (ey - cy) * 0.25, pz - 30), 1.4, 'dkwood', square=True)
        b.beam((ex, ey, pz), (ex, ey, 2), 1.6, 'dkwood', square=True)
    b.railing([(px0, py0), (px1 - 1, py0), (px1 - 1, py1 - 1), (px0, py1 - 1), (px0, cy + 6)], pz + 2, 10, 'dkwood', gap=5)
    # the hut on it
    hx0, hx1, hy0, hy1 = cx + 4, cx + 40, cy - 30, cy + 2
    b.shell(hx0, hx1, hy0, hy1, pz + 2, pz + 28, 2, 'wood', pat=vboards(4))
    b.gable(hx0, hx1, hy0, hy1, pz + 28, 0.9, 3, 'roof', pat=shingles(3, 4), ov=4, end_mat='wood', end_pat=vboards(4))
    b.door('-y', int(hy0), 2, int(hx0) + 4, int(hx0) + 14, pz + 2, pz + 22, 'dkwood', 'dkwood', knob='brass')
    b.window('+x', int(hx1) - 1, 2, int(hy0) + 10, int(hy0) + 22, pz + 10, pz + 22, 'glass', 'dkwood', sill='wood', warm='warm', lit=0.7)
    b.window('-y', int(hy0), 2, int(hx0) + 20, int(hx0) + 30, pz + 10, pz + 20, 'glass', 'dkwood', arch='round')
    # the rope ladder down to the ground
    lx, ly = px0 + 1, cy
    b.beam((lx, ly - 4, pz), (lx - 6, ly - 4, 2), 0.5, 'rope')
    b.beam((lx, ly + 4, pz), (lx - 6, ly + 4, 2), 0.5, 'rope')
    for z in range(6, pz, 6):
        t = z / pz
        b.beam((lx - 6 * (1 - t), ly - 4, z), (lx - 6 * (1 - t), ly + 4, z), 0.6, 'wood', square=True)
    # the crow's nest higher up, a ladder to it
    nz = 116
    b.carve(cx - 20, cx + 20, cy - 20, cy + 20, nz - 6, nz + 22, mask=isleaf)
    b.cyl(cx, cy, 18, nz, nz + 2, 'wood', rin=9.5)
    b.cyl(cx, cy, 18, nz + 9, nz + 10, 'dkwood', rin=17)
    for k in range(10):
        a = k * math.pi / 5
        b.beam((cx + math.cos(a) * 17.5, cy + math.sin(a) * 17.5, nz + 2), (cx + math.cos(a) * 17.5, cy + math.sin(a) * 17.5, nz + 10), 0.6, 'dkwood')
    for z in range(pz + 4, nz, 5):
        b.put(cx - 4, cx + 4, cy - 12, cy - 11, z, z + 1, 'wood')
    # lanterns on the rail
    for (lx2, ly2) in ((px1 - 1, py0), (px0, py1 - 1)):
        b.beam((lx2, ly2, pz + 12), (lx2, ly2, pz + 16), 0.5, 'iron')
        b.ball(lx2, ly2, pz + 17, 1.6, 'warm')
    return b


# ---------------------------------------------------------------------------------------------------- 10 modern cabin
def modern_cabin():
    b = Building('10_modern_cabin', 'Modern glass cabin', 200, 150, 90)
    common(b)
    b.mat('concrete', (176, 176, 170), (164, 164, 158), (188, 188, 182), (170, 170, 164))
    b.mat('char', (30, 28, 26), (40, 36, 34), (48, 42, 38), (34, 30, 28))
    b.mat('steel', (34, 36, 40), (44, 46, 50))
    b.mat('dglass', (30, 44, 58), (36, 52, 68), (40, 58, 76))
    b.mat('solar', (24, 36, 70), (30, 46, 84))
    b.mat('frame', (180, 184, 190),)
    b.mat('tub', (90, 190, 200), (80, 176, 190))
    b.mat('oak', (176, 140, 98), (188, 152, 108), (164, 128, 88))
    b.ground(0, 200, 0, 150, 'grass', 2)
    b.put(20, 190, 10, 30, 1, 2, 'gravel')
    x0, x1, y0, y1 = 40, 140, 50, 110
    b.put(x0 - 6, x1 + 6, y0 - 6, y1 + 6, 2, 8, 'concrete')                          # the plinth
    # the ground floor: charred timber slats, a full glass south wall
    z0, z1 = 8, 40
    b.shell(x0, x1, y0, y1, z0, z1, 3, 'char', pat=vboards(3))
    b.slab('-y', y0, 0, 3, x0 + 6, x1 - 6, z0, z1 - 2, carve=True)
    b.slab('-y', y0, 1, 2, x0 + 6, x1 - 6, z0, z1 - 2, 'dglass')
    b.slab('-y', y0, 0, 1, x0 + 6, x1 - 6, z0, z1 - 2, 'steel', mask=lambda U, Z: ((U - x0 - 6) % 22 == 0) | (Z == z0) | (Z == z1 - 3))
    b.slab('-y', y0, 1, 2, x0 + 6, x1 - 6, z0, z1 - 2, 'warm', mask=lambda U, Z: ((U - x0 - 6) % 22 != 0) & (Z > z0) & (Z < z0 + 18) & (h3(U // 22, 0, 0, 4) % 3 == 0))
    b.put(x0, x1, y0, y1, z1 - 2, z1, 'concrete')
    # the upper floor: a glass box turned across, cantilevered west over the deck
    ux0, ux1, uy0, uy1, u0, u1 = x0 - 34, x0 + 70, y0 + 6, y1 - 6, z1, z1 + 30
    b.put(ux0, ux1, uy0, uy1, u0, u0 + 2, 'concrete')
    b.put(ux0, ux1, uy0, uy1, u1 - 3, u1, 'concrete')
    b.put(ux0, ux1, uy0, uy1, u0 + 2, u1 - 3, 'dglass', mask=lambda X, Y, Z: (X == ux0) | (X == ux1 - 1) | (Y == uy0) | (Y == uy1 - 1))
    b.put(ux0, ux1, uy0, uy1, u0 + 2, u1 - 3, 'steel', mask=lambda X, Y, Z: ((X == ux0) | (X == ux1 - 1) | (Y == uy0) | (Y == uy1 - 1))
          & ((((X - ux0) % 16 == 0) & ((Y == uy0) | (Y == uy1 - 1))) | (((Y - uy0) % 16 == 0) & ((X == ux0) | (X == ux1 - 1)))))
    b.put(ux0 + 1, ux1 - 1, uy0 + 1, uy1 - 1, u0 + 2, u0 + 3, 'oak')
    b.put(ux0 + 2, ux1 - 2, uy1 - 6, uy1 - 2, u0 + 3, u0 + 12, 'oak')                   # a bookcase seen through it
    b.put(ux0 + 1, ux1 - 1, uy0 + 1, uy1 - 1, u1 - 4, u1 - 3, 'warm', mask=lambda X, Y, Z: (X % 12 == 6) & (Y % 12 == 6))
    # the roof: a parapet, solar panels on rails
    b.put(ux0, ux1, uy0, uy1, u1, u1 + 3, 'concrete', mask=lambda X, Y, Z: (X < ux0 + 2) | (X >= ux1 - 2) | (Y < uy0 + 2) | (Y >= uy1 - 2))
    for k in range(5):
        px = ux0 + 8 + k * 18
        b.put(px, px + 15, uy0 + 6, uy1 - 6, u1 + 2, u1 + 4, 'solar',
              mask=lambda X, Y, Z, px=px: (Z == u1 + 2 + ((Y - uy0) > (uy1 - uy0) // 2)))
        b.put(px, px + 15, uy0 + 6, uy1 - 6, u1 + 2, u1 + 4, 'frame',
              mask=lambda X, Y, Z, px=px: (Z == u1 + 2 + ((Y - uy0) > (uy1 - uy0) // 2)) & (((X - px) % 5 == 0) | ((Y - uy0) % 7 == 0)))
    # the deck on the west, under the cantilever: oak boards, a hot tub, a glass balustrade
    b.put(ux0 - 4, x0, y0 - 6, y1 + 6, 6, 8, 'oak', pat=lambda X, Y, Z, n: np.where(Y % 3 == 0, 0, 1 + h3(Y // 3, X // 20, 0, 7) % (n - 1)))
    b.cyl(ux0 + 18, y0 + 18, 10, 6, 13, 'char', rin=8.5)
    b.cyl(ux0 + 18, y0 + 18, 8.5, 6, 12, 'tub')
    b.put(ux0 - 4, ux0 - 3, y0 - 6, y1 + 6, 8, 18, 'dglass', mask=lambda X, Y, Z: Z < 17)
    b.put(ux0 - 4, ux0 - 3, y0 - 6, y1 + 6, 17, 18, 'steel')
    # a steel stair to the roof terrace on the east, planters of grass
    for k in range(16):
        b.put(x1, x1 + 12, y0 + 4 + k * 3, y0 + 7 + k * 3, 8 + k * 2, 10 + k * 2, 'steel')
    b.put(x1 + 11, x1 + 12, y0 + 4, y0 + 52, 10, 50, 'steel', mask=lambda X, Y, Z: np.abs((Z - 18) - (Y - y0 - 4) * 0.66) < 1)
    for (px, py) in ((x0 + 10, y0 - 14), (x0 + 50, y0 - 14), (x0 + 90, y0 - 14)):
        b.put(px, px + 20, py, py + 6, 2, 8, 'concrete')
        b.put(px + 1, px + 19, py + 1, py + 5, 8, 14, 'leaf', mask=lambda X, Y, Z: (h3(X, Y, Z, 3) % 100) < 70 - (Z - 8) * 10)
    return b


BUILDERS = [stone_cottage, red_barn, aframe, lighthouse, windmill, ranger_station, boathouse, chapel, treehouse, modern_cabin]


# ---------------------------------------------------------------------------------------------------- writing
def write_vox(path, V, pal):
    """one MagicaVoxel block: SIZE, XYZI, RGBA (V <= 256 a side, z up)"""
    xs, ys, zs = np.nonzero(V)
    n = len(xs)
    xyzi = np.empty((n, 4), np.uint8)
    xyzi[:, 0], xyzi[:, 1], xyzi[:, 2], xyzi[:, 3] = xs, ys, zs, V[xs, ys, zs]
    size = struct.pack('<4sii3i', b'SIZE', 12, 0, *V.shape)
    xy = struct.pack('<4siii', b'XYZI', 4 + 4 * n, 0, n) + xyzi.tobytes()
    rgba = bytearray()
    for i in range(256):
        c = pal[i] if i < len(pal) else (0, 0, 0)
        rgba += bytes((c[0], c[1], c[2], 255))
    rg = struct.pack('<4sii', b'RGBA', 1024, 0) + bytes(rgba)
    body = size + xy + rg
    with open(path, 'wb') as f:
        f.write(b'VOX ' + struct.pack('<i', 150) + struct.pack('<4sii', b'MAIN', 0, len(body)) + body)
    return n


def save(b, out):
    d = os.path.join(out, b.key)
    os.makedirs(d, exist_ok=True)
    for f in os.listdir(d):
        if f.endswith('.vox') and f.startswith('b_'):   # (only this tool's own blocks)
            os.remove(os.path.join(d, f))
    nz = np.nonzero(b.V.any(axis=(0, 1)))[0]
    top = int(nz.max()) + 1 if len(nz) else 1
    lines = [f'name {b.key[:2]} {b.label}', f'height {top * 0.1:.1f}', f'cells {int(np.count_nonzero(b.V))}', 'cell 0.1', f'span {max(b.X, b.Y) * 0.1:.1f}']
    blocks = 0
    for bx in range(0, b.X, 256):
        for by in range(0, b.Y, 256):
            for bz in range(0, top, 256):
                part = b.V[bx:bx + 256, by:by + 256, bz:min(top, bz + 256)]
                if not part.any():
                    continue
                name = f'b_{bx // 256}_{by // 256}_{bz // 256}.vox'
                write_vox(os.path.join(d, name), np.ascontiguousarray(part), b.pal)
                # its corner, cells from the building's foot (the middle of its plot, on the ground)
                lines.append(f'block {name} {bx - b.X // 2} {by - b.Y // 2} {bz}')
                blocks += 1
    with open(os.path.join(d, 'tree.txt'), 'w', newline='\n') as f:
        f.write('\n'.join(lines) + '\n')
    return top, blocks


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument('--out', default=os.path.join(ROOT, 'source', 'buildings'))
    ap.add_argument('--only', type=int, nargs='*')
    a = ap.parse_args()
    os.makedirs(a.out, exist_ok=True)
    for i, fn in enumerate(BUILDERS, 1):
        if a.only and i not in a.only:
            continue
        t0 = time.time()
        b = fn()
        top, blocks = save(b, a.out)
        print(f'{i:2d} {b.label:22s} {b.X / 10:5.1f} x {b.Y / 10:5.1f} x {top / 10:5.1f} m  {np.count_nonzero(b.V):8d} voxels'
              f'  {len(b.pal):3d} colours  {blocks} block(s)  {time.time() - t0:5.1f} s', flush=True)


if __name__ == '__main__':
    sys.exit(main())
