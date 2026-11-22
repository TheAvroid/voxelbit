"""goat_horns.py -- SLENDER HORNS for the baked mountain goat (user 2026-11-22: "can you refine the horns on the goat....").
The bake left each frame's horns as one black block on the head (~5 x 4 x 4 voxels, the two horns merged). Here, frame by
frame: the horn cluster (the dark voxels joined to the highest one, 6-connected) is taken off, and in its place two slim
horns are drawn -- one a side of the head's middle, each a 1-voxel line from where that side's horn sits on the skull to
where its tip was, so the head's own pose (grazing, alert...) is kept and the gap between them shows.

  python goat_horns.py <life dir> [--dry] [--only clip/NN]
Back the folder up first; a re-bake brings the block back.
"""
import argparse, collections, glob, os, struct

def chunks(d):
    out = []
    def walk(i, end):
        while i < end:
            cid = d[i:i+4]; n, m = struct.unpack('<ii', d[i+4:i+12]); out.append((cid, i + 12, n))
            i2 = i + 12 + n
            if cid == b'MAIN': walk(i2, i2 + m); i2 += m
            i = i2
    walk(8, len(d)); return out

N6 = ((1,0,0),(-1,0,0),(0,1,0),(0,-1,0),(0,0,1),(0,0,-1))

def refine(path, dry):
    d = bytearray(open(path, 'rb').read()); cs = chunks(d)
    pal = next(([tuple(d[o+4*j:o+4*j+4]) for j in range(256)] for cid, o, n in cs if cid == b'RGBA'), None)
    xyzi = [(o, n) for cid, o, n in cs if cid == b'XYZI']
    size = [struct.unpack('<iii', bytes(d[o:o+12])) for cid, o, n in cs if cid == b'SIZE']
    if pal is None or len(xyzi) != 1: return 'skipped'
    o, n = xyzi[0]; k = struct.unpack('<i', d[o:o+4])[0]
    vox = {}
    for j in range(k):
        x, y, z, c = d[o+4+4*j:o+8+4*j]; vox[(x, y, z)] = c
    dark = lambda c: max(pal[c-1][:3]) < 70
    darks = [p for p, c in vox.items() if dark(c)]
    if not darks: return 'no dark'
    top = max(darks, key=lambda p: p[2])
    def grow(seed):
        got, todo = {seed}, [seed]
        while todo:
            x, y, z = todo.pop()
            for a, b, c in N6:
                q = (x+a, y+b, z+c)
                if q in vox and q not in got and dark(vox[q]): got.add(q); todo.append(q)
        return got
    horn = grow(top)
    if len(horn) < 8:   # (a stray dark voxel on top -- a head-down frame: the LARGEST dark cluster off the floor is the horns)
        seen, best = set(), set()
        for p in darks:
            if p in seen or p[2] <= 2: continue
            g = grow(p); seen |= g
            if len(g) > len(best): best = g
        horn = best
    if len(horn) < 8: return f'horn cluster too small ({len(horn)})'
    hornC = collections.Counter(vox[p] for p in horn).most_common(1)[0][0]
    # its base: horn voxels touching the head (a non-dark voxel); its direction: base -> the far end
    base = [p for p in horn if any((p[0]+a, p[1]+b, p[2]+c) in vox and not dark(vox[(p[0]+a, p[1]+b, p[2]+c)]) for a, b, c in N6)]
    if not base: base = sorted(horn, key=lambda p: p[2])[:4]
    mean = lambda ps: tuple(sum(p[i] for p in ps) / len(ps) for i in range(3))
    b0 = mean(base)
    far = max(horn, key=lambda p: sum((p[i] - b0[i]) ** 2 for i in range(3)))
    dv = [far[i] - b0[i] for i in range(3)]; L = max(1e-6, sum(q*q for q in dv) ** 0.5); dv = [q / L for q in dv]
    tOf = lambda p: sum((p[i] - b0[i]) * dv[i] for i in range(3))
    midX = mean(list(horn))[0]
    new = []
    for side in (-1, 1):
        ps = [p for p in horn if (p[0] - midX) * side > 0.25]
        if len(ps) < 3: continue
        ts = [tOf(p) for p in ps]; t0, t1 = min(ts), max(ts)
        B = mean([p for p in ps if tOf(p) <= t0 + 0.75]); T = mean([p for p in ps if tOf(p) >= t1 - 0.75])
        # (from half a voxel into the skull, so it is joined; to the tip)
        B = tuple(B[i] - 0.5 * dv[i] for i in range(3))
        line, last = [], None
        steps = int(max(abs(T[i] - B[i]) for i in range(3)) * 4) + 1
        for s in range(steps + 1):
            f = s / steps; q = tuple(int(round(B[i] + (T[i] - B[i]) * f)) for i in range(3))
            if q == last: continue
            if last is not None:   # (6-connected: no voxel only touching the one before at an edge or corner)
                for i in range(3):
                    if q[i] != last[i]:
                        step = list(last); step[i] = q[i]; step = tuple(step)
                        if step != q and step not in line: line.append(step)
                        last = step
            line.append(q); last = q
        new += line
    if len(new) < 4: return 'no sides'
    for p in horn: del vox[p]
    sx, sy, sz = size[0]
    for p in new:
        if 0 <= p[0] < sx and 0 <= p[1] < sy and 0 <= p[2] < sz: vox[p] = hornC   # (into the skull's top too: joined)
    # rewrite XYZI (count may change) -- rebuild the file from its chunks
    items = sorted(vox.items())
    body = struct.pack('<i', len(items)) + b''.join(bytes((x, y, z, c)) for (x, y, z), c in items)
    hdr_at = o - 12
    old_len = 12 + n
    newchunk = b'XYZI' + struct.pack('<ii', len(body), 0) + body
    d2 = d[:hdr_at] + newchunk + d[hdr_at + old_len:]
    # MAIN's child size
    main_children = struct.unpack('<i', bytes(d2[16:20]))[0] + (len(newchunk) - old_len)
    d2[16:20] = struct.pack('<i', main_children)
    if not dry: open(path, 'wb').write(bytes(d2))
    return f'horn {len(horn)} -> {len(new)} voxels'

ap = argparse.ArgumentParser(); ap.add_argument('dir'); ap.add_argument('--dry', action='store_true'); ap.add_argument('--only')
a = ap.parse_args()
fs = sorted(glob.glob(os.path.join(a.dir, '*', '*.vox')))
if a.only: fs = [f for f in fs if f.replace(os.sep, '/').endswith(a.only + '.vox')]
for f in fs: print(os.path.relpath(f, a.dir), refine(f, a.dry))
