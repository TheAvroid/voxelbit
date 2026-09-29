"""glb_inspect.py -- run inside Blender: list a glb's meshes, armature, actions and size.

  blender -b --factory-startup -P tools/glb_inspect.py -- FILE.glb
"""
import sys

import bpy
from mathutils import Vector

path = sys.argv[sys.argv.index('--') + 1]
bpy.ops.wm.read_factory_settings(use_empty=True)
bpy.ops.import_scene.gltf(filepath=path)
meshes = [o for o in bpy.data.objects if o.type == 'MESH']
arms = [o for o in bpy.data.objects if o.type == 'ARMATURE']
lo = Vector((1e9, 1e9, 1e9))
hi = Vector((-1e9, -1e9, -1e9))
for o in meshes:
    for c in o.bound_box:
        w = o.matrix_world @ Vector(c)
        lo = Vector(map(min, lo, w))
        hi = Vector(map(max, hi, w))
print('FILE', path)
print('MESHES', [(o.name, len(o.data.vertices), len(o.data.polygons), [m.name for m in o.data.materials]) for o in meshes])
print('ARMATURES', [(a.name, len(a.data.bones)) for a in arms])
print('BOUNDS lo', tuple(round(v, 3) for v in lo), 'hi', tuple(round(v, 3) for v in hi))
for a in bpy.data.actions:
    print('ACTION', repr(a.name), tuple(round(f, 1) for f in a.frame_range))
imgs = [(i.name, tuple(i.size)) for i in bpy.data.images]
print('IMAGES', imgs)
