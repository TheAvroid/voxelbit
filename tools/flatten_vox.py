"""flatten_vox.py -- a MagicaVoxel scene, composed into ONE model.

(user 2026-10-04: put cottage.vox in the game -- "when pressing b, I can see a
hologram of the house in front of me".)

The engine's .vox loader composes a scene graph from TRANSLATIONS only (see
voxel/vox.h, "ONLY TRANSLATION IS HONOURED"), and cottage.vox has a piece
turned 90 degrees. This applies every nTRN's rotation (_r) and translation
(_t), nested, skips shapes on hidden layers, and writes a single SIZE/XYZI
model with the scene's palette -- which the loader reads exactly as authored.

Convention: a model's voxel (x, y, z) sits at  R * (v - floor(size/2)) + T  --
the same pivot the engine's composer uses for an unrotated piece, so a file
with no rotations comes out identical to what the engine would build.

  py tools/flatten_vox.py IN.vox OUT.vox [--preview out.png]
"""
import struct
import sys

import numpy as np


def rstr(d, o):
    n = struct.unpack_from('<i', d, o)[0]
    return d[o + 4:o + 4 + n].decode('latin1'), o + 4 + n


def rdict(d, o):
    n = struct.unpack_from('<i', d, o)[0]
    o += 4
    r = {}
    for _ in range(n):
        k, o = rstr(d, o)
        v, o = rstr(d, o)
        r[k] = v
    return r, o


def rotation(byte):
    """MagicaVoxel _r: bits 0-1 the column of row 0's 1, bits 2-3 row 1's, the
    remaining column is row 2's; bits 4/5/6 make rows 0/1/2 negative."""
    r = np.zeros((3, 3), int)
    i0, i1 = byte & 3, (byte >> 2) & 3
    i2 = 3 - i0 - i1
    for row, col in enumerate((i0, i1, i2)):
        r[row, col] = -1 if (byte >> (4 + row)) & 1 else 1
    return r


def main():
    src, dst = sys.argv[1], sys.argv[2]
    d = open(src, 'rb').read()
    assert d[:4] == b'VOX ', 'not a .vox'
    models, nodes, hidden_layers, rgba = [], {}, set(), None
    o = 8
    pending = None
    while o + 12 <= len(d):
        cid = d[o:o + 4]
        n, m = struct.unpack_from('<ii', d, o + 4)
        b = o + 12
        if cid == b'MAIN':
            o = b + n
            continue
        if cid == b'SIZE':
            pending = struct.unpack_from('<iii', d, b)
        elif cid == b'XYZI':
            cnt = struct.unpack_from('<i', d, b)[0]
            vox = np.frombuffer(d, np.uint8, cnt * 4, b + 4).reshape(-1, 4)
            models.append((pending, vox))
        elif cid == b'RGBA':
            rgba = d[b:b + 1024]
        elif cid == b'LAYR':
            lid = struct.unpack_from('<i', d, b)[0]
            attr, _ = rdict(d, b + 4)
            if attr.get('_hidden') == '1':
                hidden_layers.add(lid)
        elif cid in (b'nTRN', b'nGRP', b'nSHP'):
            nid = struct.unpack_from('<i', d, b)[0]
            attr, p = rdict(d, b + 4)
            if cid == b'nTRN':
                child, _res, layer, nf = struct.unpack_from('<iiii', d, p)
                p += 16
                frame, _ = rdict(d, p) if nf else ({}, p)
                t = np.array([int(v) for v in frame.get('_t', '0 0 0').split()])
                r = rotation(int(frame['_r'])) if '_r' in frame else np.eye(3, dtype=int)
                nodes[nid] = ('T', child, r, t, layer, attr.get('_hidden') == '1')
            elif cid == b'nGRP':
                cnt = struct.unpack_from('<i', d, p)[0]
                nodes[nid] = ('G', list(struct.unpack_from('<%di' % cnt, d, p + 4)))
            else:
                cnt = struct.unpack_from('<i', d, p)[0]
                p += 4
                ms = []
                for _ in range(cnt):
                    ms.append(struct.unpack_from('<i', d, p)[0])
                    _, p = rdict(d, p + 4)
                nodes[nid] = ('S', ms)
        o = b + n + m

    # Walk the graph from the root, accumulating (R, T): world = R * local + T
    out = []

    def walk(nid, R, T):
        node = nodes[nid]
        if node[0] == 'T':
            _, child, r, t, layer, hidden = node
            if hidden or layer in hidden_layers:
                return
            walk(child, R @ r, R @ t + T)
        elif node[0] == 'G':
            for c in node[1]:
                walk(c, R, T)
        else:
            for mi in node[1]:
                (sx, sy, sz), vox = models[mi]
                local = vox[:, :3].astype(int) - np.array([sx // 2, sy // 2, sz // 2])
                world = local @ R.T + T
                out.append((world, vox[:, 3]))
                print('  model %d %dx%dx%d, %d voxels%s' % (mi, sx, sy, sz, len(vox),
                      '' if (R == np.eye(3, dtype=int)).all() else ', rotated'))

    if nodes:
        walk(0, np.eye(3, dtype=int), np.zeros(3, int))
    else:
        (sx, sy, sz), vox = models[0]
        out.append((vox[:, :3].astype(int), vox[:, 3]))
    pos = np.concatenate([w for w, _ in out])
    col = np.concatenate([c for _, c in out])
    lo = pos.min(0)
    pos -= lo
    size = pos.max(0) + 1
    assert (size <= 256).all(), 'composed model %s is over 256 on a side -- needs pieces' % size
    # later shapes win where two overlap, as MagicaVoxel draws them
    grid = {}
    for (x, y, z), c in zip(pos.tolist(), col.tolist()):
        grid[(x, y, z)] = c
    print('composed %d x %d x %d, %d voxels (%d overlaps)' % (size[0], size[1], size[2], len(grid), len(pos) - len(grid)))

    xyzi = bytearray(struct.pack('<i', len(grid)))
    for (x, y, z), c in grid.items():
        xyzi += bytes((x, y, z, c))
    chunk = lambda cid, body: cid + struct.pack('<ii', len(body), 0) + bytes(body)
    body = chunk(b'SIZE', struct.pack('<iii', *size)) + chunk(b'XYZI', xyzi)
    if rgba:
        body += chunk(b'RGBA', rgba)
    with open(dst, 'wb') as f:
        f.write(b'VOX ' + struct.pack('<i', 150) + b'MAIN' + struct.pack('<ii', 0, len(body)) + body)
    print('wrote', dst)

    if '--preview' in sys.argv:
        from PIL import Image
        pal = np.frombuffer(rgba, np.uint8).reshape(256, 4)[:, :3] if rgba else np.full((256, 3), 200, np.uint8)
        sx, sy, sz = (int(v) for v in size)
        views = []
        for axis, (w, h) in ((2, (sx, sy)), (1, (sx, sz)), (0, (sy, sz))):   # top, front, side
            img = np.full((h, w, 3), 30, np.uint8)
            depth = np.full((h, w), -1)
            for (x, y, z), c in grid.items():
                u, v, dd = {2: (x, sy - 1 - y, z), 1: (x, sz - 1 - z, -y), 0: (y, sz - 1 - z, x)}[axis]
                if dd > depth[v, u]:
                    depth[v, u] = dd
                    img[v, u] = pal[(c - 1) & 255]
            views.append(img)
        H = max(v.shape[0] for v in views)
        strip = np.concatenate([np.pad(v, ((0, H - v.shape[0]), (0, 4), (0, 0))) for v in views], 1)
        k = sys.argv.index('--preview')
        Image.fromarray(strip).resize((strip.shape[1] * 3, strip.shape[0] * 3), Image.NEAREST).save(sys.argv[k + 1])
        print('preview (top | front | side):', sys.argv[k + 1])


if __name__ == '__main__':
    main()
