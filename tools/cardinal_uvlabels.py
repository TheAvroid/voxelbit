import bpy, sys, json
argv = sys.argv[sys.argv.index('--')+1:]
bpy.ops.wm.read_factory_settings(use_empty=True)
bpy.ops.import_scene.fbx(filepath=argv[0])
bird = bpy.data.objects['cardinal_1.001']
me = bird.data
names = {g.index: g.name for g in bird.vertex_groups}
def lab(gn):
    if gn in ('Bip01 Ponytail1', 'Bip01 Head'): return 'crest'
    if gn == 'Bip01 beakBottom': return 'face'
    if gn in ('Bip01 Neck1',): return 'neck'
    if any(k in gn for k in ('Calf', 'Foot', 'Toe')): return 'leg'
    return 'body'
uv = me.uv_layers.active.data
out = []
for p in me.polygons:
    votes = {}
    for vi in p.vertices:
        v = me.vertices[vi]
        if v.groups:
            gn = names[max(v.groups, key=lambda g: g.weight).group]
            l = lab(gn); votes[l] = votes.get(l, 0) + 1
    l = max(votes, key=votes.get) if votes else 'body'
    out.append([l, [list(uv[li].uv) for li in p.loop_indices]])
json.dump(out, open(argv[1], 'w'))
print('FACES', len(out))
