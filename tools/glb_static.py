"""glb_static.py -- run inside Blender: a STATIC (unrigged) glb's triangles and
their texture colours, for tools/bake_parrot_scans.py.

  blender -b --factory-startup -P tools/glb_static.py -- IN.glb OUT.npz [DECIMATE] [EXCLUDE,NAMES]

OUT.npz: verts (V,3) float32 world positions (Blender: Z up), tris (T,3) int,
tri_rgb (T,3) uint8 -- each triangle's colour from the base texture at its
centroid UV (an unlit Emission image too), tri_obj (T,), objs (names).
DECIMATE (a ratio, 1 = none) simplifies a mesh far denser than 10 cm voxels can
use -- the AI-built flight macaw is 1.9 M triangles.
(glb_frames.py samples ANIMATIONS and needs an armature; these have none.)
"""
import sys

import bpy
import numpy as np

argv = sys.argv[sys.argv.index('--') + 1:]
src, out = argv[0], argv[1]
ratio = float(argv[2]) if len(argv) > 2 else 1.0
excl = set(argv[3].split(',')) if len(argv) > 3 and argv[3] else set()
bpy.ops.wm.read_factory_settings(use_empty=True)
bpy.ops.import_scene.gltf(filepath=src)
meshes = [o for o in bpy.data.objects if o.type == 'MESH' and o.name not in excl]
if ratio < 1.0:
    for o in meshes:
        m = o.modifiers.new('decimate', 'DECIMATE')
        m.ratio = ratio


def base_image(mat):
    if not mat or not mat.use_nodes:
        return None, (0.6, 0.6, 0.6)
    for n in mat.node_tree.nodes:
        if n.type == 'BSDF_PRINCIPLED':
            inp = n.inputs['Base Color']
            if inp.is_linked:
                node = inp.links[0].from_node
                for _ in range(4):
                    if node.type == 'TEX_IMAGE':
                        return node.image, None
                    nxt = [l.from_node for i in node.inputs if i.is_linked for l in i.links]
                    if not nxt:
                        break
                    node = nxt[0]
            c = inp.default_value
            return None, (c[0], c[1], c[2])
    for n in mat.node_tree.nodes:
        if n.type == 'TEX_IMAGE' and n.image is not None:
            return n.image, None
    return None, (0.6, 0.6, 0.6)


pix = {}


def sample(img, uv):
    if img.name not in pix:
        pix[img.name] = np.array(img.pixels[:], dtype=np.float32).reshape(img.size[1], img.size[0], img.channels)
    a = pix[img.name]
    h, w = a.shape[0], a.shape[1]
    return a[int((uv[1] % 1.0) * (h - 1)), int((uv[0] % 1.0) * (w - 1)), :3]


dg = bpy.context.evaluated_depsgraph_get()
verts, tris, rgb, tobj = [], [], [], []
voff = 0
for oi, o in enumerate(meshes):
    e = o.evaluated_get(dg)
    me = e.to_mesh()
    me.calc_loop_triangles()
    M = np.array(e.matrix_world)
    co = np.empty(len(me.vertices) * 3, np.float32)
    me.vertices.foreach_get('co', co)
    verts.append(co.reshape(-1, 3) @ M[:3, :3].T + M[:3, 3])
    uvl = me.uv_layers.active.data if me.uv_layers.active else None
    for lt in me.loop_triangles:
        tris.append([voff + v for v in lt.vertices])
        mat = me.materials[lt.material_index] if len(me.materials) else None
        img, flat = base_image(mat)
        if img is not None and uvl is not None:
            c = sample(img, np.mean([uvl[l].uv[:] for l in lt.loops], axis=0))
        else:
            c = np.array(flat)
            c = np.where(c <= 0.0031308, c * 12.92, 1.055 * np.power(np.clip(c, 0, 1), 1 / 2.4) - 0.055)
        rgb.append(np.clip(c * 255 + 0.5, 0, 255).astype(np.uint8))
        tobj.append(oi)
    voff += len(me.vertices)
    e.to_mesh_clear()
np.savez_compressed(out, verts=np.concatenate(verts, 0).astype(np.float32), tris=np.array(tris, np.int32),
                    tri_rgb=np.array(rgb, np.uint8), tri_obj=np.array(tobj, np.int32),
                    objs=np.array([o.name for o in meshes]))
print('WROTE', out, sum(len(v) for v in verts), 'verts', len(tris), 'tris')
