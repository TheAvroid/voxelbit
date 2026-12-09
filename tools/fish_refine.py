"""fish_refine.py -- the cod, salmon and catfish CLEANED at their real size (user 2026-11-21: "can you refine the cod,
salmon, and catfish models in asset.bat" -> "same size, cleaner").

Their bakes (bake_animals.py: salmon_wm / cod_wm from the WildMesh trout, catfish_hq from faerbogdan99's scan) paint the
mesh's TRIANGLES -- gradients, the texture's light and dark, 7 cm spots -- and a body three voxels across averages all of
that into a speckle of 20+ near-random colours per frame, with the eye marks lost inside it. This pass works on the baked
VOXELS instead, every frame of every clip: each voxel gets a ROLE from where it sits in the body -- back, flank, belly, the
head (the salmon's green), a fin (over the body's top line), the tail (the last ~15%), the eyes -- and the role's ONE colour
(the cod's and the catfish's mottle hashed on BODY-relative cells, so it does not crawl as the body bends between frames).
The catfish's white whiskers stay white (user 11-18: "add white whiskers") but only their first 2 voxels off the head --
at 3 they splayed wider than the body into a white plate.

Run after any re-bake of these three (it reads the folder's current frames). Backs up each folder once to
source/animals/fish_<kind>/<name>-before-refine-2026-11-21 before writing. --dry: print, write nothing.
"""
import os, shutil, struct, sys
from collections import defaultdict

LIFE = 'C:/voxelbit/game/assets/life'
SRC = 'C:/voxelbit/source/animals'
FISH = {'salmon_wm': 'fish_salmon', 'cod_wm': 'fish_cod', 'catfish_hq': 'fish_catfish'}
# THE CATFISH RE-BAKED AT 1.5 m (user 2026-12-02: "refine the catfish more, its too blocky" -> 1.5 m): its refine reads its own
# backup of the NEW bake (the 11-21 one is the 1.0 m bake, kept)
BAK_DATE = {'catfish_hq': '2026-12-09'}   # (2026-12-09: re-baked with the swim on its tail -- fish_swim --flip)
WHISKER = (236, 236, 232)
EYE = (14, 13, 13)

COATS = {
    # the spawning sockeye: red body, darker back, olive-green head with a pale jaw, dark red fins
    'salmon_wm': dict(back=(124, 30, 28), flank=(180, 46, 38), belly=(206, 132, 116),
                      hback=(58, 84, 48), hflank=(82, 110, 62), hbelly=(198, 202, 178),
                      fin=(104, 36, 32), tail=(92, 40, 34), headA=0.30, mottle=None),
    # the Atlantic cod: a mottled olive-brown back, tan flanks, a cream belly
    'cod_wm': dict(back=(132, 110, 72), flank=(184, 162, 120), belly=(234, 226, 200),
                   fin=(124, 104, 70), tail=(118, 98, 66), headA=0.0,
                   mottle=((100, 82, 54), 0.40, (150, 128, 90), 0.15)),
    # the channel catfish: slate back, grey flanks with a few dark spots, a pale belly
    'catfish_hq': dict(back=(46, 48, 52), flank=(82, 84, 88), belly=(156, 156, 152),
                       fin=(52, 54, 58), tail=(52, 54, 58), headA=0.0,
                       mottle=(None, 0.0, (40, 42, 46), 0.18), broadHead=True),
}


def load(p):
    b = open(p, 'rb').read()
    i, size, vox, pal = 8, None, [], None
    while i < len(b):
        cid = b[i:i + 4]
        n, m = struct.unpack('<ii', b[i + 4:i + 12])
        d = b[i + 12:i + 12 + n]
        if cid == b'SIZE':
            size = struct.unpack('<iii', d[:12])
        elif cid == b'XYZI':
            k = struct.unpack('<i', d[:4])[0]
            vox = [tuple(d[4 + 4 * j:8 + 4 * j]) for j in range(k)]
        elif cid == b'RGBA':
            pal = [tuple(d[4 * j:4 * j + 4]) for j in range(256)]
        i += 12 if cid == b'MAIN' else 12 + n + m
    return size, [((x, y, z), pal[c - 1][:3]) for x, y, z, c in vox]


def save(p, size, cells):
    cols = sorted(set(cells.values()))
    assert len(cols) <= 255
    idx = {c: k + 1 for k, c in enumerate(cols)}
    xyzi = struct.pack('<i', len(cells)) + b''.join(struct.pack('<BBBB', x, y, z, idx[c]) for (x, y, z), c in sorted(cells.items()))
    rgba = b''.join(struct.pack('<BBBB', *c, 255) for c in cols) + b'\0\0\0\0' * (256 - len(cols))
    def chunk(cid, d): return cid + struct.pack('<ii', len(d), 0) + d
    body = chunk(b'SIZE', struct.pack('<iii', *size)) + chunk(b'XYZI', xyzi) + chunk(b'RGBA', rgba)
    open(p, 'wb').write(b'VOX ' + struct.pack('<i', 150) + b'MAIN' + struct.pack('<ii', 0, len(body)) + body)


def h01(*k):
    v = 2166136261
    for t in k:
        v = ((v ^ (t & 0xFFFF)) * 16777619) & 0xFFFFFFFF
    v ^= v >> 13
    v = (v * 0x5bd1e995) & 0xFFFFFFFF
    return (v ^ (v >> 15)) / 4294967295.0


def refine(name, size, vox):
    coat = COATS[name]
    whisk = {p for p, c in vox if c == WHISKER}
    body = {p for p, c in vox if c != WHISKER}
    ys = [p[1] for p in body]
    y0, y1 = min(ys), max(ys)
    L = max(1, y1 - y0)
    # the body's top line: the commonest column top over its middle (a fin stands above it)
    tops = defaultdict(int)
    for (x, y, z) in body:
        tops[(x, y)] = max(tops[(x, y)], z)
    mids = [t for (x, y), t in tops.items() if 0.2 <= (y - y0) / L <= 0.7]
    zTop = max(set(mids), key=mids.count) if mids else max(p[2] for p in body)
    rows = defaultdict(list)
    for p in body:
        rows[p[1]].append(p)
    # THE BODY'S UNDERSIDE (catfish -- see the bottom fin below): the lowest layer present in at least 60% of the rows from the
    # nose to the tail's root; everything under it is the scan's pale blobs, not the body -- taken off before the head is
    # widened on that underside
    finBottom = set()
    zBot = 0
    if coat.get('broadHead'):
        span = [y for y in range(y0, y1 + 1) if 0.05 <= (y - y0) / L <= 0.85]
        for zz in range(0, zTop + 1):
            have = sum(1 for y in span if any(q[2] == zz for q in rows.get(y, [])))
            if span and have >= 0.6 * len(span):
                zBot = zz
                break
        for q in [q for q in body if q[2] < zBot]:
            body.discard(q)
            rows[q[1]].remove(q)
    # THE BROAD FLAT HEAD (catfish -- user 2026-12-02: "can you refine the catfish further" at 1.5 m): the scan's head came out
    # the NARROWEST part, 2 voxels -- a catfish's is its widest, flat, the eyes out at its sides. Over the front of the body
    # (a < kHeadEndA) each row's bottom layer is widened to the head's half-width H(a) round the row's own middle (it follows
    # the swim's bend frame by frame), the layer over it to H(a) - 1: a wide, flat, tapering head. Coloured below as any body
    if coat.get('broadHead'):
        kHeadEndA = 0.42
        def half(a):   # 1 at the nose, 2 by a tenth of the length, 2 to a third, back to the body's own by kHeadEndA
            if a < 0.08: return 1
            if a < 0.33: return 2
            return 1
        for y in range(y0, y1 + 1):
            a = (y - y0) / L
            pts = rows.get(y, [])
            core = [q for q in pts if q[2] <= zTop]
            if a >= kHeadEndA or not core:
                continue
            zlo = max(zBot, min(q[2] for q in core))
            xc = round(sum(q[0] for q in core) / len(core))
            for z, hw in ((zlo, half(a)), (zlo + 1, max(1, half(a) - 1))):
                if z > zTop:
                    continue
                for x in range(xc - hw, xc + hw + 1):
                    if 0 <= x < size[0] and (x, y, z) not in body:
                        body.add((x, y, z))
                        rows[y].append((x, y, z))
    # THE BOTTOM FIN CARVED (catfish -- user 2026-12-02: "can you carve the bottom fin"): under the body the scan left pale
    # blobs -- a slab 5 wide under the chin, lumps mid-body -- not fins. Everything under the body's own bottom layer (the
    # commonest core bottom over its middle) goes; in its place a catfish's ANAL FIN, a keel one voxel wide down the rear of
    # the underside (a 0.55..0.85), and a small pair of PELVIC fins at mid-body -- each on the row's own middle, so they
    # follow the swim's bend; all the fins' dark colour
    if coat.get('broadHead') and zBot >= 1:
        for y in range(y0, y1 + 1):
            a = (y - y0) / L
            core = [q for q in rows.get(y, []) if q[2] == zBot]
            if not core:
                continue
            xc = round(sum(q[0] for q in core) / len(core))
            fins = []
            if 0.55 <= a <= 0.85:
                fins.append((xc, y, zBot - 1))                         # (the anal fin's keel)
            if 0.42 <= a <= 0.48:
                fins += [(xc - 1, y, zBot - 1), (xc + 1, y, zBot - 1)]   # (the pelvic pair)
            for f in fins:
                if 0 <= f[0] < size[0] and f not in body:
                    body.add(f)
                    rows[y].append(f)
                    finBottom.add(f)
    # THE TAIL FORKED (catfish -- user 2026-12-02, a shot of the tail: "this fin"): the scan's caudal fin came out a solid slab,
    # 3 rows of 3-5 voxels with a stepped top. A channel catfish's is FORKED: a narrow wrist, then an upper and a lower lobe
    # with a notch between, the upper a little longer. The rows past the body's last (a >= kTailA) are taken off and the
    # fork laid in their place, one voxel thin, each row on the old tail's own middle (the swim's bend kept), round the
    # body's mid height zc. Rows (d after the root): the wrist 3 tall; then the lobes part round the notch
    tailFin = set()
    if coat.get('broadHead'):
        kTailA = 0.85
        yRoot = max(y for y in range(y0, y1 + 1) if (y - y0) / L < kTailA and rows.get(y))
        oldX = {}
        for y in range(yRoot + 1, y1 + 1):
            pts = rows.get(y, [])
            if pts:
                oldX[y] = round(sum(q[0] for q in pts) / len(pts))
            for q in list(pts):
                body.discard(q)
            rows[y] = []
        rootPts = [q for q in rows.get(yRoot, []) if q[2] <= zTop]
        xr = round(sum(q[0] for q in rootPts) / len(rootPts)) if rootPts else size[0] // 2
        zc = (zBot + zTop) // 2
        prof = [(-1, 0, 1), (-2, -1, 1, 2), (-2, 2, 3), (3,)]   # (z offsets from zc, row by row)
        lastX, slope = xr, 0
        ys = sorted(oldX)
        if len(ys) >= 2:
            slope = oldX[ys[-1]] - oldX[ys[-2]]
        for d, offs in enumerate(prof, start=1):
            y = yRoot + d
            if y >= size[1]:
                break
            x = oldX[y] if y in oldX else (lastX + slope if oldX else xr)
            lastX = x
            for dz in offs:
                z = zc + dz
                if 0 <= z < size[2] and 0 <= x < size[0]:
                    f = (x, y, z)
                    body.add(f)
                    rows.setdefault(y, []).append(f)
                    tailFin.add(f)
        y1 = max(y1, max((f[1] for f in tailFin), default=y1))
    out = {}
    for y, pts in rows.items():
        a = (y - y0) / L
        core = [p for p in pts if p[2] <= zTop]
        zlo = min((p[2] for p in core), default=zTop)
        zhi = max((p[2] for p in core), default=zTop)
        xc = round(sum(p[0] for p in pts) / len(pts))
        for (x, yy, z) in pts:
            if a >= 0.85 or zhi == zlo and a > 0.6:
                col = coat['tail']
            elif z > zTop:
                col = coat['fin']
            else:
                role = 'back' if z >= zhi else ('belly' if z == zlo and zhi > zlo else 'flank')
                if coat.get('broadHead') and role == 'belly' and (x, yy, z + 1) not in body:
                    role = 'flank'   # (the flat head's wide bottom layer, seen from above: grey, not the pale belly)
                if a < coat['headA']:
                    role = 'h' + role
                col = coat[role]
                m = coat['mottle']
                if m and role in ('back', 'flank'):
                    r = h01(y - y0, z - zlo, x - xc, 7)
                    if role == 'back' and m[0] and r < m[1]:
                        col = m[0]
                    elif role == 'flank' and r < m[3]:
                        col = m[2]
            if (x, yy, z) in finBottom:
                col = coat['fin']
            if (x, yy, z) in tailFin:
                col = coat['tail']
            out[(x, y, z)] = col
    # THE EYES: the first row from the nose with a layer at least 3 wide -- its two side voxels at that layer, black
    eyes = 0
    for y in range(y0 + max(1, round(0.12 * L)), y0 + max(2, round(0.45 * L)) + 1):
        best = None
        for z in sorted({p[2] for p in rows.get(y, []) if p[2] <= zTop}, reverse=True):
            xs = sorted(p[0] for p in rows[y] if p[2] == z)
            if coat.get('broadHead') and len(xs) >= 3:   # (the catfish's eyes on top of its flat head, at the sides)
                best = (z, xs)
                break
            if len(xs) >= 3 and (best is None or len(xs) > len(best[1])):
                best = (z, xs)
        if best:
            z, xs = best
            out[(xs[0], y, z)] = EYE
            out[(xs[-1], y, z)] = EYE
            eyes = 2
            break
    # THE WHISKERS: white, only within 2 voxels of the head
    kept = 0
    for p in whisk:
        if any(max(abs(p[0] - q[0]), abs(p[1] - q[1]), abs(p[2] - q[2])) <= 2 for q in body):
            out[p] = WHISKER
            kept += 1
    return out, dict(colours=len(set(out.values())), eyes=eyes, whiskers=f'{kept}/{len(whisk)}', zTop=zTop, len=L + 1)


def main():
    dry = '--dry' in sys.argv
    only = [a for a in sys.argv[1:] if not a.startswith('--')]   # (names: just those fish -- 2026-12-02)
    for name, src in FISH.items():
        if only and name not in only:
            continue
        d = f'{LIFE}/{name}'
        bak = f'{SRC}/{src}/{name}-before-refine-{BAK_DATE.get(name, "2026-11-21")}'
        if not dry and not os.path.exists(bak):
            shutil.copytree(d, bak)
            print(f'backed up {d} -> {bak}')
        for clip in sorted(os.listdir(d)):
            cd = f'{d}/{clip}'
            if not os.path.isdir(cd):
                continue
            # always refine from the BACKUP's frames when there is one, so running twice gives the same result
            sd = f'{bak}/{clip}' if os.path.isdir(f'{bak}/{clip}') else cd
            stats = None
            frames = sorted(f for f in os.listdir(sd) if f.endswith('.vox'))
            for f in frames:
                size, vox = load(f'{sd}/{f}')
                cells, st = refine(name, size, vox)
                stats = stats or (len(vox), st)
                if not dry:
                    save(f'{cd}/{f}', size, cells)
            n0, st = stats
            print(f'{name}/{clip}: {len(frames)} frames, frame 0: {n0} voxels, {st}')


if __name__ == '__main__':
    main()
