"""carve_corners.py -- ROUND A BAKED ANIMAL'S BOXY CORNERS (user 2026-11-22, the WildMesh rat: "its very blocky" ->
"just carve it out"). The 10 cm rule keeps the voxels; the shape is what can be smoother. Frame by frame, the outer
CORNERS of the body's bulk are shaved: a voxel open to the air on 3+ of its 6 faces that still sits in a mostly solid
neighbourhood (>= MIN_SOLID of its 26 neighbours) -- the corner of a block. A thin part (a tail, a leg, an ear: a line or
a sheet one voxel through) has few solid neighbours and is left alone, so nothing breaks. One pass, or --passes N.
Pieces cut off by the carve (none expected) are never made: a voxel whose removal would leave a neighbour with no other
face-neighbour is kept.

  python carve_corners.py <life dir> [--passes 1] [--min-solid 5] [--dry]
Back the folder up first; a re-bake brings the corners back -- rerun this after.
"""
import argparse, glob, os, struct

N6 = ((1,0,0),(-1,0,0),(0,1,0),(0,-1,0),(0,0,1),(0,0,-1))
N26 = [(a,b,c) for a in (-1,0,1) for b in (-1,0,1) for c in (-1,0,1) if (a,b,c) != (0,0,0)]

def chunks(d):
    out = []
    def walk(i, end):
        while i < end:
            cid = d[i:i+4]; n, m = struct.unpack('<ii', d[i+4:i+12]); out.append((cid, i, n))
            i2 = i + 12 + n
            if cid == b'MAIN': walk(i2, i2 + m); i2 += m
            i = i2
    walk(8, len(d)); return out

def carve(path, passes, min_solid, dry):
    d = bytearray(open(path, 'rb').read())
    cs = chunks(d)
    xyzi = [(i, n) for cid, i, n in cs if cid == b'XYZI']
    if len(xyzi) != 1: return 'skipped (models: %d)' % len(xyzi)
    hdr, n = xyzi[0]
    o = hdr + 12
    k = struct.unpack('<i', d[o:o+4])[0]
    vox = {}
    for j in range(k):
        x, y, z, c = d[o+4+4*j:o+8+4*j]; vox[(x, y, z)] = c
    before = len(vox)
    # (the bake's marks -- eyes, nose, ears -- are never carved: their colours)
    rg = [(i, n2) for cid, i, n2 in cs if cid == b'RGBA']
    pal = [tuple(d[rg[0][0] + 12 + 4*i:rg[0][0] + 12 + 4*i + 3]) for i in range(256)] if rg else []
    KEEP = {(14, 12, 12), (226, 140, 146), (206, 140, 140), (196, 148, 140)}   # (eyes, nose, ears -- the ears the tail's pink since 11-22)
    keep = {p for p, c in vox.items() if pal and pal[c - 1] in KEEP}
    # (THE HEAD KEEPS ITS VOLUME -- user 2026-11-22: "the head looks terrible... it looks flat": every voxel within 2.5 of the
    #  eyes' middle -- the bake's steady eyes -- is never carved)
    eyes = [p for p, c in vox.items() if pal and pal[c - 1] == (14, 12, 12)]
    if eyes:
        em = [sum(p[i] for p in eyes) / len(eyes) for i in range(3)]
        keep |= {p for p in vox if sum((p[i] - em[i]) ** 2 for i in range(3)) <= 2.5 ** 2}
    # (THE THIN ROWS ARE NEVER CARVED -- a tail's root is a row of few voxels, and shaving it parted the tail from the body)
    import collections
    rows = collections.Counter(y for (x, y, z) in vox)
    big = max(rows.values()) if rows else 0
    for _ in range(passes):
        cut = []
        for (x, y, z) in vox:
            if z == 0 or rows[y] < big / 3.0 or (x, y, z) in keep: continue   # (its feet stay on the ground; the thin parts stay whole)
            open6 = sum((x+a, y+b, z+c) not in vox for a, b, c in N6)
            if open6 < 3: continue
            solid = sum((x+a, y+b, z+c) in vox for a, b, c in N26)
            if solid < min_solid: continue
            cut.append((x, y, z))
        cutset = set(cut)
        for p in cut:   # (never strand a neighbour: each face-neighbour keeps another solid face-neighbour)
            x, y, z = p
            ok = True
            for a, b, c in N6:
                q = (x+a, y+b, z+c)
                if q in vox and q not in cutset:
                    others = sum((q[0]+e, q[1]+f, q[2]+g) in vox and (q[0]+e, q[1]+f, q[2]+g) not in cutset for e, f, g in N6)
                    if others == 0: ok = False
            if ok: del vox[p]
    items = sorted(vox.items())
    body = struct.pack('<i', len(items)) + b''.join(bytes((x, y, z, c)) for (x, y, z), c in items)
    new = b'XYZI' + struct.pack('<ii', len(body), 0) + body
    d2 = d[:hdr] + new + d[hdr + 12 + n:]
    d2[16:20] = struct.pack('<i', struct.unpack('<i', bytes(d2[16:20]))[0] + len(new) - (12 + n))
    if not dry: open(path, 'wb').write(bytes(d2))
    return '%d -> %d voxels' % (before, len(vox))

ap = argparse.ArgumentParser(); ap.add_argument('dir'); ap.add_argument('--passes', type=int, default=1)
ap.add_argument('--min-solid', type=int, default=5); ap.add_argument('--dry', action='store_true')
a = ap.parse_args()
for f in sorted(glob.glob(os.path.join(a.dir, '*', '*.vox'))):
    print(os.path.relpath(f, a.dir), carve(f, a.passes, a.min_solid, a.dry))
