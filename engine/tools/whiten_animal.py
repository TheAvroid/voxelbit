"""A BAKED ANIMAL IN ITS WINTER WHITE (user 2026-11-20: "make a white version of the current fox in game ... put it in
earth.bat ... also put it in the asset.bat" -- life/redfox -> life/arcticfox, which the arctic fox row (kMarchFox) wears).

Every clip folder of game/assets/life/<src> is copied to life/<dst> with its colours turned:
  - the COAT (any colour not dark): a white, its shade kept from the old colour's lightness (222..248, a warm white);
  - the DARK colours (lightness < kDarkL): BLACK only where they make the eyes and nose -- within kSnoutVox of the head's
    end of the model along its long axis (the end the walk's ears stand at) -- a pale grey everywhere else (the red fox's
    black stockings and ear backs: the arctic fox is white to its toes).
clips.json and any other files come across unchanged.

    py -3 tools/whiten_animal.py redfox arcticfox
    py -3 tools/whiten_animal.py mountaingoat --lift 1.45     (IN PLACE: the coat's colours brightened, the dark kept --
                                                                the mountain goat's bake came out grey, 140-180, user
                                                                2026-11-20; a mountain goat is creamy white)
"""
import os
import shutil
import struct
import sys

LIFE = os.path.join(os.path.dirname(os.path.abspath(__file__)), '..', '..', 'game', 'assets', 'life')
kDarkL = 80
kSnoutVox = 4


def lum(c):
    return 0.30 * c[0] + 0.59 * c[1] + 0.11 * c[2]


def read(p):
    b = open(p, 'rb').read()
    assert b[:4] == b'VOX ', p
    i = 8
    n, m = struct.unpack('<ii', b[i + 4:i + 12])
    i += 12 + n
    chunks = []
    while i < len(b):
        cid = b[i:i + 4]
        n, m = struct.unpack('<ii', b[i + 4:i + 12])
        chunks.append([cid, bytearray(b[i + 12:i + 12 + n]), b[i + 12 + n:i + 12 + n + m]])
        i += 12 + n + m
    return b[:8], chunks


def write(p, head, chunks):
    body = b''.join(c[0] + struct.pack('<ii', len(c[1]), len(c[2])) + bytes(c[1]) + c[2] for c in chunks)
    with open(p, 'wb') as f:
        f.write(head + b'MAIN' + struct.pack('<ii', 0, len(body)) + body)


def get(chunks, cid):
    for c in chunks:
        if c[0] == cid:
            return c
    return None


def voxels(chunks):
    x = get(chunks, b'XYZI')[1]
    k = struct.unpack('<i', x[:4])[0]
    return [list(x[4 + 4 * j:8 + 4 * j]) for j in range(k)]


def head_end(src):
    """+1 if the head is at the model's high end of its long axis, -1 the low end; the long axis 0 (x) or 1 (y) -- off the
    walk's first frame: the ears are the highest voxels"""
    _, ch = read(os.path.join(src, 'walk', '00.vox'))
    sx, sy, sz = struct.unpack('<iii', bytes(get(ch, b'SIZE')[1]))
    ax = 1 if sy >= sx else 0
    vs = voxels(ch)
    top = max(v[2] for v in vs)
    ears = [v[ax] for v in vs if v[2] >= top - 1]
    mid = (max(v[ax] for v in vs) + min(v[ax] for v in vs)) / 2.0
    return ax, (1 if sum(ears) / len(ears) > mid else -1)


def whiten(path, out, ax, sign):
    head, ch = read(path)
    pal = get(ch, b'RGBA')[1]
    cols = [tuple(pal[4 * i:4 * i + 4]) for i in range(256)]   # entry i = palette index i + 1
    vs = voxels(ch)
    used = sorted({v[3] for v in vs})
    dark = {c for c in used if lum(cols[c - 1]) < kDarkL}
    # a free index for the dark voxels that are not the snout's (the old dark index keeps BLACK for the eyes and nose)
    free = [i for i in range(1, 256) if i not in used]
    end = max(v[ax] for v in vs) if sign > 0 else min(v[ax] for v in vs)
    remap = {}
    for c in dark:
        remap[c] = free.pop(0)
    xyzi = get(ch, b'XYZI')[1]
    for j, v in enumerate(vs):
        if v[3] in dark and abs(v[ax] - end) > kSnoutVox:
            xyzi[4 + 4 * j + 3] = remap[v[3]]
    newpal = list(cols)
    for c in used:
        r, g, b, a = cols[c - 1]
        if c in dark:
            newpal[c - 1] = (20, 18, 18, 255)   # the eyes and the nose
            gr = 200 + int(lum(cols[c - 1]) * 0.15)   # (the stockings' old shades, kept apart)
            newpal[remap[c] - 1] = (gr, gr - 1, gr - 3, 255)
        else:
            w = int(max(222, min(248, 222 + (lum((r, g, b)) - 80) * 0.25)))
            newpal[c - 1] = (w, w - 1, w - 4, 255)
    get(ch, b'RGBA')[1][:] = bytes(sum((list(p) for p in newpal), []))
    write(out, head, ch)


def lift(path, k):
    head, ch = read(path)
    pal = get(ch, b'RGBA')[1]
    used = {v[3] for v in voxels(ch)}
    for c in used:
        r, g, b, a = pal[4 * (c - 1):4 * (c - 1) + 4]
        if lum((r, g, b)) < kDarkL:
            continue
        pal[4 * (c - 1):4 * (c - 1) + 3] = bytes(min(248, int(x * k + 0.5)) for x in (r, g, b))
    write(path, head, ch)


def main():
    if '--lift' in sys.argv:
        k = float(sys.argv[sys.argv.index('--lift') + 1])
        n = 0
        for root, _, files in os.walk(os.path.join(LIFE, sys.argv[1])):
            for f in files:
                if f.endswith('.vox'):
                    lift(os.path.join(root, f), k)
                    n += 1
        print('whiten_animal: %s lifted x%.2f, %d frames' % (sys.argv[1], k, n))
        return
    src, dst = os.path.join(LIFE, sys.argv[1]), os.path.join(LIFE, sys.argv[2])
    ax, sign = head_end(src)
    print('whiten_animal: %s -> %s, the head at the %s end of %s' % (sys.argv[1], sys.argv[2], 'high' if sign > 0 else 'low', 'xy'[ax]))
    n = 0
    for root, _, files in os.walk(src):
        rel = os.path.relpath(root, src)
        od = os.path.join(dst, rel)
        os.makedirs(od, exist_ok=True)
        for f in files:
            if f.endswith('.vox'):
                whiten(os.path.join(root, f), os.path.join(od, f), ax, sign)
                n += 1
            else:
                shutil.copyfile(os.path.join(root, f), os.path.join(od, f))
    print('whiten_animal: %d frames' % n)


if __name__ == '__main__':
    main()
