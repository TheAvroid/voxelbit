"""loadbar_composite.py -- THE LOADING SCREEN'S TEN VOXELS, FROM THEIR TAKE TO THE SPLASH'S SEQUENCE (user 2026-12-09: "the
voxels should be in the actual scene itself, similar to the snow voxels that came down" -> grey fall, then light up).

The take: the apple room with the apple hidden and the bar on (V2_APPLE_HIDE + V2_APPLE_BAR, ui/app_room.cpp), recorded
lock-step at the loading video's own size and rate, with V2_APPLE_BAR_LOG -- each recorded frame's camera and the ten
voxels' poses (ui/applebar.h). This turns it into what platform/splash.h lays over the apple video (bg_video.mp4):

  per frame, only the TILE x TILE tiles with something in them (the voxels and their shadows -- the splash touches
  nothing else: user 2026-12-09 "the loading screen is very laggy when the voxels come down"), packed into one atlas PNG,
  each cell the tile + a 1 px apron, twice as wide:
    left  half: the voxels premultiplied, K = B - E * ratio * (1 - a) (B the take, E the empty room -- its frames before
                the bar) + their coverage a as alpha -- from the log's poses projected through its camera, 4x4
                supersampled, so they cover the apple when they pass in front
    right half: what they do to the room, per channel, x 128 (1.0 = untouched) -- their shadows and contact darkening
                DRAWN at the logged poses (floor_shade), fitted to the take's still frames (fit_shadow); the take's
                own floor is not used (its DLSS trails). ITS ALPHA: which voxel (i + 1) x 20, 0 none
                -- all ten fall and wave WHITE (kAppleBarWhite) and the splash tints each its own colour as the load
                reaches it (orange first -- splash.h barComposite)
  the splash: out = A * ratio * (1 - a) + K, A the apple video's pixel (A = E: the take's own pixel)

  bar.txt: the source size, the rate, the frame count, the light-up frames (k lit and at rest, k = 0..10), the away
  frame, "tiles T cells-a-row", then a line per frame: the tile count, then each tile's tx ty (in atlas order).

Usage: py -3.13 loadbar_composite.py <take.mp4> <bar.log> <bar_at s | rec+s> <out dir>
  (rec+s: s after the log's first frame -- the take recorded with V2_APPLE_BAR_AT=rec+s)
"""
import os
import subprocess
import sys

import numpy as np
from PIL import Image, ImageDraw
from scipy import ndimage

VOX = 0.1                    # VOXEL_M: a flyer's local voxel
WAVE_AT, WAVE_STEP, PASS_S = 4.1, 0.08, 1.4   # app_room.cpp's wave (s after V2_APPLE_BAR_AT): first pass, hop gap, pass
LOOP_PASSES = 2                                # the loop: passes 1 and 2 (right to left, left to right), white; then again
RAINBOW = False              # the index written, so the splash tints each voxel its own colour as the load reaches it
                             # (user 2026-12-09: "start with the color orange") -- off since: WHITE <-> BLACK below
FLIP_BLACK = 0.0             # (off: "actually keep them white") WHITE <-> DARK ON EVERY HOP (user 2026-12-09: "alternate the loading boxes to white to black.
                             # when the boxes jump, they transition colors" -> "make the boxes dark grey, not black"): against white, when dark
                             # (of the take's display values -- dark, its shading still read); 0 = off, all white
SHADOW_REST_N = 4            # the shadows' fit: a still frame = this many with no voxel moving
SS = 4                       # coverage supersampling
TILE, CELLS = 32, 16         # the splash's tiles (px of the take) and cells a row in a frame's atlas
IDX_SCALE = 20.0             # the lit index in the ratio half's alpha: (i + 1) x 20, 0 none lit
WHITE = 200                  # app_room.cpp kAppleBarWhite: the lit voxels' albedo, the splash's tint divides by it


def parse_log(path):
    out = []
    for line in open(path):
        r = line.split()
        v = list(map(float, r[2:16]))
        cam = dict(pos=np.array(v[0:3]), u=np.array(v[3:6]), v=np.array(v[6:9]), w=np.array(v[9:12]), hw=v[12], hh=v[13])
        vox, k = [], 16
        for _ in range(10):
            model = int(r[k])
            m = np.array(list(map(float, r[k + 1:k + 10]))).reshape(3, 3)
            t = np.array(list(map(float, r[k + 10:k + 13])))
            vox.append((model, m, t))
            k += 13
        out.append((int(r[0]), float(r[1]), cam, vox))
    return out


ROUND_N, ROUND_R = 48, 17.0   # applebar.h kAppleBarRoundN / kAppleBarRoundR: the cube clouds' squircle round (sub-voxels)
SSR = 3                      # the smooth render's supersampling (a side)
FIT_EVERY = 4                # the lighting fit reads every 4th frame


def _rounded_outline_points():
    """points round the rounded cube (its local [0, VOX]^3, y up, z toward the camera at rest) -- the convex hull of their
    projection is its outline. Only its four edges along z are rounded (app_room.cpp: the face toward the camera a
    rounded square), so quarter circles at the four corners of x/y, at both ends of z. A touch outside the model's own
    sub-voxel steps (radius + half a sub-voxel), so none of it is left out"""
    r = ROUND_R / ROUND_N
    rad = (ROUND_R + 0.5) / ROUND_N
    pts = []
    for cx in (r, 1 - r):
        for cy in (r, 1 - r):
            a0 = np.arctan2(np.sign(cy - 0.5), np.sign(cx - 0.5)) - np.pi / 4
            for ang in a0 + np.linspace(0.0, np.pi / 2, 24):
                x = np.clip(cx + np.cos(ang) * rad, 0.0, 1.0)
                y = np.clip(cy + np.sin(ang) * rad, 0.0, 1.0)
                for z in (0.0, 1.0):
                    pts.append((x, y, z))
    return np.array(pts) * VOX


CORNERS = _rounded_outline_points()


def hull(pts):
    pts = sorted(set(pts))
    if len(pts) < 3:
        return pts

    def cr(o, a, b):
        return (a[0] - o[0]) * (b[1] - o[1]) - (a[1] - o[1]) * (b[0] - o[0])

    lo, up = [], []
    for p in pts:
        while len(lo) >= 2 and cr(lo[-2], lo[-1], p) <= 0:
            lo.pop()
        lo.append(p)
    for p in reversed(pts):
        while len(up) >= 2 and cr(up[-2], up[-1], p) <= 0:
            up.pop()
        up.append(p)
    return lo[:-1] + up[:-1]


def silhouettes(cam, vox, W, H):
    hs = []
    for i, (model, m, t) in enumerate(vox):
        if model < 0:
            continue
        d = t + CORNERS @ m.T - cam['pos']
        z = d @ cam['w']
        if np.any(z <= 0.01):
            continue
        x = (0.5 + 0.5 * (d @ cam['u']) / z / cam['hw']) * W
        y = (0.5 - 0.5 * (d @ cam['v']) / z / cam['hh']) * H
        hs.append((i, model, hull(list(zip(np.round(x, 3).tolist(), np.round(y, 3).tolist())))))
    return hs


def coverage(hs, W, H):
    """(a, lit index): a the voxels' coverage -- SUMMED, not the most of any one (two touching voxels each half over a seam
    pixel cover it whole); the index the lit ones' i + 1 weighted by their coverage (a seam between two lit ones: between
    their numbers, so the splash's tint blends across it), 0 where none lit"""
    a = np.zeros((H, W), np.float32)
    lw = np.zeros((H, W), np.float32)
    li = np.zeros((H, W), np.float32)
    for i, model, h in hs:
        xs = [p[0] for p in h]
        ys = [p[1] for p in h]
        x0, y0 = max(0, int(min(xs)) - 1), max(0, int(min(ys)) - 1)
        x1, y1 = min(W, int(max(xs)) + 2), min(H, int(max(ys)) + 2)
        if x1 <= x0 or y1 <= y0:
            continue
        im = Image.new('L', ((x1 - x0) * SS, (y1 - y0) * SS), 0)
        ImageDraw.Draw(im).polygon([((px - x0) * SS, (py - y0) * SS) for px, py in h], fill=255)
        cov = np.asarray(im, np.float32).reshape(y1 - y0, SS, x1 - x0, SS).mean(axis=(1, 3)) / 255.0
        a[y0:y1, x0:x1] += cov
        if model == 1:
            lw[y0:y1, x0:x1] += cov
            li[y0:y1, x0:x1] += cov * float(i + 1)
    idx = np.where(lw > 1e-3, li / np.maximum(lw, 1e-3), 0.0)
    return np.minimum(a, 1.0), idx


# -- THE CUBES DRAWN SMOOTH, LIKE THE CUBE CLOUDS (user 2026-12-09: "make them look like the clouds, the cube ones") --------
# The take's voxel mesh can only shade a rounded edge in steps (it read as a groove: "its like indented"); here each cube
# is the clouds' own shape (BlockyClouds.slang bcBoxDist: every edge a squircle, the 3-norm, BC_RADIUS / BC_UNIT of the
# side), sphere-traced per pixel through the log's camera at its logged pose, SSR x SSR a pixel, and lit by the room's
# own light measured off the take: an AMBIENT CUBE (a colour for each of the six world directions, mixed by the normal's
# squared parts) fitted to the take's voxel pixels, grey and white apart. The shadows stay the take's (same shape there).
CUBE8 = np.array([[a, b, c] for a in (0, 1) for b in (0, 1) for c in (0, 1)], np.float64)


def sd_cloud_box(p):
    """the clouds' rounded box in the cube's unit space ([0, 1]^3): < 0 inside"""
    r = ROUND_R / ROUND_N
    d = np.abs(p - 0.5) - (0.5 - r)
    o = np.maximum(d, 0.0)
    return np.cbrt((o * o * o).sum(-1) + 1e-12) + np.minimum(d.max(-1), 0.0) - r


def trace_cube(cam, m, t, W, H):
    """one cube: (x0, y0, hit, depth, world normal) on the SSR grid of its screen box, or None"""
    M = m * VOX
    Mi = np.linalg.inv(M)
    P = t + CUBE8 @ M.T - cam['pos']
    z = P @ cam['w']
    if np.any(z <= 0.01):
        return None
    xs = (0.5 + 0.5 * (P @ cam['u']) / z / cam['hw']) * W
    ys = (0.5 - 0.5 * (P @ cam['v']) / z / cam['hh']) * H
    x0, y0 = max(0, int(np.floor(xs.min())) - 1), max(0, int(np.floor(ys.min())) - 1)
    x1, y1 = min(W, int(np.ceil(xs.max())) + 1), min(H, int(np.ceil(ys.max())) + 1)
    if x1 <= x0 or y1 <= y0:
        return None
    gx = x0 + (np.arange((x1 - x0) * SSR) + 0.5) / SSR
    gy = y0 + (np.arange((y1 - y0) * SSR) + 0.5) / SSR
    X, Y = np.meshgrid(gx, gy)
    nx, ny = 2.0 * X / W - 1.0, 1.0 - 2.0 * Y / H
    dirs = cam['w'] + nx[..., None] * cam['hw'] * cam['u'] + ny[..., None] * cam['hh'] * cam['v']
    ou = Mi @ (cam['pos'] - t)
    du = dirs @ Mi.T
    L = np.linalg.norm(du, axis=-1)
    du /= L[..., None]
    oc = ou - 0.5
    b = du @ oc
    disc = b * b - (oc @ oc - 0.76)   # (a sphere round the cube: radius 0.872)
    ok = disc > 0
    sq = np.sqrt(np.maximum(disc, 0.0))
    tt = np.maximum(-b - sq, 0.0)
    tf = -b + sq
    hit = np.zeros(X.shape, bool)
    for _ in range(64):
        act = ok & ~hit & (tt < tf)
        if not act.any():
            break
        d = sd_cloud_box(ou + du[act] * tt[act][:, None])
        h = d < 2e-4
        idx = np.flatnonzero(act)
        hit.flat[idx[h]] = True
        tt.flat[idx[~h]] += d[~h]
    hit &= tt < tf
    pu = ou + du * tt[..., None]
    e = 1e-3
    g = np.stack([sd_cloud_box(pu + np.array(v)) - sd_cloud_box(pu - np.array(v))
                  for v in ((e, 0, 0), (0, e, 0), (0, 0, e))], axis=-1)
    nw = g @ Mi   # (the normal to the world: by the inverse transpose)
    nw /= np.maximum(np.linalg.norm(nw, axis=-1, keepdims=True), 1e-12)
    return x0, y0, hit, tt / L, nw


def basis6(n):
    """the ambient cube's six weights for normals n (..., 3): +x -x +y -y +z -z, the squared parts"""
    q = n * n
    return np.concatenate([np.where(n > 0, q, 0.0), np.where(n < 0, q, 0.0)], axis=-1)[..., [0, 3, 1, 4, 2, 5]]


def render_smooth(cam, vox, W, H, alb=None):
    """per pixel: the cubes' coverage, the six weights summed premultiplied (by class: grey 0, lit 1; x alb[i], the cube's
    albedo against white, if given), the lit index weights -- each cube's SSR samples hidden where a nearer cube is hit"""
    res = []
    for i, (model, m, t) in enumerate(vox):
        if model < 0:
            continue
        r = trace_cube(cam, m, t, W, H)
        if r is not None:
            res.append((i, model) + r)
    vis = [r[4].copy() for r in res]
    for ia, ra in enumerate(res):
        for ib, rb in enumerate(res):
            if ia == ib:
                continue
            ax0, ay0, ah = ra[2] * SSR, ra[3] * SSR, ra[4]
            bx0, by0, bh = rb[2] * SSR, rb[3] * SSR, rb[4]
            x0, y0 = max(ax0, bx0), max(ay0, by0)
            x1, y1 = min(ax0 + ah.shape[1], bx0 + bh.shape[1]), min(ay0 + ah.shape[0], by0 + bh.shape[0])
            if x1 <= x0 or y1 <= y0:
                continue
            sa = (slice(y0 - ay0, y1 - ay0), slice(x0 - ax0, x1 - ax0))
            sb = (slice(y0 - by0, y1 - by0), slice(x0 - bx0, x1 - bx0))
            vis[ia][sa] &= ~(bh[sb] & (rb[5][sb] < ra[5][sa]))
    a = np.zeros((H, W), np.float32)
    w6 = np.zeros((2, H, W, 6), np.float32)
    lw = np.zeros((H, W), np.float32)
    li = np.zeros((H, W), np.float32)
    for (i, model, x0, y0, hit, depth, nw), v in zip(res, vis):
        h, w = hit.shape[0] // SSR, hit.shape[1] // SSR
        cov = v.reshape(h, SSR, w, SSR).mean(axis=(1, 3))
        wts = (basis6(nw) * v[..., None]).reshape(h, SSR, w, SSR, 6).mean(axis=(1, 3))
        a[y0:y0 + h, x0:x0 + w] += cov
        w6[model, y0:y0 + h, x0:x0 + w] += wts * (1.0 if alb is None else alb[i])
        if model == 1:
            lw[y0:y0 + h, x0:x0 + w] += cov
            li[y0:y0 + h, x0:x0 + w] += cov * float(i + 1)
    idx = np.where(lw > 1e-3, li / np.maximum(lw, 1e-3), 0.0)
    return np.minimum(a, 1.0), w6, idx


def fit_light(take, log, s0, e0, W, H):
    """THE ROOM'S LIGHT ON THE CUBES: for grey and white apart, six colours (+x -x +y -y +z -z) whose normal-weighted mix
    best gives the take's own cube pixels (whole-covered ones only), every FIT_EVERY-th frame; a direction never seen
    falls to the mean (a ridge)"""
    AtA = np.zeros((2, 6, 6))
    Atb = np.zeros((2, 6, 3))
    for i, fr in enumerate(frames(take, W, H)):
        if i >= e0:
            break
        if i < s0 or (i - s0) % FIT_EVERY:
            continue
        _, _, cam, vox = log[i]
        a, w6, _ = render_smooth(cam, vox, W, H)
        B = fr.astype(np.float64)
        for c in range(2):
            ws = w6[c].sum(-1)
            sel = (a > 0.999) & (ws > 0.999)
            if sel.sum() < 4:
                continue
            A = w6[c][sel].astype(np.float64)
            AtA[c] += A.T @ A
            Atb[c] += A.T @ B[sel]
    out = []
    for c in range(2):
        lam = 1e-3 * max(1.0, np.trace(AtA[c]))
        mean = Atb[c].sum(0) / max(1e-9, AtA[c].sum())
        col = np.linalg.solve(AtA[c] + lam * np.eye(6), Atb[c] + lam * mean[None, :])
        out.append(np.clip(col, 0, 255))
        print(f"light {('grey', 'white')[c]}: " + '  '.join(f"{k} {tuple(int(x) for x in col[j])}"
                                                           for j, k in enumerate(('+x', '-x', '+y', '-y', '+z', '-z'))))
    return out


# -- THE SHADOWS DRAWN TOO (user 2026-12-09: "smooth out the artifacts when the boxes are jumping up and down. the shadows
# are artifacting") ------------------------------------------------------------------------------------------------------
# The take's own floor round a moving cube is DLSS'd: white trails of where it was for frames after, dark ticks where the
# gaps' shadows were filled in under the rounded corners -- no fill of the take's pixels was clean. So, like the cubes
# themselves, their shadows are drawn: each floor pixel (the camera's ray onto the floor plane the cubes stand on)
# sphere-traced toward the sun through each cube's cloud shape for a soft shadow, plus a contact darkening by its
# distance to each cube; the ratio 1 - SUN * (1 - s) - SKY * o, per channel. The sun's direction, the blur w0, the
# darkening's reach and SUN / SKY are FITTED to the take's still frames (fit_shadow).
# THE PENUMBRA: w0 + the distance to the cube x SUN_TAN (user 2026-12-09, a screenshot: "the shadows when they fall are
# blobs" -- it was IQ's k * h / t, a penumbra of t / k: a sun 7 degrees wide, a cube a metre up a disc of shadow, cut off
# round by the trace's bounding sphere. A sun's is a hair: a falling cube's shadow stays a cube's)
SHADOW_ITERS = 64
SHADOW_FADE_M = 1.5          # A FALLING CUBE'S SHADOW FADES IN over its first metres down (user 2026-12-09: "the marshmellow
                             # shadows just seem to appear instantly": they start 4 m up, out of the picture, and their
                             # shadows fell on the floor in it whole the frame they began)
SUN_TAN = 0.01               # the sun's half-width (tan): the penumbra's growth with distance (the real sun ~0.005)


def floor_rays(cam, x0, y0, x1, y1, W, H, fy):
    gx = x0 + np.arange(x1 - x0) + 0.5
    gy = y0 + np.arange(y1 - y0) + 0.5
    X, Y = np.meshgrid(gx, gy)
    nx, ny = 2.0 * X / W - 1.0, 1.0 - 2.0 * Y / H
    dirs = cam['w'] + nx[..., None] * cam['hw'] * cam['u'] + ny[..., None] * cam['hh'] * cam['v']
    tt = (fy - cam['pos'][1]) / np.where(dirs[..., 1] < -1e-6, dirs[..., 1], -1e-6)
    ok = (dirs[..., 1] < -1e-6) & (tt > 0)
    return cam['pos'] + dirs * np.where(ok, tt, 0.0)[..., None], ok


def floor_shade(cam, vox, W, H, sun, w0, reach, fy, op=None):
    """the floor's sun visibility s (1 lit) and its occlusion o (0 none), per pixel, from the cubes at their logged poses
    (op: each cube's shadow's strength, 0..1 -- SHADOW_FADE_M)"""
    s = np.ones((H, W), np.float32)
    o = np.zeros((H, W), np.float32)
    for c, (model, m, t) in enumerate(vox):
        if model < 0 or (op is not None and op[c] <= 0.0):
            continue
        f = 1.0 if op is None else op[c]
        M = m * VOX
        Mi = np.linalg.inv(M)
        side = np.linalg.norm(M[:, 0])
        X = t + CUBE8 @ M.T
        Xf = X - sun[None, :] * ((X[:, 1] - fy) / sun[1])[:, None]   # (the corners' shadows on the floor)
        Xa = X.copy()
        Xa[:, 1] = fy
        tmax = max(0.0, float(t[1] + 0.5 * side - fy)) / sun[1] + 2.0 * side   # (floor to cube along the sun, metres)
        pen = w0 + tmax * SUN_TAN
        g = 0.6 * side + reach + pen
        pts = np.vstack([Xf, Xa])
        pts = np.vstack([pts + np.array([dx, 0.0, dz]) for dx in (-g, g) for dz in (-g, g)])
        d = pts - cam['pos']
        z = d @ cam['w']
        if np.any(z <= 0.01):
            continue
        xs = (0.5 + 0.5 * (d @ cam['u']) / z / cam['hw']) * W
        ys = (0.5 - 0.5 * (d @ cam['v']) / z / cam['hh']) * H
        x0, y0 = max(0, int(np.floor(xs.min()))), max(0, int(np.floor(ys.min())))
        x1, y1 = min(W, int(np.ceil(xs.max())) + 1), min(H, int(np.ceil(ys.max())) + 1)
        if x1 <= x0 or y1 <= y0:
            continue
        P, ok = floor_rays(cam, x0, y0, x1, y1, W, H, fy)
        ou = (P - t) @ Mi.T
        du = Mi @ sun
        lu = np.linalg.norm(du)
        du = du / lu
        oc = ou - 0.5
        b = oc @ du
        rad = 0.9 + 1.5 * pen / side   # (a sphere round the cube and its penumbra, the cube's units)
        disc = b * b - ((oc * oc).sum(-1) - rad * rad)
        hitS = ok & (disc > 0)
        sq = np.sqrt(np.maximum(disc, 0.0))
        tt = np.maximum(-b - sq, 0.02)
        tf = -b + sq
        res = np.ones(P.shape[:2])
        act = hitS & (tt < tf)
        for _ in range(SHADOW_ITERS):
            if not act.any():
                break
            h = sd_cloud_box(ou[act] + du * tt[act][:, None])
            res[act] = np.minimum(res[act], h / (w0 / side + tt[act] * SUN_TAN))
            tt[act] += np.clip(h, 0.005, 0.2)
            act &= tt < tf
        res = np.clip(res, 0.0, 1.0)
        res = res * res * (3.0 - 2.0 * res)
        dw = sd_cloud_box(ou) / lu   # (to the cube, metres)
        ao = np.clip(1.0 - dw / reach, 0.0, 1.0) ** 2
        s[y0:y1, x0:x1] *= np.where(ok, 1.0 - f * (1.0 - res), 1.0).astype(np.float32)
        o[y0:y1, x0:x1] += np.where(ok, f * ao, 0.0).astype(np.float32)
    return s, np.minimum(o, 1.0)


def sun_dir(az, el):
    a, e = np.radians(az), np.radians(el)
    return np.array([np.cos(e) * np.cos(a), np.sin(e), np.cos(e) * np.sin(a)])


def fit_shadow(samples, W, H, fy):
    """THE SHADOW MODEL FITTED: samples = [(log entry, the take's ratio B / E)] at rest; over a box round the row (the cubes
    themselves left out), the sun's azimuth / elevation, then the blur w0 and the reach by search, SUN / SKY by least
    squares at each. Returns (sun, w0, reach, SUN rgb, SKY rgb)"""
    regs = []
    for (_, _, cam, vox), ratio in samples:
        a, _, _ = render_smooth(cam, vox, W, H)
        cov = ndimage.binary_dilation(a > 0.001, iterations=3)
        ys, xs = np.nonzero(a > 0.001)
        y0, y1 = max(0, ys.min() - 60), min(H, ys.max() + 160)
        x0, x1 = max(0, xs.min() - 160), min(W, xs.max() + 160)
        sel = np.zeros((H, W), bool)
        sel[y0:y1:2, x0:x1:2] = True
        sel &= ~cov
        regs.append((cam, vox, sel, 1.0 - ratio[sel]))

    def err(sun, w0, reach, solve=False):
        A, Y = [], []
        for cam, vox, sel, y in regs:
            s, o = floor_shade(cam, vox, W, H, sun, w0, reach, fy)
            A.append(np.stack([1.0 - s[sel], o[sel]], axis=1))
            Y.append(y)
        A, Y = np.concatenate(A), np.concatenate(Y)
        C, *_ = np.linalg.lstsq(A, Y, rcond=None)
        e = float(((A @ C - Y) ** 2).mean())
        return (e, C) if solve else e

    best = min(((err(sun_dir(az, el), 0.008, 0.05), az, el) for az in range(0, 360, 15) for el in range(15, 80, 10)))
    _, az, el = best
    for step in (5.0, 2.0):
        best = min(((err(sun_dir(az + da, el + de), 0.008, 0.05), az + da, el + de)
                    for da in (-2 * step, -step, 0, step, 2 * step) for de in (-step, 0, step)))
        _, az, el = best
    sun = sun_dir(az, el)
    _, w0, reach = min(((err(sun, w, r), w, r) for w in (0.002, 0.004, 0.007, 0.012, 0.02, 0.035)
                        for r in (0.02, 0.035, 0.05, 0.08, 0.12)))
    e, C = err(sun, w0, reach, solve=True)
    print(f"shadow fit: sun az {az:g} el {el:g}, blur {w0:g} m, reach {reach:g} m; SUN {np.round(C[0], 3)} SKY {np.round(C[1], 3)}; "
          f"rms {np.sqrt(e):.4f}")
    return sun, w0, reach, C[0], C[1]


def frames(path, W, H):
    p = subprocess.Popen(['ffmpeg', '-v', 'quiet', '-i', path, '-f', 'rawvideo', '-pix_fmt', 'rgb24', '-'], stdout=subprocess.PIPE)
    n = W * H * 3
    while True:
        b = p.stdout.read(n)
        if len(b) < n:
            break
        yield np.frombuffer(b, np.uint8).reshape(H, W, 3)
    p.stdout.close()
    p.wait()


def main():
    take, logp, bar_at_s, outd = sys.argv[1], sys.argv[2], sys.argv[3], sys.argv[4]
    os.makedirs(outd, exist_ok=True)
    for f in os.listdir(outd):
        if f.startswith('f') and f.endswith('.png'):
            os.remove(os.path.join(outd, f))
    W, H = 2048, 1152
    log = parse_log(logp)
    bar_at = log[0][1] + float(bar_at_s[4:]) if bar_at_s.startswith('rec+') else float(bar_at_s)
    tb = [t - bar_at for (_, t, _, _) in log]
    shown = [any(v[0] >= 0 for v in rec[3]) for rec in log]
    s0 = next(i for i in range(len(log)) if tb[i] >= 0.0)
    # THE LOOP: from the first frame of pass 1 for LOOP_PASSES passes (whole frames: PASS_S x 30); the take up to its end
    loop_a = next(i for i in range(len(log)) if tb[i] >= WAVE_AT + PASS_S) - s0
    loop_b = loop_a + int(round(LOOP_PASSES * PASS_S * 30))
    e0 = s0 + loop_b + 1
    # THE STILL FRAMES the shadows are fitted to: the last of each run of SHADOW_REST_N frames with every voxel down and
    # none moving (the denoiser settled), four at most, spread
    def moved(k):
        for c in range(10):
            p, q = log[k][3][c], log[k - 1][3][c]
            if (p[0] >= 0) != (q[0] >= 0) or (p[0] >= 0 and np.abs(p[2] - q[2]).max() > 1e-5):
                return True
        return False
    run, rest = 0, []
    for k in range(s0 + 1, e0):
        run = 0 if moved(k) else run + 1
        if run >= SHADOW_REST_N and all(v[0] >= 0 for v in log[k][3]) and (k + 1 >= e0 or moved(k + 1)):
            rest.append(k)
    rest = [rest[int(q)] for q in np.linspace(0, len(rest) - 1, min(4, len(rest)))] if rest else []
    # (the floor: where the still voxels stand)
    _, _, _, vox_r = log[rest[0]]
    fy = min(float((t + CUBE8 @ (m * VOX).T)[:, 1].min()) for model, m, t in vox_r if model >= 0)
    # THE EMPTY ROOM: the frames before the bar, averaged (the first few skipped -- the denoiser settling)
    acc, cnt, still = np.zeros((H, W, 3), np.float64), 0, {}
    for i, fr in enumerate(frames(take, W, H)):
        if i > rest[-1]:
            break
        if 8 <= i < s0 - 2:
            acc += fr
            cnt += 1
        if i == s0 - 2:
            Ec = np.maximum(acc / max(1, cnt), 1.0).astype(np.float32)
        if i in rest:
            still[i] = fr.astype(np.float32) / Ec
    print(f"empty room from {cnt} frames; bar frames {s0}..{e0}; still frames {[k - s0 for k in rest]}; floor y {fy:.3f}")
    light = fit_light(take, log, s0, e0, W, H)
    sun, sk, reach, SUN, SKY = fit_shadow([(log[k], still[k]) for k in rest], W, H, fy)
    # WHITE <-> BLACK ON EVERY HOP (FLIP_BLACK): each cube's hops off the floor in the wave, from the log (its foot above
    # the floor); white after an even count, black after an odd, eased across the hop itself. (Passes 1 + 2 are the loop:
    # two hops each, so every cube is the same colour at its end as at its start)
    alb = {i: [1.0] * 10 for i in range(s0, e0)}
    if FLIP_BLACK > 0.0:
        for c in range(10):
            up = []
            for i in range(s0, e0):
                model, m, t = log[i][3][c]
                foot = float((t + CUBE8 @ (m * VOX).T)[:, 1].min()) if model >= 0 else fy
                up.append(tb[i] >= WAVE_AT - 0.05 and foot > fy + 1e-4)
            hops, k = [], 0
            while k < len(up):
                if up[k]:
                    k1 = k
                    while k1 < len(up) and up[k1]:
                        k1 += 1
                    hops.append((k, k1))   # (frames s0 + k .. s0 + k1 - 1 off the floor)
                    k = k1
                else:
                    k += 1
            col = lambda h: 1.0 if h % 2 == 0 else FLIP_BLACK
            for k in range(len(up)):
                done = sum(1 for h0, h1 in hops if h1 <= k)
                cur = [(h0, h1) for h0, h1 in hops if h0 <= k < h1]
                v = col(done)
                if cur:
                    h0, h1 = cur[0]
                    u = (k - h0 + 1) / (h1 - h0 + 1)
                    u = u * u * (3.0 - 2.0 * u)
                    v = col(done) + (col(done + 1) - col(done)) * u
                alb[s0 + k][c] = v
            print(f"cube {c}: {len(hops)} hops")
    # (SHADOW_FADE_M: each cube's height when it first appears; its shadow's strength by how far it has come down since)
    foot = lambda m, t: float((t + CUBE8 @ (m * VOX).T)[:, 1].min())
    h0 = [next((foot(log[i][3][c][1], log[i][3][c][2]) for i in range(len(log)) if log[i][3][c][0] >= 0), fy) for c in range(10)]

    def shadow_op(vox):
        out = []
        for c, (model, m, t) in enumerate(vox):
            u = np.clip((h0[c] - foot(m, t)) / SHADOW_FADE_M, 0.0, 1.0) if model >= 0 else 0.0
            out.append(float(u * u * (3.0 - 2.0 * u)))
        return out
    tiles, n = [], 0
    T, CW, CH = TILE, 2 * (TILE + 2), TILE + 2
    for i in range(s0, e0):
        j = i - s0
        _, _, cam, vox = log[i]
        a, w6, idx = render_smooth(cam, vox, W, H, alb[i])
        if not RAINBOW:
            idx = np.zeros_like(idx)
        # WHAT THE VOXELS DO TO THE ROOM, DRAWN (floor_shade): their shadows and contact darkening at this frame's poses --
        # nothing of the take's own floor (its DLSS trails round a moving voxel: "the shadows are artifacting"). Under the
        # voxels too: the floor as it is there, so their rounded corners and the 1 cm gaps show the true floor
        s_, o_ = floor_shade(cam, vox, W, H, sun, sk, reach, fy, shadow_op(vox))
        ratio = 1.0 - SUN[None, None] * (1.0 - s_[..., None]) - SKY[None, None] * o_[..., None]
        # THE CUBES PREMULTIPLIED, DRAWN SMOOTH (render_smooth): their colour from the fitted light by each pixel's normals,
        # already x the coverage
        C = np.clip(w6[0] @ light[0] + w6[1] @ light[1], 0, 255)
        used = (a > 0.004) | (np.abs(ratio - 1.0).max(axis=2) > 0.004)
        # THE TILES WITH SOMETHING IN THEM (TILE px on a fixed grid), each with a 1 px apron of its neighbours so the
        # splash's bilinear never reads past it; packed CELLS a row into the frame's atlas
        gw, gh = (W + T - 1) // T, (H + T - 1) // T
        pad = np.zeros((gh * T, gw * T), bool)
        pad[:H, :W] = used
        hit = pad.reshape(gh, T, gw, T).any(axis=(1, 3))
        tys, txs = np.nonzero(hit)
        ft = list(zip(txs.tolist(), tys.tolist()))
        if ft:
            full = np.concatenate([np.dstack([C, a[..., None] * 255.0]),
                                   np.dstack([np.clip(ratio * 128.0, 0, 255), idx[..., None] * IDX_SCALE])], axis=2)
            rows_ = (len(ft) + CELLS - 1) // CELLS
            atlas = np.zeros((rows_ * CH, min(len(ft), CELLS) * CW, 4), np.float32)
            for c, (tx, ty) in enumerate(ft):
                xs = np.clip(np.arange(tx * T - 1, tx * T + T + 1), 0, W - 1)
                ys = np.clip(np.arange(ty * T - 1, ty * T + T + 1), 0, H - 1)
                cell = full[np.ix_(ys, xs)]
                cx, cy = (c % CELLS) * CW, (c // CELLS) * CH
                atlas[cy:cy + CH, cx:cx + T + 2] = cell[..., 0:4]
                atlas[cy:cy + CH, cx + T + 2:cx + CW] = cell[..., 4:8]
            Image.fromarray(atlas.round().astype(np.uint8), 'RGBA').save(os.path.join(outd, f"f{j:03d}.png"), optimize=True)
        tiles.append(ft)
        n += 1
    # (lit k: the frame before voxel k's first hop -- it turns white at the top of it; the splash's tick counts these.
    #  lit 10 = the loop's start)
    lit = [next(i for i in range(s0, e0) if tb[i] >= WAVE_AT + WAVE_STEP * k) - s0 - 1 for k in range(10)] + [loop_a]
    away = loop_b
    with open(os.path.join(outd, 'bar.txt'), 'w') as f:
        f.write("# loadbar_composite.py: src W H, fps, frames, lit 0..10, the loop's end; wtiles T cells-a-row idx-scale "
                "white loop-start loop-end; then a frame a line: count, tx ty each\n")
        f.write(f"{W} {H}\n30\n{n}\n{' '.join(map(str, lit))}\n{away}\n"
                f"wtiles {T} {CELLS} {IDX_SCALE:g} {WHITE} {loop_a} {loop_b}\n")
        for ft in tiles:
            f.write(' '.join([str(len(ft))] + [f"{tx} {ty}" for tx, ty in ft]) + "\n")
    total = sum(os.path.getsize(os.path.join(outd, f)) for f in os.listdir(outd))
    print(f"{n} frames, lit at {lit}, loop {loop_a}..{loop_b}; {total / 1e6:.1f} MB in {outd}")


if __name__ == '__main__':
    main()
