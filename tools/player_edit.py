"""player_edit.py -- the player's head and torso as ONE .vox to edit in MagicaVoxel (user 2026-10-12: "can you create me a
.vox file to edit the head" -> "let me edit the torso too from the editor. in the same file as the head").

  py tools/player_edit.py [--force]

writes game/assets/player/edit/head_torso.vox -- the head, chest and hips of the body (tools/bake_player.py), stood
together as they are at rest, in a box with room round them to grow (MARGIN voxels: a hat, broader shoulders) -- and
head_torso.txt beside it: where the box sits in the bake's space and which of its rows each part owns:

  origin x y z          metres: where voxel (0,0,0)'s corner is (x, y, z up; the feet on z = 0, facing -y)
  band <part> z0 z1     the part is the box's rows z0 .. z1-1 (the head's runs to the top)

The game (player/playerbody.h) wears the file in place of those three baked parts when it is there, each part its
band's voxels, so an edit holds through every re-bake; a running developer build reloads it on save. Delete the two
files to go back to the baked parts. Will not overwrite an existing edit without --force.
"""
import os
import struct
import sys

BODY = 'C:/voxelbit/game/assets/player'
OUT = BODY + '/edit'
MARGIN = 3          # empty voxels round the parts, every side but the bottom (and 4 over the head)
PARTS = ('hips', 'chest', 'head')   # bottom to top


def read_vox(path):
    b = open(path, 'rb').read()
    p, size, vox, pal = 20, None, None, None
    while p < len(b):
        cid = b[p:p + 4]
        n, m = struct.unpack_from('<II', b, p + 4)
        c = p + 12
        if cid == b'SIZE':
            size = struct.unpack_from('<III', b, c)
        elif cid == b'XYZI':
            k = struct.unpack_from('<I', b, c)[0]
            vox = [struct.unpack_from('<BBBB', b, c + 4 + 4 * i) for i in range(k)]
        elif cid == b'RGBA':
            pal = [struct.unpack_from('<BBBB', b, c + 4 * i) for i in range(256)]
        p = c + n + m
    return size, vox, pal


def write_vox(path, dims, vox, pal):
    def chunk(cid, content, children=b''):
        return cid + struct.pack('<II', len(content), len(children)) + content + children
    body = b''.join(struct.pack('<BBBB', x, y, z, c) for (x, y, z), c in sorted(vox.items()))
    rgba = b''.join(struct.pack('<BBBB', *pal[i][:3], 255) for i in range(256))
    data = chunk(b'SIZE', struct.pack('<III', *dims)) + chunk(b'XYZI', struct.pack('<I', len(vox)) + body) + \
        chunk(b'RGBA', rgba)
    open(path, 'wb').write(b'VOX ' + struct.pack('<I', 150) + chunk(b'MAIN', b'', data))


def main():
    target = OUT + '/head_torso.vox'
    if os.path.exists(target) and '--force' not in sys.argv:
        sys.exit('%s exists (your edit) -- --force to replace it' % target)
    V = 0.1
    corner, index = {}, {}
    lines = [l.split() for l in open(BODY + '/rig.txt') if l.startswith('part ')]
    for i, w in enumerate(lines):
        corner[w[1]] = tuple(float(v) for v in w[2:5])
        index[w[1]] = i
    parts = {}
    for name in PARTS:
        size, vox, pal = read_vox('%s/parts/%02d.vox' % (BODY, index[name]))
        parts[name] = (size, vox, pal)
    # ONE PALETTE OUT OF THE THREE, by colour (user 2026-10-12: "the colors are not right in the vox file"): the bake
    # writes each part with the palette AS IT STOOD THEN, and the clothes' shades are added as they are made -- so the
    # head, written first, has none of the shirt's and jeans' shades, and the torso's voxels read empty entries out of
    # it. Each voxel keeps its own part's colour, re-indexed into this one.
    rgbIx = {}

    def ix(rgb):
        if rgb not in rgbIx:
            rgbIx[rgb] = len(rgbIx) + 1
            assert len(rgbIx) <= 255, 'more than 255 colours'
        return rgbIx[rgb]
    lo =[min(corner[n][a] for n in PARTS) for a in range(3)]
    hi = [max(corner[n][a] + parts[n][0][a] * V for n in PARTS) for a in range(3)]
    origin = (lo[0] - MARGIN * V, lo[1] - MARGIN * V, lo[2])
    dims = (int(round((hi[0] - lo[0]) / V)) + 2 * MARGIN, int(round((hi[1] - lo[1]) / V)) + 2 * MARGIN,
            int(round((hi[2] - lo[2]) / V)) + MARGIN + 1)
    vox = {}
    rows = {}
    for name in PARTS:
        off = [int(round((corner[name][a] - origin[a]) / V)) for a in range(3)]
        rows[name] = off[2]
        ppal = parts[name][2]
        for x, y, z, c in parts[name][1]:
            vox[(x + off[0], y + off[1], z + off[2])] = ix(tuple(ppal[c - 1][:3]))
    pal = [(0, 0, 0, 255)] * 256
    for rgb, i in rgbIx.items():
        pal[i - 1] = (*rgb, 255)
    os.makedirs(OUT, exist_ok=True)
    write_vox(target, dims, vox, pal)
    bands = ['band hips %d %d' % (rows['hips'], rows['chest']), 'band chest %d %d' % (rows['chest'], rows['head']),
             'band head %d %d' % (rows['head'], dims[2])]
    open(OUT + '/head_torso.txt', 'w').write(
        '# tools/player_edit.py -- game/assets/player/edit/head_torso.vox: where it stands, which rows are which part\n'
        'origin %.4f %.4f %.4f\n' % origin + '\n'.join(bands) + '\n')
    print('wrote %s (%dx%dx%d, %d voxels) and head_torso.txt: %s' % (target, *dims, len(vox), '; '.join(bands)))


if __name__ == '__main__':
    main()
