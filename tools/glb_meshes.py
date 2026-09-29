"""glb_meshes.py -- run inside Blender: every mesh of a glb with its size, the
armature that deforms it, and its world bounds (for picking the animal out of a
scene).  blender -b --factory-startup -P tools/glb_meshes.py -- FILE.glb
"""
import sys

import bpy
from mathutils import Vector

path = sys.argv[sys.argv.index('--') + 1]
bpy.ops.wm.read_factory_settings(use_empty=True)
bpy.ops.import_scene.gltf(filepath=path)
for i, o in enumerate(o for o in bpy.data.objects if o.type == 'MESH'):
    arm = None
    for m in o.modifiers:
        if m.type == 'ARMATURE' and m.object:
            arm = m.object.name
    ws = [o.matrix_world @ Vector(c) for c in o.bound_box]
    lo = [min(w[k] for w in ws) for k in range(3)]
    hi = [max(w[k] for w in ws) for k in range(3)]
    name = o.name.encode('ascii', 'replace').decode()
    print('MESH %2d %-34s verts %6d faces %6d arm %-10s lo (%.2f %.2f %.2f) hi (%.2f %.2f %.2f) mats %s' % (
        i, name[:34], len(o.data.vertices), len(o.data.polygons), arm, *lo, *hi,
        [m.name for m in o.data.materials]))
for a in bpy.data.objects:
    if a.type == 'ARMATURE':
        print('ARM', a.name, len(a.data.bones), [b.name.encode('ascii', 'replace').decode() for b in a.data.bones][:8])
