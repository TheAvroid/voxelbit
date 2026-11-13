"""car_parts.py -- the Desktop lambo.vox (source/levels/lambo_source.vox) split into the drivable car's parts
(user 2026-11-10: "let the player right click on the car to enter it ... wasds to navigate" + "make it red" + "make the
wheels turn off grid"): game/assets/vehicles/lambo_body.vox (the body, its lime paint turned red) and lambo_wheel.vox
(one wheel, its axle along x) -- drawn as five moving pieces by ForestApp::tickCar (player/app_car.cpp), the wheels
spinning and steering smoothly, not on the voxel grid. Prints where each wheel sits for app_car.cpp's kCarWheel.
"""
import os
import struct
import sys

import numpy as np

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import vox_to_level as v  # noqa: E402

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
SRC = os.path.join(ROOT, 'source', 'levels', 'lambo_source.vox')
OUT = os.path.join(ROOT, 'game', 'assets', 'vehicles')
RED = {121: (200, 24, 26), 122: (158, 18, 22)}   # the lime body and its shade -> red


def parts():
    d = open(SRC, 'rb').read()
    nodes, models, sizes, pal = {}, [], [], None
    i = 8
    n, m = struct.unpack_from('<ii', d, i + 4)
    i += 12 + n
    end = i + m
    while i < end:
        cid = d[i:i + 4]
        n, m = struct.unpack_from('<ii', d, i + 4)
        body = d[i + 12:i + 12 + n]
        i += 12 + n + m
        if cid == b'SIZE':
            sizes.append(struct.unpack_from('<iii', body))
        elif cid == b'XYZI':
            c = struct.unpack_from('<i', body)[0]
            models.append(np.frombuffer(body, np.uint8, c * 4, 4).reshape(-1, 4))
        elif cid == b'nTRN':
            nid = struct.unpack_from('<i', body)[0]
            att, o = v.rd_dict(body, 4)
            child, _r, _l, _n = struct.unpack_from('<iiii', body, o)
            fr, o = v.rd_dict(body, o + 16)
            nodes[nid] = ('T', child, att, fr)
        elif cid == b'nGRP':
            nid = struct.unpack_from('<i', body)[0]
            att, o = v.rd_dict(body, 4)
            k = struct.unpack_from('<i', body, o)[0]
            nodes[nid] = ('G', list(struct.unpack_from('<%di' % k, body, o + 4)))
        elif cid == b'nSHP':
            nid = struct.unpack_from('<i', body)[0]
            att, o = v.rd_dict(body, 4)
            nodes[nid] = ('S', struct.unpack_from('<i', body, o + 4)[0])
        elif cid == b'RGBA':
            pal = np.frombuffer(body, np.uint8).reshape(256, 4).copy()
    out = {}

    def walk(nid, R, t, name):
        nd = nodes[nid]
        if nd[0] == 'T':
            Rl = v.rot(nd[3]['_r']) if '_r' in nd[3] else np.eye(3, dtype=np.int64)
            tl = np.array(list(map(int, nd[3]['_t'].split())), float) if '_t' in nd[3] else np.zeros(3)
            walk(nd[1], R @ Rl, R @ tl + t, nd[2].get('_name', name))
        elif nd[0] == 'G':
            for c in nd[1]:
                walk(c, R, t, name)
        else:
            vv = models[nd[1]]
            s = np.array(sizes[nd[1]], float)
            w = (vv[:, :3].astype(float) + 0.5 - s / 2) @ R.T.astype(float) + t
            out[name] = (w, vv[:, 3].copy())

    walk(0, np.eye(3, dtype=np.int64), np.zeros(3), '')
    return out, pal


def write_vox(path, w, ci, pal):
    cells = np.floor(w - w.min(0) + 1e-6).astype(int)
    size = cells.max(0) + 1
    data = np.concatenate([cells.astype(np.uint8), ci[:, None].astype(np.uint8)], axis=1)

    def chunk(cid, content):
        return cid + struct.pack('<II', len(content), 0) + content
    body = chunk(b'SIZE', struct.pack('<III', *size)) + chunk(b'XYZI', struct.pack('<I', len(data)) + data.tobytes())
    body += chunk(b'RGBA', pal[:, :4].tobytes())
    open(path, 'wb').write(b'VOX ' + struct.pack('<I', 150) + b'MAIN' + struct.pack('<II', 0, len(body)) + body)
    return size


def main():
    os.makedirs(OUT, exist_ok=True)
    p, pal = parts()
    for k, c in RED.items():
        pal[k - 1, :3] = c
    bw, bc = p['body']
    bsize = write_vox(os.path.join(OUT, 'lambo_body.vox'), bw, bc, pal)
    ww, wc = p['wheel_fl']
    wsize = write_vox(os.path.join(OUT, 'lambo_wheel.vox'), ww, wc, pal)
    # WHERE EACH PIECE SITS, in voxels from the ground under the body's middle (x across, y along -- the FRONT at -y --,
    # z up): the wheels' bottom is the ground
    ground = min(p[n][0][:, 2].min() for n in p if n.startswith('wheel')) - 0.5
    mid = (bw.min(0) + bw.max(0)) / 2
    print('body size (MV x across, y along, z up)', tuple(bsize), 'its middle over the ground', round(mid[2] - ground, 2))
    print('wheel size', tuple(wsize))
    for n in ('wheel_fl', 'wheel_fr', 'wheel_bl', 'wheel_br'):
        w = p[n][0]
        c = (w.min(0) + w.max(0)) / 2
        print(n, 'centre from the body middle: across %.1f along %.1f up-from-ground %.1f' % (c[0] - mid[0], c[1] - mid[1], c[2] - ground))


if __name__ == '__main__':
    main()
