"""rat_paint.py -- THE RAT'S PARTS, PAINTED (user 2026-11-22, the WildMesh rat after the carve: "just looks like a blob").
At 10 cm the bake's noisy brown runs head to tail and the eye finds no rat in it. A rat is read by its PARTS, so each
frame is repainted by where its voxels are, the head at the -y end (bake_animals faces every animal -y):
  * the COAT in clean bands, not the texture's speckle: a dark brown back, mid-brown flanks, a cream belly;
  * the TAIL pink-grey -- the thin run behind the body (a row of the length with few voxels, past the body's middle);
  * the FEET pink -- the lowest row, under the body;
  * the EARS pink -- the head's top voxels;
  * the NOSE pink -- the frontmost voxels.
The palette's last free entries take the new colours. No eyes (the standing rule: none painted unless asked).

  python rat_paint.py <life dir> [--dry]
"""
import argparse, collections, glob, os, struct

COAT_BACK, COAT_SIDE, COAT_SIDE2, BELLY = (86, 68, 56), (104, 84, 69), (92, 74, 61), (196, 182, 160)
TAIL, FEET, EAR, NOSE = (196, 148, 140), (214, 160, 150), (206, 140, 140), (226, 140, 146)
# (THE FUR'S OWN TEXTURE BACK -- user 2026-11-22: "ADD A BIT MORE texture to the mouse... the colors are flat,, especially
#  at the top part": each coat band in five shades, the voxel's shade picked by how light the bake's own texture was there
#  -- the texture rides the body, so the fur's grain holds still as it moves; a random grain would crawl frame to frame)
SHADES = [0.76, 0.88, 1.0, 1.12, 1.24]
BANDS = [COAT_BACK, COAT_SIDE, COAT_SIDE2, BELLY]
def shade(col, f): return tuple(max(0, min(255, int(round(c * f)))) for c in col)
MUZZLE, MUZZLE2 = (132, 112, 96), (120, 101, 86)   # (the snout before the eyes: a lighter grey-brown, as a rat's)
EYE = (14, 12, 12)
# THE HEAD'S SHAPES' SCALE (user 2026-11-22: "shrink the size of the current mouse... its too big when compared to the other
# rodents" -- the bake went from withers 0.42 to 0.25 m): the skull, snout, eyes' spot and the ears' places, in voxels, x HK;
# a little over the body's own 0.6, as a small animal's head is the bigger share of it. The ears' disc keeps its size (2 x 2)
HK = 0.8
NEW = [shade(b, f) for b in BANDS for f in SHADES] + [TAIL, FEET, EAR, NOSE, MUZZLE, MUZZLE2, EYE]

def chunks(d):
    out = []
    def walk(i, end):
        while i < end:
            cid = d[i:i+4]; n, m = struct.unpack('<ii', d[i+4:i+12]); out.append((cid, i, n))
            i2 = i + 12 + n
            if cid == b'MAIN': walk(i2, i2 + m); i2 += m
            i = i2
    walk(8, len(d)); return out

def paint(path, dry):
    d = bytearray(open(path, 'rb').read())
    cs = chunks(d)
    xyzi = [(i, n) for cid, i, n in cs if cid == b'XYZI']
    rgba = [(i, n) for cid, i, n in cs if cid == b'RGBA']
    if len(xyzi) != 1 or len(rgba) != 1: return 'skipped'
    o = xyzi[0][0] + 12
    k = struct.unpack('<i', d[o:o+4])[0]
    vox = {}
    for j in range(k):
        x, y, z, c = d[o+4+4*j:o+8+4*j]; vox[(x, y, z)] = j
    # the new colours on the palette's last unused entries (index = entry + 1)
    used = set(d[o+4+4*j+3] for j in range(k))
    po = rgba[0][0] + 12
    free = [e for e in range(255, 0, -1) if e not in used][:len(NEW)]
    if len(free) < len(NEW): return 'no room in the palette'
    idx = {}
    for col, e in zip(NEW, free):
        d[po + 4*(e-1):po + 4*(e-1) + 4] = bytes((col[0], col[1], col[2], 255)); idx[col] = e
    # the body's measure: rows along y (length), the solid count in each
    rows = collections.Counter(y for (x, y, z) in vox)
    ys = sorted(rows); y0, y1 = ys[0], ys[-1]
    zmax_all = max(z for (x, y, z) in vox)
    big = max(rows.values())
    # the body: rows with at least a third of the fattest row; the tail: thin rows past the body's last fat row
    fat = [y for y in ys if rows[y] >= big / 3.0]
    bodyEnd = max(fat); headEnd = y0 + max(2, int(round(0.28 * (bodyEnd - y0))))
    xs = [x for (x, y, z) in vox]; xmid = 0.5 * (min(xs) + max(xs))
    # THE BAKE'S OWN PARTS KEPT (spec markColour / headFeatures -- the eyes, the nose, the ears ride the head bone, steady
    # frame to frame; user 2026-11-22: "the nose and ears need to be more steady"): never repainted here
    pal = [tuple(d[po + 4*i:po + 4*i + 3]) for i in range(256)]
    KEEP = {(14, 12, 12), (226, 140, 146), (206, 140, 140), (196, 148, 140)}   # (eyes, nose, ears -- the ears the tail's pink since 11-22)
    # THE HEAD PAINTED AS A HEAD (user 2026-11-22: "the head looks terrible... it looks flat"): a slice along the body cuts
    # ACROSS the face of a rat sitting up, so the bands put belly cream on the lower half of its head -- a flat pale plate.
    # Within 2.5 voxels of the eyes' middle: the dark coat at and over the eyes' row, the flank's brown under it, no cream
    eyes = [p for p, j in vox.items() if pal[d[o+4+4*j+3] - 1] == (14, 12, 12)]
    em = [sum(p[i] for p in eyes) / len(eyes) for i in range(3)] if eyes else None
    # THE SNOUT TAPERS (user 2026-11-22: "can you refine the head of the mouse a bit more" -- the face was as wide and tall
    # at the nose as at the eyes, a box): along each frame's own line from the eyes' middle to the nose (the bake's steady
    # marks -- so it points the way the head does, walking or sitting up), the voxels in front of the eyes are kept only
    # within a radius narrowing from 1.9 by the eyes to 0.9 at the nose -- the rest go; what stays is the muzzle's lighter
    # grey-brown
    dropHead, muzzle = set(), set()
    noseV = [p for p, j in vox.items() if pal[d[o+4+4*j+3] - 1] == (226, 140, 146)]
    if em is not None and noseV:
        nm = [sum(p[i] for p in noseV) / len(noseV) for i in range(3)]
        fv = [nm[i] - em[i] for i in range(3)]
        L = max(1e-3, sum(c * c for c in fv) ** 0.5)
        fv = [c / L for c in fv]
        for p, j in vox.items():
            if pal[d[o+4+4*j+3] - 1] in KEEP:
                continue
            v = [p[i] - em[i] for i in range(3)]
            t = sum(v[i] * fv[i] for i in range(3))
            if t <= 0.6 or t > L + 0.5 or sum(c * c for c in v) > 4.5 ** 2:
                continue
            r = sum((v[i] - t * fv[i]) ** 2 for i in range(3)) ** 0.5
            allow = 1.9 - 1.0 * min(1.0, (t - 0.6) / max(0.1, L - 0.6))
            (dropHead if r > allow + 0.01 else muzzle).add(p)
        # ...AND THE CRANIUM ROUNDED (user 2026-11-22: "can you carve out the head a bit more... its blocky"): behind the snout,
        # within the head, a voxel over the eyes' line and more than 2.2 off it goes -- the box's upper corners
        for p, j in vox.items():
            if pal[d[o+4+4*j+3] - 1] in KEEP or p in muzzle or p in dropHead:
                continue
            v = [p[i] - em[i] for i in range(3)]
            if sum(c * c for c in v) > 4.5 ** 2:
                continue
            t = sum(v[i] * fv[i] for i in range(3))
            if t > 0.6 or t < -3.0:
                continue
            r = sum((v[i] - t * fv[i]) ** 2 for i in range(3)) ** 0.5
            near = sum(c * c for c in v) <= 3.0 ** 2   # (the jaw's corners only close in: the neck stays joined)
            if (r > 1.9 and v[2] > 0.3) or (near and r > 2.0 and v[2] < -0.5):
                dropHead.add(p)
    # THE TAIL BY ITS CLUMPS, NOT ITS ROWS (user 2026-11-22, the rat made smaller: a row's count could not tell a tail's fat
    # root or a slice through a haunch from the thin tail): behind the body, each voxel's clump in its own slice (8-connected in
    # x and z) -- 1 or 2 voxels is tail, more is the body
    tailClump = {}
    for yy in range(bodyEnd - 1, y1 + 1):
        pts = {(x_, z_) for (x_, y_, z_) in vox if y_ == yy}
        while pts:
            stack = [pts.pop()]; comp = [stack[0]]
            while stack:
                cx_, cz_ = stack.pop()
                for dx_ in (-1, 0, 1):
                    for dz_ in (-1, 0, 1):
                        q_ = (cx_ + dx_, cz_ + dz_)
                        if q_ in pts: pts.discard(q_); stack.append(q_); comp.append(q_)
            for (x_, z_) in comp: tailClump[(x_, yy, z_)] = len(comp)
    out = {}
    for (x, y, z), j in vox.items():
        if (x, y, z) in dropHead:
            out[j] = None
            continue
        if (x, y, z) in muzzle:
            out[j] = MUZZLE if (x + y + z) % 2 else MUZZLE2
            continue
        if pal[d[o+4+4*j+3] - 1] in KEEP:
            continue
        if em is not None and (x - em[0]) ** 2 + (y - em[1]) ** 2 + (z - em[2]) ** 2 <= 2.5 ** 2:
            out[j] = COAT_BACK if z >= em[2] else (COAT_SIDE if (x + y + z) % 3 else COAT_SIDE2)
            continue
        if y > bodyEnd - 1 and tailClump.get((x, y, z), 99) <= 2:   # (a thin clump behind the body -- see tailClump)
            out[j] = TAIL; continue
        col_top = max(zz for (xx, yy, zz) in vox if xx == x and yy == y)
        zs_here = [zz for (xx, yy, zz) in vox if yy == y]
        lo, hi = min(zs_here), max(zs_here)
        h = (z - lo) / max(1, hi - lo)   # 0 the belly's floor .. 1 the back's top, in this slice
        if z == 0 and y <= bodyEnd:
            # (FOUR PAWS, NOT A SLED: the bottom row pink only under the forelegs and the hind legs; between them it goes, so
            #  the belly stands a voxel off the ground on its legs)
            L = max(1, bodyEnd - y0)
            fore = y0 + 0.18 * L <= y <= y0 + 0.38 * L
            hind = bodyEnd - 0.30 * L <= y <= bodyEnd - 0.04 * L
            if fore or hind: out[j] = FEET
            else: out[j] = None
            continue
        # (the nose and the ears are the bake's now -- headFeatures; the guesses here jumped frame to frame)
        if h >= 0.72:
            out[j] = COAT_BACK
        elif h <= 0.28:
            out[j] = BELLY
        else:
            out[j] = COAT_SIDE if (x + y + z) % 3 else COAT_SIDE2
    # THE HEAD, REBUILT (user 2026-11-22: "I want you to redo the ears and head.... keep refining it... the body is fine"):
    # the baked head trimmed and patched stayed a lumpy box. Now, each frame, the head's own frame -- forward from the eyes'
    # middle to the nose (the bake's steady marks), up the world's up square to it, side across -- and in it a rat's head
    # drawn from shapes: a rounded skull behind the eyes, a snout tapering from the cheeks to the nose; black eyes on the
    # skull's sides, level; the pink nose at the tip; two round ears in the tail's pink standing on the crown, facing
    # forward, a gap between. Its colours by place in that frame (the grain hashed in it, so it rides the head): dark over
    # the crown, brown on the cheeks, the lighter muzzle, a cream chin. The neck and the body behind and under are untouched
    added = {}
    sizes = [struct.unpack('<iii', bytes(d[i+12:i+24])) for cid, i, n2 in cs if cid == b'SIZE']
    if em is not None and noseV and sizes:
        SX, SY, SZ = sizes[0]
        nmh = [sum(p[i] for p in noseV) / len(noseV) for i in range(3)]
        Lh = max(1.0, sum((nmh[i] - em[i]) ** 2 for i in range(3)) ** 0.5)   # (the head's length, eyes to nose -- not L: the paws reuse it)
        fv = [(nmh[i] - em[i]) / Lh for i in range(3)]
        dot = lambda a_, b_: a_[0] * b_[0] + a_[1] * b_[1] + a_[2] * b_[2]
        upw = [0.0, 0.0, 1.0]
        uu = [upw[i] - dot(upw, fv) * fv[i] for i in range(3)]
        ul = dot(uu, uu) ** 0.5
        if ul < 0.2:   # (looking straight up or down: its up from the body's length instead)
            uu = [0.0, -1.0, 0.0]; ul = 1.0
        uu = [c / ul for c in uu]
        sv = [fv[1] * uu[2] - fv[2] * uu[1], fv[2] * uu[0] - fv[0] * uu[2], fv[0] * uu[1] - fv[1] * uu[0]]
        def loc(p):
            v = [p[i] - em[i] for i in range(3)]
            return dot(v, fv), dot(v, sv), dot(v, uu)
        def skull(t, sd, u):
            return ((t + 0.7 * HK) / (2.0 * HK)) ** 2 + (sd / max(1.1, 1.55 * HK)) ** 2 + ((u - 0.25 * HK) / max(1.0, 1.45 * HK)) ** 2 <= 1.0
        def snout(t, sd, u):
            if not (-0.2 <= t <= Lh + 0.3):
                return False
            f = (t + 0.2) / (Lh + 0.5)
            rad, cu = max(0.55, 1.25 * HK - 0.7 * HK * f), -0.3 * HK * f
            return sd * sd + (u - cu) ** 2 <= rad * rad
        def ear(t, sd, u):
            for sg in (1.0, -1.0):
                if sg * sd >= 1.0 and abs(t + 1.35 * HK) <= 0.55 and (sd - sg * max(1.5, 1.65 * HK)) ** 2 + (u - 1.9 * HK) ** 2 <= 1.05 ** 2:
                    return True
            return False
        def zone(t, sd, u):   # (what is rebuilt: the head's box -- not the neck behind it, not the chest under it)
            return -2.6 * HK <= t <= Lh + 0.9 and abs(sd) <= 2.9 and -1.3 * HK <= u <= 3.4
        def hcol(p, t, sd, u):
            if ear(t, sd, u):
                return TAIL
            g = SHADES[int(abs(hash((round(t * 2), round(sd * 2), round(u * 2)))) % 5)]
            # (the snout's underside is muzzle, not chin -- user 2026-11-22: "its still there": a pale chin voxel under the
            #  pink nose read as something in its mouth)
            if t > 0.25:
                return MUZZLE if round(t + sd + u) % 2 else MUZZLE2
            if u < -0.75:
                return shade(BELLY, g)
            if u > 0.55:
                return shade(COAT_BACK, g)
            return shade(COAT_SIDE, g)
        head = {}
        for p, j in vox.items():
            t, sd, u = loc(p)
            # (NOTHING HANGING UNDER THE SNOUT -- user 2026-11-22: "can you remove this voxel from the mouses mouth: when its
            #  running": the bake's chin and jaw, under the snout's lower edge in front of the eyes, outside the zone when the
            #  head points down -- they go; a paw reaching forward under it, never)
            # (...AND NOTHING PAST THE NOSE: a foreleg stretched out ahead of a head pointing down, running, met the face
            #  there -- within 2.5 of the tip, off the ground, it goes)
            if t > Lh + 0.4 and p[2] > 0 and out.get(j) != FEET and sum((p[i] - nmh[i]) ** 2 for i in range(3)) <= 2.5 ** 2:
                out[j] = None
                continue
            if 0.6 < t <= Lh + 1.5 and abs(sd) <= 2.2 and p[2] > 0 and out.get(j) != FEET:
                f_ = min(1.0, max(0.0, (t + 0.2) / (Lh + 0.5)))
                if -2.6 <= u < (-0.3 * f_) - (1.25 - 0.7 * f_) - 0.2:
                    out[j] = None
                    continue
            if not zone(t, sd, u):
                # (the bake's own eyes, nose and ears left outside the new head -- strays over it -- go)
                if pal[d[o+4+4*j+3] - 1] in KEEP and sum((p[i] - em[i]) ** 2 for i in range(3)) <= 6.5 ** 2:
                    out[j] = None
                continue
            if skull(t, sd, u) or snout(t, sd, u) or ear(t, sd, u):
                head[p] = j
            else:
                out[j] = None
        r = 4
        for x in range(int(em[0]) - r - 2, int(em[0]) + r + 3):
            for y in range(int(em[1]) - r - 2, int(em[1]) + r + 3):
                for z in range(int(em[2]) - r - 2, int(em[2]) + r + 3):
                    p = (x, y, z)
                    if p in head or not (0 <= x < SX and 0 <= y < SY and 0 <= z < SZ):
                        continue
                    t, sd, u = loc(p)
                    if zone(t, sd, u) and (skull(t, sd, u) or snout(t, sd, u) or ear(t, sd, u)):
                        if p in vox:
                            head[p] = vox[p]
                        else:
                            head[p] = None
        cols = {p: hcol(p, *loc(p)) for p in head}
        # the eyes: each side's outermost voxel near the eyes' own place (just behind the snout, a little up), level
        for sg in (1.0, -1.0):
            cand = [p for p in head if cols[p] != TAIL]
            cand = [p for p in cand if abs(loc(p)[0] + 0.15) <= 0.8 and abs(loc(p)[2] - 0.45) <= 0.8 and sg * loc(p)[1] > 0]
            if cand:
                cols[max(cand, key=lambda p: (sg * loc(p)[1], -abs(loc(p)[2] - 0.45)))] = EYE
        # the nose: the foremost voxel on the snout's line
        cand = [p for p in head if cols[p] not in (TAIL, EYE) and abs(loc(p)[1]) <= 0.7]
        if cand:
            cols[max(cand, key=lambda p: loc(p)[0])] = NOSE
        for p, j in head.items():
            if j is None:
                added[p] = cols[p]
            else:
                out[j] = cols[p]
    # the file again: every voxel its colour, the dropped ones gone (the XYZI rebuilt -- its count may change)
    jpos = {j: p for p, j in vox.items()}
    lum = lambda c: 0.2126 * c[0] + 0.7152 * c[1] + 0.0722 * c[2]
    # (EACH BAND AGAINST ITS OWN MEAN -- the back's fur is darker than the rat's average, and against that it all fell to
    #  the darkest shade: the top still flat)
    means = {}
    for b in BANDS:
        vals = [lum(pal[d[o+4+4*j+3] - 1]) for j, col in out.items() if col == b]
        means[b] = sum(vals) / len(vals) if vals else 1.0
    def grain(j, col):   # (the band's shade from the bake's own lightness at this voxel)
        r = lum(pal[d[o+4+4*j+3] - 1]) / max(1.0, means[col])
        lv = max(0, min(4, int(round((r - 1.0) / 0.13)) + 2))
        return shade(col, SHADES[lv])
    items = []
    for j in range(k):
        col = out.get(j)
        if j in out and col is None: continue
        x, y, z = jpos[j]
        items.append((x, y, z, idx[grain(j, col)] if col in BANDS else idx[col] if col else d[o+4+4*j+3]))
    for (x, y, z), col in added.items():   # (the rebuilt head's new voxels)
        items.append((x, y, z, idx[col]))
    hdr, n = xyzi[0]
    body = struct.pack('<i', len(items)) + b''.join(bytes(t) for t in items)
    new = b'XYZI' + struct.pack('<ii', len(body), 0) + body
    d2 = d[:hdr] + new + d[hdr + 12 + n:]
    d2[16:20] = struct.pack('<i', struct.unpack('<i', bytes(d2[16:20]))[0] + len(new) - (12 + n))
    if not dry: open(path, 'wb').write(bytes(d2))
    c = collections.Counter(v for v in out.values() if v)
    return 'tail %d feet %d ears %d nose %d (body to y %d of %d..%d)' % (c[TAIL], c[FEET], c[EAR], c[NOSE], bodyEnd, y0, y1)

ap = argparse.ArgumentParser(); ap.add_argument('dir'); ap.add_argument('--dry', action='store_true')
a = ap.parse_args()
for f in sorted(glob.glob(os.path.join(a.dir, '*', '*.vox'))):
    print(os.path.relpath(f, a.dir), paint(f, a.dry))
