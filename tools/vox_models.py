"""vox_models.py -- every model in a MagicaVoxel .vox, separately (read_vox in align_frames.py merges them):
   py -3 vox_models.py <file.vox>     lists each model's size, voxel count and colours
   import: models(path) -> [(size(x,y,z), [(x,y,z,c)...])], palette(path) -> [(r,g,b,a)] * 256 (index 1-based)"""
import struct, sys


def _walk(b):
    out, pal, size = [], None, None
    def walk(off, end):
        nonlocal pal, size
        while off < end - 12:
            cid = b[off:off + 4].decode('latin1')
            n1, csz = struct.unpack_from('<II', b, off + 4)
            if cid == 'SIZE':
                size = struct.unpack_from('<III', b, off + 12)
            elif cid == 'XYZI':
                n = struct.unpack_from('<I', b, off + 12)[0]
                out.append((size, [tuple(b[off + 16 + i * 4: off + 20 + i * 4]) for i in range(n)]))
            elif cid == 'RGBA':
                raw = b[off + 12: off + 12 + 1024]
                pal = [tuple(raw[i * 4:i * 4 + 4]) for i in range(256)]
            elif cid == 'MAIN':
                walk(off + 12 + n1, off + 12 + n1 + csz)
                off += 12 + n1 + csz
                continue
            off += 12 + n1 + csz
    walk(8, len(b))
    return out, pal


def models(path):
    return _walk(open(path, 'rb').read())[0]


def palette(path):
    return _walk(open(path, 'rb').read())[1]


if __name__ == '__main__':
    ms, pal = _walk(open(sys.argv[1], 'rb').read())
    for k, (size, vs) in enumerate(ms):
        cols = sorted(set(v[3] for v in vs))
        print('model %d: size %s, %d voxels, colours %s' % (k, size, len(vs), [(c, pal[c - 1][:3]) for c in cols] if pal else cols))
        # a picture, the largest face (x by z), top row first
        sx, sy, sz = size
        grid = {(v[0], v[2]): v[3] for v in vs}
        for z in range(sz - 1, -1, -1):
            print('   ' + ''.join('%2d' % grid[(x, z)] if (x, z) in grid else ' .' for x in range(sx)))
