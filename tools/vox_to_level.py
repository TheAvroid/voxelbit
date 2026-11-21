"""vox_to_level.py -- ANY MagicaVoxel scene -> a level .vox the engine loads as THE LEVEL (fps.bat's V2_LEVEL_VOX).
(user 2026-11-10: "take the castle.vox file on the desktop and put it in fps.bat")

    py -3 tools/vox_to_level.py <scene.vox> <name>
        -> game/assets/level/<name>.vox + <name>.maps + <name>_preview.png

A MagicaVoxel scene is many models placed by a tree of transforms (nTRN / nGRP / nSHP, 24 rotations, hidden layers).
This walks that tree, puts every voxel where MagicaVoxel shows it (a model's voxel centre minus half its size, turned,
moved), drops what overlaps, and writes the whole thing back out as plain pieces of <= 256 a side with plain moves --
the shape the level loader composes (World::loadLevel / toWorldWhole). One source voxel = one 10 cm voxel.

THE LEVEL'S COLOUR TRAPS, handled here (see fps_map5.py):
  * the engine exposes a level ~2x: every colour goes through the tone curve 229.5 * (v / 255) ^ 1.35;
  * any colour with g > r + 24 and g > b + 24 becomes the wood's GRASS material, which draws WHITE in a level --
    such greens get their blue lifted just off the rule;
  * (2, 104, 200) is the water sentinel -- nudged off it.
The level table has roughly 100 free entries: more colours than that and the extra voxels come back as air (the load
log's "lost") -- this warns over 100.
"""
import math
import os
import struct
import sys

import numpy as np
from PIL import Image

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
LEVEL = os.path.join(ROOT, 'game', 'assets', 'level')
MAX_AXIS = 256


def rd_dict(b, o):
    n = struct.unpack_from('<i', b, o)[0]
    o += 4
    r = {}
    for _ in range(n):
        ln = struct.unpack_from('<i', b, o)[0]; o += 4; k = b[o:o + ln].decode('latin1'); o += ln
        ln = struct.unpack_from('<i', b, o)[0]; o += 4; v = b[o:o + ln].decode('latin1'); o += ln
        r[k] = v
    return r, o


def rot(byte):
    b = int(byte)
    R = np.zeros((3, 3), dtype=np.int64)
    i0, i1 = b & 3, (b >> 2) & 3
    i2 = 3 - i0 - i1
    R[0, i0] = -1 if (b >> 4) & 1 else 1
    R[1, i1] = -1 if (b >> 5) & 1 else 1
    R[2, i2] = -1 if (b >> 6) & 1 else 1
    return R


def load_scene(path):
    """Every shown voxel of a MagicaVoxel file: (N, 3) int32 world coords (z up) and (N,) palette indices, + palette."""
    d = open(path, 'rb').read()
    if d[:4] != b'VOX ':
        raise SystemExit('%s is not a MagicaVoxel file' % path)
    i = 8
    n, m = struct.unpack_from('<ii', d, i + 4)
    i += 12 + n
    end = i + m
    models, sizes, nodes, hidden, pal = [], [], {}, set(), None
    while i < end:
        cid = d[i:i + 4]
        n, m = struct.unpack_from('<ii', d, i + 4)
        body = d[i + 12:i + 12 + n]
        i += 12 + n + m
        if cid == b'SIZE':
            sizes.append(struct.unpack_from('<iii', body))
        elif cid == b'XYZI':
            c = struct.unpack_from('<i', body)[0]
            models.append(np.frombuffer(body, dtype=np.uint8, count=c * 4, offset=4).reshape(-1, 4))
        elif cid == b'nTRN':
            nid = struct.unpack_from('<i', body)[0]
            att, o = rd_dict(body, 4)
            child, _res, layer, _nf = struct.unpack_from('<iiii', body, o)
            fr, o = rd_dict(body, o + 16)
            nodes[nid] = ('T', child, layer, att, fr)
        elif cid == b'nGRP':
            nid = struct.unpack_from('<i', body)[0]
            att, o = rd_dict(body, 4)
            k = struct.unpack_from('<i', body, o)[0]
            nodes[nid] = ('G', list(struct.unpack_from('<%di' % k, body, o + 4)), att)
        elif cid == b'nSHP':
            nid = struct.unpack_from('<i', body)[0]
            att, o = rd_dict(body, 4)
            nodes[nid] = ('S', struct.unpack_from('<i', body, o + 4)[0], att)
        elif cid == b'LAYR':
            lid = struct.unpack_from('<i', body)[0]
            att, _o = rd_dict(body, 4)
            if att.get('_hidden') == '1':
                hidden.add(lid)
        elif cid == b'RGBA':
            pal = np.frombuffer(body, dtype=np.uint8).reshape(256, 4)[:, :3].copy()
    out = []

    def walk(nid, R, t):
        nd = nodes[nid]
        if nd[0] == 'T':
            _, child, layer, att, fr = nd
            if att.get('_hidden') == '1' or layer in hidden:
                return
            Rl = rot(fr['_r']) if '_r' in fr else np.eye(3, dtype=np.int64)
            tl = np.array(list(map(int, fr['_t'].split())), dtype=np.float64) if '_t' in fr else np.zeros(3)
            walk(child, R @ Rl, R @ tl + t)
        elif nd[0] == 'G':
            if nd[2].get('_hidden') == '1':
                return
            for c in nd[1]:
                walk(c, R, t)
        else:
            v = models[nd[1]]
            s = np.array(sizes[nd[1]], dtype=np.float64)
            c = v[:, :3].astype(np.float64) + 0.5 - s / 2.0
            out.append((np.floor(c @ R.T.astype(np.float64) + t).astype(np.int32), v[:, 3].copy()))

    if not nodes:   # (an old single-model file: no scene tree)
        out = [(models[0][:, :3].astype(np.int32), models[0][:, 3].copy())]
    else:
        walk(0, np.eye(3, dtype=np.int64), np.zeros(3))
    if pal is None:
        raise SystemExit('no palette (RGBA) in %s' % path)
    return np.concatenate([o[0] for o in out]), np.concatenate([o[1] for o in out]), pal


def level_colour(c):
    c = [int(round(229.5 * (v / 255.0) ** 1.35)) for v in c]
    # (greens are no longer lifted off the grass rule: since 2026-11-10 World::buildLevelPalette applies that rule to
    #  arcade.vox alone, and every other level keeps its greens as they are)
    if tuple(c) == (2, 104, 200):                # (the water sentinel)
        c[2] = 201
    return tuple(c)


def chunk(cid, content, children=b''):
    return cid + struct.pack('<II', len(content), len(children)) + content + children


def s_dict(dct):
    out = struct.pack('<i', len(dct))
    for k, v in dct.items():
        out += struct.pack('<i', len(k)) + k + struct.pack('<i', len(v)) + v
    return out


def cuts(n):
    k = int(math.ceil(n / float(MAX_AXIS)))
    e = [int(round(i * n / float(k))) for i in range(k + 1)]
    return [(e[i], e[i + 1]) for i in range(k)]


def main():
    if len(sys.argv) != 3:
        raise SystemExit(__doc__)
    src, name = sys.argv[1], sys.argv[2].lower()
    xyz, ci, pal = load_scene(src)
    p = (xyz - xyz.min(0)).astype(np.int64)
    ext = p.max(0) + 1
    lin = (p[:, 2] * ext[1] + p[:, 1]) * ext[0] + p[:, 0]
    _u, last = np.unique(lin[::-1], return_index=True)          # (overlaps: the later instance wins)
    keep = len(lin) - 1 - last
    p, ci = p[keep], ci[keep]
    used = np.unique(ci)
    print('%s: %d voxels shown, %d after overlaps, %d colours; %d x %d x %d = %.1f x %.1f x %.1f m'
          % (src, len(xyz), len(p), len(used), ext[0], ext[1], ext[2], ext[0] * 0.1, ext[1] * 0.1, ext[2] * 0.1))
    if len(used) > 100:
        print('WARNING: %d colours -- over the level table\'s ~100 free entries; the rest load as air' % len(used))
    newpal = [level_colour(pal[k]) for k in range(256)]
    write_level(p, ci, newpal, name, os.path.basename(src))


def write_level(p, ci, newpal, name, src_label, spawn=None):
    """Voxels (N, 3: x across, y along -- the level's z --, z up; >= 0) of palette indices ci (1..255) and the 256
    level colours -> game/assets/level/<name>.vox + .maps + _preview.png (also tools/live_lidar_test.py's writer)."""
    p = np.asarray(p, dtype=np.int64)
    ci = np.asarray(ci, dtype=np.uint8)
    ext = p.max(0) + 1
    # PIECES of <= 256 a side, each its own model with a plain move to its middle (the shape fps_map*.py writes)
    xs, ys, zs = cuts(int(ext[0])), cuts(int(ext[1])), cuts(int(ext[2]))
    bx = np.searchsorted([a for a, _ in xs], p[:, 0], side='right') - 1
    by = np.searchsorted([a for a, _ in ys], p[:, 1], side='right') - 1
    bz = np.searchsorted([a for a, _ in zs], p[:, 2], side='right') - 1
    piece = (bx * len(ys) + by) * len(zs) + bz
    order = np.argsort(piece, kind='stable')
    p, ci, piece = p[order], ci[order], piece[order]
    bounds = np.searchsorted(piece, np.arange(len(xs) * len(ys) * len(zs) + 1))
    pieces = []
    for k in range(len(xs) * len(ys) * len(zs)):
        a, b = bounds[k], bounds[k + 1]
        if a == b:
            continue
        ix, rem = divmod(k, len(ys) * len(zs))
        iy, iz = divmod(rem, len(zs))
        (x0, x1), (y0, y1), (z0, z1) = xs[ix], ys[iy], zs[iz]
        v = np.stack([p[a:b, 0] - x0, p[a:b, 1] - y0, p[a:b, 2] - z0, ci[a:b]], axis=1).astype(np.uint8)
        pieces.append((x0, y0, z0, x1 - x0, y1 - y0, z1 - z0, v))
    body = b''
    for (_x0, _y0, _z0, sx, sy, sz, v) in pieces:
        body += chunk(b'SIZE', struct.pack('<III', sx, sy, sz))
        body += chunk(b'XYZI', struct.pack('<I', len(v)) + v.tobytes())
    body += chunk(b'nTRN', struct.pack('<i', 0) + s_dict({}) + struct.pack('<iiii', 1, -1, -1, 1) + s_dict({}))
    kids = [2 + 2 * i for i in range(len(pieces))]
    body += chunk(b'nGRP', struct.pack('<i', 1) + s_dict({}) + struct.pack('<i', len(kids)) +
                  b''.join(struct.pack('<i', k) for k in kids))
    for i, (x0, y0, z0, sx, sy, sz, _v) in enumerate(pieces):
        t = b'%d %d %d' % (x0 + sx // 2, y0 + sy // 2, z0 + sz // 2)
        body += chunk(b'nTRN', struct.pack('<i', 2 + 2 * i) + s_dict({}) +
                      struct.pack('<iiii', 3 + 2 * i, -1, 0, 1) + s_dict({b'_t': t}))
        body += chunk(b'nSHP', struct.pack('<i', 3 + 2 * i) + s_dict({}) + struct.pack('<i', 1) +
                      struct.pack('<i', i) + s_dict({}))
    for layer in range(8):
        body += chunk(b'LAYR', struct.pack('<i', layer) + s_dict({b'_name': b'', b'_hidden': b'0'}) + struct.pack('<i', -1))
    rgba = b''.join(struct.pack('<BBBB', c[0], c[1], c[2], 255) for c in newpal[:255]) + struct.pack('<BBBB', 0, 0, 0, 255)
    body += chunk(b'RGBA', rgba)
    out = os.path.join(LEVEL, name + '.vox')
    open(out, 'wb').write(b'VOX ' + struct.pack('<I', 150) + chunk(b'MAIN', b'', body))
    print('wrote %s -- %d pieces, %.1f MB' % (out, len(pieces), os.path.getsize(out) / 1e6))
    with open(os.path.join(LEVEL, name + '.maps'), 'w', newline='\n') as f:
        f.write('# %s in grid VOXELS: name x0 z0 x1 z1 -- written by tools/vox_to_level.py from %s\n' % (name, src_label))
        # (+ "sx sz": where you arrive, when the caller chose it -- World::LevelMap::spawnX)
        f.write('%s 0 0 %d %d%s\n' % (name, ext[0], ext[1], '' if spawn is None else ' %d %d' % (spawn[0], spawn[1])))
    # the preview: the top voxel of each column, shaded by height (north = +y up the image)
    hz = np.full((ext[1], ext[0]), -1, np.int32)
    col = np.zeros((ext[1], ext[0], 3), np.uint8)
    o = np.argsort(p[:, 2], kind='stable')
    q = p[o]
    hz[q[:, 1], q[:, 0]] = q[:, 2]
    col[q[:, 1], q[:, 0]] = np.array(newpal, dtype=np.uint8)[ci[o].astype(int) - 1]
    shade = (0.55 + 0.45 * np.maximum(hz, 0) / max(1, hz.max()))[..., None]
    Image.fromarray((col * shade).astype(np.uint8)[::-1]).save(os.path.join(LEVEL, name + '_preview.png'))
    print('preview written')


if __name__ == '__main__':
    main()
