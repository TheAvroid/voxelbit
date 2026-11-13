"""A MAGICAVOXEL CAR -> the engine's vehicle files (user 2026-11-13: "I want you to replace the current car in the game with
the car.vox on the desktop").

    py -3 tools/vox_vehicle.py --src source/vehicles/car/car.vox --name car

The .vox is a scene of named parts already at 10 cm voxels: `body` and `wheel_fl` `wheel_fr` `wheel_bl` `wheel_br` (front /
back, left / right), each turned and placed by its nTRN (_r, _t). The car's own frame is found from the wheels: FORWARD is
from the back wheels' middle to the front wheels', RIGHT from the left wheels to the right ones, UP the scene's +z. Written
the way tools/voxelize_vehicle.py writes a car (read by ForestApp::readVehicle, player/app_car.cpp):
    game/assets/vehicles/<name>_body.vox, <name>_wheel.vox (front), <name>_wheel_rear.vox, <name>.vehicle
    .vox axes: x across (+ the right), y along (the nose at 0, + toward the back), z up
    .vehicle: bodyup = the body box's middle over the ground (the wheels' lowest voxel), wheelpos across / along from the
    body's middle and the hub's height over the ground, voxels; wheelr_m, wheelbase_m; the drive, steering, camera and
    reach of the sports car it replaces unless given.
"""
import argparse, os, struct
import numpy as np

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
OUT = os.path.join(ROOT, 'game', 'assets', 'vehicles')
VOX = 0.1


def read_scene(path):
    d = open(path, 'rb').read()
    assert d[:4] == b'VOX ', path

    def rstr(p):
        n, = struct.unpack_from('<i', d, p)
        return d[p + 4:p + 4 + n].decode('utf-8', 'replace'), p + 4 + n

    def rdict(p):
        k, = struct.unpack_from('<i', d, p)
        p += 4
        out = {}
        for _ in range(k):
            a, p = rstr(p)
            b, p = rstr(p)
            out[a] = b
        return out, p

    def chunks(o, end):
        while o < end:
            cid = d[o:o + 4]
            n, m = struct.unpack_from('<ii', d, o + 4)
            yield cid, o + 12, n, m
            o += 12 + n + m

    models, pal, trn, shp = [], None, {}, {}
    size = None
    for cid, p, n, m in chunks(8, len(d)):
        for c2, p2, n2, m2 in chunks(p + n, p + n + m):
            if c2 == b'SIZE':
                size = struct.unpack_from('<iii', d, p2)
            elif c2 == b'XYZI':
                k, = struct.unpack_from('<i', d, p2)
                v = np.frombuffer(d, np.uint8, 4 * k, p2 + 4).reshape(-1, 4).astype(np.int64)
                models.append((np.array(size), v))
            elif c2 == b'RGBA':
                pal = np.frombuffer(d, np.uint8, 1024, p2).reshape(256, 4)
            elif c2 == b'nTRN':
                nid, = struct.unpack_from('<i', d, p2)
                attr, q = rdict(p2 + 4)
                child, = struct.unpack_from('<i', d, q)
                fr, _ = rdict(q + 16)
                trn[nid] = (attr.get('_name', ''), child, fr)
            elif c2 == b'nSHP':
                nid, = struct.unpack_from('<i', d, p2)
                attr, q = rdict(p2 + 4)
                mid, = struct.unpack_from('<i', d, q + 4)
                shp[nid] = mid
    parts = {}
    for nid, (name, child, fr) in trn.items():
        if child in shp and name:
            parts[name] = (models[shp[child]], fr)
    return parts, pal


def rot(r):
    """MagicaVoxel's packed rotation byte -> 3x3"""
    r = int(r)
    i0, i1 = r & 3, (r >> 2) & 3
    i2 = 3 - i0 - i1
    R = np.zeros((3, 3))
    R[0, i0] = -1 if r & 16 else 1
    R[1, i1] = -1 if r & 32 else 1
    R[2, i2] = -1 if r & 64 else 1
    return R


def placed(model, fr):
    """a part's voxels' middles in the scene (float), and their colour indices"""
    size, v = model
    R = rot(fr.get('_r', '4'))   # (4: the identity -- rows 0, 1, 2)
    t = np.array([float(x) for x in fr.get('_t', '0 0 0').split()])
    local = v[:, :3] + 0.5 - size // 2
    return local @ R.T + t, v[:, 3]


def write_vox(path, mv, ci, pal):
    size = mv.max(0) + 1
    assert size.max() <= 256, size
    def chunk(cid, content, children=b''):
        return cid + struct.pack('<ii', len(content), len(children)) + content + children
    body = chunk(b'SIZE', struct.pack('<III', *[int(s) for s in size]))
    body += chunk(b'XYZI', struct.pack('<I', len(mv)) + np.concatenate([mv, ci[:, None]], 1).astype(np.uint8).tobytes())
    body += chunk(b'RGBA', pal.astype(np.uint8).tobytes())
    open(path, 'wb').write(b'VOX ' + struct.pack('<I', 150) + chunk(b'MAIN', b'', body))
    return size


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument('--src', required=True)
    ap.add_argument('--name', required=True)
    ap.add_argument('--drive', default='6.00 72.00 18.00 4.00 9.00')   # (the sports car's: 0-100 in ~5 s, 260 top)
    ap.add_argument('--steer', default='0.55 18.00 16.00')
    ap.add_argument('--cam', default='6.00 1.50')
    ap.add_argument('--reach', default='5.0')
    a = ap.parse_args()
    src = a.src if os.path.isabs(a.src) else os.path.join(ROOT, a.src)
    parts, pal = read_scene(src)
    need = ['body', 'wheel_fl', 'wheel_fr', 'wheel_bl', 'wheel_br']
    miss = [k for k in need if k not in parts]
    assert not miss, 'missing parts %s (have %s)' % (miss, sorted(parts))
    P = {k: placed(*parts[k]) for k in need}
    hub = {k: (P[k][0].min(0) + P[k][0].max(0)) / 2 for k in need if k.startswith('wheel')}   # (each wheel's box middle)
    # THE CAR'S FRAME, off its wheels
    fwd = (hub['wheel_fl'] + hub['wheel_fr']) / 2 - (hub['wheel_bl'] + hub['wheel_br']) / 2
    fwd[2] = 0
    fwd /= np.linalg.norm(fwd)
    right = (hub['wheel_fr'] + hub['wheel_br']) / 2 - (hub['wheel_fl'] + hub['wheel_bl']) / 2
    right[2] = 0
    right -= fwd * (right @ fwd)
    right /= np.linalg.norm(right)
    up = np.array([0.0, 0.0, 1.0])
    print('  forward %s, right %s (scene axes)' % (np.round(fwd, 3), np.round(right, 3)))

    def frame(p):   # scene -> (across + right, along + back, up)
        return np.stack([p @ right, -(p @ fwd), p @ up], 1)

    allp = np.concatenate([P[k][0] for k in need])
    ground = (allp @ up).min() - 0.5           # (the lowest voxel's bottom)
    bp, bci = P['body']
    bf = frame(bp)
    blo = np.floor(bf.min(0)).astype(np.int64)
    bmv = np.floor(bf - blo).astype(np.int64)
    bsize = write_vox(os.path.join(OUT, a.name + '_body.vox'), bmv, bci, pal)
    bmid = blo + bsize / 2.0                   # the body box's middle, car frame
    lines = ['# written by tools/vox_vehicle.py from %s -- read by ForestApp::readVehicle (player/app_car.cpp)' % os.path.relpath(src, ROOT).replace('\\', '/'),
             '# lengths in VOXELS (10 cm) unless the key says _m; across + = the right, along + = toward the back',
             'kind car', 'body game/assets/vehicles/%s_body.vox' % a.name, 'bodyup %.2f' % (bmid[2] - ground)]
    for k, fn in (('wheel_fr', '_wheel.vox'), ('wheel_br', '_wheel_rear.vox')):
        wp, wci = P[k]
        wf = frame(wp)
        wlo = np.floor(wf.min(0)).astype(np.int64)
        write_vox(os.path.join(OUT, a.name + fn), np.floor(wf - wlo).astype(np.int64), wci, pal)
    lines += ['wheel game/assets/vehicles/%s_wheel.vox' % a.name, 'rearwheel game/assets/vehicles/%s_wheel_rear.vox' % a.name]
    alongs = {}
    for k in ('wheel_fr', 'wheel_fl', 'wheel_br', 'wheel_bl'):
        h = frame(hub[k][None])[0]
        alongs[k] = h[1] - bmid[1]
        lines.append('wheelpos %.2f %.2f %.2f %d' % (h[0] - bmid[0], h[1] - bmid[1], h[2] - ground, 1 if k in ('wheel_fr', 'wheel_fl') else 0))
    wf = frame(P['wheel_fr'][0])
    wr_m = (wf[:, 2].max() - wf[:, 2].min() + 1) / 2 * VOX
    wb = (alongs['wheel_br'] + alongs['wheel_bl']) / 2 - (alongs['wheel_fr'] + alongs['wheel_fl']) / 2
    lines += ['wheelr_m %.3f' % wr_m, 'wheelbase_m %.2f' % (wb * VOX), 'drive_m %s' % a.drive, 'steer %s' % a.steer,
              'box_m %.2f %.2f %.2f' % (bsize[1] * VOX / 2, bsize[0] * VOX / 2, bsize[2] * VOX / 2),
              'cam_m %s' % a.cam, 'reach_m %s' % a.reach, 'spin_dps 45']
    open(os.path.join(OUT, a.name + '.vehicle'), 'w', newline='\n').write('\n'.join(lines) + '\n')
    print('  %s_body.vox %s' % (a.name, tuple(int(s) for s in bsize)))
    print('  ' + '\n  '.join(lines[2:]))


if __name__ == '__main__':
    main()
