"""voxelize_bus.py -- THE BUS for fps.bat (user 2026-11-12: "design a highly detailed bus. Try to find a high quality model
somewhere and voxelize it" + "recolor the white bus to yellow. keep the roof white" + "give me controls to move the bus
around the map and rotate it").

    py -3 tools/voxelize_bus.py   -> game/assets/vehicles/bus_body.vox, bus_wheel.vox, bus_wheel_rear.vox, bus.vehicle
                                     + source/vehicles/transit_bus/bus_preview.png (four flat views)

SOURCE: kurtismedia's "Transit Bus | Two Service Doors (variant)" (Sketchfab 80ccd0ba61af4c0cbc862db81b85a3e1, CC-BY 4.0,
1.9 M triangles: a full interior -- seats, poles, grab rails, stop buttons, the driver's cab and dials, lamps, mirrors,
suspension) in source/vehicles/transit_bus/transit_bus.glb. Credited in game/assets/vehicles/CREDITS.txt.

WHAT IS DONE TO IT:
- The rig's control widgets (every `material_0` mesh -- the 3D viewport-control text, the shape-key sliders) and the two
  Viewport_Indicator dots are dropped: they float metres off the bus.
- The file has NO textures and most materials' factors are plain white (Blender's node colours did not survive the
  export), so every material is given its colour here (COLOURS). The paint, Exterior_Main, is school-bus YELLOW below the
  roof line and WHITE above it (y >= ROOF_Y) -- "keep the roof white".
- MIRRORED to a left-hand-drive bus: the model is a UK one (the driver at -x, the doors on the kerb side +x with the nose
  at +z). Turned across x: the driver sits on the left and the doors open on the right, as on the roads the game is set.
- A HOLLOW SHELL at 10 cm, as authored: only the voxels the surfaces pass through, so the inside stays air and the seats,
  poles and cab are inside it. The windows are left OPEN (GLASS = None): the engine has no see-through voxel, and dark
  glass hid every seat. Set GLASS to a colour to glaze them.
- The four wheels come out as their OWN models, each voxelized round its own axle (a grid centred on the hub, so it rolls
  true), hub facing +x (the right side; ForestApp::tickCar turns the left ones about). Front and rear differ (the rear
  is the dual, dished one).

THE .vox AXES (car_parts.py's, what player/app_car.cpp reads): x ACROSS (+ = the bus's right), y ALONG with the NOSE at
y 0 (+ = toward the back), z UP.

bus.vehicle -- the spec ForestApp::loadCar reads when a level's .car names "bus" (key value lines, voxels unless noted).
"""
import json
import os
import struct
import sys

import numpy as np
from PIL import Image

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
GLB = os.path.join(ROOT, 'source', 'vehicles', 'transit_bus', 'transit_bus.glb')
OUT = os.path.join(ROOT, 'game', 'assets', 'vehicles')
VOX = 0.1
SAMPLE = 0.45                 # lattice step on a triangle, in voxels
ROOF_Y = 2.48                 # the paint above this (m, from the tyres' bottom) stays white
GLASS = None                  # None: the windows are open; an (r, g, b): glazed in that colour
SKIP_MATS = {'material_0', 'Viewport_Indicator_L', 'Viewport_Indicator_R'}
WHEEL_GROUPS = {'front_r': 'wheel_f.r_100', 'front_l': 'wheel f.l_106', 'rear_l': 'wheel b.l_111', 'rear_r': 'wheel b.r_116'}

YELLOW = (246, 186, 18)
WHITE = (236, 236, 232)
COLOURS = {
    'Exterior_Main': YELLOW, 'Roof_Panel': WHITE,
    'Rubber': (22, 22, 24), 'Window_Frames': (24, 24, 27), 'Black_Hardware': (26, 26, 29), 'Door_Parts': (26, 26, 29),
    'Underpanel': (40, 36, 36), 'Vent': (20, 20, 22), 'Sign_Grill': (16, 16, 18), 'Brush': (58, 58, 60),
    'Wheel_Rims': (196, 194, 192), 'Passenger_Poles': (214, 176, 32), 'Metal_Grips': (186, 188, 192),
    'Rails': (186, 188, 192), 'Hinge': (96, 96, 100), 'Chair_Mounts': (92, 92, 98),
    'Steering_Wheel': (30, 30, 33), 'Driver_Casing': (26, 26, 28), 'Hud_Dials': (40, 46, 52), 'Driver_Dials_Glass': (60, 66, 72),
    'Dial_Casing': (70, 70, 74), 'Driver_Needle_Center': (24, 24, 26), 'Drivers_Dial_Needle': (230, 90, 30),
    'Casing_Hud_Panel_3': (44, 44, 48), 'Drivers_Carpet': (48, 48, 52), 'Drivers_Wall_Panel': (186, 186, 182),
    'Registration_Plates': (236, 234, 222), 'Interior_Floor': (74, 76, 82), 'Wall_Panel': (198, 198, 192),
    'Seat_Base': (58, 58, 64), 'Chair': (36, 66, 150),
    'Bulb_Fog_Light_Rear': (250, 60, 40), 'Bulb_Reverse_Light': (250, 248, 240), 'Bulb_Break_Light': (230, 30, 30),
    'Orange_Light_Glass': (250, 130, 24), 'White_Light_Glass': (238, 238, 232), 'Red_Light_Glass': (200, 22, 22),
    'Orange_Light_Glass.001': (250, 130, 24), 'White_Light_Glass.001': (238, 238, 232), 'Red_Light_Glass.001': (200, 22, 22),
    'Exterior_Light_Casing': (40, 40, 42), 'Light_Casing_Frames': (48, 48, 50), 'Light_Casing_Frames.001': (48, 48, 50),
    'Light_Films': (90, 90, 92), 'Bulb_Indicator_Left': (250, 140, 30), 'Bulb_Indicator_RIGHT': (250, 140, 30),
    'Passenger_Lights_White': (240, 240, 234), 'Passenger_Lights_Blue': (60, 92, 200), 'Bulb_Passenger_Cabin_Lights': (246, 244, 230),
    'Bulb_Door_Lights': (246, 244, 230), 'Roof_Dividers': (60, 60, 64), 'Bus_Stopping_Sign': (214, 40, 30),
    'Stop_Button_Casing': (214, 176, 32), 'Stop_Button': (190, 22, 22), 'MIrrors': (150, 166, 182),
    'Bulb_Side_Lamps.001': (250, 140, 30), 'Bulb_High_Beam_Lights': (246, 246, 238), 'Passenger_Signs': (244, 150, 20),
}
# (the glass: dropped unless GLASS says otherwise)
GLASS_MATS = {'Windows'}

# ------------------------------------------------------------------------------------------------------------ the glb
d = open(GLB, 'rb').read()
clen = struct.unpack_from('<I', d, 12)[0]
js = json.loads(d[20:20 + clen])
BIN = d[20 + clen + 8:]


def acc(ai):
    a = js['accessors'][ai]
    bv = js['bufferViews'][a['bufferView']]
    off = bv.get('byteOffset', 0) + a.get('byteOffset', 0)
    n = {'SCALAR': 1, 'VEC2': 2, 'VEC3': 3, 'VEC4': 4}[a['type']]
    dt = np.dtype({5120: np.int8, 5121: np.uint8, 5122: np.int16, 5123: np.uint16, 5125: np.uint32, 5126: np.float32}[a['componentType']])
    st = bv.get('byteStride')
    if st and st != dt.itemsize * n:
        raw = np.lib.stride_tricks.as_strided(np.frombuffer(BIN, np.uint8, offset=off), shape=(a['count'], dt.itemsize * n),
                                              strides=(st, 1))
        return raw.copy().view(dt).reshape(a['count'], n)
    return np.frombuffer(BIN, dt, a['count'] * n, off).reshape(a['count'], n)


def node_mat(n):
    if 'matrix' in n:
        return np.array(n['matrix'], dtype=np.float64).reshape(4, 4).T
    T = n.get('translation', [0, 0, 0])
    x, y, z, w = n.get('rotation', [0, 0, 0, 1])
    S = n.get('scale', [1, 1, 1])
    r = np.array([[1 - 2 * (y * y + z * z), 2 * (x * y - z * w), 2 * (x * z + y * w)],
                  [2 * (x * y + z * w), 1 - 2 * (x * x + z * z), 2 * (y * z - x * w)],
                  [2 * (x * z - y * w), 2 * (y * z + x * w), 1 - 2 * (x * x + y * y)]])
    m = np.eye(4)
    m[:3, :3] = r * np.array(S)[None, :]
    m[:3, 3] = T
    return m


parent = {}
for i, n in enumerate(js['nodes']):
    for c in n.get('children', []):
        parent[c] = i


def world_mat(ni):
    m = node_mat(js['nodes'][ni])
    while ni in parent:
        ni = parent[ni]
        m = node_mat(js['nodes'][ni]) @ m
    return m


def ancestors(ni):
    out = []
    while ni in parent:
        ni = parent[ni]
        out.append(js['nodes'][ni].get('name', ''))
    return out


MATNAMES = [m.get('name', '?') for m in js['materials']]
# every triangle, in world metres, MIRRORED across x (the left-hand-drive bus), with its material and its group
tri_parts = {k: [] for k in ['body'] + list(WHEEL_GROUPS)}
skipped = {}
for ni, n in enumerate(js['nodes']):
    if 'mesh' not in n:
        continue
    M = world_mat(ni)
    anc = ancestors(ni)
    group = 'body'
    for k, g in WHEEL_GROUPS.items():
        if g in anc:
            group = k
    for pr in js['meshes'][n['mesh']]['primitives']:
        mname = MATNAMES[pr['material']] if 'material' in pr else 'material_0'
        pos = acc(pr['attributes']['POSITION']).astype(np.float64)
        idx = acc(pr['indices']).astype(np.int64).ravel() if 'indices' in pr else np.arange(len(pos))
        if mname in SKIP_MATS or (mname in GLASS_MATS and GLASS is None):
            skipped[mname] = skipped.get(mname, 0) + len(idx) // 3
            continue
        if pr.get('mode', 4) != 4:
            continue
        wp = (M[:3, :3] @ pos.T).T + M[:3, 3]
        wp[:, 0] = -wp[:, 0]
        t = wp[idx.reshape(-1, 3)]
        tri_parts[group].append((t, mname))
print('skipped:', skipped)

ground = min(t[:, :, 1].min() for g in tri_parts.values() for t, _ in g)
print('ground (tyre bottom) y = %.3f m' % ground)


def sample(parts, origin):
    """Every surface sample -> (voxel index (N,3), colour (N,3), material id (N,)), indexes from `origin` (m)."""
    idx_all, col_all, mid_all = [], [], []
    for (t, mname) in parts:
        v0, v1, v2 = t[:, 0], t[:, 1], t[:, 2]
        e = np.maximum.reduce([np.linalg.norm(v1 - v0, axis=1), np.linalg.norm(v2 - v0, axis=1), np.linalg.norm(v2 - v1, axis=1)])
        nreq = np.maximum(1, np.ceil(e / (VOX * SAMPLE)).astype(np.int64))
        mid = MATNAMES.index(mname)
        for nn in np.unique(nreq):
            sel = np.nonzero(nreq == nn)[0]
            ii, jj = np.meshgrid(np.arange(nn + 1), np.arange(nn + 1), indexing='ij')
            keep = (ii + jj) <= nn
            a = ii[keep] / nn
            b = jj[keep] / nn
            c = 1.0 - a - b
            pts = v0[sel][:, None, :] * a[None, :, None] + v1[sel][:, None, :] * b[None, :, None] + v2[sel][:, None, :] * c[None, :, None]
            pts = pts.reshape(-1, 3)
            vi = np.floor((pts - origin) / VOX).astype(np.int64)
            col = np.tile(np.array(GLASS if mname in GLASS_MATS else COLOURS.get(mname, (128, 128, 128)), np.float64), (len(pts), 1))
            if mname == 'Exterior_Main':
                col[pts[:, 1] - ground >= ROOF_Y] = WHITE
            idx_all.append(vi)
            col_all.append(col)
            mid_all.append(np.full(len(pts), mid, np.int64))
    return np.concatenate(idx_all), np.concatenate(col_all), np.concatenate(mid_all)


def resolve(vi, col):
    """One colour a voxel: the colour MOST of its samples wear (not the mean -- yellow beside black is not olive)."""
    lo = vi.min(0)
    vi = vi - lo
    dims = vi.max(0) + 1
    flat = (vi[:, 0] * dims[1] + vi[:, 1]) * dims[2] + vi[:, 2]
    ckey = (col[:, 0].astype(np.int64) << 16) | (col[:, 1].astype(np.int64) << 8) | col[:, 2].astype(np.int64)
    pair = flat * (1 << 24) + ckey
    up, cnt = np.unique(pair, return_counts=True)
    vox = up >> 24
    order = np.lexsort((-cnt, vox))
    up, vox = up[order], vox[order]
    first = np.r_[True, vox[1:] != vox[:-1]]
    vox, key = vox[first], up[first] & 0xFFFFFF
    x = vox // (dims[1] * dims[2])
    y = (vox // dims[2]) % dims[1]
    z = vox % dims[2]
    rgb = np.stack([(key >> 16) & 255, (key >> 8) & 255, key & 255], axis=1)
    return np.stack([x, y, z], axis=1) + lo, rgb


# ------------------------------------------------------------------------------------------------------------ the body
vi, col, _m = sample(tri_parts['body'], np.array([0.0, ground, 0.0]))
bvox, brgb = resolve(vi, col)
print('body: %d voxels' % len(bvox))


# ------------------------------------------------------------------------------------------------------------ the wheels
def wheel(key):
    parts = tri_parts[key]
    allp = np.concatenate([t.reshape(-1, 3) for t, _ in parts])
    lo, hi = allp.min(0), allp.max(0)
    c = (lo + hi) / 2
    r = max(hi[1] - lo[1], hi[2] - lo[2]) / 2
    n = int(np.ceil(r / VOX))              # the grid -n..n-1 round the hub in y and z: the hub on a voxel corner
    origin = np.array([lo[0], c[1] - n * VOX, c[2] - n * VOX])
    vi, col, _ = sample(parts, origin)
    vi[:, 1:] = np.clip(vi[:, 1:], 0, 2 * n - 1)
    v, rgb = resolve(vi, col)
    return v, rgb, c, n


wheels = {k: wheel(k) for k in WHEEL_GROUPS}

# ------------------------------------------------------------------------------------------------------------ write
# the grid's axes (x across, y up, z along the glb's +z = the nose) -> the .vox's (x across, y along nose-first, z up)
pal_cols = {}


def pal_index(rgb):
    out = np.zeros(len(rgb), np.uint8)
    for i, c in enumerate(map(tuple, rgb)):
        if c not in pal_cols:
            pal_cols[c] = len(pal_cols) + 1
            if len(pal_cols) > 255:
                sys.exit('more than 255 colours')
        out[i] = pal_cols[c]
    return out


def to_mv(v):
    """grid (x, y up, z nose+) -> MV (x, y nose at 0, z up), from 0"""
    x = v[:, 0] - v[:, 0].min()
    up = v[:, 1] - v[:, 1].min()
    along = v[:, 2].max() - v[:, 2]
    return np.stack([x, along, up], axis=1)


def write_vox(path, mv, ci, pal):
    size = mv.max(0) + 1
    if size.max() > 256:
        sys.exit('%s: %s is over 256 on a side' % (path, size))
    data = np.concatenate([mv.astype(np.uint8), ci[:, None]], axis=1)

    def chunk(cid, content):
        return cid + struct.pack('<II', len(content), 0) + content
    rgba = b''
    for i in range(256):
        c = pal[i] if i < len(pal) else (0, 0, 0)
        rgba += struct.pack('<BBBB', int(c[0]), int(c[1]), int(c[2]), 255)
    body = chunk(b'SIZE', struct.pack('<III', *[int(s) for s in size])) + chunk(b'XYZI', struct.pack('<I', len(data)) + data.tobytes())
    body += chunk(b'RGBA', rgba)
    open(path, 'wb').write(b'VOX ' + struct.pack('<I', 150) + b'MAIN' + struct.pack('<II', 0, len(body)) + body)
    return size


bci = pal_index(brgb)
wci = {k: pal_index(w[1]) for k, w in wheels.items()}
pal = [None] * len(pal_cols)
for c, i in pal_cols.items():
    pal[i - 1] = c
os.makedirs(OUT, exist_ok=True)
bmv = to_mv(bvox)
bsize = write_vox(os.path.join(OUT, 'bus_body.vox'), bmv, bci, pal)
# the right side's wheels are the models (hub out at +x); the far side's are the same turned about by the engine
wsize = write_vox(os.path.join(OUT, 'bus_wheel.vox'), to_mv(wheels['front_r'][0]), wci['front_r'], pal)
rsize = write_vox(os.path.join(OUT, 'bus_wheel_rear.vox'), to_mv(wheels['rear_r'][0]), wci['rear_r'], pal)
print('body %s  wheel %s  rear wheel %s  (MV x across, y along, z up), %d colours' % (tuple(bsize), tuple(wsize), tuple(rsize), len(pal)))

# WHERE THE PIECES SIT, in voxels: the body's middle over the ground; each wheel's hub from the body's middle (across +
# = right, along + = toward the back), and up from the ground
bmid_x = (bvox[:, 0].min() + bvox[:, 0].max() + 1) / 2.0 * VOX              # m, grid x (mirrored glb x)
bmid_up = (bvox[:, 1].min() + bvox[:, 1].max() + 1) / 2.0                    # voxels over the ground
bmid_z = (bvox[:, 2].min() + bvox[:, 2].max() + 1) / 2.0 * VOX               # m, glb z (+ = the nose)
lines = ['# written by tools/voxelize_bus.py -- read by ForestApp::loadCar (player/app_car.cpp) when a .car names "bus"',
         '# lengths in VOXELS (10 cm) unless the key says _m; across + = the right, along + = toward the back',
         'body game/assets/vehicles/bus_body.vox', 'wheel game/assets/vehicles/bus_wheel.vox',
         'rearwheel game/assets/vehicles/bus_wheel_rear.vox', 'bodyup %.2f' % bmid_up]
hubs = []
for k in ('front_r', 'front_l', 'rear_r', 'rear_l'):
    _v, _c, c, n = wheels[k]
    across = (c[0] - bmid_x) / VOX
    along = (bmid_z - c[2]) / VOX
    up = (c[1] - ground) / VOX
    hubs.append((k, across, along, up, n))
    lines.append('wheelpos %.2f %.2f %.2f %d' % (across, along, up, 1 if k.startswith('front') else 0))
wheel_r = wheels['front_r'][3] * VOX
fz = np.mean([h[2] for h in hubs if h[0].startswith('front')])
rz = np.mean([h[2] for h in hubs if h[0].startswith('rear')])
lines += ['wheelr_m %.3f' % wheel_r, 'wheelbase_m %.2f' % ((rz - fz) * VOX),
          'box_m %.2f %.2f %.2f' % (bsize[1] * VOX / 2, bsize[0] * VOX / 2, bsize[2] * VOX / 2),
          # a city bus: ~0-50 km/h in 9 s, 80 km/h at the top, a big lock and a long chase camera
          'drive_m %.2f %.2f %.2f %.2f %.2f' % (1.8, 22.0, 6.0, 1.6, 5.0),
          'steer %.2f %.2f %.2f' % (0.62, 9.0, 4.5),
          'cam_m %.2f %.2f' % (15.5, 3.4), 'reach_m 9.0', 'spin_dps 45']
open(os.path.join(OUT, 'bus.vehicle'), 'w', newline='\n').write('\n'.join(lines) + '\n')
print('\n'.join(lines[2:]))


# ------------------------------------------------------------------------------------------------------------ preview
def view(axis_drop, flip_cols=False, flip_rows=True, from_max=True):
    """Flat projection of the body (+ wheels in place) along one axis, nearest voxel wins, shaded by depth."""
    allv = [bvox]
    allc = [brgb]
    for k, across, along, up, n in hubs:
        v = wheels[k][0].astype(np.float64)
        v = v - np.array([0, n, n]) + 0.5
        if k.endswith('_l'):
            v[:, 0] = -v[:, 0]
            v[:, 2] = -v[:, 2]
        off = np.array([bmid_x / VOX + across - (0.5 if False else 0), up, bmid_z / VOX - along])
        # the wheel grid's x runs from its tyre's outer face (lo); centre it
        v[:, 0] -= (wheels[k][0][:, 0].min() + wheels[k][0][:, 0].max() + 1) / 2.0 * (1 if k.endswith('_r') else -1)
        allv.append(np.floor(v + off).astype(np.int64))
        allc.append(wheels[k][1])
    V = np.concatenate(allv)
    C = np.concatenate(allc).astype(np.float64)
    V = V - V.min(0)
    keep = [a for a in range(3) if a != axis_drop]
    depth = V[:, axis_drop] if from_max else -V[:, axis_drop]
    dims = V.max(0) + 1
    img = np.zeros((dims[keep[1]], dims[keep[0]], 3), np.uint8) + 30
    zb = np.full((dims[keep[1]], dims[keep[0]]), -1e9)
    o = np.argsort(depth)
    for i in o:
        r, cc = V[i, keep[1]], V[i, keep[0]]
        zb[r, cc] = depth[i]
        sh = 0.55 + 0.45 * (depth[i] - depth.min()) / max(1, depth.max() - depth.min())
        img[r, cc] = np.clip(C[i] * sh, 0, 255)
    if flip_rows:
        img = img[::-1]
    if flip_cols:
        img = img[:, ::-1]
    return Image.fromarray(img).resize((img.shape[1] * 4, img.shape[0] * 4), Image.NEAREST)


side_r = view(0, flip_cols=True, from_max=True).rotate(90, expand=True)    # from the right (+x), the length across
side_l = view(0, flip_cols=False, from_max=False).rotate(90, expand=True)   # from the left
front = view(2, flip_cols=True, from_max=True)      # from the nose
top = view(1, flip_rows=False, from_max=True).rotate(90, expand=True)
W = max(side_r.width, top.width) + front.width + 30
H = side_r.height + side_l.height + top.height + 40
sheet = Image.new('RGB', (W, H), (20, 20, 22))
sheet.paste(side_r, (10, 10))
sheet.paste(side_l, (10, side_r.height + 20))
sheet.paste(top, (10, side_r.height + side_l.height + 30))
sheet.paste(front, (side_r.width + 20, 10))
sheet.save(os.path.join(os.path.dirname(GLB), 'bus_preview.png'))   # (beside the source, not in the shipped assets)
print('preview -> source/vehicles/transit_bus/bus_preview.png')
