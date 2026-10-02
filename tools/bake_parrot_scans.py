"""bake_parrot_scans.py -- the four parrots from real-shaped STATIC models (scans and
sculpts), each species its own body, voxelised at 10 cm.

(user 2026-10-02: "find new parrot models" -> the recommendation -> "follow
through with your recommendations".)

SOURCES (source/animals, Sketchfab, CC-BY -- see CREDITS in game/assets/life),
exported by tools/glb_static.py to <name>_static.npz:
  macaw_watt      "Blue and Yellow Macaw (Ara ararauna)" by The Watt Institution
                  -- a museum specimen's scan, ON ITS STAND (cut away here)
  macaw_sdpm      "Parrot" by SDPM Esare -- a scarlet macaw, perched
  cockatoo_alex   "Sulphur-Crested Cockatoo" by AlexGiardiniere -- perched
  macaw_pigcraft  "Scarlet Macaw in Flight" by Pigcraft -- 1.9 M triangles
                  (decimated to 5 %), wings raised, NOT rigged despite its name

  blue_macaw      perched: the Watt scan              flight: Pigcraft, recoloured
  scarlet_macaw   perched: SDPM                       flight: Pigcraft
  green_macaw     perched: SDPM, recoloured           flight: Pigcraft, recoloured
  cockatoo        perched: AlexGiardiniere            flight: Pigcraft, white + crest

OUT: life/<name>/scan/ -- rotate/00..10 (perched: a smooth quarter turn 00..05
from facing -y toward +x, held 06..10; the grip at the box centre, `drop` over
its bottom), flight/00..08 (seven beats, the glide, the flare), bird.json. The
same sets as tools/bake_parrots.py writes, for ai/birds.h.

THE FLAP: none of these is rigged. Pigcraft's bird is levelled (its body axis
turned flat, facing -y) and each wing's vertices -- out past the shoulder --
are turned about the shoulder's fore-aft axis to the beat's angle, blended in
over the first stretch so the shoulder bends rather than tears. Its own pose
(pitched up, wings high) is the FLARE as it was modelled.

  python tools/bake_parrot_scans.py [blue_macaw scarlet_macaw green_macaw cockatoo]
"""
import colorsys
import json
import math
import os
import sys

import numpy as np
from scipy.spatial import cKDTree

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import bake_animals as ba  # noqa: E402
import bake_parrots as bp  # noqa: E402

SRC = 'C:/voxelbit/source/animals'
LIFE = ba.LIFE
V = ba.V

# nose-to-tail length in the game, metres: twice the real bird, as before
# ONE MODEL FOR ALL FOUR (user 2026-10-02: "make the newly generated [red] macaw,
# the same model all the other parrots use. then just change the color [to] the
# right bird"): SDPM's scarlet, perched, at the scarlet's size, recoloured; the
# flight Pigcraft's for all, as it was. (Each species had its own body: the
# Watt Institution's blue-and-yellow scan and AlexGiardiniere's cockatoo --
# still in source/animals and selectable here by PERCH.)
LENGTH = {'scarlet_macaw': 1.68, 'blue_macaw': 1.68, 'green_macaw': 1.68, 'cockatoo': 1.68}
PERCH = {'blue_macaw': 'macaw_sdpm', 'scarlet_macaw': 'macaw_sdpm', 'green_macaw': 'macaw_sdpm',
         'cockatoo': 'macaw_sdpm'}
EYE = (14, 12, 12)
CREST = (246, 214, 58)
# the beat's wing angles (radians up from level), down fast, up slower -- as songgen's
FLAP = [1.05, 0.55, -0.10, -0.65, -0.35, 0.25, 0.75]
GLIDE = 0.05


def load(name):
    d = np.load('%s/%s_static.npz' % (SRC, name))
    return d['verts'].astype(np.float64), d['tris'], d['tri_rgb'].astype(np.float64)


def hsv(C):
    return np.array([colorsys.rgb_to_hsv(*(c / 255.0)) for c in C])


# -- THE WATT SCAN'S STAND --------------------------------------------------
# One welded mesh, bird and stand. Measured (see the 2026-10-02 notes): a turned
# post on a round base about (2.55, 0.25), r 1.45, up to the PERCH BAR -- axis
# through (2.54, 0.19, 2.26) along (0.74, 0.67, -0.03), r ~0.45. Out: everything
# inside the post's cylinder under the bar, and the bar's wood -- not the dark
# claws gripping it.
WATT_AXIS = np.array([2.55, 0.25])
WATT_BAR = (np.array([2.54, 0.19, 2.26]), np.array([0.74, 0.67, -0.03]))


def watt_keep(Vv, F, C):
    cen = Vv[F].mean(1)
    r = np.linalg.norm(cen[:, :2] - WATT_AXIS, axis=1)
    c0, dv = WATT_BAR
    dv = dv / np.linalg.norm(dv)
    t = (cen - c0) @ dv
    dist = np.linalg.norm((cen - c0) - np.outer(t, dv), axis=1)
    h = hsv(C)
    dark = (h[:, 2] < 0.38) | ((h[:, 1] < 0.22) & (h[:, 2] < 0.55))
    stand = (r < 1.62) & (cen[:, 2] < 1.85)
    bar = (dist < 0.55) & (np.abs(t) < 1.75) & ~dark
    return ~(stand | bar)


# -- FRAME: grip at the origin, facing -y, z up --------------------------------
def frame_of(Vv, F, C, grip, fwd):
    """Translate the grip to the origin and turn about z so `fwd` (horizontal)
    becomes -y."""
    f = np.array([fwd[0], fwd[1]]) / np.linalg.norm(fwd[:2])
    ang = math.atan2(f[0], -f[1])          # the turn taking f onto -y
    c, s = math.cos(-ang), math.sin(-ang)
    P = Vv - grip
    x = P[:, 0] * c - P[:, 1] * s
    y = P[:, 0] * s + P[:, 1] * c
    return np.stack([x, y, P[:, 2]], 1)


def feet_grip(Vv, F, C, head_z):
    """The perch grip: the dark, unsaturated claws below the body's middle --
    their centre across, their 10th-percentile height."""
    cen = Vv[F].mean(1)
    h = hsv(C)
    z0, z1 = cen[:, 2].min(), cen[:, 2].max()
    claw = (h[:, 2] < 0.5) & (h[:, 1] < 0.35) & (cen[:, 2] < z0 + 0.55 * (z1 - z0)) & (cen[:, 2] < head_z)
    if claw.sum() < 10:
        raise RuntimeError('no claws found')
    P = cen[claw]
    # (the claws are the cluster nearest the body's middle across -- the
    #  tail's dark tip hangs lower but far out behind)
    mid = cen[:, :2].mean(0)
    near = np.linalg.norm(P[:, :2] - mid, axis=1) < np.percentile(np.linalg.norm(P[:, :2] - mid, axis=1), 60)
    P = P[near]
    return np.array([P[:, 0].mean(), P[:, 1].mean(), np.percentile(P[:, 2], 10)])


def perched_source(name):
    """-> verts in the bird frame (grip at the origin, facing -y, z up, model
    units), tris, colours, and the head centre (for the eyes)."""
    src = PERCH[name]
    Vv, F, C = load(src)
    if src == 'macaw_watt':
        keep = watt_keep(Vv, F, C)
        F, C = F[keep], C[keep]
        # the museum specimen is faded: a little colour back
        hh = hsv(C)
        hh[:, 1] = np.clip(hh[:, 1] * 1.25, 0, 1)
        C = np.array([colorsys.hsv_to_rgb(*q) for q in hh]) * 255.0
    if src == 'cockatoo_alex':
        # ITS TEXTURE CARRIES BAKED SHADING -- the white bird read grey: the
        # pale feathers lifted toward white (the bill and feet left dark)
        hh = hsv(C)
        pale = (hh[:, 1] < 0.30) & (hh[:, 2] > 0.45)
        hh[pale, 2] = np.clip(hh[pale, 2] * 1.30, 0, 0.97)
        C = np.array([colorsys.hsv_to_rgb(*q) for q in hh]) * 255.0
    used = np.unique(F)
    P = Vv[used]
    top = P[P[:, 2] > np.percentile(P[:, 2], 96)].mean(0)                 # the crown
    low = P[P[:, 2] < np.percentile(P[:, 2], 3)].mean(0)                  # the tail tip
    fwd = top - low
    if src == 'cockatoo_alex':
        fwd = np.array([1.0, 0.0, 0.0])        # its crest stands over its back: measured facing +x
    grip = feet_grip(Vv, F, C, top[2])
    Vf = frame_of(Vv, F, C, grip, fwd)
    head = frame_of(top[None], F, C, grip, fwd)[0]
    return Vf, F, C, head


# -- RECOLOUR, in the bird frame (facing -y, z up) --------------------------------
def classes(C):
    out = []
    for h, s, v in hsv(C):
        h *= 360.0
        if s < 0.25:
            out.append('pale' if v > 0.62 else 'dark' if v < 0.30 else 'grey')
        elif h < 18 or h > 330:
            out.append('red')
        elif h < 70:
            out.append('yellow')
        elif h < 165:
            out.append('green')
        else:
            out.append('blue')
    return np.array(out)


def clean_scarlet(Vf, F, C, head):
    """A SCARLET MACAW'S OWN COLOURS, clean (user 2026-10-02: "update the colors
    on the red macaw. the colors are not right"). Both textures carry their
    shading baked in -- SDPM's is a third near-black maroon and grey, so the
    voxels came out brown. So:
      1. a triangle that is dark or grey ONLY because it is in shadow (not on
         the head -- the black lower mandible, the eye -- and not at the feet)
         takes the class of its six nearest lit neighbours;
      2. every class gets the scarlet macaw's own colours (Wikipedia: "mostly
         scarlet", the upper wing coverts YELLOW, often tipped GREEN, the flight
         feathers and the tail's end DARK BLUE, the rump and tail coverts LIGHT
         BLUE; bare WHITE skin from the eye to the bill; the upper mandible
         pale horn, the lower black), three shades each from the texture's own
         light and dark so the modelling still reads.
    -> (colours, classes). The grip / body centre is the frame's origin."""
    cls = classes(C)
    hv = hsv(C)
    cen = Vf[F].mean(1)
    span = np.linalg.norm(Vf.max(0) - Vf.min(0))
    isHead = np.linalg.norm(cen - head, axis=1) < 0.13 * span
    isFeet = np.linalg.norm(cen, axis=1) < 0.07 * span
    # (on the head a dull yellow is the upper mandible's pale horn, not a feather:
    #  it came out orange)
    nearHead = np.linalg.norm(cen - head, axis=1) < 0.20 * span   # (the bill reaches past isHead)
    # (and any yellow AHEAD of the head's centre is the bill: SDPM paints its
    #  upper mandible a saturated tan)
    cls = np.where(nearHead & (cls == 'yellow') & ((hv[:, 1] < 0.45) | (cen[:, 1] < head[1])), 'pale', cls)
    shadow = ((cls == 'dark') | (cls == 'grey') | ((cls == 'red') & (hv[:, 2] < 0.30))) & ~isHead & ~isFeet
    lit = ~shadow
    cls = cls.copy()
    if shadow.any() and lit.any():
        tree = cKDTree(cen[lit])
        _, idx = tree.query(cen[shadow], k=6)
        litc = cls[lit]
        for j, row in zip(np.nonzero(shadow)[0], idx):
            vals, counts = np.unique(litc[row], return_counts=True)
            cls[j] = vals[np.argmax(counts)]
    # the shade: the texture's own value, ranked within each class
    shade = np.zeros(len(C), int)
    for k in set(cls):
        m = cls == k
        r = np.argsort(np.argsort(hv[m, 2])) / max(1, m.sum() - 1)
        shade[m] = np.minimum(2, (r * 3).astype(int))
    pal = {'red': [(176, 22, 26), (206, 32, 30), (228, 52, 40)],
           'yellow': [(236, 172, 18), (250, 198, 28), (255, 220, 64)],
           'green': [(30, 124, 58), (42, 146, 70), (60, 168, 84)],
           'blue': [(22, 64, 160), (32, 98, 200), (90, 164, 226)],     # the rump's pale blue the lightest
           'pale': [(214, 206, 192), (232, 226, 214), (244, 240, 232)],   # the bare face, the horn bill
           'dark': [(22, 20, 20), (30, 28, 28), (40, 36, 36)],          # the lower mandible, the eye
           'grey': [(66, 62, 60), (82, 78, 76), (98, 94, 90)]}          # the feet
    out = np.array([pal[k][s] for k, s in zip(cls, shade)], np.float64)
    # on the head, a grey that is not the bill's black is the pale horn of the upper mandible
    hg = isHead & (cls == 'grey')
    out[hg] = (226, 216, 196)
    return out, cls


def recolour(name, Vf, F, C, head):
    """Each species' colours on a SCARLET macaw's pattern (SDPM's perched, or
    Pigcraft's flight), from the CLEANED scarlet's class (clean_scarlet) and
    where the triangle is on the bird. `head` the crown in the same frame."""
    C, cls = clean_scarlet(Vf, F, C, head)
    if name == 'scarlet_macaw':
        return C
    cen = Vf[F].mean(1)
    a, b, c = Vf[F[:, 0]], Vf[F[:, 1]], Vf[F[:, 2]]
    n = np.cross(b - a, c - a)
    n /= np.maximum(np.linalg.norm(n, axis=1, keepdims=True), 1e-12)
    span = np.linalg.norm(Vf.max(0) - Vf.min(0))
    dh = np.linalg.norm(cen - head, axis=1)
    isHead = dh < 0.16 * span
    face = isHead & (n[:, 1] < -0.4)                       # facing ahead (-y)
    tail = cen[:, 1] > np.percentile(cen[:, 1], 80)        # the hindmost fifth
    tip = cen[:, 1] > np.percentile(cen[:, 1], 95)
    under = n[:, 2] < -0.15
    out = C.copy()
    for i, k in enumerate(cls):
        if name == 'blue_macaw':
            if k in ('red', 'yellow', 'green'):
                if face[i] and n[i, 2] > 0.0:
                    out[i] = (126, 182, 62)               # the lime forehead
                elif isHead[i] and under[i]:
                    out[i] = (30, 30, 34)                 # the black chin band
                elif under[i]:
                    out[i] = (246, 188, 34)               # yellow beneath
                else:
                    out[i] = (34, 142, 210)               # aqua blue above
            elif k == 'blue':
                out[i] = (28, 96, 176)
        elif name == 'green_macaw':
            if k in ('red', 'yellow', 'green'):
                if face[i] and n[i, 2] > 0.0:
                    out[i] = (196, 44, 40)                # the red forehead
                elif tip[i]:
                    out[i] = (150, 196, 222)              # the tail's pale blue tip
                elif tail[i]:
                    out[i] = (168, 70, 50)                # brownish-red tail
                elif under[i]:
                    out[i] = (110, 160, 50)
                else:
                    out[i] = (84, 150, 44)
        elif name == 'cockatoo':
            if k in ('dark', 'grey'):
                out[i] = (78, 78, 86) if isHead[i] else (92, 92, 98)   # the bill, the feet
            elif under[i]:
                out[i] = (240, 230, 168)                  # tinged yellow beneath
            else:
                out[i] = (244, 244, 240)
    return out


# -- THE FLIGHT: Pigcraft's bird levelled, and its wings beaten ---------------
def flight_source():
    """-> (level verts, tris, colours, shoulder half-width, shoulder z, wing
    angle as modelled, the flare verts, head) in a frame facing -y, z up, the
    body centre at the origin."""
    Vv, F, C = load('macaw_pigcraft')
    used = np.unique(F)
    # FIRST ITS HEADING: the model is turned in plan (its wingspan runs on a
    # diagonal). The span is the widest horizontal axis; the body is the strip
    # across it through the middle; the head is the body's HIGHER end (it is
    # pitched up). Turn so the head is toward -y, about the body's centre.
    P0 = Vv[used]
    c0 = P0.mean(0)
    evh, evech = np.linalg.eigh(np.cov((P0[:, :2] - c0[:2]).T))
    span = evech[:, -1]
    across = (P0[:, :2] - c0[:2]) @ span
    strip = P0[np.abs(across) < 0.06]
    hd0 = strip[strip[:, 2] > np.percentile(strip[:, 2], 92)].mean(0)
    tl0 = strip[strip[:, 2] < np.percentile(strip[:, 2], 4)].mean(0)
    Vv = frame_of(Vv, F, C, strip.mean(0), hd0 - tl0)
    P = Vv[used]
    body = P[np.abs(P[:, 0]) < 0.06]
    # the body axis in y-z (it faces -y, pitched up): head = the top of the body
    # strip, tail = its lowest
    hd = body[body[:, 2] > np.percentile(body[:, 2], 92)].mean(0)
    tl = body[body[:, 2] < np.percentile(body[:, 2], 4)].mean(0)
    ctr = body.mean(0)
    ax = hd - tl
    pitch = math.atan2(ax[2], -ax[1])                     # up from level toward -y
    c, s = math.cos(pitch), math.sin(pitch)

    # turn about x by the pitch: the head's (-cos p, sin p) in y-z goes to (-1, 0)
    def level(Q):
        Q = Q - ctr
        y = Q[:, 1] * c - Q[:, 2] * s
        z = Q[:, 1] * s + Q[:, 2] * c
        return np.stack([Q[:, 0], y, z], 1)
    L = level(Vv)
    hl = level(hd[None])[0]
    print('  levelled head at y %.3f z %.3f (should be ahead, near level)' % (hl[1], hl[2]))
    flare = Vv - ctr
    hf = hd - ctr                          # the head in the flare (as modelled)
    # THE TAIL IS DRAWN, NOT MODELLED (user 2026-10-02: "fix the tail on the
    # flying parrot"): the model's is separate long feathers fanned out and off
    # to one side, which voxelised as two prongs with a gap. Its triangles go
    # (behind the rump, near the midline, low), and bake() draws a macaw's
    # tail on the line rump -> tip: one long tapering wedge, centred.
    cL = L[F].mean(1)
    tailTri = (cL[:, 1] > 0.12) & (np.abs(cL[:, 0]) < 0.22) & (cL[:, 2] < 0.08)
    F, C = F[~tailTri], C[~tailTri]
    rumpZ = float(np.median(L[used][(np.abs(L[used][:, 0]) < 0.05) & (np.abs(L[used][:, 1] - 0.10) < 0.02), 2]))
    tR = np.array([0.0, 0.10, rumpZ])
    tT = np.array([0.0, 0.54, rumpZ - 0.03])

    def unlevel(q):   # level frame -> the flare (modelled) frame: the pitch undone
        return np.array([q[0], q[1] * c + q[2] * s, -q[1] * s + q[2] * c])
    tailL = (tR, tT)
    tailF = (unlevel(tR), unlevel(tT))
    # the shoulder: the body's half-width at the wing roots, its height
    xs = 0.075
    root = L[used][(np.abs(L[used][:, 0]) > xs) & (np.abs(L[used][:, 0]) < xs + 0.04)]
    zs = float(np.median(root[:, 2]))
    wing = L[used][np.abs(L[used][:, 0]) > 0.25]
    ang0 = float(np.median(np.arctan2(wing[:, 2] - zs, np.abs(wing[:, 0]) - xs)))
    print('  flight source: pitch %.0f deg, shoulder x %.3f z %.3f, wing up %.0f deg as modelled' %
          (math.degrees(pitch), xs, zs, math.degrees(ang0)))
    return L, F, C, xs, zs, ang0, flare, hl, hf, tailL, tailF


def beat(L, xs, zs, ang0, angle):
    """The wings turned about the shoulders' fore-aft axis from their modelled
    angle to `angle`, blended in over 0.10 out from the shoulder.
    NOT THE TAIL (user 2026-10-02: "fix the tail on the flying parrot"): its
    feathers fan out past the shoulders' width, and those beat with the wings
    -- the tail tore into two prongs. Behind the body (y > 0.02) and inside
    0.16 of the midline nothing turns, eased over the 0.06 beyond."""
    Q = L.copy()
    ax_ = np.abs(Q[:, 0])
    w = np.clip((ax_ - xs) / 0.10, 0.0, 1.0)
    w = w * w * (3 - 2 * w)
    behind = np.clip((Q[:, 1] - 0.0) / 0.04, 0.0, 1.0)             # 0 ahead of the rump .. 1 behind it
    inside = np.clip((0.22 - ax_) / 0.06, 0.0, 1.0)                 # 1 within 0.16 .. 0 past 0.22
    w = w * (1.0 - behind * inside)
    d = (angle - ang0) * w
    sx = np.sign(Q[:, 0])
    u = ax_ - xs
    v = Q[:, 2] - zs
    cu, sv = np.cos(d), np.sin(d)
    nu = u * cu - v * sv
    nv = u * sv + v * cu
    Q[:, 0] = np.where(ax_ > xs, sx * (xs + nu), Q[:, 0])
    Q[:, 2] = np.where(ax_ > xs, zs + nv, Q[:, 2])
    return Q


# -- EYES (as bake_parrots: on each side of the head, all frames or none) -------
def tail_colour(name, t):
    """The tail's colour at t (0 the rump .. 1 the tip), seen from above."""
    if name == 'scarlet_macaw':
        return (206, 32, 30) if t < 0.70 else (32, 98, 200)      # red, the end blue
    if name == 'blue_macaw':
        return (34, 142, 210) if t < 0.5 else (28, 96, 176)      # blue
    if name == 'green_macaw':
        return (168, 70, 50) if t < 0.80 else (150, 196, 222)    # brownish-red, tipped pale blue
    return (244, 244, 240)                                        # the cockatoo's white


def draw_tail(vox, R, T, k, name, dims):
    """A macaw's tail between the rump R and the tip T (grid metres): one
    tapering wedge, flat, centred -- 0.06 model units across at the rump to a
    point. Never over the body."""
    n = max(4, int(np.linalg.norm(T - R) / (V * 0.4)))
    for i in range(n + 1):
        t = i / n
        c = R + (T - R) * t
        hw = (0.045 * (1.0 - t) + 0.006) * k
        for dx in np.arange(-hw, hw + 1e-9, V * 0.5):
            q = c + np.array([dx, 0.0, 0.0])
            kk = tuple(int(math.floor(v / V)) for v in q)
            if all(0 <= kk[a] < dims[a] for a in range(3)) and kk not in vox:
                vox[kk] = np.array(tail_colour(name, t), np.float64)


def eyes_for(vox, head_g, hw_g, right):
    taken, picks = set(), []
    for sx in (-1, 1):
        ep = head_g + np.array([sx * 0.42 * hw_g * right[0], sx * 0.42 * hw_g * right[1], -0.02])
        side = (int(round(sx * right[0])), int(round(sx * right[1])))
        kk = bp.mark_on_side(vox, ep, side, taken)
        if kk is not None:
            taken.add(kk)
            picks.append(kk)
    across = lambda kk: kk[0] * round(right[0]) + kk[1] * round(right[1])
    return picks if len(picks) == 2 and across(picks[0]) != across(picks[1]) else None


def crest_voxels(head_g, k_m, back, dims):
    """The cockatoo's yellow crest, up and back from the crown, its tip forward."""
    pts = [head_g + np.array([0, 0, -0.03]), head_g + back * 0.02 + np.array([0, 0, 0.05]),
           head_g + back * 0.07 + np.array([0, 0, 0.12]), head_g + back * 0.05 + np.array([0, 0, 0.18])]
    out = set()
    for p0, p1 in zip(pts[:-1], pts[1:]):
        for t in np.linspace(0, 1, 6):
            q = p0 + (p1 - p0) * t
            kk = tuple(int(math.floor(c / V)) for c in q)
            if all(0 <= kk[a] < dims[a] for a in range(3)):
                out.add(kk)
    return out


def yaw(P, th):
    return bp.yaw(P, th)


def bake(name, flight_cache={}):
    length = LENGTH[name]
    # -- PERCHED -------------------------------------------------------------
    Vf, F, C, head = perched_source(name)
    used = np.unique(F)
    Pu = Vf[used]
    # the length: beak to tail tip, the mesh's long axis -- the COCKATOO'S
    # without its raised crest (with it the crest counted as length and the
    # body came out 35 voxels)
    if PERCH[name] == 'cockatoo_alex':
        Pu = Vf[np.unique(F[classes(C) != 'yellow'])]
    q = Pu - Pu.mean(0)
    ev, evec = np.linalg.eigh(np.cov(q.T))
    t = q @ evec[:, -1]
    k = length / (t.max() - t.min())
    # RECOLOURED ONLY WHERE THE MODEL IS ANOTHER SPECIES (the scarlet SDPM worn
    # by the great green): the Watt macaw and the cockatoo are their own birds
    Crec = recolour(name, Vf, F, C, head) if (PERCH[name] == 'macaw_sdpm') else C
    # the head's width, metres: the mesh across, near the crown
    nearH = Pu[np.linalg.norm(Pu - head, axis=1) < 0.08 * (t.max() - t.min())]
    hw = (nearH[:, 0].max() - nearH[:, 0].min()) * k if len(nearH) > 3 else 0.2
    frames = []
    for f in range(11):
        u = min(1.0, f / 5.0)
        th = (math.pi / 2) * (u * u * (3 - 2 * u))
        frames.append((yaw(Vf * k, th), th))
    allP = np.concatenate([fr[0][used] for fr in frames], 0)
    half = np.max(np.abs(allP[:, :2])) + 0.12
    nxy = int(math.ceil(2 * half / V)) | 1
    nz0 = int(math.ceil(-allP[:, 2].min() / V)) + 1
    drop = nz0 * V
    crestRoom = 3 if name == 'cockatoo' else 0
    dims = (nxy, nxy, nz0 + int(math.ceil(allP[:, 2].max() / V)) + 2 + crestRoom)
    off = np.array([nxy * V * 0.5, nxy * V * 0.5, drop])
    rot = []
    for P, th in frames:
        vox = bp.voxelise(P + off, F, Crec, dims, legZ=drop + 0.15)
        head_g = yaw((head * k)[None], th)[0] + off
        rot.append((vox, th, head_g))
    # -- FLIGHT --------------------------------------------------------------
    if 'src' not in flight_cache:
        flight_cache['src'] = flight_source()
    L, FF, FC, xs, zs, ang0, flare, hl, hf, tailL, tailF = flight_cache['src']
    if name == 'cockatoo' and PERCH[name] == 'cockatoo_alex':
        # A COCKATOO'S TAIL IS SHORT: the macaw's, behind the body (y > 0.02 in
        # the levelled model), drawn in to 35 %; and its flare is the beat's
        # own wings-high pose (the modelled flare has the long tail)
        L = L.copy()
        L[:, 1] = np.where(L[:, 1] > 0.02, 0.02 + (L[:, 1] - 0.02) * 0.35, L[:, 1])
        flare = beat(L, xs, zs, ang0, 1.25)
        hf = hl
        tailF = tailL
    fused = np.unique(FF)
    tf = L[fused][:, 1]
    # (beak to the DRAWN tail's tip: the modelled tail is gone from the mesh,
    #  and measured without it the bird came out four times the voxels)
    kf = length / (max(tf.max(), tailL[1][1]) - tf.min())
    FCrec = recolour(name, L, FF, FC, hl)
    poses = [beat(L, xs, zs, ang0, a) for a in FLAP] + [beat(L, xs, zs, ang0, GLIDE), flare]
    poses = [p * kf for p in poses]
    allF = np.concatenate([p[fused] for p in poses], 0)
    fz0 = allF[:, 2].min()
    fh = np.max(np.abs(allF[:, :2]), 0) + 0.12
    fdims = (int(math.ceil(2 * fh[0] / V)) | 1, int(math.ceil(2 * fh[1] / V)) | 1,
             int(math.ceil((allF[:, 2].max() - fz0) / V)) + 2 + crestRoom)
    foff = np.array([fdims[0] * V * 0.5, fdims[1] * V * 0.5, -fz0 + V * 0.5])
    fly = []
    tailK = 0.4 if name == 'cockatoo' else 1.0          # a cockatoo's tail is short
    for j, P in enumerate(poses):
        vox = bp.voxelise(P + foff, FF, FCrec, fdims)
        R, T = tailL if j < 8 else tailF
        T = R + (T - R) * tailK
        draw_tail(vox, R * kf + foff, T * kf + foff, kf, name, fdims)
        h = (hl if j < 8 else hf) * kf + foff
        fly.append((vox, 0.0, h))
    # -- MARKS: the eyes (all frames or none), the cockatoo's crest -------------
    marks = {}
    eyes = {}
    for sname, sets, dm in (('rotate', rot, dims), ('flight', fly, fdims)):
        for fi, (vox, th, hg) in enumerate(sets):
            right = np.array([math.cos(th), math.sin(th)])
            pk = eyes_for(vox, hg, hw, right)
            if pk:
                eyes[(sname, fi)] = pk
            # (perched too: at 10 cm the model's own thin crest feathers fall
            #  between voxels)
            if name == 'cockatoo':
                back = np.array([-math.sin(th), math.cos(th), 0.0])   # the bird's tailward, turned
                for kk in crest_voxels(hg, k, back, dm):
                    marks.setdefault((sname, fi), {})[kk] = CREST
    # ALL OR NONE PER SET: the perched set and the flight set each play as a
    # cycle of their own, so an eye that comes and goes WITHIN one flickers;
    # one set having them and the other not does not
    nfr = len(rot) + len(fly)
    for sname, n_ in (('rotate', len(rot)), ('flight', len(fly))):
        got = [key for key in eyes if key[0] == sname]
        if len(got) == n_:
            for key in got:
                for kk in eyes[key]:
                    marks.setdefault(key, {})[kk] = EYE
    # -- WRITE -----------------------------------------------------------------
    allrgb = [c for s_ in (rot, fly) for (vox, _a, _b) in s_ for c in vox.values()]
    pal = ba.kmeans(np.array(allrgb), 24)
    ptree = cKDTree(pal)
    mcols = [EYE] + ([CREST] if name == 'cockatoo' else [])
    pal = np.concatenate([pal, np.array(mcols, np.float64)], 0)
    base = '%s/%s/scan' % (LIFE, name)
    for sname, sets, dm in (('rotate', rot, dims), ('flight', fly, fdims)):
        sdir = '%s/%s' % (base, sname)
        os.makedirs(sdir, exist_ok=True)
        for fn in os.listdir(sdir):
            if fn.endswith('.vox'):
                os.remove(os.path.join(sdir, fn))
        for fi, (vox, _a, _b) in enumerate(sets):
            qd = {kk: int(ptree.query(c)[1]) + 1 for kk, c in vox.items()}
            for kk, col in marks.get((sname, fi), {}).items():
                qd[kk] = len(pal) - len(mcols) + mcols.index(col) + 1
            ba.write_vox('%s/%02d.vox' % (sdir, fi), dm, qd, pal)
    json.dump({'drop': round(float(drop), 3), 'length': length, 'perched': PERCH[name] + '.glb',
               'flight': 'macaw_pigcraft.glb'}, open(base + '/bird.json', 'w'), indent=1)
    print('%-13s perched %s drop %.1f m (%d vox), flight %s (%d vox), eyes %s' % (
        name, dims, drop, int(np.mean([len(r[0]) for r in rot])), fdims, int(np.mean([len(r[0]) for r in fly])),
        '%d/%d frames had room (per set, all or none)' % (len(eyes), nfr)))


def main():
    names = [a for a in sys.argv[1:] if not a.startswith('--')] or list(LENGTH)
    for n in names:
        bake(n)


if __name__ == '__main__':
    main()
