"""import_parrots.py -- the user's four parrots, from their raw MagicaVoxel file.

(user 2026-10-04: "I want you to redo the red macaw. located C:/voxelbit/source/
wip/life/birds -- just use the raw files. the flying parrot is done ... there are
4 parrots, all of them have their respective flying animations. I create another
red macaw thats labeled base. this is the model that is used to perch and rotate
on trees. create the other 3 parrots based off the red macaw. have them all on
the field")

SOURCE: source/wip/life/birds/parrot.vox, BASE layer. Every node is three 5x7xN
models played 0 1 2 1 -- the side wings (x 0/4) at rest, up one, up two: THE
FLIGHT. "base" is the red macaw again, the PERCHED model (its model 0). All four
share one layout from the face down -- the spine at x 2 facing -y, the bill
y 0..1 z 5, the eye y 2 z 6, the blush y 2 z 5, shoulders x 1/3 z 4, the wings
x 0/4 z 3, the feet x 1/3 y 2 z 1, the tail to z 0 -- and differ above the eye
(the red's crown, the green's red forehead, the blue's green crown, the
cockatoo's yellow crest) and in colour. So the other three perch the red
macaw's way: each one's own model 0, played through the base's perched
animation. Every voxel and colour is the user's, untouched; only the motion
and the frame layout are made here.

OUT: life/<scarlet_macaw|blue_macaw|green_macaw|cockatoo>/ in the toucan's
layout (tools/import_toucan.py; ai/birds.h plays it with ownHop, colours exact):
  rotate/00..14  perched, one odd grid, the feet in the middle voxel: idle, a
                 head bob, a crouch, a hop that turns a quarter (-y -> +x) at
                 its top on 06, a landing, a bob; 14 is 00 turned, so the cycle
                 closes on the feet
  flight/00..08  the user's own cycle: beats 0 1 2 2 1 0 0 (closing on itself,
                 the doubles a hold at the top and the bottom), the glide (1),
                 the flare (2) -- on one grid centred on the feet
  bird.json      {"drop": the feet's height over the grid's floor, m}

  py tools/import_parrots.py
"""
import json
import os
import shutil
import sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import bake_animals as ba  # noqa: E402
import import_toucan as it  # noqa: E402

SRC = 'C:/voxelbit/source/wip/life/birds/parrot.vox'
# engine name -> (the node it perches as, the node it flies as)
PARROTS = {
    'scarlet_macaw': ('base', 'red maccaw'),
    'blue_macaw':    ('blue macaw', 'blue macaw'),
    'green_macaw':   ('green macaw', 'green macaw'),
    'cockatoo':      ('cockatoo', 'cockatoo'),
}
TURN_AT = 6
HEAD_Z = 5          # the head is every voxel from here up
FEET = (2, 2, 1)    # the grip: between the two feet voxels (x 1/3, y 2, z 1)
BEAT = [0, 1, 2, 2, 1, 0, 0]   # the user's 0 1 2 1 as seven beats that close
GLIDE, FLARE = 1, 2


def node_models(models, nodes, name):
    """the node's models in their played order (the shape's frames)"""
    tid = it.named(nodes, name)
    shp = nodes[nodes[tid][2]]
    order = [mid for mid, _f in sorted(shp[2], key=lambda m: m[1])]
    return [{(x, y, z): c for x, y, z, c in models[mid][1]} for mid in order]


def pose(base, head_d=(0, 0), crouch=0, lift=0, turned=False):
    """a perched frame: the head shifted by head_d (dy, dz), everything but the
    feet lowered by `crouch`, the whole bird raised by `lift`, turned a quarter
    about the feet"""
    fx, fy, fz = FEET
    feet = {p: c for p, c in base.items() if p[2] == fz and p[1] == fy and p[0] != fx}
    body = {p: c for p, c in base.items() if p not in feet and p[2] < HEAD_Z}
    head = {p: c for p, c in base.items() if p[2] >= HEAD_Z}
    out = {}
    for (x, y, z), c in body.items():
        out[(x, y, z - crouch)] = c
    for (x, y, z), c in head.items():   # the head last: its face wins a shared voxel
        out[(x, y + head_d[0], z + head_d[1] - crouch)] = c
    for p, c in feet.items():
        out[p] = c
    out = {(x - fx, y - fy, z + lift): c for (x, y, z), c in out.items()}   # feet-relative
    if turned:   # -y -> +x: (dx, dy) -> (-dy, dx)
        out = {(-y, x, z): c for (x, y, z), c in out.items()}
    return out


def folded(m):
    """THE WINGS FOLDED IN (user 2026-10-04: "when the parrots are jumping in the
    trees, fold in the wings"): the side wings at x 0/4 move in against the
    body to x 1/3 -- for the hop only; perched still, they sit as drawn"""
    return {((1 if x == 0 else 3 if x == 4 else x), y, z): c for (x, y, z), c in m.items()}


def perched(base):
    fold = folded(base)
    return [
        pose(base),                                # 00
        pose(base),                                # 01
        pose(base, head_d=(-1, -1)),               # 02 a bob, forward and down
        pose(base),                                # 03
        pose(fold, crouch=1),                      # 04 the crouch      } THE HOP, WINGS
        pose(fold, lift=1),                        # 05 up              } FOLDED IN
        pose(fold, lift=2, turned=True),           # 06 the top, TURNED }
        pose(fold, lift=1, turned=True),           # 07                 }
        pose(fold, crouch=1, turned=True),         # 08 the landing     }
        pose(base, turned=True),                   # 09
        pose(base, turned=True),                   # 10
        pose(base, head_d=(-1, -1), turned=True),  # 11 a bob
        pose(base, turned=True),                   # 12
        pose(base, turned=True),                   # 13
        pose(base, turned=True),                   # 14 = 00 turned: the cycle closes
    ]


def write_set(frames, sdir, pal):
    """all frames on ONE odd grid, (0, 0) in its middle voxel; returns (floor z, dims)"""
    allp = [p for fr in frames for p in fr]
    hx = max(max(abs(p[0]) for p in allp), max(abs(p[1]) for p in allp))
    n = 2 * hx + 1
    z0 = min(p[2] for p in allp)
    dims = (n, n, max(p[2] for p in allp) - z0 + 1)
    for i, fr in enumerate(frames):
        ba.write_vox('%s/%02d.vox' % (sdir, i), dims, {(x + hx, y + hx, z - z0): c for (x, y, z), c in fr.items()}, pal)
    return z0, dims


def main():
    models, pal, nodes = it.read(SRC)
    black = {c for c in range(1, 256) if pal[c - 1] == (0, 0, 0)}
    fx, fy, fz = FEET
    for name, (perch_node, fly_node) in PARROTS.items():
        base = node_models(models, nodes, perch_node)[0]
        fly = node_models(models, nodes, fly_node)
        out = '%s/%s' % (ba.LIFE, name)
        if os.path.isdir(out):
            shutil.rmtree(out)
        rot = perched(base)
        z0, rdims = write_set(rot, out + '/rotate', pal)
        fl = [{(x - fx, y - fy, z): c for (x, y, z), c in fly[i].items()} for i in BEAT + [GLIDE, FLARE]]
        _, fdims = write_set(fl, out + '/flight', pal)
        drop = (0 - z0) * ba.V   # the feet (z 0, feet-relative) over the grid's floor
        json.dump({'drop': round(drop, 3),
                   'source': 'source/wip/life/birds/parrot.vox: perched "%s" model 0, flight "%s" (the user); '
                             'motion by tools/import_parrots.py' % (perch_node, fly_node),
                   'turn_at': TURN_AT, 'flight': 'the user\'s models %s, glide %d, flare %d' % (BEAT, GLIDE, FLARE)},
                  open(out + '/bird.json', 'w'), indent=1)
        eyes = [sum(1 for c in fr.values() if c in black) for fr in rot + fl]
        print('%-13s perched "%s" %s %d vox, drop %.1f; flight "%s" %s %d vox; eye voxels %s' % (
            name, perch_node, rdims, len(rot[0]), drop, fly_node, fdims, len(fl[0]), sorted(set(eyes))))


if __name__ == '__main__':
    main()
