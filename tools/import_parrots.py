"""import_parrots.py -- the user's own voxel parrots into the game.

(user 2026-10-02: "locate the parrot file here: C:/voxelbit/source/wip/life/birds
import these parrots instead of the current ones.")

SOURCE: source/wip/life/birds/parrot.vox, its BASE layer -- four parrots, each a
three-model idle played 0 1 2 1 (the shape node's frames):

  "red maccaw"   models  0  1  2   (5 x 7 x 10)
  "blue macaw"   models 20 21 22   (5 x 7 x  9)
  "green macaw"  models 17 18 19   (5 x 7 x  8)
  "cockatoo"     models 14 15 16   (5 x 7 x 12, the crest)

The other layers (the red macaw's "peck" and hidden "jump") are works in
progress and are not imported.

OUT: life/<species>/hand/
  rotate/00..10  PERCHED, as the user's own songbirds are laid out (life/robin):
                 00..04 facing -y (the beak at y = 0), 05..10 a quarter turn on
                 to +x -- the turn lands on the hop (ai/birds.h kBirdLift lifts
                 frames 04 and 05). The idle 0 1 2 1 0 plays through each half.
                 The user's models and palette, voxel for voxel.
  flight/00..08  IN THE AIR: the file has no flight, so the Sketchfab macaw's
                 wing beat (tools/bake_parrots.py) is baked at this parrot's
                 length and its colours SNAPPED to the ones this parrot wears in
                 the user's file -- it keeps its own colours when it flies.
  bird.json      {"drop": how far under the feet the grid begins}

  python tools/import_parrots.py
"""
import json
import os
import sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import bake_animals as ba  # noqa: E402
import bake_parrots as bp  # noqa: E402

SRC = 'C:/voxelbit/source/wip/life/birds/parrot.vox'
V = ba.V

# species -> (the user's three idle models, the flight's beak-to-tail length m)
# The length is the user's bird measured beak to tail tip on the diagonal (the
# macaws ~0.95 m on a 5 x 7 x 10 grid), so the flying bird is the perched one's size.
SPECIES = {
    'scarlet_macaw': ((0, 1, 2), 1.0),
    'blue_macaw': ((20, 21, 22), 1.0),
    'green_macaw': ((17, 18, 19), 1.0),
    'cockatoo': ((14, 15, 16), 0.9),
}
# the idle through each half of the perched cycle (see the header)
SEQ = [0, 1, 2, 1, 0, 0, 1, 2, 1, 0, 0]


def read_models(path):
    """Every model (size, [(x, y, z, colour index)]) and the 256-entry RGBA
    palette, in file order -- the shape nodes' model ids index this list."""
    import struct
    b = open(path, 'rb').read()
    i, models, pal = 8, [], None
    while i < len(b):
        cid = b[i:i + 4]
        n, m = struct.unpack('<II', b[i + 4:i + 12])
        c = b[i + 12:i + 12 + n]
        if cid == b'MAIN':
            i += 12
            continue
        if cid == b'SIZE':
            models.append([struct.unpack('<III', c), []])
        elif cid == b'XYZI':
            k = struct.unpack('<I', c[:4])[0]
            models[-1][1] = [tuple(c[4 + 4 * j:8 + 4 * j]) for j in range(k)]
        elif cid == b'RGBA':
            pal = [tuple(c[4 * j:4 * j + 3]) for j in range(256)]
        i += 12 + n + m
    return models, pal


def quarter(size, vox):
    """A quarter turn on the grid, from facing -y to facing +x: the beak's row
    y = 0 becomes the column x = Y - 1."""
    X, Y, Z = size
    return (Y, X, Z), [(Y - 1 - y, x, z, c) for x, y, z, c in vox]


def main():
    models, pal = read_models(SRC)
    for name, (ids, flen) in SPECIES.items():
        base = '%s/%s/hand' % (ba.LIFE, name)
        rdir = base + '/rotate'
        os.makedirs(rdir, exist_ok=True)
        for fn in os.listdir(rdir):
            if fn.endswith('.vox'):
                os.remove(os.path.join(rdir, fn))
        for f, k in enumerate(SEQ):
            size, vox = models[ids[k]]
            if f >= 5:
                size, vox = quarter(size, vox)
            ba.write_vox('%s/%02d.vox' % (rdir, f), size, {(x, y, z): c for x, y, z, c in vox}, pal)
        # THE FEET: the lowest dark voxels under the body -- the grip, so the
        # grid begins `drop` under the branch (the tail tip hangs below them)
        size, vox = models[ids[0]]
        dark = [z for x, y, z, c in vox if sum(pal[c - 1]) < 150 and z < size[2] // 2]
        feet = min(dark) if dark else 0
        drop = feet * V
        json.dump({'drop': round(drop, 3), 'source': 'source/wip/life/birds/parrot.vox (the user)',
                   'flight': 'macaw.glb (Mateus Schwaab, CC-BY), snapped to these colours'},
                  open(base + '/bird.json', 'w'), indent=1)
        # THE FLIGHT, in this parrot's own colours
        # (EVERY colour it wears, matched in Lab -- see bake_parrots.lab. Its
        # main colours alone lost the blue macaw's belly: the user shaded the
        # orange in six tones of three voxels each.)
        cols = sorted({pal[c - 1] for k in ids for (_x, _y, _z, c) in models[k][1]})
        print('%-13s perched %s, feet at z %d (drop %.1f m), %d colours' % (name, size, feet, drop, len(cols)))
        bp.bake(name, length=flen, base=base, snap=cols, only=('flight',))


if __name__ == '__main__':
    main()
