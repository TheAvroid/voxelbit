"""fish_steady_eye.py -- a STEADY EYE on a baked fish (user 2026-11-22: "on the salmon and cod fish... try to keep their
black eye steady"). The bake samples the eye wherever the swim's mesh put it each frame, so on cod_wm / salmon_wm it
wandered rows 4..7 and heights 0..2 while the head stood still. This clears every eye voxel (to its neighbours' commonest
colour) and paints one eye a side at a FIXED row behind the nose and a fixed height, on the head's outermost column that
frame (it rides the head's sway, nothing else).

  python fish_steady_eye.py <life dir> [--row 5] [--z 2] [--dry]       e.g. game/assets/life/cod_wm
Every clip folder (swim, run, idle...) is done. Back the folder up first; a re-bake brings the wandering eye back.
"""
import argparse, collections, glob, os, struct

def chunks(d):
    out = []
    def walk(i, end):
        while i < end:
            cid = d[i:i+4]; n, m = struct.unpack('<ii', d[i+4:i+12])
            out.append((cid, i + 12, n))
            i2 = i + 12 + n
            if cid == b'MAIN': walk(i2, i2 + m); i2 += m
            i = i2
    walk(8, len(d))
    return out

def fix(path, row, zEye, dry):
    d = bytearray(open(path, 'rb').read())
    cs = chunks(d)
    pal = None
    for cid, o, n in cs:
        if cid == b'RGBA': pal = [tuple(d[o+4*j:o+4*j+4]) for j in range(256)]
    xyzi = [(o, n) for cid, o, n in cs if cid == b'XYZI']
    if pal is None or len(xyzi) != 1: return 'skipped (palette / model count)'
    o, n = xyzi[0]
    k = struct.unpack('<i', d[o:o+4])[0]
    vox = {}
    for j in range(k):
        x, y, z, c = d[o+4+4*j:o+8+4*j]
        vox[(x, y, z)] = (j, c)
    dark = lambda c: max(pal[c-1][:3]) < 40
    eyes = [p for p, (j, c) in vox.items() if dark(c)]
    if not eyes: return 'no eye'
    eyeC = vox[eyes[0]][1]
    for p in eyes:   # (cleared: the commonest colour round it that is not the eye)
        x, y, z = p
        near = [vox[q][1] for q in ((x+1,y,z),(x-1,y,z),(x,y+1,z),(x,y-1,z),(x,y,z+1),(x,y,z-1)) if q in vox and not dark(vox[q][1])]
        if not near: near = [c for q, (j, c) in vox.items() if q[1] == y and not dark(c)]
        c = collections.Counter(near).most_common(1)[0][0] if near else vox[p][1]
        j = vox[p][0]; d[o+4+4*j+3] = c; vox[p] = (j, c)
    at = [p for p in vox if p[1] == row and p[2] == zEye]
    if not at: return f'no head voxel at row {row} height {zEye}'
    xs = [p[0] for p in at]
    put = sorted({(min(xs), row, zEye), (max(xs), row, zEye)})
    for p in put:
        j = vox[p][0]; d[o+4+4*j+3] = eyeC
    if not dry: open(path, 'wb').write(bytes(d))
    return f'eye was {sorted(eyes)} -> {put}'

ap = argparse.ArgumentParser()
ap.add_argument('dir'); ap.add_argument('--row', type=int, default=5); ap.add_argument('--z', type=int, default=2)
ap.add_argument('--dry', action='store_true')
a = ap.parse_args()
for f in sorted(glob.glob(os.path.join(a.dir, '*', '*.vox'))):
    print(os.path.relpath(f, a.dir), fix(f, a.row, a.z, a.dry))
