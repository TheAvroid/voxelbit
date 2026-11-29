"""make_benches.py -- two workbenches as .vox, and a picture of each (user 2026-11-29: a photo of a maple Roubo bench --
"can you voxelize a bench that looks like this: put the hammer on it, with the red plyers and a wrench. then take a png of
it" -- then "another one": a picture of a chunky, dark, splayed-leg bench with a sledgehammer, a blue vise and iron corners).
3 cm voxels; the game's own pixel-art tools (game/assets/stone_tools/workbench.vox: the hammer = model 5, the red pliers =
model 0, the wrench = model 3) at x2 (6 cm a pixel -- a 30 cm hammer). No maker's logo (the photo's is not
ours). Out: source/wip/decoration/roubo_bench.vox + _preview.png, rustic_bench.vox + _preview.png.
  py -3.13 make_benches.py"""
import math, os, struct, sys
import numpy as np
from PIL import Image, ImageDraw, ImageFilter

sys.path.insert(0, os.path.dirname(__file__))
from vox_models import models, palette

OUT = 'C:/voxelbit/source/wip/decoration/'
TOOLS = 'C:/voxelbit/game/assets/stone_tools/workbench.vox'
GAME = 'C:/voxelbit/game/assets/decoration/'


def h3(x, y, z, s=0):
    v = (x * 73856093) ^ (y * 19349663) ^ (z * 83492791) ^ (s * 2654435761)
    v &= 0xFFFFFFFF
    v ^= v >> 13
    v = (v * 0x5bd1e995) & 0xFFFFFFFF
    v ^= v >> 15
    return (v & 0xFFFF) / 65535.0


def shade(rgb, k):
    return tuple(int(max(0, min(255, c * k))) for c in rgb)


class Grid:
    def __init__(self):
        self.v = {}

    def put(self, x, y, z, rgb):
        self.v[(x, y, z)] = rgb

    def box(self, x0, x1, y0, y1, z0, z1, rgb_of):
        for x in range(x0, x1 + 1):
            for y in range(y0, y1 + 1):
                for z in range(z0, z1 + 1):
                    self.put(x, y, z, rgb_of(x, y, z))

    def clear(self, x, y, z):
        self.v.pop((x, y, z), None)


def tool(model_ix, scale=2):
    """a workbench.vox tool, its face (x across, z up) laid flat: -> [(dx, dy, rgb)] in tool pixels (dy = its old z)"""
    size, vs = models(TOOLS)[model_ix]
    pal = palette(TOOLS)
    return size, [(x, z, pal[c - 1][:3]) for (x, y, z, c) in vs if y == 0]


def lay(g, pix, x0, y0, z0, scale=2, flipy=False, rot=False, thick=2):
    """the flat tool on the bench: each pixel a scale x scale tile, `scale` voxels deep? no -- one tool pixel thick = 1 voxel"""
    for (px, py, rgb) in pix:
        if rot:
            px, py = py, px
        if flipy:
            py = -py
        for a in range(scale):
            for b in range(scale):
                g.put(x0 + px * scale + a, y0 + py * scale + b, z0, rgb)
                if thick > 1: g.put(x0 + px * scale + a, y0 + py * scale + b, z0 + 1, shade(rgb, 1.08))





def blueprint(g, x0, x1, y0, y1, z):
    """a BLUEPRINT sheet one voxel thick: deep blue, a faint grid, a white border and a white drawing of a bench
       (top, two legs, the stretcher) with a dimension line under it and a little title block in the corner"""
    blue, grid, ink = (28, 68, 148), (52, 96, 176), (226, 236, 248)
    W, Hh = x1 - x0, y1 - y0
    def line(c):
        return c
    for x in range(x0, x1 + 1):
        for y in range(y0, y1 + 1):
            u, v = x - x0, y - y0
            c = shade(blue, 0.96 + 0.06 * h3(x, y, z, 11))
            if u % 4 == 0 or v % 4 == 0:
                c = grid
            if u in (1, W - 1) or v in (1, Hh - 1):
                c = ink
            g.put(x, y, z, c)
    # the drawing (y grows to the back of the bench, so the sheet reads from the front: the bench top is the far line)
    def ink_at(u, v):
        g.put(x0 + u, y0 + v, z, ink)
    for u in range(4, 17): ink_at(u, 11)                  # the top
    for u in range(4, 17): ink_at(u, 10)
    for v in range(5, 10): ink_at(5, v); ink_at(15, v)    # the legs
    for u in range(5, 16): ink_at(u, 7)                   # the stretcher
    for u in range(4, 17): ink_at(u, 3)                   # the dimension line, its end ticks
    ink_at(4, 4), ink_at(16, 4), ink_at(4, 2), ink_at(16, 2)
    for u in range(17, 20):                               # the title block, lower right
        for v in range(2, 5):
            if u in (17, 19) or v in (2, 4):
                ink_at(u, v)


# ---------------------------------------------------------------------------------------------------------------------
# 1. THE ROUBO: a thick maple top, legs flush at the front, a leg vise with its chop and screw, a shelf of boards on the
#    low stretchers, dog holes along the front, holdfast holes in the right front leg, draw-bore pegs
# ---------------------------------------------------------------------------------------------------------------------
def roubo():
    g = Grid()
    L, D, H, T = 70, 20, 29, 4          # length, depth, height, top thickness (voxels of 3 cm)
    maple = (116, 76, 50)               # (walnut brown now -- user: "make the bench a more walnut brown"; was maple 219,196,158)
    def wood(x, y, z, strip_axis='y'):
        s = (y // 2) if strip_axis == 'y' else (x // 3)
        k = 0.93 + 0.1 * h3(s, 0, 0, 7) + 0.05 * (h3(x, y, z) - 0.5)
        if h3(x // 4, y, z // 3, 3) > 0.93: k *= 0.9   # (a darker streak of grain)
        return shade(maple, k)
    top0 = H - T
    g.box(0, L - 1, 0, D - 1, top0, H - 1, lambda x, y, z: wood(x, y, z))
    # the legs: 4 x 4, the front pair flush with the top's front, the back pair 4 in from the back
    legs = [(8, 0), (56, 0), (8, D - 5), (56, D - 5)]
    for lx, ly in legs:
        g.box(lx, lx + 3, ly, ly + 3, 0, top0 - 1, lambda x, y, z: wood(x, y, z, 'x'))
    # the stretchers (front and back, low) and the end rails
    for ly in (0, D - 5):
        g.box(12, 55, ly + 1, ly + 3, 5, 7, lambda x, y, z: wood(x, y, z, 'x'))
    for lx in (8, 56):
        g.box(lx, lx + 3, 4, D - 6, 5, 7, lambda x, y, z: wood(x, y, z, 'x'))
    # the shelf: boards across, each its own shade, a dark seam between
    for x in range(12, 56):
        board = (x - 12) // 6
        for y in range(4, D - 5):
            seam = (x - 12) % 6 == 5
            g.put(x, y, 8, shade(maple, (0.78 if seam else 0.9 + 0.08 * h3(board, 1, 1, 9)) * (0.97 + 0.04 * h3(x, y, 8))))
    # the leg vise: the chop in front of the left front leg, floor to top, chamfered at its head
    for z in range(0, H):
        for x in range(7, 13):
            if z >= H - 3 and (x < 7 + (z - (H - 3)) or x > 12 - (z - (H - 3))):
                continue
            for y in (-2, -1):
                g.put(x, y, z, wood(x, y, z, 'x'))
    # its screw: a black hub on the chop, the handle bar across it
    blk = (30, 30, 33)
    for x in range(8, 12):
        for z in range(15, 19):
            if (x - 9.5) ** 2 + (z - 16.5) ** 2 <= 3.2:
                g.put(x, -3, z, blk)
    for x in range(2, 18):
        g.put(x, -4, 16, (38, 38, 42))
    for x in (2, 17):
        g.put(x, -4, 17, blk), g.put(x, -4, 15, blk)
    # the dog holes along the front, a hole = the top voxel gone and the one under it dark
    for x in range(14, 66, 7):
        g.clear(x, 3, H - 1)
        g.put(x, 3, H - 2, (40, 26, 18))
    for x, y in ((30, 12), (47, 12), (62, 14)):
        g.clear(x, y, H - 1)
        g.put(x, y, H - 2, (40, 26, 18))
    # the planing stop's iron, top left
    g.box(2, 4, 2, 3, H - 1, H - 1, lambda x, y, z: (40, 40, 44))
    # holdfast holes down the right front leg's face, and the draw-bore pegs (dark dots)
    for z in (6, 13, 20):
        g.put(57, -1, z, (70, 54, 36)) if False else None
        g.clear(57, 0, z)
        g.put(57, 1, z, (36, 24, 16))
    for (x, y, z) in ((59, 0, 23), (60, 0, 23), (59, 0, 6), (10, 0, 6)):
        g.put(x, y, z, (160, 118, 78))
    # THE TOOLS on the top: the hammer, the red pliers, the wrench
    _, hammer = tool(5)
    _, pliers = tool(0)
    lay(g, hammer, 10, 6, H, rot=False)
    lay(g, pliers, 49, 7, H, rot=False)
    blueprint(g, 24, 45, 4, 17, H)
    _, wrench = tool(3)   # (the game's own wrench -- workbench.vox model 3, open jaws at both ends; user: "there should already be one the vox file")
    lay(g, wrench, 58, 6, H, rot=False)
    return g


# ---------------------------------------------------------------------------------------------------------------------
# 1b. THE ROUBO AT THE GAME'S 10 cm (/bench, user 2026-11-29: "let me spawn in the workbench with /bench"): every voxel in
#     the game is 10 cm (the standing rule), so the 3 cm bench above would stand 7 m long -- this one is a real bench's
#     size, 2.1 x 0.7 m and 0.9 m to the top, the same walnut, the blueprint in the middle, the hammer, the red pliers and
#     a double open-end wrench on it, the leg vise and its screw at the front left. Front (vise side) = y 0 = the nose
#     ---------------------------------------------------------------------------------------------------------------------
def roubo10():
    g = Grid()
    L, D, H = 21, 7, 8                       # length, depth, the top's row (0.9 m to its upper face)
    walnut = (116, 76, 50)
    def wood(x, y, z, a='y'):
        s = y if a == 'y' else x // 2
        return shade(walnut, (0.9 + 0.12 * h3(s, 0, 0, 7)) * (0.96 + 0.06 * h3(x, y, z)))
    g.box(0, L - 1, 0, D - 1, H, H, lambda x, y, z: wood(x, y, z))
    for lx in (2, 18):
        for ly in (0, 5):
            g.box(lx, lx, ly, ly, 0, H - 1, lambda x, y, z: wood(x, y, z, 'x'))
    for ly in (0, 5):                                     # the long stretchers, low
        g.box(3, 17, ly, ly, 1, 1, lambda x, y, z: wood(x, y, z, 'x'))
    for lx in (2, 18):                                    # the end rails
        g.box(lx, lx, 1, 4, 1, 1, lambda x, y, z: wood(x, y, z, 'x'))
    for x in range(3, 18):                                # the shelf on them, a board every 3, a darker seam
        for y in range(0, 6):
            seam = (x - 3) % 3 == 2
            g.put(x, y, 2, shade(walnut, (0.74 if seam else 0.86 + 0.1 * h3((x - 3) // 3, 1, 1, 9)) * (0.97 + 0.04 * h3(x, y, 2))))
    g.box(1, 2, -1, -1, 0, H, lambda x, y, z: wood(x, y, z, 'x'))   # the leg vise's chop
    g.put(1, -2, 5, (30, 30, 33)), g.put(2, -2, 5, (30, 30, 33))   # its screw's hub
    for x in range(-1, 5):
        g.put(x, -3, 5, (44, 44, 48))                     # its handle bar
    for x in (4, 7, 10, 13, 16):                          # the dog holes along the front
        g.put(x, 1, H, (40, 26, 18))
    g.put(0, 1, H + 1, (60, 60, 66))                      # the planing stop's iron
    # THE BLUEPRINT, the middle: deep blue, a white bench drawn on it, its corners a lighter blue
    blue, ink, edge = (28, 68, 148), (226, 236, 248), (52, 96, 176)
    for x in range(7, 12):
        for y in range(2, 6):
            g.put(x, y, H + 1, edge if (x in (7, 11) and y in (2, 5)) else blue)
    for x in (8, 9, 10): g.put(x, 4, H + 1, ink)          # (the drawing: the top...
    g.put(8, 3, H + 1, ink), g.put(10, 3, H + 1, ink)     #  ...and its legs)
    # THE TOOLS AT THE GAME'S OWN SIZE (user 2026-11-29: "I need you to keep the size of the little tools"): workbench.vox's
    # hammer, red pliers and wrench, one tool voxel = one 10 cm voxel, laid flat on the top -- as big as they are in the game
    _, hammer = tool(5)
    _, pliers = tool(0)
    _, wrench = tool(3)
    lay(g, hammer, 1, 1, H + 1, scale=1, thick=1)
    lay(g, pliers, 13, 1, H + 1, scale=1, thick=1)
    lay(g, wrench, 16, 1, H + 1, scale=1, thick=1)
    # ...AND THE PENCIL AND THE SAW (user 2026-11-29: "bring in the pencil and the saw into bench.vox"), their own size too:
    # the pencil lying across the blueprint's front edge, on the paper; the saw (10 long) on the lower shelf -- the top
    # is full
    _, pencil = tool(1)
    _, saw = tool(4)
    lay(g, pencil, 7, 2, H + 2, scale=1, rot=True, thick=1)
    lay(g, saw, 5, 1, 3, scale=1, thick=1)
    return g


# ---------------------------------------------------------------------------------------------------------------------
# 2. THE RUSTIC BENCH: dark planks, iron corner caps, splayed legs with gold bands, a shelf rail, a leg vise block with its
#    iron screw, a sledgehammer on a sheet of parchment, a blue bench vise at the back corner, a copper hook
# ---------------------------------------------------------------------------------------------------------------------
def rustic():
    g = Grid()
    L, D, H, T = 44, 20, 24, 4
    dark = (112, 76, 50)
    def plank(x, y, z):
        p = y // 5
        seam = y % 5 == 4
        k = (0.72 if seam else 0.92 + 0.12 * h3(p, 0, 0, 5)) * (0.95 + 0.08 * h3(x, y, z))
        if h3(x // 5, p, z, 2) > 0.85: k *= 0.88
        return shade(dark, k)
    top0 = H - T
    g.box(0, L - 1, 0, D - 1, top0, H - 1, plank)
    iron = (118, 120, 126)
    for cx, cy in ((0, 0), (L - 4, 0), (0, D - 4), (L - 4, D - 4)):
        for x in range(cx, cx + 4):
            for y in range(cy, cy + 4):
                for z in range(top0 - 1, H):
                    edge = x in (0, L - 1) or y in (0, D - 1) or z in (H - 1, top0 - 1)
                    if edge and (x - cx in (0, 3) or y - cy in (0, 3) or z == H - 1):
                        g.put(x, y, z, shade(iron, 0.9 + 0.15 * h3(x, y, z, 4)))
    # the legs: 4 x 4, splayed out lengthwise and sideways as they go down
    legc = (92, 62, 40)
    gold = (206, 164, 70)
    for sx_, lx in ((-1, 6), (1, L - 10)):
        for sy_, ly in ((-1, 2), (1, D - 6)):
            for z in range(0, top0 - 1):
                f = (top0 - 1 - z) / (top0 - 1)
                ox, oy = int(round(sx_ * 3.5 * f)), int(round(sy_ * 2.5 * f))
                band = z in (5, 6, 14, 15)
                for x in range(lx + ox, lx + ox + 4):
                    for y in range(ly + oy, ly + oy + 4):
                        c = shade(gold, 0.9 + 0.2 * h3(x, y, z)) if band and z in (5, 14) else \
                            shade((70, 60, 52), 1.0) if band else shade(legc, 0.9 + 0.12 * h3(x, y, z, 6))
                        g.put(x, y, z, c)
    # the shelf rail along the front and a board across the middle, low
    g.box(6, L - 7, 1, 3, 8, 10, lambda x, y, z: plank(x, y + 2, z))
    g.box(9, L - 10, 4, D - 6, 8, 8, lambda x, y, z: plank(x, y, z))
    # the leg vise block at the left front, two dark holes in its face, an iron screw out to the left
    vb = (100, 68, 44)
    g.box(-4, 2, -2, 6, top0 - 4, H + 3, lambda x, y, z: shade(vb, 0.9 + 0.12 * h3(x, y, z, 8)))
    for hx in (-2, 1):
        for z in (H, H + 1):
            g.put(hx, -2, z, (28, 22, 18))
    g.box(-7, -5, 1, 3, top0 - 1, top0 + 1, lambda x, y, z: shade(iron, 0.7 + 0.2 * h3(x, y, z)))
    # the parchment, a sledgehammer lying on it
    for x in range(12, 28):
        for y in range(3, 14):
            edge = x in (12, 27) or y in (3, 13)
            g.put(x, y, H, shade((232, 214, 160), 0.9 if edge else 0.98 + 0.05 * h3(x, y, H)))
    for x in range(16, 21):
        for y in range(5, 10):
            for z in range(H + 1, H + 5):
                g.put(x, y, z, shade((52, 52, 56), 0.85 + 0.25 * h3(x, y, z, 1)))
    for t in range(0, 13):
        x, y = 21 + t, 7 + t // 3
        for dz in (H + 1, H + 2):
            for dy in (0, 1):
                g.put(x, y + dy, dz, shade((160, 38, 36), 0.85 + 0.2 * h3(x, y, dz)))
    # the blue vise at the back right corner: its body, its jaw, the orange plate, the screw bar
    blue = (96, 148, 212)
    g.box(L - 10, L - 4, D - 6, D - 2, H, H + 3, lambda x, y, z: shade(blue, 0.85 + 0.2 * h3(x, y, z, 11)))
    g.box(L - 10, L - 4, D - 6, D - 3, H + 4, H + 6, lambda x, y, z: shade(blue, 1.0 + 0.1 * h3(x, y, z, 12)))
    g.box(L - 11, L - 3, D - 7, D - 6, H + 4, H + 4, lambda x, y, z: (214, 118, 58))
    g.box(L - 3, L + 1, D - 4, D - 4, H + 2, H + 2, lambda x, y, z: shade(blue, 0.8))
    # a copper hook near the front right
    for (x, y) in ((L - 9, 3), (L - 8, 2), (L - 7, 2), (L - 6, 3), (L - 6, 4), (L - 5, 5), (L - 4, 5)):
        g.put(x, y, H, (186, 108, 64))
    return g


# ---------------------------------------------------------------------------------------------------------------------
def write_vox(g, path):
    xs = [k[0] for k in g.v]; ys = [k[1] for k in g.v]; zs = [k[2] for k in g.v]
    x0, y0, z0 = min(xs), min(ys), min(zs)
    sx, sy, sz = max(xs) - x0 + 1, max(ys) - y0 + 1, max(zs) - z0 + 1
    # the palette: the colours quantised (4 a channel) until they fit 255
    q = 4
    while True:
        keyed = {k: tuple((c // q) * q for c in rgb) for k, rgb in g.v.items()}
        cols = sorted(set(keyed.values()))
        if len(cols) <= 255: break
        q += 2
    idx = {c: i + 1 for i, c in enumerate(cols)}
    xyzi = b''.join(struct.pack('<BBBB', x - x0, (sy - 1) - (y - y0), z - z0, idx[keyed[(x, y, z)]]) for (x, y, z) in g.v)
    pal = b''.join(struct.pack('<BBBB', *c, 255) for c in cols) + b'\x00\x00\x00\xff' * (256 - len(cols))
    def chunk(cid, content, children=b''):
        return cid + struct.pack('<II', len(content), len(children)) + content + children
    body = chunk(b'SIZE', struct.pack('<III', sx, sy, sz)) + chunk(b'XYZI', struct.pack('<I', len(g.v)) + xyzi) + chunk(b'RGBA', pal)
    open(path, 'wb').write(b'VOX ' + struct.pack('<I', 150) + chunk(b'MAIN', b'', body))
    return (sx, sy, sz), len(g.v), len(cols)


def render(g, path, az=-38.0, el=26.0, W=1800, Hh=1350, bg=((22, 22, 24), (58, 58, 62))):
    """a 3/4 view: each voxel's visible faces, far to near, lit from the upper front left, a little ambient occlusion, a soft
    shadow on a dark floor; drawn at 2x and brought down for smooth edges"""
    S = 2
    a, e = math.radians(az), math.radians(el)
    v = np.array([math.sin(a) * math.cos(e), -math.cos(a) * math.cos(e), math.sin(e)])   # (to the camera)
    r = np.array([math.cos(a), math.sin(a), 0.0])
    u = np.cross(v, r); u /= np.linalg.norm(u)
    if u[2] < 0: u = -u
    light = np.array([-0.45, -0.6, 0.85]); light /= np.linalg.norm(light)
    occ = g.v
    pts = np.array(list(occ.keys()), float)
    cen = (pts.min(0) + pts.max(0)) / 2
    proj = lambda p: (float(np.dot(p - cen, r)), float(-np.dot(p - cen, u)))
    corners = [proj(np.array(c, float)) for c in [(pts[:, 0].min(), pts[:, 1].min(), pts[:, 2].min()), (pts[:, 0].max() + 1, pts[:, 1].max() + 1, pts[:, 2].max() + 1)]]
    span = max(abs(pts[:, 0].max() - pts[:, 0].min()), abs(pts[:, 1].max() - pts[:, 1].min()), abs(pts[:, 2].max() - pts[:, 2].min())) + 2
    sc = 0.78 * min(W, Hh) * S / span * 1.15
    ox, oy = W * S / 2, Hh * S / 2 + 0.06 * Hh * S
    img = Image.new('RGB', (W * S, Hh * S), bg[0])
    dr = ImageDraw.Draw(img)
    for yy in range(Hh * S):   # (a soft gradient: lighter at the floor's horizon)
        t = yy / (Hh * S)
        c = tuple(int(bg[0][i] + (bg[1][i] - bg[0][i]) * max(0.0, 1 - abs(t - 0.62) * 2.2)) for i in range(3))
        dr.line([(0, yy), (W * S, yy)], fill=c)
    zmin = pts[:, 2].min()
    # the shadow: every voxel's floor print, offset away from the light, blurred
    sh = Image.new('L', img.size, 0)
    sd = ImageDraw.Draw(sh)
    for (x, y, z) in occ:
        off = (z - zmin) * 0.35
        quad = [(x + off * 0.5, y + off * 0.7), (x + 1 + off * 0.5, y + off * 0.7), (x + 1 + off * 0.5, y + 1 + off * 0.7), (x + off * 0.5, y + 1 + off * 0.7)]
        poly = []
        for qx, qy in quad:
            X, Y = proj(np.array([qx, qy, zmin]))
            poly.append((ox + X * sc, oy + Y * sc))
        sd.polygon(poly, fill=150)
    sh = sh.filter(ImageFilter.GaussianBlur(14 * S))
    img = Image.composite(Image.new('RGB', img.size, (8, 8, 9)), img, sh.point(lambda p: int(p * 0.75)))
    dr = ImageDraw.Draw(img)
    faces = []
    N = [((1, 0, 0), [(1, 0, 0), (1, 1, 0), (1, 1, 1), (1, 0, 1)]), ((-1, 0, 0), [(0, 0, 0), (0, 0, 1), (0, 1, 1), (0, 1, 0)]),
         ((0, 1, 0), [(0, 1, 0), (0, 1, 1), (1, 1, 1), (1, 1, 0)]), ((0, -1, 0), [(0, 0, 0), (1, 0, 0), (1, 0, 1), (0, 0, 1)]),
         ((0, 0, 1), [(0, 0, 1), (1, 0, 1), (1, 1, 1), (0, 1, 1)]), ((0, 0, -1), [(0, 0, 0), (0, 1, 0), (1, 1, 0), (1, 0, 0)])]
    for (x, y, z), rgb in occ.items():
        for n, quad in N:
            if (x + n[0], y + n[1], z + n[2]) in occ: continue
            nn = np.array(n, float)
            if np.dot(nn, v) <= 0: continue
            # ambient occlusion: the face's 8 neighbours one step out along its normal
            t1 = [i for i in range(3) if n[i] == 0]
            ao = 0
            for da in (-1, 0, 1):
                for db in (-1, 0, 1):
                    if da == db == 0: continue
                    p = [x + n[0], y + n[1], z + n[2]]
                    p[t1[0]] += da; p[t1[1]] += db
                    ao += tuple(p) in occ
            k = (0.42 + 0.58 * max(0.0, float(np.dot(nn, light)))) * (1.0 - 0.045 * ao)
            if n[2] == 1: k *= 1.06
            c = shade(rgb, k)
            poly = []
            for qx, qy, qz in quad:
                X, Y = proj(np.array([x + qx, y + qy, z + qz], float))
                poly.append((ox + X * sc, oy + Y * sc))
            depth = float(np.dot(np.array([x + 0.5, y + 0.5, z + 0.5]) + 0.5 * nn, v))
            faces.append((depth, poly, c))
    faces.sort(key=lambda f: f[0])
    for _, poly, c in faces:
        dr.polygon(poly, fill=c, outline=shade(c, 0.93))
    img = img.resize((W, Hh), Image.LANCZOS)
    img.save(path)


if __name__ == '__main__':
    os.makedirs(OUT, exist_ok=True)
    for name, make, az in (('roubo_bench', roubo, -34.0),):   # (the rustic bench: not made -- user 2026-11-29)
        g = make()
        dims, n, ncol = write_vox(g, OUT + name + '.vox')
        render(g, OUT + name + '_preview.png', az=az)
        print('%s: %s voxels %s, %d colours -> %s.vox + _preview.png' % (name, n, dims, ncol, OUT + name))
    # (the game's: 10 cm voxels -- /bench)
    g = roubo10()
    # (NOT into the game any more: game/assets/decoration/bench.vox is the user's own edit since 2026-11-29 -- never overwrite it)
    dims, n, ncol = write_vox(g, OUT + 'bench_10cm.vox')
    render(g, OUT + 'bench_10cm_preview.png', az=-34.0)
    print('bench (10 cm): %s voxels %s, %d colours -> %sbench_10cm.vox' % (n, dims, ncol, OUT))
