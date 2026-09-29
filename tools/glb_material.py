"""glb_material.py -- run inside Blender: how each material's base colour is fed
(texture, vertex colour, flat), for tools/glb_frames.py.
  blender -b --factory-startup -P tools/glb_material.py -- FILE.glb
"""
import sys

import bpy

path = sys.argv[sys.argv.index('--') + 1]
bpy.ops.wm.read_factory_settings(use_empty=True)
bpy.ops.import_scene.gltf(filepath=path)
for m in bpy.data.materials:
    if not m.use_nodes:
        print('MAT', m.name, 'no nodes', tuple(m.diffuse_color))
        continue
    for n in m.node_tree.nodes:
        ins = [(i.name, [l.from_node.type + ':' + l.from_node.name for l in i.links]) for i in n.inputs if i.is_linked]
        extra = ''
        if n.type == 'TEX_IMAGE' and n.image:
            extra = ' image=%s %s' % (n.image.name, tuple(n.image.size))
        if n.type == 'BSDF_PRINCIPLED':
            extra = ' base=%s' % (tuple(round(v, 3) for v in n.inputs['Base Color'].default_value),)
        print('MAT', m.name, n.type, n.name, ins, extra)
for o in bpy.data.objects:
    if o.type == 'MESH':
        print('MESH', o.name, 'color attrs', [a.name for a in o.data.color_attributes], 'uv', [u.name for u in o.data.uv_layers])
