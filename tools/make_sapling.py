# make_sapling.py -- the pine sapling as a .vox, game/assets/decoration/sapling.vox (user 2026-11-29: "can you create me a
# sapling vox file. an existing sapling that you make for the pine trees. have it be craftable with foilage voxels" ->
# "find me a new sapling that looks better and replace it. find a smaller sapling").
#
# The second take: the TOP of a real young pine at full 10 cm detail -- the library's Jeffrey pine "open-grown sapling cone"
# (library/trees/jeffrey-pine/001_jeffrey-pine_05m.vox, pinegen, 5 m) -- its leader and first whorls, NEEDLES layers of them,
# on a STEM voxels-tall bark stem in the tree's own trunk colour (its middle column near the ground). ~0.9 m, every voxel
# the tree's own. (The first take shrank a 22 m pine into 1.9 m blocks -- TreeStream::growStages -- chunky; --blocks keeps it.)
#   py -3.13 make_sapling.py            (the top-of-a-sapling take)
#   py -3.13 make_sapling.py --blocks   (the first take: growStages of foilage/pine9/pine_8.vox)
import struct, sys
from collections import Counter

OUT = r'C:\voxelbit\game\assets\decoration\sapling.vox'
TOP_SRC = r'C:\voxelbit\library\trees\jeffrey-pine\001_jeffrey-pine_05m.vox'
NEEDLES = 7      # (layers of the crown's top kept)
STEM = 2         # (bark under them)
BLOCK_SRC = r'C:\voxelbit\game\assets\foilage\pine9\pine_8.vox'
PLANT, KEEP_STEM, VOXEL_M = 5, 2, 0.1


def read_vox(p):
    b = open(p, 'rb').read()
    i, size, xyz, pal = 8, None, None, None
    while i < len(b):
        cid = b[i:i + 4]
        n, m = struct.unpack('<ii', b[i + 4:i + 12])
        d = b[i + 12:i + 12 + n]
        if cid == b'SIZE' and size is None:
            size = struct.unpack('<iii', d[:12])
        elif cid == b'XYZI' and xyz is None:
            k = struct.unpack('<i', d[:4])[0]
            xyz = [tuple(d[4 + 4 * j:8 + 4 * j]) for j in range(k)]
        elif cid == b'RGBA':
            pal = d[:1024]
        i += 12 + (n if cid != b'MAIN' else 0)
    return size, xyz, pal


def write_vox(vox, pal):
    mx = max(v[0] for v in vox) + 1
    my = max(v[1] for v in vox) + 1
    mz = max(v[2] for v in vox) + 1
    size = struct.pack('<iii', mx, my, mz)
    xyzi = struct.pack('<i', len(vox)) + b''.join(struct.pack('<BBBB', *v) for v in vox)

    def chunk(cid, data, kids=b''):
        return cid + struct.pack('<ii', len(data), len(kids)) + data + kids
    kids = chunk(b'SIZE', size) + chunk(b'XYZI', xyzi) + chunk(b'RGBA', pal or bytes(1024))
    open(OUT, 'wb').write(b'VOX ' + struct.pack('<i', 150) + chunk(b'MAIN', b'', kids))
    return mx, my, mz


def top_take():
    (sx, sy, sz), xyz, pal = read_vox(TOP_SRC)
    zmax = max(v[2] for v in xyz)
    crown = [v for v in xyz if v[2] > zmax - NEEDLES]
    # the trunk's colour: the commonest voxel in the middle columns of the lowest rows
    cx, cy = sx // 2, sy // 2
    low = [v[3] for v in xyz if v[2] < 6 and abs(v[0] - cx) <= 1 and abs(v[1] - cy) <= 1]
    bark = Counter(low).most_common(1)[0][0]
    # the leader's column: where the top voxel stands
    tx, ty = [(v[0], v[1]) for v in xyz if v[2] == zmax][0]
    x0 = min(v[0] for v in crown)
    y0 = min(v[1] for v in crown)
    z0 = zmax - NEEDLES + 1
    vox = [(x - x0, y - y0, z - z0 + STEM, c) for x, y, z, c in crown]
    have = {(v[0], v[1], v[2]) for v in vox}
    for z in range(STEM):
        vox.append((tx - x0, ty - y0, z, bark))
    # (the stem up into the crown's bottom whorl, if the leader's column is empty there)
    for z in range(STEM, STEM + 3):
        if (tx - x0, ty - y0, z) not in have:
            vox.append((tx - x0, ty - y0, z, bark))
    mx, my, mz = write_vox(vox, pal)
    print(f'{TOP_SRC}: its top {NEEDLES} layers on {STEM} of bark -> sapling {mx}x{my}x{mz}, {len(vox)} voxels '
          f'({mz * VOXEL_M:.1f} m) -> {OUT}')


def block_take():
    (sx, sy, sz), xyz, pal = read_vox(BLOCK_SRC)
    grid = {(x, y, z): c for x, y, z, c in xyz}
    f = max(2, round((sz - PLANT) * VOXEL_M / 1.2))
    cx, cy = sx // 2, sy // 2
    hx, hy = max(0, (cx - f // 2 + f - 1) // f), max(0, (cy - f // 2 + f - 1) // f)
    x0, y0 = cx - f // 2 - hx * f, cy - f // 2 - hy * f
    mx, my = 2 * hx + 1, 2 * hy + 1
    cand, cnt, last = {}, {}, {}
    for (x, y, z), v in grid.items():
        if z < PLANT or x < x0 or y < y0:
            continue
        o = ((x - x0) // f, (y - y0) // f, PLANT + (z - PLANT) // f)
        if o[0] >= mx or o[1] >= my:
            continue
        last[o] = v
        if cnt.get(o, 0) == 0:
            cand[o], cnt[o] = v, 1
        else:
            cnt[o] += 1 if cand[o] == v else -1
    out = {o: (cand[o] if cnt[o] > 0 else last[o]) for o in last}
    foot = out.get((hx, hy, PLANT))
    if foot:
        for z in range(PLANT - KEEP_STEM, PLANT):
            out[(hx, hy, z)] = foot
    zlo = PLANT - KEEP_STEM
    vox = [(x, y, z - zlo, c) for (x, y, z), c in out.items()]
    print('block take:', write_vox(vox, pal), len(vox), 'voxels ->', OUT)


if __name__ == '__main__':
    block_take() if '--blocks' in sys.argv else top_take()
