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

  py tools/flatten_vox.py IN.vox OUT.vox [--preview out.png] [--apart NAME PIECE.vox]

--apart NAME PIECE.vox (user 2026-10-31, Cabin 2's axe on its table: "when the user left clicks the axe, the player picks
it up"): every shape under an nTRN named NAME is left out of OUT and written, composed the same way, to PIECE.vox; its
place in OUT's voxels (the piece's minimum corner, x y z as MagicaVoxel counts them -- z up) is printed as
`apart NAME at X Y Z size SX SY SZ`.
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
                nodes[nid] = ('T', child, r, t, layer, attr.get('_hidden') == '1', attr.get('_name'))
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
    apart_name = sys.argv[sys.argv.index('--apart') + 1] if '--apart' in sys.argv else None
    apart = []

    def walk(nid, R, T, inApart=False):
        node = nodes[nid]
        if node[0] == 'T':
            _, child, r, t, layer, hidden, name = node
            if hidden or layer in hidden_layers:
                return
            walk(child, R @ r, R @ t + T, inApart or (apart_name is not None and name == apart_name))
        elif node[0] == 'G':
            for c in node[1]:
                walk(c, R, T, inApart)
        else:
            for mi in node[1]:
                (sx, sy, sz), vox = models[mi]
                local = vox[:, :3].astype(int) - np.array([sx // 2, sy // 2, sz // 2])
                world = local @ R.T + T
                (apart if inApart else out).append((world, vox[:, 3]))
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
    if apart:
        apos = np.concatenate([w for w, _ in apart]) - lo
        acol = np.concatenate([c for _, c in apart])
        alo = apos.min(0)
        asz = apos.max(0) - alo + 1
        print('apart %s at %d %d %d size %d %d %d' % (apart_name, *alo, *asz))
        ap = sys.argv[sys.argv.index('--apart') + 2]
        ax = bytearray(struct.pack('<i', len(apos)))
        for (x, y, z), c in zip((apos - alo).tolist(), acol.tolist()):
            ax += bytes((x, y, z, c))
        ch = lambda cid, body: cid + struct.pack('<ii', len(body), 0) + bytes(body)
        abody = ch(b'SIZE', struct.pack('<iii', *(int(v) for v in asz))) + ch(b'XYZI', ax) + (ch(b'RGBA', rgba) if rgba else b'')
        with open(ap, 'wb') as f:
            f.write(b'VOX ' + struct.pack('<i', 150) + b'MAIN' + struct.pack('<ii', 0, len(abody)) + abody)
        print('wrote', ap)
    elif apart_name:
        print('apart %s: no such piece' % apart_name)
    size = pos.max(0) + 1
    # later shapes win where two overlap, as MagicaVoxel draws them
    grid = {}
    for (x, y, z), c in zip(pos.tolist(), col.tolist()):
        grid[(x, y, z)] = c
    print('composed %d x %d x %d, %d voxels (%d overlaps)' % (size[0], size[1], size[2], len(grid), len(pos) - len(grid)))

    # --smooth-top Z: A SHINGLED ROOF EVENED (user 2026-10-30, Cabin 2: "the roof is artifacting"): its shingles alternate a
    # voxel up and down row by row and column by column, and every one-voxel slot between them shades near black in the
    # game -- a checkerboard of holes. Every column whose top is at or over Z, inside the roof (6 of its 8 neighbours roof
    # too: no post or rail is touched), takes the roof's top smoothed over ~1 voxel: its top voxel moved up (its own colour
    # copied) or down by at most one, so the faces read as even stepped slopes
    if '--smooth-top' in sys.argv:
        from scipy import ndimage
        zt = int(sys.argv[sys.argv.index('--smooth-top') + 1])
        dims = tuple(int(v) for v in size)
        top = np.full(dims[:2], -1, np.int64)
        for (x, y, z) in grid:
            if z > top[x, y]:
                top[x, y] = z
        roof = top >= zt
        nb = ndimage.convolve(roof.astype(int), np.ones((3, 3), int), mode='constant') - roof
        inner = roof & (nb >= 6)
        sm = ndimage.gaussian_filter(np.where(roof, top, 0).astype(float), 1.0) / \
            np.maximum(ndimage.gaussian_filter(roof.astype(float), 1.0), 1e-6)
        want = np.rint(sm).astype(np.int64)
        moved = 0
        for x, y in zip(*np.nonzero(inner)):
            t, w = int(top[x, y]), int(want[x, y])
            if w > t:
                c = grid[(x, y, t)]
                for z in range(t + 1, w + 1):
                    grid[(x, y, z)] = c
                moved += 1
            elif w < t:
                c = grid.pop((x, y, t))
                for z in range(t - 1, w - 1, -1):
                    grid.pop((x, y, z), None)
                grid[(x, y, w)] = c
                moved += 1
        size = np.maximum(size, np.array([dims[0], dims[1], max(z for (_, _, z) in grid) + 1]))
        print('smooth-top %d: %d roof columns evened' % (zt, moved))
    chunk = lambda cid, body: cid + struct.pack('<ii', len(body), 0) + bytes(body)
    if (size <= 256).all():
        xyzi = bytearray(struct.pack('<i', len(grid)))
        for (x, y, z), c in grid.items():
            xyzi += bytes((x, y, z, c))
        body = chunk(b'SIZE', struct.pack('<iii', *size)) + chunk(b'XYZI', xyzi)
    else:
        # OVER 256 ON A SIDE (user 2026-10-30, Cabin 2: 92 x 91 x 262): blocks of at most 256, each placed by an nTRN at
        # its centre -- the engine's own voxSave layout (voxel/vox.h), which voxLoad composes back voxel for voxel
        K = 256
        blocks = {}
        for (x, y, z), c in grid.items():
            blocks.setdefault((x // K, y // K, z // K), []).append((x % K, y % K, z % K, c))
        body, placed = b'', []
        for (bx, by, bz), vs in sorted(blocks.items(), key=lambda kv: (kv[0][2], kv[0][1], kv[0][0])):
            o = (bx * K, by * K, bz * K)
            bs = tuple(int(min(K, size[a] - o[a])) for a in range(3))
            xyzi = bytearray(struct.pack('<i', len(vs)))
            for v in vs:
                xyzi += bytes(v)
            body += chunk(b'SIZE', struct.pack('<iii', *bs)) + chunk(b'XYZI', xyzi)
            placed.append((o, bs))
        u32 = lambda v: struct.pack('<I', v & 0xFFFFFFFF)
        s = lambda t: u32(len(t)) + t.encode('latin1')
        body += chunk(b'nTRN', u32(0) + u32(0) + u32(1) + u32(-1) + u32(-1) + u32(1) + u32(0))
        body += chunk(b'nGRP', u32(1) + u32(0) + u32(len(placed)) + b''.join(u32(2 + 2 * k) for k in range(len(placed))))
        for k, (o, bs) in enumerate(placed):
            t = '%d %d %d' % tuple(o[a] + bs[a] // 2 for a in range(3))
            body += chunk(b'nTRN', u32(2 + 2 * k) + u32(0) + u32(3 + 2 * k) + u32(-1) + u32(0) + u32(1) + u32(1) + s('_t') + s(t))
            body += chunk(b'nSHP', u32(3 + 2 * k) + u32(0) + u32(1) + u32(k) + u32(0))
        print('  over 256: %d blocks' % len(placed))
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
