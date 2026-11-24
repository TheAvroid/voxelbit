"""A SONGBIRD IN ANOTHER COLOUR (user 2026-11-23: "make a yellow version of the song birds.... and play the yellow version
with this sound" -- wren.mp3): game/assets/life/<src> (the user's hand-made bird: rotate/00..10, flight/00..06, base.vox,
any other .vox) copied to life/<dst> with its body's hue turned. Only the colours of the body's hue family move (within
kHueBand of the most-used saturated colour's hue): each keeps its own value (its shade) and takes the new hue at
kSat -- so the feathers' shading survives; the white, the beak's and feet's orange, the cheek's pink and the eyes' black
stay as the bird has them.

    py -3 tools/recolor_songbird.py blue_bird yellow_bird --hue 0.145 [--force]
"""
import colorsys
import collections
import os
import shutil
import sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import whiten_animal as W  # noqa: E402  (its .vox read / write)

LIFE = W.LIFE
kHueBand = 0.06
kSat = 0.82


def body_hue(path):
    """the body's hue and saturation: the most-used saturated colour's"""
    head, ch = W.read(path)
    pal = W.get(ch, b'RGBA')[1]
    cnt = collections.Counter(v[3] for v in W.voxels(ch))
    for c, _ in cnt.most_common():
        r, g, b = (x / 255.0 for x in pal[4 * (c - 1):4 * (c - 1) + 3])
        h, s, v = colorsys.rgb_to_hsv(r, g, b)
        if s > 0.35 and v > 0.25:
            return h, s
    return None


def recolor(path, out, h0, s0, hue):
    head, ch = W.read(path)
    pal = W.get(ch, b'RGBA')[1]
    used = {v[3] for v in W.voxels(ch)}
    n = 0
    for c in used:
        r, g, b = (x / 255.0 for x in pal[4 * (c - 1):4 * (c - 1) + 3])
        h, s, v = colorsys.rgb_to_hsv(r, g, b)
        d = min(abs(h - h0), 1.0 - abs(h - h0))
        if s < 0.3 or d > kHueBand:
            continue
        # (THE SHADING IS THE SATURATION: the blue bird's body is one brightness, 0xe3, its feathers told apart by how
        #  saturated each is, 45-70% -- each keeps its share of the body colour's, at kSat)
        nr, ng, nb = colorsys.hsv_to_rgb(hue, min(1.0, kSat * s / s0), v)
        pal[4 * (c - 1):4 * (c - 1) + 3] = bytes(int(round(x * 255)) for x in (nr, ng, nb))
        n += 1
    W.write(out, head, ch)
    return n


def main():
    src, dst = sys.argv[1], sys.argv[2]
    hue = float(sys.argv[sys.argv.index('--hue') + 1]) if '--hue' in sys.argv else 0.145
    s, d = os.path.join(LIFE, src), os.path.join(LIFE, dst)
    if os.path.exists(d) and '--force' not in sys.argv:
        sys.exit('recolor_songbird: %s is there already (--force: written over)' % d)
    hs = body_hue(os.path.join(s, 'rotate', '00.vox'))
    if hs is None:
        sys.exit('recolor_songbird: no body colour found')
    h0, s0 = hs
    print('body hue %.3f (saturation %.2f) -> %.3f' % (h0, s0, hue))
    total = 0
    for root, _, files in os.walk(s):
        rel = os.path.relpath(root, s)
        od = os.path.join(d, rel)
        os.makedirs(od, exist_ok=True)
        for f in sorted(files):
            if f.lower().endswith('.vox'):
                total += recolor(os.path.join(root, f), os.path.join(od, f), h0, s0, hue)
            else:
                shutil.copy2(os.path.join(root, f), os.path.join(od, f))
    print('wrote %s (%d palette colours turned)' % (d, total))


if __name__ == '__main__':
    main()
