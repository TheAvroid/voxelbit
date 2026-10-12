"""bake_amanita.py -- the fly agarics from a REAL SCAN, voxelised at 10 cm.

(user 2026-10-11: "find me some high quality red mushrooms on the internet to use
in our world" -> "check the desktop for the file. I want you to voxelize it and
spread it around the pine forest" + "make sure it obeys foilage sway".)

SOURCE (source/amanita-salt-point, Sketchfab, CC-BY -- see CREDITS.txt beside the
output): "Amanita Muscaria" by diffdaff, a RealityCapture photogrammetry scan of a
group of fly agarics at Salt Point State Park, California -- 5.2 M triangles, one
8192 texture, centimetres. The North American fly agaric (var. flavivolvata), the
one that fruits under the Sierra's conifers round Tahoe.

A NAMED EXCEPTION to the one generation rule (as the red fox is): the user asked
for this scan. plantgen's grown fly agaric stays behind V2_MUSHROOM_GEN=1.

  python tools/bake_amanita.py parse     OBJ -> amanita.npz (once, a few minutes)
  python tools/bake_amanita.py preview   orthographic views of the scan -> recordings/
  python tools/bake_amanita.py bake      the mushrooms -> game/assets/foilage/amanita/
"""
import os
import sys
import time

import numpy as np

SRC = 'C:/voxelbit/source/amanita-salt-point'
OBJ = SRC + '/obj/Amanitas_OBJ/Amanitas_3_Model_2.obj'
TEX = SRC + '/textures/Amanitas_3_Model_2_u0_v0.png'
NPZ = SRC + '/amanita.npz'


def parse():
    t0 = time.time()
    with open(OBJ, 'rb') as f:
        data = f.read()
    lines = data.split(b'\n')
    del data
    v = [ln[2:] for ln in lines if ln.startswith(b'v ')]
    vt = [ln[3:] for ln in lines if ln.startswith(b'vt ')]
    fc = [ln[2:] for ln in lines if ln.startswith(b'f ')]
    del lines
    V = np.array(b' '.join(v).split(), dtype=np.float64).reshape(-1, 3).astype(np.float32)
    del v
    VT = np.array(b' '.join(vt).split(), dtype=np.float32).reshape(-1, 2)
    del vt
    F = np.array(b' '.join(fc).replace(b'/', b' ').split(), dtype=np.int64).reshape(-1, 9)
    del fc
    FV = (F[:, 0::3] - 1).astype(np.int32)
    FT = (F[:, 1::3] - 1).astype(np.int32)
    np.savez(NPZ, V=V, VT=VT, FV=FV, FT=FT)
    print('parsed %d verts, %d uvs, %d faces in %.0f s' % (len(V), len(VT), len(FV), time.time() - t0))
    print('bounds (cm)', V.min(0), V.max(0))


def load():
    d = np.load(NPZ)
    return d['V'], d['VT'], d['FV'], d['FT']


def texture():
    from PIL import Image
    Image.MAX_IMAGE_PIXELS = None
    return np.asarray(Image.open(TEX).convert('RGB'))


def surface(V, VT, FV, FT, tex, per=1):
    """Points on the surface with their texture colours: each face's centroid, plus
    `per`-1 random barycentric points more (a dense cloud for the voxeliser)."""
    rng = np.random.default_rng(7)
    pts, cols = [], []
    H, W = tex.shape[:2]
    for k in range(per):
        if k == 0:
            w = np.full((len(FV), 3), 1.0 / 3.0, np.float32)
        else:
            a = rng.random((len(FV), 2), dtype=np.float32)
            flip = a.sum(1) > 1
            a[flip] = 1 - a[flip]
            w = np.column_stack([1 - a[:, 0] - a[:, 1], a[:, 0], a[:, 1]])
        p = (V[FV[:, 0]] * w[:, :1] + V[FV[:, 1]] * w[:, 1:2] + V[FV[:, 2]] * w[:, 2:])
        uv = (VT[FT[:, 0]] * w[:, :1] + VT[FT[:, 1]] * w[:, 1:2] + VT[FT[:, 2]] * w[:, 2:])
        u = np.clip((uv[:, 0] * W).astype(np.int32), 0, W - 1)
        v = np.clip(((1 - uv[:, 1]) * H).astype(np.int32), 0, H - 1)
        pts.append(p)
        cols.append(tex[v, u])
    return np.concatenate(pts), np.concatenate(cols)


def next_recording(name):
    rec = 'C:/voxelbit/recordings'
    n = 0
    for f in os.listdir(rec):
        head = f.split('_', 1)[0]
        if head.isdigit():
            n = max(n, int(head))
    return '%s/%d_%s.png' % (rec, n + 1, name)


def ortho(P, C, ax_u, ax_v, ax_d, res, toward_plus):
    """An orthographic splat: the nearest point to the viewer wins each pixel."""
    lo, hi = P.min(0), P.max(0)
    span = max(hi[ax_u] - lo[ax_u], hi[ax_v] - lo[ax_v])
    iu = ((P[:, ax_u] - lo[ax_u]) / span * (res - 1)).astype(np.int64)
    iv = ((hi[ax_v] - P[:, ax_v]) / span * (res - 1)).astype(np.int64)
    d = P[:, ax_d] if toward_plus else -P[:, ax_d]
    order = np.argsort(d)   # far first, near last overwrites
    img = np.full((res, res, 3), 40, np.uint8)
    img[iv[order], iu[order]] = C[order]
    return img


def preview():
    from PIL import Image
    V, VT, FV, FT = load()
    tex = texture()
    P, C = surface(V, VT, FV, FT, tex, per=1)
    top = ortho(P, C, 0, 1, 2, 1400, True)      # looking down z
    side = ortho(P, C, 0, 2, 1, 1400, False)    # looking along +y
    side2 = ortho(P, C, 1, 2, 0, 1400, True)    # looking along -x
    out = next_recording('amanita_scan_views')
    Image.fromarray(np.concatenate([top, side, side2], axis=1)).save(out)
    print(out)


# -- THE BAKE ------------------------------------------------------------------
# The scan holds THREE fly agarics on a patch of floor -- a red BUTTON, a MATURE
# orange-scarlet plate, and a big OLD one still wearing its warts: plantgen's three
# ages exactly. Each goes into its slot's box WIDTH (8, 12, 23 voxels -- the boxes the
# scatter and the life code were tuned against), its height whatever the scan says.
OUT = 'C:/voxelbit/game/assets/foilage/amanita'
WIDTH = [8, 12, 23]          # button, mature, old: the cap's width in 10 cm voxels
COLOURS = [6, 8, 12]         # the palette each wears (k-means of its voxels)
CAP_HUE_SHIFT = [0.0, 10.0, 8.0]   # degrees toward red: the flat caps to the button's hue (~7)
CAP_SAT = [0.0, 0.14, 0.17]        # ...and its saturation (~0.84)


def hsv(C):
    c = C.astype(np.float32) / 255.0
    mx, mn = c.max(1), c.min(1)
    s = np.where(mx > 0, (mx - mn) / np.maximum(mx, 1e-6), 0)
    return c, mx, s


def classes(C):
    """0 floor, 1 cap (red / orange), 2 white (stem, gills, warts)."""
    c, mx, s = hsv(C)
    r, g, b = c[:, 0], c[:, 1], c[:, 2]
    red = (r > 0.45) & (r > 1.35 * g) & (r > 1.5 * b) & (s > 0.45)
    white = (mx > 0.55) & (s < 0.32) & ~red
    k = np.zeros(len(C), np.uint8)
    k[red] = 1
    k[white] = 2
    return k


def components(mask2d):
    """4-connected components of a small 2D bool grid -> label grid (0 = none)."""
    lab = np.zeros(mask2d.shape, np.int32)
    n = 0
    for (i, j) in zip(*np.nonzero(mask2d)):
        if lab[i, j]:
            continue
        n += 1
        st = [(i, j)]
        lab[i, j] = n
        while st:
            a, b = st.pop()
            for da, db in ((1, 0), (-1, 0), (0, 1), (0, -1)):
                p, q = a + da, b + db
                if 0 <= p < mask2d.shape[0] and 0 <= q < mask2d.shape[1] and mask2d[p, q] and not lab[p, q]:
                    lab[p, q] = n
                    st.append((p, q))
    return lab, n


def solidify(occ):
    """Everything the outside air cannot reach is inside: filled."""
    from scipy import ndimage
    pad = np.pad(occ, 1)
    air = ndimage.label(~pad, structure=ndimage.generate_binary_structure(3, 1))[0]
    outside = air == air[0, 0, 0]
    return ~outside[1:-1, 1:-1, 1:-1]


def kmeans(X, k, it=30, seed=1):
    rng = np.random.default_rng(seed)
    Cn = X[rng.choice(len(X), size=min(k, len(X)), replace=False)].astype(np.float64)
    for _ in range(it):
        a = ((X[:, None, :] - Cn[None]) ** 2).sum(-1).argmin(1)
        for j in range(len(Cn)):
            if (a == j).any():
                Cn[j] = X[a == j].mean(0)
    a = ((X[:, None, :] - Cn[None]) ** 2).sum(-1).argmin(1)
    return Cn, a


def write_vox(path, dims, idx, pal):
    """idx: uint8 grid (x, y, z), 0 empty, colour c at RGBA entry c-1."""
    import struct

    def chunk(cid, content, children=b''):
        return cid + struct.pack('<II', len(content), len(children)) + content + children
    xs, ys, zs = np.nonzero(idx)
    body = np.column_stack([xs, ys, zs, idx[xs, ys, zs]]).astype(np.uint8).tobytes()
    size = chunk(b'SIZE', struct.pack('<III', *dims))
    xyzi = chunk(b'XYZI', struct.pack('<I', len(xs)) + body)
    rgba = b''.join(struct.pack('<BBBB', *(list(pal[i]) + [255]) if i < len(pal) else (0, 0, 0, 255)) for i in range(256))
    os.makedirs(os.path.dirname(path), exist_ok=True)
    with open(path, 'wb') as f:
        f.write(b'VOX ' + struct.pack('<I', 150) + chunk(b'MAIN', b'', size + xyzi + chunk(b'RGBA', rgba)))


def bake():
    from PIL import Image
    t0 = time.time()
    V, VT, FV, FT = load()
    tex = texture()
    P, C = surface(V, VT, FV, FT, tex, per=6)
    K = classes(C)
    print('%d surface points (%.0f s): cap %d, white %d' % (len(P), time.time() - t0, (K == 1).sum(), (K == 2).sum()))
    # THE CAPS: the red points on a coarse plan grid, in connected pieces; the big three are the mushrooms
    lo, hi = P.min(0), P.max(0)
    G = 160
    cell = (hi[:2] - lo[:2]).max() / G
    red = P[K == 1]
    gi = ((red[:, :2] - lo[:2]) / cell).astype(np.int64).clip(0, G - 1)
    grid = np.zeros((G, G), np.int32)
    np.add.at(grid, (gi[:, 0], gi[:, 1]), 1)
    lab, n = components(grid > 20)
    caps = []
    for L in range(1, n + 1):
        sel = lab[gi[:, 0], gi[:, 1]] == L
        if sel.sum() < 2000:
            continue
        q = red[sel]
        cx, cy = np.median(q[:, 0]), np.median(q[:, 1])
        rad = np.percentile(np.hypot(q[:, 0] - cx, q[:, 1] - cy), 99)
        caps.append((2 * rad, cx, cy, rad))
    caps.sort()
    print('caps (diameter, x, y):', [(round(float(d)), round(float(x)), round(float(y))) for d, x, y, _ in caps])
    assert len(caps) == 3, 'expected three caps, found %d' % len(caps)
    sheets = []
    for age, (diam, cx, cy, rad) in enumerate(caps):
        d = np.hypot(P[:, 0] - cx, P[:, 1] - cy)
        # the ground line: the floor's points in a ring just past the cap
        ring = (d > 1.15 * rad) & (d < 1.6 * rad) & (K == 0)
        ground = np.percentile(P[ring, 2], 60)
        keep = (d < 1.08 * rad) & (P[:, 2] > ground) & ((K != 0) | (P[:, 2] > ground + 0.35 * rad))
        # ...the floor under a cap (grass, needles) is not the mushroom: off, unless it is up in the cap
        q, qc, qk = P[keep], C[keep], K[keep]
        s = diam / WIDTH[age]                      # one voxel, in scan units
        ox, oy = cx - 0.5 * WIDTH[age] * s, cy - 0.5 * WIDTH[age] * s
        ix = ((q[:, 0] - ox) / s).astype(np.int64)
        iy = ((q[:, 1] - oy) / s).astype(np.int64)
        iz = ((q[:, 2] - ground) / s).astype(np.int64)
        sx = sy = WIDTH[age]
        sz = int(iz.max()) + 1
        ok = (ix >= 0) & (ix < sx) & (iy >= 0) & (iy < sy)
        ix, iy, iz, qc, qk = ix[ok], iy[ok], iz[ok], qc[ok], qk[ok]
        flat = (ix * sy + iy) * sz + iz
        cnt = np.bincount(flat, minlength=sx * sy * sz)
        # a voxel needs a real share of the surface in it: strays (a hair of grass) drop out
        occ = (cnt >= max(30, int(0.02 * cnt.max()))).reshape(sx, sy, sz)
        # THE STEM MEETS THE CAP: a gap of up to 3 voxels in a column (the old one's stem top, thin
        # in the scan just under the cap) is closed, so nothing hangs
        for x in range(sx):
            for y in range(sy):
                zs = np.nonzero(occ[x, y])[0]
                for a, b in zip(zs[:-1], zs[1:]):
                    if 1 < b - a <= 4:
                        occ[x, y, a:b] = True
        # GRASS SPECKS round its foot go: the 26-connected bodies of fewer than 12 voxels
        from scipy import ndimage
        lb, nl = ndimage.label(occ, structure=np.ones((3, 3, 3)))
        sizes = np.bincount(lb.ravel())
        occ = (lb > 0) & (sizes[lb] >= 12)
        # ...and then ONE body: anything still apart from the biggest is dropped (nothing floats)
        lb, nl = ndimage.label(occ, structure=np.ones((3, 3, 3)))
        if nl > 1:
            print('   %d bodies, keeping the biggest (others %s)' % (nl, sorted(np.bincount(lb.ravel())[1:])[:-1]))
            occ = lb == (np.bincount(lb.ravel())[1:].argmax() + 1)
        solid = solidify(occ)
        # each surface voxel's colour: the majority class of its points, the mean of that class
        col = np.zeros((sx * sy * sz, 3))
        for cls in (0, 1, 2):
            m = qk == cls
            n_c = np.bincount(flat[m], minlength=sx * sy * sz)
            sums = np.stack([np.bincount(flat[m], weights=qc[m, j].astype(np.float64), minlength=sx * sy * sz) for j in range(3)], 1)
            if cls == 0:
                best_n = n_c.copy()
                col = sums / np.maximum(n_c, 1)[:, None]
            else:
                win = n_c > best_n * (0.6 if cls == 1 else 0.9)   # a cap's red wins a mixed voxel
                best_n = np.where(win, n_c, best_n)
                col[win] = (sums / np.maximum(n_c, 1)[:, None])[win]
        col = col.reshape(sx, sy, sz, 3)
        # THE SCAN'S LIGHT IS BAKED IN: the gills and the stem's shaded side are dark in the
        # photographs, and the floor's brown rubs off on the stem's foot. A fly agaric's stem and
        # gills are white -- so the stem (under the cap) and the cap's dark underside wear the
        # scan's own white, shaded a little by how dark the photograph was there.
        # ONE white for the three (the button's few white points are mostly the sky's glint, blue)
        stem_c = np.median(C[K == 2].astype(np.float64), 0)
        stem_c = stem_c * (228.0 / stem_c.max())   # the white in the light, not its shaded median
        rz = iz[qk == 1]
        cap_lo = int(np.percentile(rz, 8)) if len(rz) else sz
        lum = col.mean(-1) / max(stem_c.mean(), 1)
        shade = np.clip(0.80 + 0.25 * lum, 0.80, 1.0)[..., None]
        zz = np.arange(sz)[None, None, :]
        redish = (col[..., 0] > 1.3 * col[..., 1]) & (col[..., 0] > 110)
        stem = solid & (zz < cap_lo)
        col[stem] = (stem_c[None] * shade)[stem]
        # under the cap: a voxel that is not red, with cap above it in its column, is gill
        above_red = np.flip(np.maximum.accumulate(np.flip(solid & redish, 2), 2), 2)
        cap_above = np.zeros_like(above_red)
        cap_above[..., :-1] = above_red[..., 1:]
        gill = solid & (zz >= cap_lo) & ~redish & cap_above & (col.mean(-1) < 170)
        col[gill] = (stem_c[None] * 0.92 * shade)[gill]
        # ...and a dark voxel on the cap's top or rim (the floor's colour won it): the cap's red
        cap_c = np.median(qc[qk == 1].astype(np.float64), 0)
        rim = solid & (zz >= cap_lo) & ~redish & ~gill & (col.mean(-1) < 120)
        col[rim] = cap_c
        # THE FLAT CAPS RED, NOT ORANGE (user 2026-10-11: "can you make the flattop mushroom have a more
        # red color vs the orange"): the mature and old caps photographed at hue ~15-17 deg, saturation
        # ~0.7 -- sun-faded orange -- where the button is 7 deg, 0.84. Each cap voxel's hue is turned by
        # CAP_HUE_SHIFT toward the button's and its saturation raised by CAP_SAT; its own light and dark
        # (value) kept, so the warts' white and the cap's mottling stay.
        if CAP_HUE_SHIFT[age] or CAP_SAT[age]:
            capv = solid & (zz >= cap_lo) & (col[..., 0] > 1.3 * col[..., 1]) & (col[..., 0] > 110)
            c = col[capv] / 255.0
            mx, mn = c.max(1), c.min(1)
            h = np.zeros(len(c))
            d = np.maximum(mx - mn, 1e-6)
            r_, g_, b_ = c[:, 0], c[:, 1], c[:, 2]
            h = np.where(mx == r_, ((g_ - b_) / d) % 6, np.where(mx == g_, (b_ - r_) / d + 2, (r_ - g_) / d + 4)) * 60.0
            s_ = np.where(mx > 0, d / np.maximum(mx, 1e-6), 0)
            h = np.clip(h - CAP_HUE_SHIFT[age], 0.0, 359.0)
            s_ = np.clip(s_ + CAP_SAT[age], 0.0, 0.92)
            v_ = mx
            hp = h / 60.0
            x_ = v_ * s_ * (1 - np.abs(hp % 2 - 1))
            cc = v_ * s_
            z0 = np.zeros_like(cc)
            seg = hp.astype(int) % 6
            rgb = np.select([seg[:, None] == k for k in range(6)],
                            [np.stack(t, 1) for t in ((cc, x_, z0), (x_, cc, z0), (z0, cc, x_), (z0, x_, cc), (x_, z0, cc), (cc, z0, x_))])
            col[capv] = (rgb + (v_ - cc)[:, None]) * 255.0
        # inside voxels (filled, no points): the white flesh
        inner = solid & ~occ
        col[inner] = stem_c
        X = col[solid]
        pal, a = kmeans(X, COLOURS[age])
        idx = np.zeros((sx, sy, sz), np.uint8)
        idx[solid] = (a + 1).astype(np.uint8)
        name = ['button', 'mature', 'old'][age]
        path = '%s/amanita_%d.vox' % (OUT, age)
        write_vox(path, (sx, sy, sz), idx, [tuple(int(round(v)) for v in c) for c in pal])
        print('%-7s %2d x %2d x %2d  %5d voxels  %2d colours  (ground %.0f, voxel %.1f units)  -> %s'
              % (name, sx, sy, sz, int(solid.sum()), len(pal), ground, s, path))
        # a contact sheet: front and top, each voxel a 12 px square
        z = 12
        front = np.full((sz * z, sx * z, 3), 40, np.uint8)
        top = np.full((sy * z, sx * z, 3), 40, np.uint8)
        for x in range(sx):
            for zz in range(sz):
                ys = np.nonzero(idx[x, :, zz])[0]
                if len(ys):
                    front[(sz - 1 - zz) * z:(sz - zz) * z, x * z:(x + 1) * z] = pal[idx[x, ys[0], zz] - 1]
            for y in range(sy):
                zs = np.nonzero(idx[x, y, :])[0]
                if len(zs):
                    top[(sy - 1 - y) * z:(sy - y) * z, x * z:(x + 1) * z] = pal[idx[x, y, zs[-1]] - 1]
        h = max(front.shape[0], top.shape[0])
        pad = lambda im: np.pad(im, ((0, h - im.shape[0]), (0, 12), (0, 0)), constant_values=40)
        sheets.append(np.concatenate([pad(front), pad(top)], 1))
    h = max(s.shape[0] for s in sheets)
    sheet = np.concatenate([np.pad(s, ((0, h - s.shape[0]), (0, 24), (0, 0)), constant_values=40) for s in sheets], 1)
    out = next_recording('amanita_voxels')
    Image.fromarray(sheet).save(out)
    print(out, '%.0f s' % (time.time() - t0))


if __name__ == '__main__':
    cmd = sys.argv[1] if len(sys.argv) > 1 else 'bake'
    if cmd == 'parse':
        parse()
    elif cmd == 'preview':
        preview()
    elif cmd == 'bake':
        bake()
