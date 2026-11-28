"""voxio.py -- the engine's own .vox (voxel/vox.h): read (SIZE/XYZI blocks placed by nTRN _t, composed into one grid) and
write (voxSave's layout: 256-cell blocks under nTRN 0 -> nGRP 1 -> nTRN/nSHP pairs, then RGBA). Z up, index x + y*sx + z*sx*sy."""
import struct

import numpy as np


def _chunks(b, o, end):
    while o + 12 <= end:
        cid = b[o:o + 4].decode('latin1')
        n, k = struct.unpack_from('<II', b, o + 4)
        yield cid, o + 12, n, k
        o += 12 + n + k


def read(path):
    b = open(path, 'rb').read()
    assert b[:4] == b'VOX '
    _, mo, mn, mk = next(_chunks(b, 8, len(b)))
    sizes, datas, trns, shps, pal = [], [], {}, {}, None
    cur = None
    for cid, o, n, k in _chunks(b, mo + mn, mo + mn + mk):
        if cid == 'SIZE':
            cur = struct.unpack_from('<III', b, o)
        elif cid == 'XYZI':
            cnt = struct.unpack_from('<I', b, o)[0]
            a = np.frombuffer(b, np.uint8, cnt * 4, o + 4).reshape(-1, 4)
            sizes.append(cur), datas.append(a)
        elif cid == 'RGBA':
            pal = np.frombuffer(b, np.uint8, 1024, o).reshape(256, 4)
        elif cid == 'nTRN':
            nid, = struct.unpack_from('<I', b, o)
            p = o + 4
            nd, = struct.unpack_from('<I', b, p); p += 4
            for _ in range(nd):
                l, = struct.unpack_from('<I', b, p); p += 4 + l
                l, = struct.unpack_from('<I', b, p); p += 4 + l
            child, _, _, nf = struct.unpack_from('<IIII', b, p); p += 16
            t = (0, 0, 0)
            for _ in range(nf):
                nd, = struct.unpack_from('<I', b, p); p += 4
                for _ in range(nd):
                    l, = struct.unpack_from('<I', b, p); key = b[p + 4:p + 4 + l].decode(); p += 4 + l
                    l, = struct.unpack_from('<I', b, p); val = b[p + 4:p + 4 + l].decode(); p += 4 + l
                    if key == '_t': t = tuple(int(v) for v in val.split())
            trns[child] = t
        elif cid == 'nSHP':
            nid, = struct.unpack_from('<I', b, o)
            nd, = struct.unpack_from('<I', b, o + 4)
            p = o + 8
            for _ in range(nd):
                l, = struct.unpack_from('<I', b, p); p += 4 + l
                l, = struct.unpack_from('<I', b, p); p += 4 + l
            _, mid = struct.unpack_from('<II', b, p)
            shps[mid] = nid
    place = []
    for i, (s, a) in enumerate(zip(sizes, datas)):
        t = trns.get(shps.get(i, -1), None)
        place.append((0, 0, 0) if t is None else (t[0] - s[0] // 2, t[1] - s[1] // 2, t[2] - s[2] // 2))
    lo = np.min([p for p in place], axis=0)
    hi = np.max([np.array(p) + np.array(s) for p, s in zip(place, sizes)], axis=0)
    S = hi - lo
    g = np.zeros((S[2], S[1], S[0]), np.uint8)
    for p, a in zip(place, datas):
        x, y, z = a[:, 0].astype(int) + p[0] - lo[0], a[:, 1].astype(int) + p[1] - lo[1], a[:, 2].astype(int) + p[2] - lo[2]
        g[z, y, x] = a[:, 3]
    return g, pal   # g[z, y, x]; pal[i-1] is entry i


def write(path, g, pal):
    """g[z, y, x] uint8 palette indices (0 empty); pal (255 or 256, 4) uint8"""
    sz, sy, sx = g.shape
    main = bytearray()

    def chunk(buf, cid, content, kids=b''):
        buf += cid.encode() + struct.pack('<II', len(content), len(kids)) + content + kids

    def s32(s):
        s = s.encode()
        return struct.pack('<I', len(s)) + s

    B = 256
    blocks = []
    for oz in range(0, sz, B):
        for oy in range(0, sy, B):
            for ox in range(0, sx, B):
                sub = g[oz:oz + B, oy:oy + B, ox:ox + B]
                z, y, x = np.nonzero(sub)
                if not len(x): continue
                bs = (sub.shape[2], sub.shape[1], sub.shape[0])
                xyzi = np.stack([x, y, z, sub[z, y, x]], 1).astype(np.uint8).tobytes()
                chunk(main, 'SIZE', struct.pack('<III', *bs))
                chunk(main, 'XYZI', struct.pack('<I', len(x)) + xyzi)
                blocks.append((ox, oy, oz) + bs)
    chunk(main, 'nTRN', struct.pack('<IIIIIII', 0, 0, 1, 0xFFFFFFFF, 0xFFFFFFFF, 1, 0))
    chunk(main, 'nGRP', struct.pack('<III', 1, 0, len(blocks)) + b''.join(struct.pack('<I', 2 + 2 * k) for k in range(len(blocks))))
    for k, (ox, oy, oz, bx, by, bz) in enumerate(blocks):
        t = struct.pack('<IIIIII', 2 + 2 * k, 0, 3 + 2 * k, 0xFFFFFFFF, 0, 1) + struct.pack('<I', 1) + s32('_t') + \
            s32('%d %d %d' % (ox + bx // 2, oy + by // 2, oz + bz // 2))
        chunk(main, 'nTRN', t)
        chunk(main, 'nSHP', struct.pack('<IIIII', 3 + 2 * k, 0, 1, k, 0))
    p = np.zeros((256, 4), np.uint8)
    p[:min(255, len(pal))] = np.asarray(pal, np.uint8)[:255]
    p[255] = 0
    chunk(main, 'RGBA', p.tobytes())
    f = bytearray(b'VOX ' + struct.pack('<I', 150))
    chunk(f, 'MAIN', b'', bytes(main))
    open(path, 'wb').write(f)
