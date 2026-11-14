"""fps_maps.py -- FPS.BAT'S LEVEL: three maps in one grid, stepped through with [,] and [.] in the game (user 2026-11-12:
"in fps.bat, I want you to remove everything but the platform itself" + the bus parked on it -- tools/voxelize_bus.py --
+ "can you download this model and voxelize it: <neon map>" + "let me swap maps with the , and . keys" + "download this
one too: <the second neon map>").

    py -3 tools/fps_maps.py   -> game/assets/level/fpsmaps.vox + .maps + .car + fpsmaps_preview.png

THE MAPS, laid along x with GAP_M of empty air between them (each its own rectangle in the .maps -- World::loadLevelMaps;
ForestApp::stepLevelMap hops between them in this order):
  platform -- fps4's white 64 x 64 m platform and its knee-high rim, NOTHING else on it (tools/fps_map4.py still builds
              fps4, boxes and all). The bus is parked on it (fpsmaps.car).
  neon     -- neosearch's "FPS MAP PVP ,PVE GAME NEON" (Sketchfab 5ed434ead37d4f409de7780c72414e40, CC-BY 4.0): a walled
              tray of shipping containers and crates. x SCALE_NEON (its containers come out 8.4 x 2.5 x 2.6 m), turned
              a quarter so its length runs along z like the others.
  neon2    -- neosearch's "FPS warface map neon pvp pve" (Sketchfab a2398709e28f463aab192aa2a76e8cf7, CC-BY 4.0): two
              levels of blue walls and orange decks. x SCALE_NEON2 -- at 1:1 its upper deck stood 1.9 m off the floor,
              under a player's head; at 1.6 it is 3 m.
  Sources in source/levels/neon1, neon2; credits in game/assets/level/CREDITS.txt.

EVERY FLOOR ON ONE ROW (GROUND): World::levelGroundRow is the most common column top of the WHOLE grid and
levelMapSpawn's search takes "open ground" from it -- a map whose floor sat on another row would have no ground at all.
Each map also names its own arrival (the .maps' optional "sx sz"): the middle of its +z end, on open floor.

THE MODELS ARE SOLID: their surfaces are voxelized and every pocket the outside cannot reach is filled (a container is a
closed box, and a hollow one would mesh its own inside and give way under a shovel).
Colours: the glTF factors are LINEAR -> sRGB, then the level tone curve (fps_map4's: the engine's exposure lifts level
colours ~2x), three shades of noise. The neon strips are white voxels -- a level voxel does not glow.
"""
import json
import math
import os
import struct
import sys

import numpy as np
from PIL import Image
from scipy import ndimage

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
NAME = 'fpsmaps'
LEVEL = os.path.join(ROOT, 'game', 'assets', 'level')
V = 0.1
GROUND = 4                   # every map's floor fills rows 0..GROUND-1 (0.4 m); you stand on row GROUND
GAP_M = 150.0                # air between two maps
MAX_AXIS = 256
SCALE_NEON, SCALE_NEON2 = 1.25, 1.6
SCALE_BLOCKOUT = 15.0          # blockout: its world units x15 (its scale figure would be 2.7 m; see the maps list)
SHADE = (0.96, 1.0, 1.04)


def tone(c, k=1.0):
    c = [int(round(229.5 * (min(255.0, v * k) / 255.0) ** 1.35)) for v in c]
    if c[1] > c[0] + 20 and c[1] > c[2] + 20:   # (a green the engine would turn into its GRASS -- World::loadLevel)
        c[0] = c[1] - 20
    return tuple(c)


def srgb(lin):
    lin = np.clip(np.asarray(lin, np.float64), 0, 1)
    return tuple(int(round(255 * (12.92 * v if v <= 0.0031308 else 1.055 * v ** (1 / 2.4) - 0.055))) for v in lin)


# ------------------------------------------------------------------------------------------------------- the platform
def platform():
    """fps4's floor and rim, nothing else: (grid uint8 colour index, colours list)"""
    W = L = 640
    cols = [(238, 238, 236), (214, 214, 212)]           # floor, rim
    g = np.zeros((W, GROUND + 9, L), np.uint8)
    g[:, 0:GROUND, :] = 1
    for (a, b, c, d) in ((0, W, 0, 4), (0, W, L - 4, L), (0, 4, 0, L), (W - 4, W, 0, L)):
        g[a:b, GROUND:GROUND + 9, c:d] = 2
    return g, cols


# ------------------------------------------------------------------------------------------------------- a glb map
def glb_map(path, scale, quarter_turn, skip=(), colour=None, grid=None):
    """skip: node names containing any of these are left out (a model's scale figure); colour: {material name: sRGB}
    for materials whose colour is a texture; grid: (material name, minor m, major m, minor sRGB, major sRGB) -- the
    floor's blueprint grid drawn in voxels (a texture's lines are finer than 10 cm)"""
    d = open(path, 'rb').read()
    clen = struct.unpack_from('<I', d, 12)[0]
    js = json.loads(d[20:20 + clen])
    BIN = d[20 + clen + 8:]

    def acc(ai):
        a = js['accessors'][ai]
        bv = js['bufferViews'][a['bufferView']]
        off = bv.get('byteOffset', 0) + a.get('byteOffset', 0)
        n = {'SCALAR': 1, 'VEC2': 2, 'VEC3': 3, 'VEC4': 4}[a['type']]
        dt = np.dtype({5121: np.uint8, 5123: np.uint16, 5125: np.uint32, 5126: np.float32}[a['componentType']])
        st = bv.get('byteStride')
        if st and st != dt.itemsize * n:
            raw = np.lib.stride_tricks.as_strided(np.frombuffer(BIN, np.uint8, offset=off),
                                                  shape=(a['count'], dt.itemsize * n), strides=(st, 1))
            return raw.copy().view(dt).reshape(a['count'], n)
        return np.frombuffer(BIN, dt, a['count'] * n, off).reshape(a['count'], n)

    def node_mat(n):
        if 'matrix' in n:
            return np.array(n['matrix'], dtype=np.float64).reshape(4, 4).T
        T = n.get('translation', [0, 0, 0])
        x, y, z, w = n.get('rotation', [0, 0, 0, 1])
        S = n.get('scale', [1, 1, 1])
        r = np.array([[1 - 2 * (y * y + z * z), 2 * (x * y - z * w), 2 * (x * z + y * w)],
                      [2 * (x * y + z * w), 1 - 2 * (x * x + z * z), 2 * (y * z - x * w)],
                      [2 * (x * z - y * w), 2 * (y * z + x * w), 1 - 2 * (x * x + y * y)]])
        m = np.eye(4)
        m[:3, :3] = r * np.array(S)[None, :]
        m[:3, 3] = T
        return m

    parent = {c: i for i, n in enumerate(js['nodes']) for c in n.get('children', [])}

    def world_mat(ni):
        m = node_mat(js['nodes'][ni])
        while ni in parent:
            ni = parent[ni]
            m = node_mat(js['nodes'][ni]) @ m
        return m

    mats = js['materials']
    colours = [tone((colour or {}).get(m.get('name')) or
                    srgb(m.get('pbrMetallicRoughness', {}).get('baseColorFactor', [0.8, 0.8, 0.8, 1])[:3])) for m in mats]
    tris = []
    for ni, n in enumerate(js['nodes']):
        if 'mesh' not in n or any(k in n.get('name', '') for k in skip):
            continue
        M = world_mat(ni)
        for pr in js['meshes'][n['mesh']]['primitives']:
            if pr.get('mode', 4) != 4:
                continue
            pos = acc(pr['attributes']['POSITION']).astype(np.float64)
            idx = acc(pr['indices']).astype(np.int64).ravel() if 'indices' in pr else np.arange(len(pos))
            wp = ((M[:3, :3] @ pos.T).T + M[:3, 3]) * scale
            if quarter_turn:                       # length along z: (x, z) -> (-z, x), a turn, not a mirror
                wp = np.stack([-wp[:, 2], wp[:, 1], wp[:, 0]], axis=1)
            tris.append((wp[idx.reshape(-1, 3)], pr.get('material', 0) + 1))
    lo = np.min([t.reshape(-1, 3).min(0) for t, _ in tris], axis=0) - V
    hi = np.max([t.reshape(-1, 3).max(0) for t, _ in tris], axis=0) + V
    dims = np.ceil((hi - lo) / V).astype(int) + 1
    g = np.zeros(tuple(dims), np.uint8)
    for t, mi in tris:
        v0, v1, v2 = t[:, 0], t[:, 1], t[:, 2]
        e = np.maximum.reduce([np.linalg.norm(v1 - v0, axis=1), np.linalg.norm(v2 - v0, axis=1), np.linalg.norm(v2 - v1, axis=1)])
        nreq = np.maximum(1, np.ceil(e / (V * 0.45)).astype(np.int64))
        for nn in np.unique(nreq):
            sel = np.nonzero(nreq == nn)[0]
            for s0 in range(0, len(sel), max(1, 4000000 // ((nn + 1) * (nn + 2) // 2))):
                ss = sel[s0:s0 + max(1, 4000000 // ((nn + 1) * (nn + 2) // 2))]
                ii, jj = np.meshgrid(np.arange(nn + 1), np.arange(nn + 1), indexing='ij')
                keep = (ii + jj) <= nn
                a, b = ii[keep] / nn, jj[keep] / nn
                c = 1.0 - a - b
                pts = (v0[ss][:, None, :] * a[None, :, None] + v1[ss][:, None, :] * b[None, :, None] +
                       v2[ss][:, None, :] * c[None, :, None]).reshape(-1, 3)
                vi = np.floor((pts - lo) / V).astype(np.int64)
                # (a later material paints over an earlier one: the strips over the floor they lie on)
                g[vi[:, 0], vi[:, 1], vi[:, 2]] = mi
    # SOLID: every pocket the outside cannot reach -- a closed container, the inside of a wall
    shell = g > 0
    pad = np.pad(shell, 1)
    barrier = pad.copy()
    for ax in (0, 1, 2):
        barrier |= np.roll(pad, 1, axis=ax) | np.roll(pad, -1, axis=ax)
    lbl, n = ndimage.label(~barrier)
    outside = lbl[0, 0, 0]
    inside = (lbl != outside)[1:-1, 1:-1, 1:-1] & ~shell
    # the filled voxels take the colour of the nearest shell voxel
    if inside.any():
        _d, (ix, iy, iz) = ndimage.distance_transform_edt(~shell, return_indices=True)
        g[inside] = g[ix[inside], iy[inside], iz[inside]]
    print('  %s: %d x %d x %d voxels (%.1f x %.1f x %.1f m), %d shell + %d filled'
          % (os.path.basename(path), dims[0], dims[1], dims[2], dims[0] * V, dims[1] * V, dims[2] * V,
             int(shell.sum()), int(inside.sum())))
    # THE FLOOR ON ROW GROUND: the most common column top is the floor
    solid = g > 0
    top = np.where(solid.any(1), solid.shape[1] - 1 - np.argmax(solid[:, ::-1, :], axis=1), -1)
    vals, cnt = np.unique(top[top >= 0], return_counts=True)
    floor = int(vals[np.argmax(cnt)])
    shift = (GROUND - 1) - floor
    if shift < 0:
        g = g[:, -shift:, :]
    elif shift > 0:
        g = np.concatenate([np.repeat(g[:, :1, :], shift, axis=1), g], axis=1)
    print('    floor top row %d -> %d (%d of its columns)' % (floor, GROUND - 1, int(cnt.max())))
    # NO HOLES THROUGH THE FLOOR: the neon map's lit pits at its ends sat below the floor and the shift cut them off --
    # a bare column anywhere in the map gets the floor back, in the floor's own colour
    fl = g[:, GROUND - 1, :]
    fcol = np.bincount(fl[fl > 0]).argmax()
    bare = ~(g[:, :GROUND, :] > 0).any(1)
    g[:, :GROUND, :][np.repeat(bare[:, None, :], GROUND, axis=1)] = fcol
    print('    %d bare columns floored' % int(bare.sum()))
    if grid:
        # THE BLUEPRINT GRID: every column whose top is the grid material gets a line voxel on its top every minor m
        # (lighter) and major m (near white), counted from the map's middle so the lines sit symmetric
        gname, minor, major, cmin, cmaj = grid
        gi = [i + 1 for i, m in enumerate(mats) if m.get('name') == gname][0]
        colours += [tone(cmin), tone(cmaj)]
        imin, imaj = len(colours) - 1, len(colours)
        solid = g > 0
        top = np.where(solid.any(1), solid.shape[1] - 1 - np.argmax(solid[:, ::-1, :], axis=1), -1)
        X, Z = np.meshgrid(np.arange(g.shape[0]), np.arange(g.shape[2]), indexing='ij')
        cx, cz = g.shape[0] // 2, g.shape[2] // 2
        def on(step):
            k = int(round(step / V))
            return ((X - cx) % k == 0) | ((Z - cz) % k == 0)
        tv = np.where(top >= 0, g[X, np.maximum(top, 0), Z], 0)
        for mask, ci in ((on(minor), imin), (on(major), imaj)):
            sel = mask & (tv == gi)
            g[X[sel], top[sel], Z[sel]] = ci
        print('    blueprint grid: %d line voxels' % int(((g == imin) | (g == imaj)).sum()))
    return g, colours


# ------------------------------------------------------------------------------------------------------- compose
# THE NEON MAPS ARE OFF (user 2026-11-12, the same day: "remove the 2 maps") -- `--neon` builds them back in; the
# three-map level is parked at source/wip/level_removed/fpsmaps_with_neon_removed_20261112.vox
# BLOCKOUT (user 2026-11-14: "use <Sketchfab 32cddbd8> put it on fps.bat") -- Keskin's "Blockout (Greybox) Shooter
# Level Design Game Map", CC-BY 4.0, source/levels/blockout1/blockout1.glb. FIRST, so it is where you arrive; its scale
# figure (the "Human" nodes, 0.18 units) is left out. x SCALE_BLOCKOUT: at x10 the figure is 1.8 m but the walls only 2 m
# (just over our 1.9 m player) and the map 37 m across -- at 15 the walls are 2.8-3 m, low cover 1 m, ~56 x 50 m.
# THE COMPOUND (user 2026-11-14: "generate a high quality first person shooter map ... replace the current map with this
# map. have organic lanes") -- tools/fps_map7.py's grid and its own colours (already toned, ONE shade each: its 88 fill
# the level's ~100-colour table, the platform's 2 x 3 after them). FIRST: where you arrive. `--blockout` puts the blockout
# back in front of it.
CMP = np.load(os.path.join(ROOT, 'source', 'levels', 'compound', 'compound_map.npz'))
UNSHADED = {'compound'}
ARRIVE = {'compound': tuple(int(v) for v in CMP['spawn'])}
maps = [('compound', CMP['g'], [tuple(int(v) for v in c) for c in CMP['cols']]), ('platform',) + platform()]
if '--blockout' in sys.argv:
    maps.insert(0, ('blockout',) + glb_map(os.path.join(ROOT, 'source', 'levels', 'blockout1', 'blockout1.glb'), SCALE_BLOCKOUT,
                                           False, skip=('Human',), colour={'Grid': (23, 100, 211), 'Grid_Grey': (150, 152, 158)},
                                           grid=('Grid', 1.0, 4.0, (70, 140, 230), (205, 225, 250))))
if '--neon' in sys.argv:
    maps += [('neon',) + glb_map(os.path.join(ROOT, 'source', 'levels', 'neon1', 'neon1.glb'), SCALE_NEON, True),
             ('neon2',) + glb_map(os.path.join(ROOT, 'source', 'levels', 'neon2', 'neon2.glb'), SCALE_NEON2, False)]
gap = int(GAP_M / V)
NX = sum(g.shape[0] for _, g, _ in maps) + gap * (len(maps) - 1)
NY = max(g.shape[1] for _, g, _ in maps)
NZ = max(g.shape[2] for _, g, _ in maps)
# the palette: every map's colours x three shades
PAL, base = [], []
for name, _, cols in maps:
    base.append(len(PAL))
    for c in cols:
        for k in ((1.0,) if name in UNSHADED else SHADE):
            PAL.append(tuple(min(255, int(round(v * k))) for v in c))
if len(PAL) > 255:
    sys.exit('too many colours')
G = np.zeros((NX, NY, NZ), np.uint8)
rects = []
x = 0
for (name, g, cols), b in zip(maps, base):
    sx, sy, sz = g.shape
    z0 = (NZ - sz) // 2
    xs = np.arange(sx)[:, None, None]
    ys = np.arange(sy)[None, :, None]
    zs = np.arange(sz)[None, None, :]
    if name in UNSHADED:
        out = np.where(g > 0, b + g.astype(np.int64), 0).astype(np.uint8)
    else:
        h = (xs * 73856093) ^ (ys * 19349663) ^ (zs * 83492791)
        sh = ((((h ^ (h >> 13)) * 1274126177) >> 9) % 3).astype(np.uint8)
        out = np.where(g > 0, (b + (g.astype(np.int64) - 1) * 3 + sh + 1), 0).astype(np.uint8)
    G[x:x + sx, :sy, z0:z0 + sz] = out
    if name in ARRIVE:   # (the map names its own arrival)
        spx, spz = ARRIVE[name][0] + x, ARRIVE[name][1] + z0
        rects.append((name, x, z0, x + sx, z0 + sz, spx, spz))
        print('  map %-8s x %5d..%5d z %4d..%4d (%.0f x %.0f m), arrive at (%d, %d)'
              % (name, x, x + sx, z0, z0 + sz, sx * V, sz * V, spx, spz))
        x += sx + gap
        continue
    # ITS ARRIVAL: open floor (top on GROUND, 1.5 m clear round it) nearest the middle of its +z end
    solid = out > 0
    top = np.where(solid.any(1), sy - 1 - np.argmax(solid[:, ::-1, :], axis=1), -1)
    openf = top == GROUND - 1   # (the floor's top SOLID row: rows 0..GROUND-1 are floor)
    clear = ndimage.binary_erosion(openf, structure=np.ones((31, 31), bool))
    cand = np.argwhere(clear)
    want = np.array([sx / 2.0, sz - 40.0])
    if len(cand) == 0:
        cand = np.argwhere(openf)
    # ...WITH THE MIDDLE IN SIGHT: the game turns you to face the map's middle (World::levelMapYaw), and the blockout's
    # +z-end middle was a cubby facing a wall -- only spots whose eye-height line to the middle is open (1.0 and 1.6 m)
    def sees_middle(px, pz):
        n = int(max(abs(sx / 2.0 - px), abs(sz / 2.0 - pz))) + 1
        t = np.linspace(0, 1, n)
        lx = np.clip(np.round(px + (sx / 2.0 - px) * t).astype(int), 0, sx - 1)
        lz = np.clip(np.round(pz + (sz / 2.0 - pz) * t).astype(int), 0, sz - 1)
        return not (solid[lx, min(sy - 1, GROUND + 10), lz].any() or solid[lx, min(sy - 1, GROUND + 16), lz].any())
    seen = np.array([sees_middle(cx_, cz_) for cx_, cz_ in cand[::7]], bool)
    if seen.any():
        cand = cand[::7][seen]
    # (nearest the end's middle, the +z end weighted: arrive at the end, not halfway in)
    k = np.argmin(np.abs(cand[:, 0] - want[0]) + 2.0 * np.abs(cand[:, 1] - want[1]))
    spx, spz = int(cand[k, 0]) + x, int(cand[k, 1]) + z0
    rects.append((name, x, z0, x + sx, z0 + sz, spx, spz))
    print('  map %-8s x %5d..%5d z %4d..%4d (%.0f x %.0f m), arrive at (%d, %d)'
          % (name, x, x + sx, z0, z0 + sz, sx * V, sz * V, spx, spz))
    x += sx + gap


# ------------------------------------------------------------------------------------------------------- write the .vox
def chunk(cid, content, children=b''):
    return cid + struct.pack('<II', len(content), len(children)) + content + children


def s_dict(dct):
    out = struct.pack('<i', len(dct))
    for k, v in dct.items():
        out += struct.pack('<i', len(k)) + k + struct.pack('<i', len(v)) + v
    return out


def cuts(n):
    k = int(math.ceil(n / float(MAX_AXIS)))
    edges = [int(round(i * n / float(k))) for i in range(k + 1)]
    return [(edges[i], edges[i + 1]) for i in range(k)]


OUT = os.path.join(LEVEL, NAME + '.vox')
pieces = []
for x0, x1 in cuts(NX):
    for z0, z1 in cuts(NZ):            # (the .vox's y is the grid's z)
        for y0, y1 in cuts(NY):
            sub = G[x0:x1, y0:y1, z0:z1]
            nz = np.nonzero(sub)
            if len(nz[0]):
                # .vox axes: x, y = grid z, z = grid y (up)
                vox = np.stack([nz[0], nz[2], nz[1], sub[nz].astype(np.int64)], axis=1)
                pieces.append((x0, z0, y0, x1 - x0, z1 - z0, y1 - y0, vox))
body = b''
for (_x0, _y0, _z0, sx, sy, sz, vox) in pieces:
    body += chunk(b'SIZE', struct.pack('<III', sx, sy, sz))
    body += chunk(b'XYZI', struct.pack('<I', len(vox)) + vox.astype(np.uint8).tobytes())
body += chunk(b'nTRN', struct.pack('<i', 0) + s_dict({}) + struct.pack('<iiii', 1, -1, -1, 1) + s_dict({}))
kids = [2 + 2 * i for i in range(len(pieces))]
body += chunk(b'nGRP', struct.pack('<i', 1) + s_dict({}) + struct.pack('<i', len(kids)) + b''.join(struct.pack('<i', k) for k in kids))
for i, (x0, y0, z0, sx, sy, sz, _v) in enumerate(pieces):
    t = b'%d %d %d' % (x0 + sx // 2, y0 + sy // 2, z0 + sz // 2)
    body += chunk(b'nTRN', struct.pack('<i', 2 + 2 * i) + s_dict({}) + struct.pack('<iiii', 3 + 2 * i, -1, 0, 1) + s_dict({b'_t': t}))
    body += chunk(b'nSHP', struct.pack('<i', 3 + 2 * i) + s_dict({}) + struct.pack('<i', 1) + struct.pack('<i', i) + s_dict({}))
for layer in range(8):
    body += chunk(b'LAYR', struct.pack('<i', layer) + s_dict({b'_name': b'', b'_hidden': b'0'}) + struct.pack('<i', -1))
rgba = b''.join(struct.pack('<BBBB', *(PAL[i] if i < len(PAL) else (0, 0, 0)), 255) for i in range(256))
body += chunk(b'RGBA', rgba)
open(OUT, 'wb').write(b'VOX ' + struct.pack('<I', 150) + chunk(b'MAIN', b'', body))
print('wrote %s -- %d x %d x %d voxels, %d pieces, %d colours, %.1f MB'
      % (OUT, NX, NY, NZ, len(pieces), len(PAL), os.path.getsize(OUT) / 1e6))
with open(os.path.join(LEVEL, NAME + '.maps'), 'w', newline='\n') as f:
    f.write("# fps.bat's maps, in grid VOXELS: name x0 z0 x1 z1 [arrive x z] -- written by tools/fps_maps.py "
            "(do not hand-edit); [,] and [.] step through them in this order\n")
    for r in rects:
        f.write('%s %d %d %d %d %d %d\n' % r)
# THE BUS, parked on the platform side-on to where you arrive (ForestApp::loadCar: map x z dirx dirz vehicle)
# (ONLY WHEN THERE IS NONE: the map editor -- fps.bat [Tab] -- writes where you moved it, and a rebuild keeps that)
CARFILE = os.path.join(LEVEL, NAME + '.car')
if os.path.exists(CARFILE):
    print('kept', CARFILE, '(the map editor owns it)')
else:
  with open(CARFILE, 'w', newline='\n') as f:
    f.write('# the drivable vehicle (player/app_car.cpp): map x z dirx dirz [vehicle] -- metres from the map corner\n')
    f.write('platform 32.0 34.0 1 0 bus\n')
# THE PREVIEW: top-down, the maps side by side
solid = G > 0
top = np.where(solid.any(1), NY - 1 - np.argmax(solid[:, ::-1, :], axis=1), 0)
flat = np.take_along_axis(G, top[:, None, :], 1)[:, 0, :]
img = np.array([(20, 20, 22)] + PAL, dtype=np.uint8)[flat]
shade = (0.55 + 0.45 * (top / float(NY)))[:, :, None]
im = Image.fromarray(np.transpose((img * shade).astype(np.uint8), (1, 0, 2))[::-1])
keep = np.concatenate([np.arange(r[1], r[3]) for r in rects])   # (the gaps cut out of the picture)
im = Image.fromarray(np.asarray(im)[:, keep])
im.save(os.path.join(LEVEL, NAME + '_preview.png'))
print('preview written')
