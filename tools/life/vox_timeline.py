"""vox_timeline.py -- A LIFE FOLDER AS MAGICAVOXEL ANIMATIONS (user 2026-11-22: "can you give me a vox file of the mouse and
put each frame in the timeline in a vox file"). Each clip's NN.vox frames become ONE .vox whose single shape holds every
frame as its own model, keyed to the timeline (nSHP models with "_f" = the frame) -- MagicaVoxel plays it with its
animation controls. Every frame's colours are merged into one shared palette. An extra <name>_all.vox runs every clip
back to back.

  python vox_timeline.py <life dir> <out dir> [name]
"""
import glob, os, struct, sys

def read_vox(path):
    d = open(path, 'rb').read()
    size, xyzi, pal = None, None, None
    def walk(i, end):
        nonlocal size, xyzi, pal
        while i < end:
            cid = d[i:i+4]; n, m = struct.unpack('<ii', d[i+4:i+12]); b = d[i+12:i+12+n]
            if cid == b'SIZE' and size is None: size = struct.unpack('<iii', b[:12])
            elif cid == b'XYZI' and xyzi is None:
                k = struct.unpack('<i', b[:4])[0]; xyzi = [tuple(b[4+4*j:8+4*j]) for j in range(k)]
            elif cid == b'RGBA': pal = [tuple(b[4*j:4*j+4]) for j in range(256)]
            i2 = i + 12 + n
            if cid == b'MAIN': walk(i2, i2 + m); i2 += m
            i = i2
    walk(8, len(d))
    return size, xyzi, pal

def chunk(cid, body, kids=b''):
    return cid + struct.pack('<ii', len(body), len(kids)) + body + kids

def sstr(s):
    b = s.encode(); return struct.pack('<i', len(b)) + b

def sdict(dct):
    return struct.pack('<i', len(dct)) + b''.join(sstr(k) + sstr(v) for k, v in dct.items())

def write_anim(path, frames):
    # one palette over every frame
    colours, remap = [], []
    for size, xyzi, pal in frames:
        m = {}
        for (_, _, _, c) in xyzi:
            if c in m: continue
            rgba = pal[c - 1]
            if rgba not in colours: colours.append(rgba)
            m[c] = colours.index(rgba) + 1
        remap.append(m)
    if len(colours) > 255: raise SystemExit('%s: %d colours, over 255' % (path, len(colours)))
    kids = b''
    for (size, xyzi, pal), m in zip(frames, remap):
        kids += chunk(b'SIZE', struct.pack('<iii', *size))
        kids += chunk(b'XYZI', struct.pack('<i', len(xyzi)) + b''.join(bytes((x, y, z, m[c])) for x, y, z, c in xyzi))
    # the scene: root transform -> group -> transform -> ONE shape holding every frame on the timeline
    kids += chunk(b'nTRN', struct.pack('<i', 0) + sdict({}) + struct.pack('<iii', 1, -1, -1) + struct.pack('<i', 1) + sdict({}))
    kids += chunk(b'nGRP', struct.pack('<i', 1) + sdict({}) + struct.pack('<ii', 1, 2))
    kids += chunk(b'nTRN', struct.pack('<i', 2) + sdict({}) + struct.pack('<iii', 3, -1, 0) + struct.pack('<i', 1) + sdict({}))
    shp = struct.pack('<i', 3) + sdict({}) + struct.pack('<i', len(frames))
    for i in range(len(frames)):
        shp += struct.pack('<i', i) + sdict({'_f': str(i)})
    kids += chunk(b'nSHP', shp)
    pal = b''.join(bytes(c) for c in colours) + b'\x00\x00\x00\xff' * (256 - len(colours))
    kids += chunk(b'RGBA', pal)
    open(path, 'wb').write(b'VOX ' + struct.pack('<i', 200) + chunk(b'MAIN', b'', kids))
    return len(colours)

if __name__ == '__main__':
    src, out = sys.argv[1], sys.argv[2]
    name = sys.argv[3] if len(sys.argv) > 3 else os.path.basename(os.path.normpath(src))
    os.makedirs(out, exist_ok=True)
    every = []
    for cdir in sorted(d for d in glob.glob(os.path.join(src, '*')) if os.path.isdir(d)):
        fs = sorted(glob.glob(os.path.join(cdir, '*.vox')))
        if not fs: continue
        frames = [read_vox(f) for f in fs]
        every += frames
        clip = os.path.basename(cdir)
        n = write_anim(os.path.join(out, '%s_%s.vox' % (name, clip)), frames)
        print('%s_%s.vox  %d frames, %d colours' % (name, clip, len(frames), n))
    n = write_anim(os.path.join(out, '%s_all.vox' % name), every)
    print('%s_all.vox  %d frames, %d colours' % (name, len(every), n))
