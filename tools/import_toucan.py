"""import_toucan.py -- the user's own voxel toucan into the game.

(user 2026-10-04: "load in the toucan model located C:/voxelbit/source/wip/life/
birds. theres 2 animation files. one is flight and one is to rotate while perched
in the trees. on frame 6 on the jump model, turn it 90 degrees. replace the
current toucan model with this, remove all the toucans off the \\ keybind. I only
want this one now.")

SOURCE: source/wip/life/birds/toucan.vox, its BASE layer -- two animated groups,
each a set of parts (bill, eyes, feet, body) on keyed offsets:

  "jump"  the perched hop: the group rises z 3 -> 5 -> 3 over frames 4..8 and
          every part has its own keys; the body swaps models per frame
  "fly"   the wing beat: the body's models 5 4 6 7 8 7 6 4, the parts still

Each frame is ASSEMBLED as MagicaVoxel plays it -- a key holds until the next
one, a model sits centred on its offset (size // 2) -- onto ONE grid per set, so
the hop's rise stays in the art (each file cropped to its own content would lose
it: see ai/birds.h kBirdLift, which this bird does not use).

OUT: life/toucan/hand/
  rotate/00..14  the jump's frames 0..14; from FRAME 06 the bird is turned a
                 quarter (facing -y -> +x, the robin's convention) about its
                 feet, so it turns on the spot at the top of the hop
  flight/00..08  the beat (7 of the 8 frames, the cycle closing on itself), then
                 the glide (wings nearest level) and the flare (wings highest)
  bird.json      {"drop": the feet's height over the grid's floor, m}

  py tools/import_toucan.py
"""
import json
import os
import struct
import sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import bake_animals as ba  # noqa: E402

SRC = 'C:/voxelbit/source/wip/life/birds/toucan.vox'
OUT = '%s/toucan/hand' % ba.LIFE
V = ba.V
TURN_AT = 6          # the user's frame: turned a quarter from here on
ROTATE_FRAMES = 15   # the jump's 15 frames, 0..14 (user: "theres 15 frames total"; ai/birds.h kBirdMaxFrames)


def _str(b, o):
    n = struct.unpack_from('<i', b, o)[0]
    return b[o + 4:o + 4 + n].decode('utf-8', 'replace'), o + 4 + n


def _dict(b, o):
    n = struct.unpack_from('<i', b, o)[0]
    o += 4
    d = {}
    for _ in range(n):
        k, o = _str(b, o)
        v, o = _str(b, o)
        d[k] = v
    return d, o


def read(path):
    """models [(size, [(x,y,z,c)])], the RGB palette, the scene's nodes."""
    b = open(path, 'rb').read()
    i, models, pal, nodes = 8, [], None, {}
    while i < len(b):
        cid = b[i:i + 4]
        n, m = struct.unpack_from('<II', b, i + 4)
        c = i + 12
        if cid == b'MAIN':
            i += 12
            continue
        if cid == b'SIZE':
            models.append([struct.unpack_from('<III', b, c), []])
        elif cid == b'XYZI':
            k = struct.unpack_from('<I', b, c)[0]
            models[-1][1] = [tuple(b[c + 4 + 4 * j:c + 8 + 4 * j]) for j in range(k)]
        elif cid == b'RGBA':
            pal = [tuple(b[c + 4 * j:c + 4 * j + 3]) for j in range(256)]
        elif cid == b'nTRN':
            nid = struct.unpack_from('<i', b, c)[0]
            att, o = _dict(b, c + 4)
            child, _r, layer, nf = struct.unpack_from('<iiii', b, o)
            o += 16
            fr = []
            for _ in range(nf):
                d, o = _dict(b, o)
                fr.append(d)
            nodes[nid] = ('T', att, child, fr)
        elif cid == b'nGRP':
            nid = struct.unpack_from('<i', b, c)[0]
            att, o = _dict(b, c + 4)
            nc = struct.unpack_from('<i', b, o)[0]
            nodes[nid] = ('G', att, list(struct.unpack_from('<%di' % nc, b, o + 4)))
        elif cid == b'nSHP':
            nid = struct.unpack_from('<i', b, c)[0]
            att, o = _dict(b, c + 4)
            nm = struct.unpack_from('<i', b, o)[0]
            o += 4
            ms = []
            for _ in range(nm):
                mid = struct.unpack_from('<i', b, o)[0]
                d, o = _dict(b, o + 4)
                ms.append((mid, int(d.get('_f', '0'))))
            nodes[nid] = ('S', att, ms)
        i += 12 + n + m
    return models, pal, nodes


def keyed(frames, f, key, parse):
    """The value a node holds at frame f: its last key at or before f."""
    best, bf = None, -1
    for d in frames:
        k = int(d.get('_f', '0'))
        if k <= f and k > bf and key in d:
            best, bf = d[key], k
    if best is None:
        for d in frames:
            if key in d:
                best = d[key]
                break
    return parse(best) if best is not None else None


def shape_at(ms, f):
    best, bf = ms[0][0], -1
    for mid, k in ms:
        if k <= f and k > bf:
            best, bf = mid, k
    return best


def assemble(models, nodes, tid, f, out, off=(0, 0, 0), tag=None, tags=None):
    """Every voxel under transform `tid` at frame f, world-placed, into out
    {(x,y,z): colour}; `tags` collects each part's voxels by its shape model."""
    _, att, child, fr = nodes[tid]
    t = keyed(fr, f, '_t', lambda s: tuple(int(v) for v in s.split())) or (0, 0, 0)
    o = (off[0] + t[0], off[1] + t[1], off[2] + t[2])
    nd = nodes[child]
    if nd[0] == 'G':
        for k in nd[2]:
            assemble(models, nodes, k, f, out, o, tag, tags)
    elif nd[0] == 'T':
        assemble(models, nodes, child, f, out, o, tag, tags)
    else:
        mid = shape_at(nd[2], f)
        (sx, sy, sz), vox = models[mid]
        # THE BODY NEVER PAINTS OVER ANOTHER PART (user 2026-10-04: "the eye on
        # the last frame isnt black and there are not pink blush under the
        # eye"): the head part -- bill, black eye, pink blush -- overlaps the
        # animated body (the shape that swaps models) in most jump frames, and
        # written after it the body's dark voxels covered the face. A shape with
        # one model (a detail) always wins a shared voxel.
        body = len(nd[2]) > 1
        for x, y, z, c in vox:
            p = (o[0] + x - sx // 2, o[1] + y - sy // 2, o[2] + z - sz // 2)
            if body and p in out:
                continue
            out[p] = c
            if tags is not None:
                tags.setdefault(nd[2][0][0], []).append(p)


def named(nodes, name):
    for nid, nd in nodes.items():
        if nd[0] == 'T' and nd[1].get('_name') == name:
            return nid
    raise KeyError(name)


def grid_write(frames, sdir, pal, centre):
    """All frames on ONE grid, centred across on `centre` (x, y); returns the
    grid's floor z and its dims."""
    allp = [p for fr in frames for p in fr]
    hx = max(max(abs(p[0] - centre[0]) for p in allp), max(abs(p[1] - centre[1]) for p in allp))
    n = 2 * hx + 1
    z0 = min(p[2] for p in allp)
    nz = max(p[2] for p in allp) - z0 + 1
    dims = (n, n, nz)
    os.makedirs(sdir, exist_ok=True)
    for fn in os.listdir(sdir):
        if fn.endswith('.vox'):
            os.remove(os.path.join(sdir, fn))
    for i, fr in enumerate(frames):
        q = {(x - centre[0] + hx, y - centre[1] + hx, z - z0): c for (x, y, z), c in fr.items()}
        ba.write_vox('%s/%02d.vox' % (sdir, i), dims, q, pal)
    return z0, dims


def main():
    models, pal, nodes = read(SRC)
    jump, fly = named(nodes, 'jump'), named(nodes, 'fly')
    # -- PERCHED: the jump's frames 0..10, turned a quarter from TURN_AT ------
    rot = []
    feet = None
    for f in range(ROTATE_FRAMES):
        out, tags = {}, {}
        assemble(models, nodes, jump, f, out, tags=tags)
        if feet is None:
            # THE FEET: the 3x1x1 part, the bird's grip -- the turn's pivot
            fp = next(v for mid, v in tags.items() if models[mid][0] == (3, 1, 1))
            feet = (round(sum(p[0] for p in fp) / len(fp)), round(sum(p[1] for p in fp) / len(fp)), min(p[2] for p in fp))
        if f >= TURN_AT:
            # a quarter turn about the feet, from facing -y to +x: (dx, dy) -> (-dy, dx)
            out = {(feet[0] - (y - feet[1]), feet[1] + (x - feet[0]), z): c for (x, y, z), c in out.items()}
        rot.append(out)
    z0, dims = grid_write(rot, OUT + '/rotate', pal, feet[:2])
    drop = (feet[2] - z0) * V
    # -- FLIGHT: the beat, the glide, the flare -------------------------------
    beat = []
    for f in range(8):
        out = {}
        assemble(models, nodes, fly, f, out)
        beat.append(out)
    # the wings' height: the highest voxel off the body's midline columns
    mid = round(sum(p[0] for p in beat[0]) / len(beat[0]))
    def wing_z(fr):
        w = [p[2] for p in fr if abs(p[0] - mid) >= 2]
        return sum(w) / len(w) if w else 0.0
    wz = [wing_z(fr) for fr in beat]
    body_z = sum(p[2] for p in beat[0]) / len(beat[0])
    glide = min(range(8), key=lambda i: abs(wz[i] - body_z))
    flare = max(range(8), key=lambda i: wz[i])
    # SEVEN OF THE EIGHT: the cycle 5 4 6 7 8 7 6 4 closes on its own first
    # frame, so the last (a repeat of the second) is the one left out
    picks = list(range(7)) + [glide, flare]
    fl = [beat[i] for i in picks]
    cx = round(sum(p[0] for p in fl[0]) / len(fl[0]))
    cy = round(sum(p[1] for p in fl[0]) / len(fl[0]))
    _, fdims = grid_write(fl, OUT + '/flight', pal, (cx, cy))
    json.dump({'drop': round(drop, 3), 'source': 'source/wip/life/birds/toucan.vox (the user)',
               'turn_at': TURN_AT, 'flight': 'its own fly animation, frames %s' % picks},
              open(OUT + '/bird.json', 'w'), indent=1)
    print('toucan: rotate %d frames %s, feet %s, drop %.1f m; flight %s, wing heights %s, glide %d flare %d'
          % (len(rot), dims, feet, drop, fdims, ['%.1f' % w for w in wz], glide, flare))
    print('        voxels per perched frame', [len(r) for r in rot])


if __name__ == '__main__':
    main()
