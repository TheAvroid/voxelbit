"""gltf_node_frames.py -- glb_frames.py's NPZ for a model animated by its NODES (rigid parts, no skin, no armature):
Kenney's Blocky Characters (CC0) -- each limb a mesh under its own node, the clips keying the nodes' TRS. Blender's
sampler wants an armature; this reads the glTF itself (numpy + PIL), no Blender.

  py tools/gltf_node_frames.py IN.glb OUT.npz SPEC.json

SPEC.json: {"node_anim": true, "clips": {"rest": {"rest": true}, "idle": {"action": "idle", "frames": 16}, ...},
            "marks_auto": {"legL": "leg-left", "legR": "leg-right"}}
  marks: toe / heel = the legs' bottom vertices at the front / back (the model faces +z in glTF), footL / footR each
  leg's bottom vertices, head the head's.

OUT.npz as glb_frames.py: tris, tri_rgb, tri_uv, tri_img, img_<k> (row 0 the TOP here, with glTF's v down -- the bake
indexes y = v * (h - 1), so the two agree), clip_<name> (n, V, 3) in Blender's axes (z up), dur_<name>, mark_<name>.
"""
import base64
import io
import json
import os
import struct
import sys

import numpy as np
from PIL import Image

src, out, specp = sys.argv[1], sys.argv[2], sys.argv[3]
spec = json.load(open(specp))
raw = open(src, 'rb').read()
if raw[:4] == b'glTF':
    n = struct.unpack('<I', raw[12:16])[0]
    J = json.loads(raw[20:20 + n])
    p = 20 + n
    bn = struct.unpack('<I', raw[p:p + 4])[0]
    BIN = raw[p + 8:p + 8 + bn]
else:
    J = json.loads(raw)
    BIN = None
base = os.path.dirname(src)


def buf(i):
    b = J['buffers'][i]
    if 'uri' not in b:
        return BIN
    u = b['uri']
    if u.startswith('data:'):
        return base64.b64decode(u.split(',', 1)[1])
    return open(os.path.join(base, u), 'rb').read()


CT = {5120: np.int8, 5121: np.uint8, 5122: np.int16, 5123: np.uint16, 5125: np.uint32, 5126: np.float32}
NC = {'SCALAR': 1, 'VEC2': 2, 'VEC3': 3, 'VEC4': 4, 'MAT4': 16}


def acc(i):
    a = J['accessors'][i]
    bv = J['bufferViews'][a['bufferView']]
    dt = np.dtype(CT[a['componentType']])
    nc = NC[a['type']]
    off = bv.get('byteOffset', 0) + a.get('byteOffset', 0)
    stride = bv.get('byteStride', 0) or dt.itemsize * nc
    b = buf(bv['buffer'])
    rows = [np.frombuffer(b, dt, nc, off + k * stride) for k in range(a['count'])]
    v = np.array(rows).reshape(a['count'], nc)
    if a.get('normalized') and dt != np.float32:
        v = v.astype(np.float32) / np.iinfo(dt).max
    return v.astype(np.float64) if dt == np.float32 else v


def qmat(q):
    x, y, z, w = q
    return np.array([[1 - 2 * (y * y + z * z), 2 * (x * y - z * w), 2 * (x * z + y * w)],
                     [2 * (x * y + z * w), 1 - 2 * (x * x + z * z), 2 * (y * z - x * w)],
                     [2 * (x * z - y * w), 2 * (y * z + x * w), 1 - 2 * (x * x + y * y)]])


def trs(t, r, s):
    M = np.eye(4)
    M[:3, :3] = qmat(r) * np.asarray(s)[None, :]
    M[:3, 3] = t
    return M


nodes = J['nodes']
REST = [(np.array(nd.get('translation', [0, 0, 0]), float), np.array(nd.get('rotation', [0, 0, 0, 1]), float),
         np.array(nd.get('scale', [1, 1, 1]), float)) for nd in nodes]
if any('matrix' in nd for nd in nodes):
    sys.exit('node matrices are not handled')
parent = {c: i for i, nd in enumerate(nodes) for c in nd.get('children', [])}

# the images, row 0 the top
imgs = []
for im in J.get('images', []):
    if 'bufferView' in im:
        bv = J['bufferViews'][im['bufferView']]
        data = buf(bv['buffer'])[bv.get('byteOffset', 0):bv.get('byteOffset', 0) + bv['byteLength']]
    else:
        data = open(os.path.join(base, im['uri']), 'rb').read()
    imgs.append(np.array(Image.open(io.BytesIO(data)).convert('RGB'), np.uint8))
mat_img = []
for m in J['materials']:
    pbr = m.get('pbrMetallicRoughness', {})
    ti = pbr.get('baseColorTexture', {}).get('index')
    mat_img.append(J['textures'][ti]['source'] if ti is not None else -1)

# the meshes: every mesh node's primitives, its vertices in the node's own frame
parts = []   # (node, local verts (n,3), first index)
tris, tuv, timg, trgb = [], [], [], []
nv = 0
for ni, nd in enumerate(nodes):
    if 'mesh' not in nd:
        continue
    for pr in J['meshes'][nd['mesh']]['primitives']:
        P = acc(pr['attributes']['POSITION'])
        UV = acc(pr['attributes']['TEXCOORD_0']) if 'TEXCOORD_0' in pr['attributes'] else np.zeros((len(P), 2))
        I = acc(pr['indices']).reshape(-1, 3).astype(np.int64) if 'indices' in pr else np.arange(len(P)).reshape(-1, 3)
        ii = mat_img[pr['material']] if 'material' in pr else -1
        for t in I:
            tris.append(t + nv)
            tuv.append(UV[t])
            timg.append(ii)
            if ii >= 0:
                h, w = imgs[ii].shape[:2]
                u, v = UV[t].mean(0)
                trgb.append(imgs[ii][int((v % 1) * (h - 1)), int((u % 1) * (w - 1))])
            else:
                trgb.append((150, 150, 150))
        parts.append((ni, P, nv))
        nv += len(P)


def sample_channel(ch, t):
    s = ANIM['samplers'][ch['sampler']]
    T = acc(s['input'])[:, 0]
    Vv = acc(s['output'])
    interp = s.get('interpolation', 'LINEAR')
    if interp == 'CUBICSPLINE':
        Vv = Vv.reshape(len(T), 3, -1)[:, 1]
    if t <= T[0]:
        return Vv[0]
    if t >= T[-1]:
        return Vv[-1]
    k = int(np.searchsorted(T, t, side='right')) - 1
    if interp == 'STEP':
        return Vv[k]
    a = (t - T[k]) / max(1e-9, T[k + 1] - T[k])
    v = Vv[k] * (1 - a) + Vv[k + 1] * a
    if ch['target']['path'] == 'rotation':
        if np.dot(Vv[k], Vv[k + 1]) < 0:
            v = Vv[k] * (1 - a) - Vv[k + 1] * a
        v = v / np.linalg.norm(v)
    return v


ANIM = None


def posed(t=None):
    loc = [list(r) for r in REST]
    if ANIM is not None:
        for ch in ANIM['channels']:
            n_, path = ch['target'].get('node'), ch['target']['path']
            if n_ is None or path not in ('translation', 'rotation', 'scale'):
                continue
            loc[n_][{'translation': 0, 'rotation': 1, 'scale': 2}[path]] = sample_channel(ch, t)
    W = {}

    def world(i):
        if i not in W:
            M = trs(*loc[i])
            W[i] = (world(parent[i]) @ M) if i in parent else M
        return W[i]
    V = np.zeros((nv, 3))
    for ni, P, o in parts:
        M = world(ni)
        V[o:o + len(P)] = P @ M[:3, :3].T + M[:3, 3]
    # glTF y up, +z the model's front -> Blender's z up: (x, -z, y)
    return np.stack([V[:, 0], -V[:, 2], V[:, 1]], 1)


result = {'tris': np.array(tris, np.int32), 'tri_rgb': np.array(trgb, np.uint8),
          'tri_uv': np.array(tuv, np.float32), 'tri_img': np.array(timg, np.int32),
          'objs': np.array([nodes[ni].get('name', str(ni)) for ni, _, _ in parts])}
for k, im in enumerate(imgs):
    result['img_%d' % k] = im
anims = {a.get('name', str(i)): a for i, a in enumerate(J.get('animations', []))}
for cname, c in spec['clips'].items():
    if c.get('rest'):
        ANIM = None
        result['clip_' + cname] = np.array([posed()], np.float32)
        result['dur_' + cname] = np.array([1.0, 1], np.float32)
        continue
    ANIM = anims.get(c['action'])
    if ANIM is None:
        print('MISSING ACTION', c['action'])
        continue
    T1 = max(float(acc(s['input'])[:, 0].max()) for s in ANIM['samplers'])
    n_ = int(c['frames'])
    result['clip_' + cname] = np.array([posed(T1 * f / n_) for f in range(n_)], np.float32)
    result['dur_' + cname] = np.array([T1, n_], np.float32)
    print('CLIP', cname, c['action'], '%.3f s' % T1, n_, 'frames')
ANIM = None

# the marks, from the rest pose: the legs' bottom vertices, front (-y in Blender's axes) and back
R = posed()
names = {nodes[ni].get('name'): (o, len(P)) for ni, P, o in parts}
ma = spec.get('marks_auto', {'legL': 'leg-left', 'legR': 'leg-right', 'head': 'head'})


def bottom(nm):
    o, n_ = names[ma[nm]]
    idx = np.arange(o, o + n_)
    return idx[R[idx, 2] <= R[idx, 2].min() + 1e-4]


bl, br = bottom('legL'), bottom('legR')
both = np.concatenate([bl, br])
front = both[R[both, 1] <= R[both, 1].min() + 1e-4]
back = both[R[both, 1] >= R[both, 1].max() - 1e-4]
o, n_ = names[ma['head']]
result.update({'mark_toe': front.astype(np.int32), 'mark_heel': back.astype(np.int32),
               'mark_footL': bl.astype(np.int32), 'mark_footR': br.astype(np.int32),
               'mark_head': np.arange(o, o + n_, dtype=np.int32)})
print('REST height %.3f, width %.3f, depth %.3f; %d vertices, %d triangles' %
      (R[:, 2].max() - R[:, 2].min(), np.ptp(R[:, 0]), np.ptp(R[:, 1]), nv, len(tris)))
np.savez_compressed(out, **result)
