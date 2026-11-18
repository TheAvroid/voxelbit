"""glb_frames.py -- run inside Blender: sample a rigged glb's animations into posed
meshes, for tools/bake_animals.py.

  blender -b --factory-startup -P tools/glb_frames.py -- IN.glb OUT.npz SPEC.json

SPEC.json: {"exclude": ["Icosphere", ...],                 # object names left out
            "marks": {"eyeL": "fLeftEye_040"},             # vertex groups -> mark_<name>
            "clips": {"walk": {"action": "Walk", "frames": 16},
                      "graze": {"action": "Stand_Eating_01", "frames": 12,
                                "range": [40, 100]}, ...}}
  frames are sampled evenly over [range) (default the action's whole range; a
  cycle's last frame is its first again, so it is left out).

OUT.npz: tris (T,3) int, tri_rgb (T,3) uint8 from the textures at each
triangle's centroid UV, tri_obj (T,) the object index, objs (names), and
clip_<name> (n, V, 3) float32 world positions (Blender: Z up).
"""
import json
import math
import sys

import bpy
import numpy as np
from mathutils import Quaternion

argv = sys.argv[sys.argv.index('--') + 1:]
src, out, specp = argv[0], argv[1], argv[2]
spec = json.load(open(specp))
bpy.ops.wm.read_factory_settings(use_empty=True)
# (an FBX too -- WildMesh's paid models come as .fbx/.blend, the animations inside)
if src.lower().endswith('.fbx'):
    bpy.ops.import_scene.fbx(filepath=src)
else:
    bpy.ops.import_scene.gltf(filepath=src)
scene = bpy.context.scene
# "actions_from": another FBX whose ANIMATIONS drive this model -- the same
# rig's bone names (WildMesh's purchased doe ships rigged but with no actions in
# its FBX; its deer's 58 are on the same Rig* skeleton). Its objects are
# imported and removed; its actions stay. Pair with "armature" (this model's).
# "actions_from" may also be a LIST of FBX files (Rocketbox: one clip a file, all
# on the avatar's Bip01 skeleton): each file's armature action is renamed after
# the file's stem, so a clip's "action" is "m_walk_neutral_01" and not the
# "Bip01.003|Take 001|BaseLayer" every one of them arrives as.
# THE CLIPS' SKELETON RESTS IN ANOTHER POSE than the avatar's (its arms down, the
# avatar's out in an A), so keys copied onto the avatar kept the arms out in
# every clip. Each file's armature is KEPT, playing its own action, and the
# avatar's bones copy its bones' WORLD transforms -- "pose_from", per file
# (constraints "pose_from:<stem>", switched on by the clip that plays it).
CLIP_ARMS = {}
if isinstance(spec.get('actions_from'), list):
    import os
    tgtArm = [o for o in bpy.data.objects if o.type == 'ARMATURE'][0]
    for path in spec['actions_from']:
        before = set(bpy.data.objects)
        acts0 = set(bpy.data.actions)
        bpy.ops.import_scene.fbx(filepath=path)
        srcArm = [o for o in bpy.data.objects if o not in before and o.type == 'ARMATURE'][0]
        stem = os.path.basename(path).split('.')[0]
        for act in [a for a in bpy.data.actions if a not in acts0]:
            ad = srcArm.animation_data
            if ad is not None and ad.action is act:
                for fc in list(act.fcurves):
                    if fc.data_path in ('location', 'rotation_euler', 'rotation_quaternion', 'scale'):
                        act.fcurves.remove(fc)
                act.name = stem
                act.use_fake_user = True
            else:
                bpy.data.actions.remove(act)
        for o in [o for o in bpy.data.objects if o not in before and o is not srcArm]:
            bpy.data.objects.remove(o, do_unlink=True)
        srcArm.location = tgtArm.location
        n = 0
        for pb in tgtArm.pose.bones:
            if srcArm.pose.bones.get(pb.name) is None:
                continue
            c = pb.constraints.new('COPY_TRANSFORMS')
            c.name = 'pose_from:' + stem
            c.target = srcArm
            c.subtarget = pb.name
            c.owner_space = c.target_space = 'WORLD'
            c.influence = 0.0
            n += 1
        CLIP_ARMS[stem] = srcArm
        print('ACTIONS FROM', path, '->', stem, n, 'bones')
elif spec.get('actions_from'):
    before = set(bpy.data.objects)
    acts0 = set(bpy.data.actions)
    tgt = [o for o in bpy.data.objects if o.type == 'ARMATURE']
    # (a .glb too -- Quaternius' animation library; it must come in through the
    # SAME importer as the model, or the bones' rest orientations differ)
    if spec['actions_from'].lower().endswith(('.glb', '.gltf')):
        bpy.ops.import_scene.gltf(filepath=spec['actions_from'])
    else:
        bpy.ops.import_scene.fbx(filepath=spec['actions_from'])
    srcArm = [o for o in bpy.data.objects if o not in before and o.type == 'ARMATURE']
    # THE TWO RIGS' UNITS DIFFER (the deer's is in centimetres, the doe's in
    # metres: every bone exactly 100x): the borrowed BONE locations are scaled by
    # the bones' length ratio, and the OBJECT-level channels (the source rig's
    # own placement, up to 168 units) dropped -- the doe flew hundreds of units.
    ratio = 1.0
    if tgt and srcArm:
        rs = [tb.length / sb.length for tb in tgt[0].data.bones for sb in [srcArm[0].data.bones.get(tb.name)]
              if sb is not None and sb.length > 1e-9 and tb.length > 1e-9]
        if rs:
            ratio = float(np.median(rs))
    for act in [a for a in bpy.data.actions if a not in acts0]:
        for fc in list(act.fcurves):
            if fc.data_path in ('location', 'rotation_euler', 'rotation_quaternion', 'scale'):
                act.fcurves.remove(fc)
            elif fc.data_path.endswith('.location') and abs(ratio - 1.0) > 1e-6:
                for kp in fc.keyframe_points:
                    kp.co[1] *= ratio
                    kp.handle_left[1] *= ratio
                    kp.handle_right[1] *= ratio
    for o in [o for o in bpy.data.objects if o not in before]:
        bpy.data.objects.remove(o, do_unlink=True)
    print('ACTIONS FROM', spec['actions_from'], len(bpy.data.actions), 'bone length ratio %.4f' % ratio)
# "pose_from": another FBX on the SAME skeleton (bone names and lengths) whose
# actions are played on ITS armature, this model's bones copying each bone's
# WORLD transform (a clip with "source": true). WildMesh's blue-and-yellow
# macaw rests upright where the scarlet rests level: its Fly copied as keys
# ("actions_from") kept each bone's turn from the wrong rest, the tail hanging
# straight down in the air; copied as world poses it flies as the scarlet does.
POSE_SRC = None
if spec.get('pose_from'):
    before = set(bpy.data.objects)
    acts0 = set(bpy.data.actions)
    tgtArm = [o for o in bpy.data.objects if o.type == 'ARMATURE'][0]
    bpy.ops.import_scene.fbx(filepath=spec['pose_from'])
    POSE_SRC = [o for o in bpy.data.objects if o not in before and o.type == 'ARMATURE'][0]
    for o in [o for o in bpy.data.objects if o not in before and o.type != 'ARMATURE']:
        bpy.data.objects.remove(o, do_unlink=True)
    n = 0
    for pb in tgtArm.pose.bones:
        if POSE_SRC.pose.bones.get(pb.name) is None:
            continue
        c = pb.constraints.new('COPY_TRANSFORMS')
        c.name = 'pose_from'
        c.target = POSE_SRC
        c.subtarget = pb.name
        c.owner_space = c.target_space = 'WORLD'
        c.influence = 0.0
        n += 1
    print('POSE FROM', spec['pose_from'], n, 'bones;', [a.name for a in bpy.data.actions if a not in acts0])
# "attach": more files whose SKINNED meshes are worn by this model -- Quaternius'
# hairstyles come one to a file, each on its own copy of the same 65-bone rig:
# the mesh is kept and its Armature modifier pointed at this model's armature,
# and the copy's armature and any loose helper mesh are dropped.
if spec.get('attach'):
    import os
    body = [o for o in bpy.data.objects if o.type == 'ARMATURE'][0]
    for path in spec['attach']:
        path = path if os.path.isabs(path) else os.path.join(os.path.dirname(src), path)
        before = set(bpy.data.objects)
        if path.lower().endswith('.fbx'):
            bpy.ops.import_scene.fbx(filepath=path)
        else:
            bpy.ops.import_scene.gltf(filepath=path)
        new = [o for o in bpy.data.objects if o not in before]
        for o in new:
            mods = [m for m in o.modifiers if m.type == 'ARMATURE'] if o.type == 'MESH' else []
            if not mods:
                continue
            mw = o.matrix_world.copy()
            o.parent = body
            o.matrix_world = mw
            for m in mods:
                m.object = body
            print('ATTACH', path, '->', o.name)
        for o in new:
            if o.type != 'MESH' or not any(m.type == 'ARMATURE' for m in o.modifiers):
                bpy.data.objects.remove(o, do_unlink=True)
excl = set(spec.get('exclude', []))
# "include": name PREFIXES -- for a model that comes as a whole scene (the
# alligator's river, floor and backdrop), only the animal's own meshes
inc = spec.get('include')
meshes = [o for o in bpy.data.objects if o.type == 'MESH' and o.name not in excl and
          (not inc or any(o.name.startswith(p) for p in inc))]
arms = [o for o in bpy.data.objects if o.type == 'ARMATURE']
if spec.get('armature'):
    arms = [a for a in arms if a.name == spec['armature']] or arms
arm = arms[0]
# "decimate": a ratio, for a model far denser than 10 cm voxels can use. The
# modifier goes FIRST, before the armature, so it simplifies the REST shape
# once and every posed frame has the same triangles.
if spec.get('decimate'):
    for o in meshes:
        m = o.modifiers.new('decimate', 'DECIMATE')
        m.ratio = float(spec['decimate'])
        while o.modifiers.find('decimate') > 0:
            bpy.context.view_layer.objects.active = o
            bpy.ops.object.modifier_move_up(modifier='decimate')


def base_image(mat):
    """The image feeding the material's base colour, if any."""
    if not mat or not mat.use_nodes:
        return None, None
    for n in mat.node_tree.nodes:
        if n.type == 'BSDF_PRINCIPLED':
            inp = n.inputs['Base Color']
            if inp.is_linked:
                node = inp.links[0].from_node
                # through a mix / multiply to the texture
                for _ in range(4):
                    if node.type == 'TEX_IMAGE':
                        return node.image, None
                    nxt = [l.from_node for i in node.inputs if i.is_linked for l in i.links]
                    if not nxt:
                        break
                    node = nxt[0]
            c = inp.default_value
            return None, (c[0], c[1], c[2])
    # AN UNLIT MATERIAL (the macaw's: an image into an Emission, mixed with a
    # Transparent BSDF on its alpha) has no Principled node -- its image is
    # the colour all the same
    for n in mat.node_tree.nodes:
        if n.type == 'TEX_IMAGE' and n.image is not None:
            return n.image, None
    return None, (0.6, 0.6, 0.6)


pix_cache = {}


def sample(img, uv):
    if img.name not in pix_cache:
        a = np.array(img.pixels[:], dtype=np.float32).reshape(img.size[1], img.size[0], img.channels)
        pix_cache[img.name] = a
    a = pix_cache[img.name]
    h, w = a.shape[0], a.shape[1]
    x = int((uv[0] % 1.0) * (w - 1))
    y = int((uv[1] % 1.0) * (h - 1))
    return a[y, x, :3]


# "texture": an image file for every image the model asks for and cannot find
# (WildMesh's black bear's FBX names T_Bear.png; the pack ships T_BlackBear.png).
# A path relative to the model's own folder.
if spec.get('texture'):
    import os
    tex = os.path.join(os.path.dirname(src), spec['texture'])
    for img in bpy.data.images:
        if img.size[0] == 0:
            img.filepath = tex
            img.reload()
            print('TEXTURE', img.name, '->', tex, tuple(img.size))
# "material_textures": {material name: image file} relative to the model's folder,
# for an FBX whose image paths point at the artist's disk (Rocketbox's name
# "Map #1" and "Bitmaptexture"; its colour maps are Textures/<mat>_color.tga)
if spec.get('material_textures'):
    import os
    for mname, rel in spec['material_textures'].items():
        mat = bpy.data.materials.get(mname)
        if mat is None:
            print('NO MATERIAL', mname)
            continue
        img = bpy.data.images.load(os.path.join(os.path.dirname(src), rel), check_existing=True)
        mat.use_nodes = True
        nt = mat.node_tree
        bsdf = next((n for n in nt.nodes if n.type == 'BSDF_PRINCIPLED'), None)
        if bsdf is None:
            bsdf = nt.nodes.new('ShaderNodeBsdfPrincipled')
        tn = nt.nodes.new('ShaderNodeTexImage')
        tn.image = img
        for l in list(bsdf.inputs['Base Color'].links):
            nt.links.remove(l)
        nt.links.new(tn.outputs['Color'], bsdf.inputs['Base Color'])
        print('TEXTURE', mname, '->', rel, tuple(img.size))
# -- the static topology and the colours, from the rest pose -----------------
EXCL_MATS = set(spec.get('exclude_materials', []))
ALPHA_CUT = dict(spec.get('alpha_cut', {}))
alpha_dropped = [0]


def sample_alpha(img, uv):   # the texture's alpha at uv, 1 for an image with none -- see "alpha_cut"
    sample(img, uv)   # (fills pix_cache)
    a = pix_cache[img.name]
    if a.shape[2] < 4:
        return 1.0
    h, w = a.shape[0], a.shape[1]
    return float(a[int((uv[1] % 1.0) * (h - 1)), int((uv[0] % 1.0) * (w - 1)), 3])


dg = bpy.context.evaluated_depsgraph_get()
tris, rgb, tobj, offsets = [], [], [], []
tmat, mat_names = [], []
# "tri_uv": true -- every triangle's three corners' UVs and its image as well (tri_uv (T,3,2), tri_img (T,) -1 for
# none, img_<k> each image's pixels, row 0 the bottom as Blender keeps them), so a bake finer than the triangles
# can read the texture at each voxel (the 1 cm player, 2026-10-12) rather than one colour a triangle
WANT_UV = bool(spec.get('tri_uv'))
tuv, timg, imgs = [], [], []
voff = 0
evals = []
for oi, o in enumerate(meshes):
    e = o.evaluated_get(dg)
    me = e.to_mesh()
    evals.append((e, me))
    me.calc_loop_triangles()
    uvl = me.uv_layers.active.data if me.uv_layers.active else None
    for lt in me.loop_triangles:
        mat = me.materials[lt.material_index] if len(me.materials) else None
        # "exclude_materials": triangles of these materials left out -- the
        # WildMesh leopard's fur cards are one mesh with its body, on a texture
        # the pack does not ship
        if mat is not None and mat.name in EXCL_MATS:
            continue
        img, flat = base_image(mat)
        # "alpha_cut": {material: cut} -- a triangle of a HAIR CARD kept only where its texture is hair: the mean
        # alpha at its three corners and its middle under the cut drops it (user 2026-10-20, the WildMesh horse:
        # "weird square artifacts hanging from their neck" -- M_Hair's cards are 75% clear, and voxelised whole each
        # card was a solid sheet)
        if mat is not None and mat.name in ALPHA_CUT and img is not None and uvl is not None:
            uvs = [uvl[l].uv[:] for l in lt.loops]
            uvs.append(tuple(np.mean(uvs, axis=0)))
            if np.mean([sample_alpha(img, uv) for uv in uvs]) < ALPHA_CUT[mat.name]:
                alpha_dropped[0] += 1
                continue
        tris.append([voff + v for v in lt.vertices])
        if WANT_UV:
            if img is not None and uvl is not None:
                if img.name not in [i.name for i in imgs]:
                    imgs.append(img)
                timg.append([i.name for i in imgs].index(img.name))
                tuv.append([uvl[l].uv[:] for l in lt.loops])
            else:
                timg.append(-1)
                tuv.append([(0.0, 0.0)] * 3)
        if img is not None and uvl is not None:
            uv = np.mean([uvl[l].uv[:] for l in lt.loops], axis=0)
            c = sample(img, uv)
        else:
            c = np.array(flat if flat else (0.6, 0.6, 0.6))
        # ALREADY sRGB: an 8-bit texture's Image.pixels are its stored values
        # over 255, not linearised -- converting again washed every coat out
        # (the camel came out white). A flat base colour IS linear, though.
        if img is None:
            c = np.where(c <= 0.0031308, c * 12.92, 1.055 * np.power(np.clip(c, 0, 1), 1 / 2.4) - 0.055)
        rgb.append(np.clip(c * 255 + 0.5, 0, 255).astype(np.uint8))
        tobj.append(oi)
        # ...AND ITS MATERIAL, by name (tri_mat into mats), for the bake's "material_tint"
        mname = mat.name if mat is not None else ''
        if mname not in mat_names:
            mat_names.append(mname)
        tmat.append(mat_names.index(mname))
    offsets.append(voff)
    voff += len(me.vertices)

if ALPHA_CUT:
    print('ALPHA CUT', alpha_dropped[0], 'triangles dropped of', ', '.join(ALPHA_CUT), '--', len(tris), 'kept')
result = {'tri_mat': np.array(tmat, np.int32), 'mats': np.array(mat_names),
          'tris': np.array(tris, np.int32), 'tri_rgb': np.array(rgb, np.uint8),
          'tri_obj': np.array(tobj, np.int32), 'objs': np.array([o.name for o in meshes])}
if WANT_UV:
    result['tri_uv'] = np.array(tuv, np.float32)
    result['tri_img'] = np.array(timg, np.int32)
    for k, img in enumerate(imgs):
        sample(img, (0.0, 0.0))   # (fills pix_cache)
        result['img_%d' % k] = np.clip(pix_cache[img.name][:, :, :3] * 255 + 0.5, 0, 255).astype(np.uint8)
        print('UV IMAGE', k, img.name, tuple(img.size))

# "marks": {"eyeL": "fLeftEye_040", ...} -- the vertices weighted (>= 0.5) to a
# vertex group, as mark_<name>, so the bake can find a feature far smaller than
# a voxel in every posed frame (the fox's eyes, 2 cm across). Not with
# "decimate": its vertices are not the source's.
# (a LIST of groups marks the vertices of any of them -- the macaw's claws)
for mname, group in spec.get('marks', {}).items():
    groups = group if isinstance(group, list) else [group]
    idx = []
    for o, off in zip(meshes, offsets):
        gi = {o.vertex_groups[g].index for g in groups if o.vertex_groups.get(g) is not None}
        if not gi:
            continue
        for v in o.data.vertices:
            if any(ge.group in gi and ge.weight >= 0.5 for ge in v.groups):
                idx.append(off + v.index)
    result['mark_' + mname] = np.array(idx, np.int32)
    print('MARK', mname, group, len(idx), 'vertices')


# "part_weights": {part: [bone, ...]} -- every vertex's skin weight summed over
# each part's bones, as part_w (V, P) with part_names: the player's RIGID LIMBS
# (tools/bake_player.py rig) cut the body by these, Teardown's way -- a voxel
# model per bone, rotated off the grid, never re-voxelised.
if spec.get('part_weights'):
    pnames = list(spec['part_weights'])
    W = np.zeros((sum(len(o.data.vertices) for o in meshes), len(pnames)), np.float32)
    for o, off in zip(meshes, offsets):
        gi = {}
        for pi, pn in enumerate(pnames):
            for bn in spec['part_weights'][pn]:
                g = o.vertex_groups.get(bn)
                if g is not None:
                    gi[g.index] = pi
        for v in o.data.vertices:
            for ge in v.groups:
                if ge.group in gi:
                    W[off + v.index, gi[ge.group]] += ge.weight
    result['part_w'] = W
    result['part_names'] = np.array(pnames)
    print('PART WEIGHTS', len(pnames), 'parts;', int((W.max(1) > 0).sum()), 'of', len(W), 'vertices weighted')


def posed():
    dg = bpy.context.evaluated_depsgraph_get()
    vs = []
    for o in meshes:
        e = o.evaluated_get(dg)
        m = e.to_mesh()
        M = np.array(e.matrix_world)
        co = np.empty(len(m.vertices) * 3, np.float32)
        m.vertices.foreach_get('co', co)
        co = co.reshape(-1, 3)
        vs.append(co @ M[:3, :3].T + M[:3, 3])
        e.to_mesh_clear()
    return np.concatenate(vs, 0)


IK = {}   # leg bone -> (its IK constraint, the empty it reaches for)
BENT = []  # (pose bone, its rotation before the bend) -- put back before the next frame_set,
           # or a bone the action does not key would bend further every frame


def reach_restore():
    while BENT:
        pb, q = BENT.pop()
        pb.rotation_quaternion = q


def reach_ready(r):
    """The IK pins a "reach" needs, made once: each named leg bone's tail is
    held where the action put it, so a spine bent down folds the legs instead
    of pushing the feet through the ground."""
    for lb in r.get('ik', []):
        if lb in IK:
            continue
        e = bpy.data.objects.new('ik_' + lb, None)
        bpy.context.scene.collection.objects.link(e)
        c = arm.pose.bones[lb].constraints.new('IK')
        c.target = e
        c.chain_count = 2
        c.influence = 0.0
        IK[lb] = (c, e)


def reach_apply(r, w):
    """A "reach" (the camel's graze): the action's own pose, then each
    [bone, [axis], degrees] of r['bends'] turned a further w of the way, with
    r['ik']'s feet pinned where they stood. Called straight after frame_set."""
    for c, _ in IK.values():
        c.influence = 0.0
    if w <= 0.0:
        return
    bpy.context.view_layer.update()
    pins = {lb: arm.matrix_world @ arm.pose.bones[lb].tail for lb in r.get('ik', [])}
    for bone, axis, deg in r['bends']:
        pb = arm.pose.bones[bone]
        BENT.append((pb, pb.rotation_quaternion.copy()))
        pb.rotation_quaternion = pb.rotation_quaternion @ Quaternion(axis, math.radians(deg * w))
    for lb, at in pins.items():
        c, e = IK[lb]
        e.location = at
        c.influence = 1.0
    bpy.context.view_layer.update()


def sample_rest(c):
    """A clip {"rest": true}: the BIND pose -- no action, every bone at rest --
    with "bone_scale" applied as the clips have it, so a limb voxelised here
    meets itself in every frame"""
    if arm.animation_data is not None:
        arm.animation_data.action = None
    for pb in arm.pose.bones:
        pb.location = (0.0, 0.0, 0.0)
        pb.rotation_quaternion = (1.0, 0.0, 0.0, 0.0)
        pb.rotation_euler = (0.0, 0.0, 0.0)
        pb.scale = (1.0, 1.0, 1.0)
    for bn, ks in spec.get('bone_scale', {}).items():
        pb = arm.pose.bones.get(bn)
        if pb is not None:
            pb.scale = tuple(ks) if isinstance(ks, list) else (ks, ks, ks)
    bpy.context.view_layer.update()
    print('CLIP rest (bind pose)')
    return [posed()], 1.0


def sample_action(c):
    if c.get('rest'):
        return sample_rest(c)
    act = bpy.data.actions.get(c['action'])
    if act is None:
        # BLENDER CUTS ACTION NAMES AT 63 CHARACTERS (the WildMesh alligator's
        # "...|Idle pose to aggressive idle pose" arrives as "...idle "): the
        # shortest action the asked-for name is a prefix of, or that is a
        # prefix of it
        want = c['action'].rstrip()
        cands = [a for a in bpy.data.actions if a.name.rstrip().startswith(want) or want.startswith(a.name.rstrip())]
        if cands:
            act = min(cands, key=lambda a: abs(len(a.name.rstrip()) - len(want)))
            print('ACTION', c['action'], '->', act.name)
    if act is None:
        print('MISSING ACTION', c['action'])
        return []
    # (a "source" clip plays on the pose_from rig, this one copying it)
    rig = POSE_SRC if (c.get('source') and POSE_SRC is not None) else arm
    if act.name in CLIP_ARMS:   # a clip file's own skeleton -- see CLIP_ARMS
        rig = CLIP_ARMS[act.name]
        for pb in arm.pose.bones:
            for cn in pb.constraints:
                if cn.name.startswith('pose_from:'):
                    cn.influence = 1.0 if cn.name == 'pose_from:' + act.name else 0.0
    for pb in arm.pose.bones:
        for cn in pb.constraints:
            if cn.name.startswith('pose_from') and not cn.name.startswith('pose_from:'):
                cn.influence = 1.0 if rig is not arm else 0.0
    if rig.animation_data is None:
        rig.animation_data_create()
    rig.animation_data.action = act
    try:
        if act.slots and rig.animation_data.action_slot is None:
            rig.animation_data.action_slot = act.slots[0]
    except AttributeError:
        pass
    a0, a1 = c.get('range') or list(act.frame_range)
    n = c['frames']
    frames = []
    r = c.get('reach')
    if r:
        reach_ready(r)
    for i in range(n):
        t = a0 + (a1 - a0) * i / (n if c.get('loop', True) else max(1, n - 1))
        fi = int(np.floor(t))
        reach_restore()
        scene.frame_set(fi, subframe=float(t - fi))
        # "reach": {"bends": [[bone, [x,y,z], deg], ...], "ik": [leg bones],
        #           "w": [from, to]} -- eased over the part
        if r:
            w0, w1 = r.get('w', [1.0, 1.0])
            u = i / max(1, n - 1)
            u = u * u * (3.0 - 2.0 * u)
            reach_apply(r, w0 + (w1 - w0) * u)
        # "bone_scale": {bone: k} -- a bone (and all it carries) grown in every
        # frame, over whatever the action keyed: the Quaternius superhero's head
        # is three voxels across at 10 cm and read as a pin
        # (a LIST [x, y, z] scales the bone's own axes, y along it -- the red fox's tail made BUSHY, thicker and no
        #  longer: its fur cards are left out, and the bare tail under them was one voxel thin. User 2026-11-18)
        if spec.get('bone_scale'):
            for bn, ks in spec['bone_scale'].items():
                pb = arm.pose.bones.get(bn)
                if pb is not None:
                    pb.scale = tuple(ks) if isinstance(ks, list) else (ks, ks, ks)
            bpy.context.view_layer.update()
        frames.append(posed())
    if r:
        reach_restore()
        reach_apply(r, 0.0)
    print('CLIP', c['action'], a0, a1, n)
    fps = scene.render.fps / scene.render.fps_base
    # "pingpong": there and back, ends not repeated -- a loop made from a
    # stretch that does not loop (the fox has no eating cycle, only the way
    # down to its eating pose and the way back up)
    if c.get('pingpong'):
        frames = frames + frames[-2:0:-1]
        return frames, 2.0 * abs(a1 - a0) / fps
    # (abs: a part may run its range BACKWARDS -- the fox's way down to drink
    # is the artist's way up, reversed)
    return frames, abs(a1 - a0) / fps


# "generate": {action: {"stand": {...}}} -- AN ACTION MADE HERE, for a move the rig never shipped (user 2026-11-18: "can
# you just rig the current bear model to stand up?" -- WildMesh's black bear has no rear-up, only additive A_StandStraight
# layers, and the pack's bears that do are another skeleton). Keyed bone by bone over the "base" action (its idle, so it
# still breathes): the PELVIS pitched up about the hind legs' heads by `pitch` degrees x a weight that rises over `rise`
# frames, holds `hold`, comes down over `down`; the hind legs kept as they were in the world (they stand straight under
# it, the feet where they were); the front legs pitched back by `armsBack` of it (hanging in front of the chest); the
# neck and head pitched back by `neckBack` / `headBack` of it (it looks ahead, not at the sky).
def _gen_stand(gname, st):
    from mathutils import Matrix
    base = bpy.data.actions.get(st['base'])
    if base is None:
        print('GENERATE', gname, '-- no base action', st['base'])
        return
    R1, H1, D1 = int(st['rise']), int(st['hold']), int(st['down'])
    total = R1 + H1 + D1
    pitch = math.radians(float(st['pitch']))
    pb = arm.pose.bones
    AW = arm.matrix_world
    AWi = AW.inverted()
    X = __import__('mathutils').Vector((1.0, 0.0, 0.0))   # (world x: across the body -- the bones run along y, z up)
    if arm.animation_data is None:
        arm.animation_data_create()

    def use(act):
        arm.animation_data.action = act
        try:
            if act.slots and arm.animation_data.action_slot is None:
                arm.animation_data.action_slot = act.slots[0]
        except AttributeError:
            pass

    def wmat(n):
        return AW @ pb[n].matrix

    def setw(n, M):
        pb[n].matrix = AWi @ M
        bpy.context.view_layer.update()

    def about(M, P, ang):
        return Matrix.Translation(P) @ Matrix.Rotation(ang, 4, X) @ Matrix.Translation(-P) @ M

    hind = [n for n in st.get('hindLegs', ['LegBL1', 'LegBR1']) if n in pb]
    fore = [n for n in st.get('foreLegs', ['LegFL1', 'LegFR1']) if n in pb]
    b0, b1 = base.frame_range
    blen = max(1, int(b1 - b0))
    # which way is UP for the front: the sign that raises the head (checked, not assumed -- the FBX axes)
    use(base)
    scene.frame_set(int(b0))
    hz0 = wmat(st.get('head', 'Head')).translation.z
    P = sum((wmat(n).translation for n in hind), __import__('mathutils').Vector()) / len(hind)
    sgn = 1.0
    test = about(wmat(st.get('pelvis', 'Pelvis')), P, 0.5)
    setw(st.get('pelvis', 'Pelvis'), test)
    if wmat(st.get('head', 'Head')).translation.z < hz0:
        sgn = -1.0
    keys = []   # per frame: {bone: matrix_basis}
    for f in range(total + 1):
        if f <= R1:
            u = f / max(1, R1)
        elif f <= R1 + H1:
            u = 1.0
        else:
            u = 1.0 - (f - R1 - H1) / max(1, D1)
        w = u * u * (3.0 - 2.0 * u)
        a = sgn * pitch * w
        use(base)
        scene.frame_set(int(b0) + (f % blen))
        oldH = {n: wmat(n).copy() for n in hind}
        P = sum((m.translation for m in oldH.values()), __import__('mathutils').Vector()) / len(oldH)
        setw(st.get('pelvis', 'Pelvis'), about(wmat(st.get('pelvis', 'Pelvis')), P, a))
        for n in hind:
            setw(n, oldH[n])
        for n in fore:
            M = wmat(n)
            setw(n, about(M, M.translation.copy(), -a * float(st.get('armsBack', 0.6))))
        for n, k in ((st.get('neck', 'Neck1'), float(st.get('neckBack', 0.4))), (st.get('head', 'Head'), float(st.get('headBack', 0.3)))):
            if n in pb:
                M = wmat(n)
                setw(n, about(M, M.translation.copy(), -a * k))
        keys.append({b.name: b.matrix_basis.copy() for b in pb})
    act = bpy.data.actions.new(gname)
    use(act)
    for b in pb:
        b.rotation_mode = 'QUATERNION'
    for f, km in enumerate(keys):
        for b in pb:
            b.matrix_basis = km[b.name]
            b.keyframe_insert('location', frame=1 + f)
            b.keyframe_insert('rotation_quaternion', frame=1 + f)
            b.keyframe_insert('scale', frame=1 + f)
    arm.animation_data.action = None
    print('GENERATE', gname, '%d frames (rise %d, hold %d, down %d), pitch %.0f deg, sign %+d' % (total + 1, R1, H1, D1, math.degrees(pitch), int(sgn)))


# "generate": {action: {"walk": {...}}} -- A WALK MADE HERE, for a two-legged rig that never shipped one (user 2026-11-18:
# "make the flamingo walk and run animations" -- the kenchoo flamingo's one action is a stand, a preen and a look). From
# the base action's `baseFrame` pose: over `frames` frames, a full stride -- each THIGH swung about the hips' lateral axis
# (the line between the two thighs' heads) by +-`swing` degrees, the legs half a cycle apart; the leg in its forward half
# has its `ankles` bone folded by up to `lift` degrees (a bird's visible "knee" -- its ankle -- lifting the foot off the
# ground); the PELVIS bobbing `bob` (a fraction of the leg's length) twice a stride; the `neck` bone nodding `neckSwing`
# degrees with each step. Each sign is TESTED on the rig (the toe must go toward the head, the ankle fold must raise the
# toe), not assumed from the FBX/glTF axes.
def _gen_walk(gname, st):
    from mathutils import Matrix, Vector
    base = bpy.data.actions.get(st['base'])
    if base is None:
        print('GENERATE', gname, '-- no base action', st['base'])
        return
    N = int(st.get('frames', 24))
    pb = arm.pose.bones
    AW = arm.matrix_world
    AWi = AW.inverted()
    if arm.animation_data is None:
        arm.animation_data_create()

    def use(act):
        arm.animation_data.action = act
        try:
            if act.slots and arm.animation_data.action_slot is None:
                arm.animation_data.action_slot = act.slots[0]
        except AttributeError:
            pass

    def wmat(n):
        return AW @ pb[n].matrix

    def setw(n, M):
        pb[n].matrix = AWi @ M
        bpy.context.view_layer.update()

    def about(M, P, ang, axis):
        return Matrix.Translation(P) @ Matrix.Rotation(ang, 4, axis) @ Matrix.Translation(-P) @ M

    thighs, ankles, toes = st['thighs'], st['ankles'], st['toes']
    pel, neck, head = st['pelvis'], st.get('neck'), st['head']
    f0 = int(st.get('baseFrame', base.frame_range[0]))

    def rest():
        use(base)
        scene.frame_set(f0)
        bpy.context.view_layer.update()

    rest()
    lat = (wmat(thighs[0]).translation - wmat(thighs[1]).translation)
    lat.z = 0.0
    lat.normalize()
    fwd = wmat(head).translation - wmat(pel).translation
    fwd.z = 0.0
    fwd.normalize()
    legLen = wmat(thighs[0]).translation.z - wmat(toes[0]).translation.z
    # the signs, tested
    t0 = wmat(toes[0]).translation.copy()
    setw(thighs[0], about(wmat(thighs[0]), wmat(thighs[0]).translation.copy(), 0.3, lat))
    sSwing = 1.0 if (wmat(toes[0]).translation - t0).dot(fwd) > 0 else -1.0
    rest()
    t0 = wmat(toes[0]).translation.copy()
    setw(ankles[0], about(wmat(ankles[0]), wmat(ankles[0]).translation.copy(), 0.3, lat))
    sLift = 1.0 if wmat(toes[0]).translation.z > t0.z else -1.0
    rest()
    sw, lf = math.radians(float(st.get('swing', 25))), math.radians(float(st.get('lift', 40)))
    bob = float(st.get('bob', 0.02)) * legLen
    nk = math.radians(float(st.get('neckSwing', 5)))
    keys = []
    for f in range(N):
        ph = 2.0 * math.pi * f / N
        rest()
        Mp = wmat(pel)
        setw(pel, Matrix.Translation(Vector((0.0, 0.0, -bob * abs(math.cos(ph))))) @ Mp)
        for i in range(2):
            a = ph + math.pi * i
            M = wmat(thighs[i])
            setw(thighs[i], about(M, M.translation.copy(), sSwing * sw * math.sin(a), lat))
            # (the foot comes forward while the swing's sine rises: lift it then)
            k = max(0.0, math.cos(a))
            M = wmat(ankles[i])
            setw(ankles[i], about(M, M.translation.copy(), sLift * lf * k, lat))
        if neck and neck in pb:
            M = wmat(neck)
            setw(neck, about(M, M.translation.copy(), sSwing * nk * math.sin(2.0 * ph), lat))
        keys.append({b.name: b.matrix_basis.copy() for b in pb})
    act = bpy.data.actions.new(gname)
    use(act)
    for b in pb:
        b.rotation_mode = 'QUATERNION'
    for f, km in enumerate(keys + keys[:1]):
        for b in pb:
            b.matrix_basis = km[b.name]
            b.keyframe_insert('location', frame=1 + f)
            b.keyframe_insert('rotation_quaternion', frame=1 + f)
            b.keyframe_insert('scale', frame=1 + f)
    arm.animation_data.action = None
    print('GENERATE', gname, 'walk %d frames, swing %.0f lift %.0f, signs %+d %+d' % (N, math.degrees(sw), math.degrees(lf), int(sSwing), int(sLift)))


for _gname, _g in spec.get('generate', {}).items():
    if 'stand' in _g:
        _gen_stand(_gname, _g['stand'])
    if 'walk' in _g:
        _gen_walk(_gname, _g['walk'])


# A clip is one action, or PARTS played one after another (the bear's rise
# onto its hind legs, then the hold).
for cname, c in spec['clips'].items():
    frames, secs, first, lens = [], 0.0, None, []
    for part in c.get('parts', [c]):
        fs, dur = sample_action(part)
        frames += fs
        secs += dur
        lens.append(len(fs))
        if first is None:
            first = len(fs)
    if frames:
        result['clip_' + cname] = np.array(frames, np.float32)
        # how long the artist made it, and where its first part ends
        result['dur_' + cname] = np.array([secs, first], np.float32)
        result['parts_' + cname] = np.array(lens, np.int32)

# "transitions": {"frames": n, "fps": f} -- AN IN-BETWEEN FOR EVERY PAIR OF CLIPS (user 2026-11-18: "smooth the transitions
# between animations. there should be a transition animation between all animations. do this for the bear and polar bear"):
# each clip's FIRST pose (its first part's action at its range's start) taken bone by bone, and for each ordered pair (a, b)
# n frames of every bone going from a's pose to b's -- location and scale lerped, rotation slerped, on a smoothstep -- as
# clip_trans_<a>_<b>. Walk <-> run is left out: the game carries the stride's phase across those two already.
if spec.get('transitions'):
    tr = spec['transitions']
    tn = int(tr.get('frames', 6))
    tfps = float(tr.get('fps', 12.0))
    first_pose = {}
    for cname, c in spec['clips'].items():
        part = (c.get('parts') or [c])[0]
        act = bpy.data.actions.get(part.get('action', ''))
        if act is None:
            continue
        if arm.animation_data is None:
            arm.animation_data_create()
        arm.animation_data.action = act
        try:
            if act.slots and arm.animation_data.action_slot is None:
                arm.animation_data.action_slot = act.slots[0]
        except AttributeError:
            pass
        a0 = (part.get('range') or list(act.frame_range))[0]
        scene.frame_set(int(round(a0)))
        bpy.context.view_layer.update()
        first_pose[cname] = {pb.name: pb.matrix_basis.decompose() for pb in arm.pose.bones}
    arm.animation_data.action = None
    names = list(first_pose)
    made = 0
    for a in names:
        for b in names:
            if a == b or {a, b} == {'walk', 'run'}:
                continue
            frames = []
            for i in range(1, tn + 1):
                u = i / (tn + 1.0)
                w = u * u * (3.0 - 2.0 * u)
                for pb in arm.pose.bones:
                    la, ra, sa = first_pose[a][pb.name]
                    lb, rb, sb = first_pose[b][pb.name]
                    from mathutils import Matrix as _M
                    pb.matrix_basis = (_M.Translation(la.lerp(lb, w)) @ ra.slerp(rb, w).to_matrix().to_4x4() @
                                       _M.Diagonal(sa.lerp(sb, w).to_4d()))
                bpy.context.view_layer.update()
                frames.append(posed())
            key = 'trans_%s_%s' % (a, b)
            result['clip_' + key] = np.array(frames, np.float32)
            result['dur_' + key] = np.array([tn / tfps, tn], np.float32)
            result['parts_' + key] = np.array([tn], np.int32)
            made += 1
    print('TRANSITIONS', made, 'pairs of', tn, 'frames')

np.savez_compressed(out, **result)
print('WROTE', out, len(tris), 'tris')
