"""Give a vehicle body a texture without changing its colours (user 2026-11-20: "can you add texture to the car... keep the
colors where they are").

Every voxel keeps its colour FAMILY -- the red paint stays red, the black trim black, the lights and the glass exactly as
they are -- but within a family it moves one shade lighter or darker in small clumps (a 3D value noise ~2 voxels across)
plus a little single-voxel grain, using ONLY shades the model already has. So nothing new reaches the world's palette
(load_vehicle_model forces each colour to its nearest world entry), and the paint reads worn and hand-made, not flat.

A family is the model's own shades of one hue: the reds (r >> g, b), and the greys (r = g = b) -- a grey moves only to a
grey within 8 of it. The lights (the emitters, keyed by their exact colours), the glass and anything else are left alone.
Only the XYZI chunk's colour bytes are rewritten; every other chunk is copied as it is. The first run keeps the original
beside it as <name>.before-texture.vox; a rerun starts from that, so it never stacks.

    py -3 tools/car_texture.py game/assets/vehicles/car_body.vox [--seed 7] [--amount 0.12]
"""
import os
import shutil
import struct
import sys

import numpy as np

KEEP = {(143, 42, 26), (121, 35, 22), (131, 73, 38), (92, 24, 24), (109, 19, 19), (200, 214, 216), (210, 210, 210)}


def arg(name, default):
    return float(sys.argv[sys.argv.index(name) + 1]) if name in sys.argv else default


def chunks(b):
    i = 8
    while i < len(b):
        cid = b[i:i + 4]
        n, c = struct.unpack('<II', b[i + 4:i + 12])
        yield cid, i, n, c
        i += 12 + (n if cid != b'MAIN' else 0)


def main():
    path = sys.argv[1]
    seed, amount = int(arg('--seed', 7)), arg('--amount', 0.12)
    orig = path[:-4] + '.before-texture.vox'
    if not os.path.exists(orig):
        shutil.copyfile(path, orig)
    b = bytearray(open(orig, 'rb').read())
    pal, size, xyzi = None, None, None
    for cid, i, n, _ in chunks(b):
        if cid == b'RGBA':
            pal = [tuple(b[i + 12 + 4 * j:i + 15 + 4 * j]) for j in range(256)]   # (entry j = colour index j+1)
        elif cid == b'SIZE' and size is None:
            size = struct.unpack('<III', b[i + 12:i + 24])
        elif cid == b'XYZI' and xyzi is None:
            xyzi = i
    if pal is None or xyzi is None:
        sys.exit('car_texture: no palette or voxels in %s' % path)
    k = struct.unpack('<I', b[xyzi + 12:xyzi + 16])[0]
    vox = np.frombuffer(bytes(b[xyzi + 16:xyzi + 16 + 4 * k]), np.uint8).reshape(k, 4)
    used = sorted(set(int(c) for c in vox[:, 3]))
    rgb = {c: pal[c - 1] for c in used}

    def family(c):
        r, g, bl = rgb[c]
        if rgb[c] in KEEP:
            return None
        if r == g == bl:
            return 'grey'
        if r > 2 * g and r > 2 * bl:
            return 'red'
        return None

    # each colour's darker and lighter neighbour within its family (by brightness), one index per distinct colour
    def lum(c):
        return sum(rgb[c])
    step = {}
    for fam in ('red', 'grey'):
        members = {}
        for c in used:
            if family(c) == fam:
                members.setdefault(rgb[c], c)   # (the first index of a duplicated colour stands for it)
        ramp = sorted(members.values(), key=lum)
        for c in used:
            if family(c) != fam:
                continue
            here = ramp.index(members[rgb[c]])
            lim = 8 * 3 if fam == 'grey' else 999
            dn = ramp[here - 1] if here > 0 and lum(c) - lum(ramp[here - 1]) <= lim else None
            up = ramp[here + 1] if here + 1 < len(ramp) and lum(ramp[here + 1]) - lum(c) <= lim else None
            step[c] = (dn, up)

    rng = np.random.default_rng(seed)
    sx, sy, sz = size
    g = rng.random((sx // 2 + 3, sy // 2 + 3, sz // 2 + 3))

    def noise(x, y, z):   # trilinear value noise, cells 2 voxels across
        fx, fy, fz = x / 2.0, y / 2.0, z / 2.0
        ix, iy, iz = int(fx), int(fy), int(fz)
        tx, ty, tz = fx - ix, fy - iy, fz - iz
        v = 0.0
        for dx in (0, 1):
            for dy in (0, 1):
                for dz in (0, 1):
                    w = (tx if dx else 1 - tx) * (ty if dy else 1 - ty) * (tz if dz else 1 - tz)
                    v += w * g[ix + dx, iy + dy, iz + dz]
        return v

    out = vox.copy()
    moved = 0
    for j in range(k):
        x, y, z, c = (int(t) for t in vox[j])
        if c not in step:
            continue
        dn, up = step[c]
        n = noise(x, y, z) + (rng.random() - 0.5) * 0.35   # (clumps, and a little grain)
        lo, hi = 0.5 - amount, 0.5 + amount
        new = dn if (n < lo and dn) else up if (n > hi and up) else c
        if new != c:
            out[j, 3] = new
            moved += 1
    b[xyzi + 16:xyzi + 16 + 4 * k] = out.tobytes()
    open(path, 'wb').write(bytes(b))
    print('car_texture: %s -- %d of %d voxels a shade lighter or darker (%d colours, none new); the original kept as %s'
          % (os.path.basename(path), moved, k, len(used), os.path.basename(orig)))


if __name__ == '__main__':
    main()
