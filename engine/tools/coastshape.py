"""THE ISLAND'S COAST, ONE SHAPE FOR EVERY TOOL (tools/island_coast.py, island_sand.py, island_palms.py; tools/rockclip.cpp
has the same numbers).

  circle   R0 + NOISE x (3, 5, 11 waves round it) -- the coast 2026-10-31 afternoon
  square   a SQUARE WITH ROUND CORNERS (user 2026-10-31 evening: "can you return the map to a square instead of a circle"
           -> "keep the beaches going around it though. make the edges curved"): half side R0, corners CORNER m round,
           the same NOISE wander added to its distance

  organic  THE ROUNDED RECTANGLE WITH BAYS AND HEADLANDS (user 2026-11-01, a reference map: "the map isnt a perfect square
           or circle. but it does resemble a rounded rectangle ... more organic curves around the edges"): the square's
           distance (half side R0, corners CORNER round) moved by LOBE m of slow waves round it (2, 3, 4 and 6 to a
           lap) -- broad headlands pushed out, bays taken in -- with the same NOISE wander on top. Our own outline.

  rugged   ...AND RAGGED, WITH A BAY OF ISLANDS (user 2026-11-01, a second reference: "make the outer edges of the map
           look like this" -- an irregular coast, a deep bay in one corner with islets in it, islets off the shore): the
           organic shape (smaller) with RUG m of mid-scale headlands and inlets (2-7 km), a round bay cut into the
           north-west with islets standing in it, an inlet in the north-east and islets offshore (RUGGED below). Our own.

All carry the 160 m ripple along the shore. coast(): metres in from the coast at WORLD (wx, wz), negative at sea.
"""
import numpy as np

SHAPE, R0, NOISE, CORNER, LOBE = 'circle', 39500.0, 300.0, 8000.0, 0.0


def configure(shape=None, r0=None, noise=None, corner=None, lobe=None):
    global SHAPE, R0, NOISE, CORNER, LOBE
    if shape is not None: SHAPE = shape
    if r0 is not None: R0 = float(r0)
    if noise is not None: NOISE = float(noise)
    if corner is not None: CORNER = float(corner)
    if lobe is not None: LOBE = float(lobe)


def from_argv(argv):
    def a(name, default):
        return argv[argv.index(name) + 1] if name in argv else default
    configure(a('--shape', 'circle'), a('--radius', 39500), a('--noise', 300), a('--corner', 8000), a('--lobe', 0))


def wander(wx, wz):
    th = np.arctan2(wz, wx)
    return NOISE * (0.55 * np.sin(3 * th + 0.7) + 0.3 * np.sin(5 * th + 2.1) + 0.15 * np.sin(11 * th + 4.0)) + \
        160.0 * np.sin(wx / 310.0 + 1.3) * np.cos(wz / 270.0 + 0.4)


# ...AND ITS BAYS AND A HEADLAND (angle round the middle -- world x east 0, z south +pi/2 --, metres in (+) or out (-),
# angular half width): a bay into the north side, one into the west, one into the south, a headland out to the north-west
BAYS = ((-1.45, 2400.0, 0.17), (3.02, 2000.0, 0.15), (1.78, 1700.0, 0.13), (-2.35, -1600.0, 0.20))


def lobes(wx, wz):
    """the organic shape's slow waves and bays round the island, m (rockclip.cpp: the same numbers)"""
    th = np.arctan2(wz, wx)
    out = LOBE * (0.42 * np.sin(2 * th + 0.3) + 0.33 * np.sin(3 * th + 1.7) + 0.22 * np.sin(4 * th + 0.9) +
                  0.14 * np.sin(6 * th + 2.6))
    for a, depth, w in BAYS:
        d = np.mod(th - a + np.pi, 2.0 * np.pi) - np.pi   # (round the circle)
        out = out - depth * np.exp(-(d / w) ** 2)
    return out


# THE RUGGED SHAPE'S PIECES (world metres; rockclip.cpp has the same numbers):
RUG = 1300.0
SOFT = 1800.0   # m: where a bay meets the coast, the corner rounded over this
BAY = (-29500.0, -27500.0, 10500.0)    # the north-west bay: its middle and radius (open to the sea past the corner)
INLETS = ((22500.0, -32000.0, 3600.0), (-35500.0, 6500.0, 2600.0))   # smaller round bites
ISLETS = ((-28500.0, -28500.0, 2300.0), (-23000.0, -31500.0, 1500.0), (-32500.0, -22000.0, 1300.0),
          (-24500.0, -24500.0, 1000.0),                                  # (in the bay)
          (11000.0, -37600.0, 1300.0), (-9000.0, 37700.0, 1100.0), (-37700.0, 9000.0, 1000.0),
          (2500.0, -38200.0, 700.0))                                     # (offshore)


def rug(wx, wz):
    return RUG * (0.42 * np.sin(wx / 2900.0 + 0.6) * np.cos(wz / 3300.0 + 1.1) + 0.26 * np.sin((wx - wz) / 2100.0 + 2.4) +
                  0.18 * np.sin((wx + 0.7 * wz) / 1300.0 + 0.2) + 0.14 * np.sin(wx / 760.0 + 1.9) * np.cos(wz / 830.0 + 0.5))


def rugged(wx, wz, main):
    """the organic coast made ragged, bitten by the bay and inlets, the islets added (a union: the nearer shore)"""
    d = np.array(main + rug(wx, wz), dtype=np.float64)
    wx, wz = np.broadcast_to(wx, d.shape), np.broadcast_to(wz, d.shape)
    # (each bite and islet worked only where it can change the answer -- the rest of the map is miles off: the same
    #  numbers, a fraction of the trig. A bite leaves d as it is where it is SOFT past it -- h = 1; an islet where its
    #  furthest rim is no nearer than d)
    for cx, cz, r in (BAY,) + INLETS:
        dist = np.hypot(wx - cx, wz - cz)
        m = dist - 1.1 * r < d + SOFT
        if not m.any():
            continue
        x, z, dm = wx[m], wz[m], d[m]
        th = np.arctan2(z - cz, x - cx)
        rim = r + 0.06 * r * np.sin(5 * th + 1.3) + 0.04 * r * np.sin(9 * th + 0.4)
        b = dist[m] - rim
        h = np.clip(0.5 + 0.5 * (b - dm) / SOFT, 0.0, 1.0)   # (a SMOOTH min: the bay's mouth rounded, no razor points)
        d[m] = b * (1.0 - h) + dm * h - SOFT * h * (1.0 - h)
    for cx, cz, r in ISLETS:
        dist = np.hypot(wx - cx, wz - cz)
        m = 1.3 * r - dist > d
        if not m.any():
            continue
        th = np.arctan2(wz[m] - cz, wx[m] - cx)
        rim = r * (1.0 + 0.18 * np.sin(2 * th + cx * 0.001) + 0.07 * np.sin(3 * th + cz * 0.001) + 0.04 * np.sin(7 * th))
        d[m] = np.maximum(d[m], rim - dist[m])
    return d


def coast(wx, wz):
    if SHAPE == 'rugged':
        qx = np.abs(wx) - (R0 - CORNER)
        qz = np.abs(wz) - (R0 - CORNER)
        out = np.hypot(np.maximum(qx, 0.0), np.maximum(qz, 0.0)) + np.minimum(np.maximum(qx, qz), 0.0) - CORNER
        return rugged(wx, wz, -out + wander(wx, wz) + lobes(wx, wz))
    if SHAPE in ('square', 'organic'):
        qx = np.abs(wx) - (R0 - CORNER)
        qz = np.abs(wz) - (R0 - CORNER)
        out = np.hypot(np.maximum(qx, 0.0), np.maximum(qz, 0.0)) + np.minimum(np.maximum(qx, qz), 0.0) - CORNER
        return -out + wander(wx, wz) + (lobes(wx, wz) if SHAPE == 'organic' else 0.0)
    return R0 + wander(wx, wz) - np.hypot(wx, wz)


def boundary_r(th, inset=0.0):
    """The radius along angle `th` (radians, world x = r cos, z = r sin) where the coast is `inset` m in (bisection)."""
    th = np.asarray(th, np.float64)
    lo = np.zeros_like(th)
    hi = np.full_like(th, 2.0 * R0)
    c, s = np.cos(th), np.sin(th)
    for _ in range(40):
        mid = 0.5 * (lo + hi)
        inside = coast(mid * c, mid * s) > inset
        lo = np.where(inside, mid, lo)
        hi = np.where(inside, hi, mid)
    return 0.5 * (lo + hi)


def recipe():
    return '--shape %s --radius %.0f --noise %.0f%s%s' % (SHAPE, R0, NOISE, ' --corner %.0f' % CORNER if SHAPE != 'circle' else '',
                                                        ' --lobe %.0f' % LOBE if SHAPE in ('organic', 'rugged') else '')
