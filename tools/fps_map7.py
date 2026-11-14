"""fps_map7.py -- "COMPOUND": fps.bat's map, an abandoned compound in a pine wood (user 2026-11-14: "generate a high quality
first person shooter map. high quality assets. try to find high quality assets on the internet and voxelize them.
replace the current map with this map. have organic lanes. not just straight lines").

    py -3 tools/compound_assets.py   (once: the scans voxelised with their textures -> source/levels/compound/cache)
    py -3 tools/fps_map7.py          -> source/levels/compound/compound_map.npz (+ compound_plan.png)
    py -3 tools/fps_maps.py          -> fpsmaps.vox, the compound FIRST (where you arrive), the platform + bus after

THE LAYOUT (90 x 90 m, spawns at the south and north ends): three WINDING lanes, Catmull-Rom curves through hand-placed
points, never straight --
  west  -- the wood trail: under pines between two wooded rises, the rusty truck and the lumber pile on it
  mid   -- the compound: the train shed's arches in front of the south spawn, a yard round the ruined house with paths
           both sides of it, shipping containers, the wrecked car, sandbags and low walls for cover
  east  -- the bunker ridge: the bunker, the stone pile, the small shed and concrete fences
and curving cross paths between them. Off the lanes the ground rises into wooded humps (value-noise fBm, up to ~3 m)
that break the sight lines; the rim rises 5 m all round. Lanes and yards stay on the floor row (GROUND), so the zombies'
and bot's ground is the paths.
THE ASSETS: CC-BY 4.0 scans and models from Sketchfab (game/assets/level/CREDITS.txt), placed at ANY yaw by inverse
mapping (every voxel of the turned box looks up its source voxel -- no holes); the closed ones filled solid. THE TREES:
run.bat's pines (library/trees, as fps_map5). THE COLOURS: everything k-means'd to KCOL + the ground's own (the level's
table holds ~100), toned for the level's exposure and kept off the GRASS rule (a green that would draw white).
"""
import glob
import os
import struct
import sys

import numpy as np
from PIL import Image
from scipy import ndimage

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
SRC = os.path.join(ROOT, 'source', 'levels', 'compound')
CACHE = os.path.join(SRC, 'cache')
TREES = os.path.join(ROOT, 'library', 'trees')
V = 0.1
GROUND = 4                 # the floor fills rows 0..GROUND-1 (fps_maps' GROUND)
W_M = 90.0
NX = NZ = int(W_M / V)
NY = 250
KCOL = 78                  # the assets' + trees' shared colours
NORIM = '--no-rim' in sys.argv   # fps_map8's: no rim, nothing written to the level (compound_map_norim.npz)
rng = np.random.default_rng(7)


def tone(c):
    """the level's exposure (fps_maps.tone) and off the grass rule"""
    c = [int(round(229.5 * (min(255.0, v) / 255.0) ** 1.35)) for v in c]
    if c[1] > c[0] + 20 and c[1] > c[2] + 20:
        c[0] = c[1] - 20
    return tuple(c)


# ----------------------------------------------------------------------------------------------------- the assets
def load_asset(name, scale=1.0, floor_cut=0.0, crop_x=None, repaint=None, hollow=None):
    """(occupancy-ready) voxels of a cached asset: positions (N,3) int from its own corner, colours (N,3) -- rescaled,
    its ground sheet cut, its insides filled -- OR, `hollow` (a building to walk into: {'wall': voxels, 'doors': [...]}),
    its inside kept as air, the walls thickened inward to `wall` voxels and the doorways cut through them"""
    d = np.load(os.path.join(CACHE, name + '.npz'))
    vox, rgb = d['vox'].astype(np.float64), d['rgb'].astype(np.float64)
    if scale != 1.0:
        # rescale by resampling: the scaled box's voxels each take the source voxel they fall in
        p = np.floor(vox * scale).astype(np.int64)
        key = (p[:, 0] << 42) | (p[:, 1] << 21) | p[:, 2]
        _, first = np.unique(key, return_index=True)
        vox, rgb = p[first].astype(np.float64), rgb[first]
    vox = vox.astype(np.int64)
    if floor_cut > 0:
        keep = vox[:, 1] >= int(round(floor_cut / V))
        vox, rgb = vox[keep], rgb[keep]
    if crop_x is not None:
        keep = (vox[:, 0] >= int(crop_x[0] / V)) & (vox[:, 0] < int(crop_x[1] / V))
        vox, rgb = vox[keep], rgb[keep]
    vox -= vox.min(0)
    # (NOTHING FLOATS: specks the scan left loose -- face-joined pieces under 40 voxels -- go)
    dims0 = vox.max(0) + 1
    o0 = np.zeros(dims0, bool)
    o0[vox[:, 0], vox[:, 1], vox[:, 2]] = True
    lbl0, _n0 = ndimage.label(o0)
    sizes = np.bincount(lbl0.ravel())
    big = sizes[lbl0[vox[:, 0], vox[:, 1], vox[:, 2]]] >= 40
    vox, rgb = vox[big], rgb[big]
    vox -= vox.min(0)
    if repaint is not None:
        rgb = repaint(rgb)
    # SOLID: the pockets the outside cannot reach (a container's inside, a wall's core)
    dims = vox.max(0) + 1
    occ = np.zeros(dims, bool)
    occ[vox[:, 0], vox[:, 1], vox[:, 2]] = True
    pad = np.pad(occ, 1)
    barrier = pad.copy()
    for ax in (0, 1, 2):
        barrier |= np.roll(pad, 1, axis=ax) | np.roll(pad, -1, axis=ax)
    # (THE GROUND IS ITS FLOOR: a scan open underneath -- most are -- is closed by the ground it stands on, so the pad
    #  under it is a wall too; "outside" is reached from the top corner)
    barrier[:, 0, :] = True
    lbl, _n = ndimage.label(~barrier)
    inside = (lbl != lbl[0, -1, 0])[1:-1, 1:-1, 1:-1] & ~occ
    if hollow is not None:
        print('    %s: %d voxels of inside air' % (name, int(inside.sum())))
    col = np.zeros(tuple(dims) + (3,), np.uint8)
    col[vox[:, 0], vox[:, 1], vox[:, 2]] = rgb.astype(np.uint8)
    if hollow is not None:
        # A BUILDING TO WALK INTO (user 2026-11-14: "make this building able to walk into"): the scan is its outside
        # skin -- the inside stays air; the skin grows INTO it to `wall` voxels (a wall a round does not just pass
        # through, and no 10 cm seam to see daylight through), in the colour of the skin it grew from
        wall = hollow.get('wall', 3)
        # (its inside is the air UNDER ITS ROOF -- a ruin's roof has gaps, so "unreachable from outside" is only a few
        #  pockets: 122k of a 24 x 12 m house)
        covered = (np.flip(np.cumsum(np.flip(occ, 1), 1), 1) > 0) & ~occ
        grow = covered & (ndimage.distance_transform_edt(~occ) <= wall)
        _d, (ix, iy, iz) = ndimage.distance_transform_edt(~occ, return_indices=True)
        col[grow] = col[ix[grow], iy[grow], iz[grow]]
        occ |= grow
        # THE DOORWAYS: (side, along 0..1, width m, height m) -- side 'z0'/'z1' a long wall (its near / far face), 'x0'/'x1'
        # an end; cut from outside until the air inside, from the floor (the lowest solid row there) up
        for side, along, w_m, h_m in hollow.get('doors', ()):
            ax = 0 if side[0] == 'z' else 2            # the axis the door runs along
            dax = 2 if side[0] == 'z' else 0           # the axis it is cut through
            n_along = dims[ax]
            c = int(along * n_along)
            half = int(w_m / V / 2)
            lo_a, hi_a = max(0, c - half), min(n_along, c + half)
            # the floor there: the lowest row with any solid in the doorway's span
            span = occ[lo_a:hi_a, :, :] if ax == 0 else occ[:, :, lo_a:hi_a]
            rows = np.nonzero(span.any(axis=(0, 2)))[0]
            y0 = int(rows.min()) + 1 if len(rows) else 1
            y1 = min(dims[1], y0 + int(h_m / V))
            # through: from the face inward to where the inside's air begins (+2), at the door's mid height
            ym = (y0 + y1) // 2
            line = occ[c, ym, :] if dax == 2 else occ[:, ym, c]
            idxs = np.nonzero(line)[0]
            if not len(idxs):
                continue
            if side[1] == '0':
                d0 = int(idxs.min())
                d1 = d0
                while d1 < len(line) and line[d1]:
                    d1 += 1
                d0, d1 = max(0, d0 - 1), min(len(line), d1 + 2)
            else:
                d1 = int(idxs.max()) + 1
                d0 = d1 - 1
                while d0 > 0 and line[d0 - 1]:
                    d0 -= 1
                d0, d1 = max(0, d0 - 2), min(len(line), d1 + 1)
            if ax == 0:
                occ[lo_a:hi_a, y0:y1, d0:d1] = False
            else:
                occ[d0:d1, y0:y1, lo_a:hi_a] = False
            print('    doorway %s at %.0f%%: %.1f m wide, %.1f m tall, through %d voxels' % (side, along * 100, w_m, h_m, d1 - d0))
        return occ, col
    if inside.any():
        _d, (ix, iy, iz) = ndimage.distance_transform_edt(~occ, return_indices=True)
        col[inside] = col[ix[inside], iy[inside], iz[inside]]
        occ |= inside
    return occ, col


def rusty(rgb):
    """the container's paint: a flat weathered rust from the texture's own light (its operator's logo painted over)"""
    lum = np.clip(rgb.mean(1) / 150.0, 0.55, 1.15)
    return np.array([128.0, 58.0, 38.0])[None, :] * lum[:, None]


# name: (asset, scale, floor_cut, crop_x, repaint)
KINDS = {
    # (walk-in, user 11-14: hollow, 0.3 m walls, a door each side of the long walls and one in each end)
    'ruin': ('ruin', 0.8, 0.0, None, None, dict(wall=3, doors=[('z0', 0.24, 1.4, 2.3), ('z0', 0.56, 1.6, 2.3),
                                                                ('z1', 0.42, 1.6, 2.3), ('x0', 0.5, 1.4, 2.3),
                                                                ('x1', 0.5, 1.4, 2.3)])),
    'shed': ('shed', 1.0, 0.0, None, None),
    'bunker': ('bunker', 1.0, 0.0, None, None),
    'container': ('container', 0.45, 0.0, None, rusty),
    'car': ('car', 0.16, 0.0, None, None),
    'truck': ('truck', 0.31, 0.0, None, None),
    'lumber': ('lumber', 0.25, 0.0, None, None),
    'stones': ('stones', 0.6, 0.0, None, None),
    'stones_s': ('stones', 0.38, 0.0, None, None),
    'wshed': ('wshed', 1.0, 0.0, None, None),
    'fence1': ('fence1', 1.0, 0.0, (0.0, 12.0), None),
    'fence2': ('fence2', 1.0, 0.0, None, None),
    'cwall': ('cwall', 1.0, 0.0, None, None),
    'sandbag': ('sandbag', 1.0, 0.0, None, None),
    'brick': ('brick', 1.0, 0.0, (10.0, 24.0), None),
}

# (kind, centre x m, centre z m, yaw deg, sink m) -- the compound, then the ridge, then the wood trail
PLACE = [
    # (the shed's floor slab is 1.2-1.3 m over its lowest voxel -- only the pillars' feet and some debris reach under
    #  it, <20% of its footprint: seated on those it stood on stilts, user 2026-11-14 "this building should be in the
    #  ground more". Sunk so the slab's top is the ground's)
    ('shed', 45.0, 22.0, 0.0, 1.4),
    ('ruin', 46.0, 50.0, 8.0, 0.1),
    ('container', 33.5, 36.0, 22.0, 0.0),
    ('container', 58.5, 37.0, -34.0, 0.0),
    ('car', 54.0, 66.0, 62.0, 0.05),
    ('sandbag', 40.0, 31.0, 4.0, 0.0),
    ('sandbag', 49.0, 72.5, -12.0, 0.0),
    ('cwall', 61.0, 27.0, 80.0, 0.0),
    ('cwall', 31.0, 64.0, -10.0, 0.0),
    ('fence2', 37.5, 74.0, 28.0, 0.0),
    ('bunker', 76.0, 58.0, 90.0, 0.2),
    ('stones', 72.5, 43.0, 30.0, 0.3),
    ('wshed', 71.0, 19.5, -15.0, 0.0),
    ('fence1', 79.0, 31.0, 78.0, 0.0),
    ('brick', 66.0, 76.0, -20.0, 0.1),
    ('truck', 19.5, 51.0, 104.0, 0.05),
    ('lumber', 22.0, 33.0, 0.0, 0.2),
    ('stones_s', 14.0, 70.0, 60.0, 0.2),
]

# the lanes: (half width m, points) -- Catmull-Rom through them
LANES = [
    (2.2, [(41, -4), (40, 6), (29, 12), (17, 22), (12.5, 36), (17.5, 50), (13.5, 63), (21, 76), (38, 84), (41, 94)]),
    (2.4, [(45, -4), (45, 8), (45, 16), (41, 30), (35, 42), (33.5, 52), (38, 62), (45.5, 72), (45, 82), (45, 94)]),
    (2.2, [(52, 34), (59.5, 44), (59, 57), (51, 67), (46, 72)]),
    (2.2, [(49, -4), (50, 6), (63, 12), (76, 22), (81, 36), (74.5, 48), (79, 62), (71, 76), (52, 84), (49, 94)]),
    (1.8, [(13, 29), (21, 27.5), (29, 31), (37, 29.5)]),
    (1.8, [(59, 57), (67, 54), (74, 56), (79.5, 52)]),
    (1.8, [(17, 58), (24, 55), (31, 58), (34.5, 55)]),
    (1.8, [(55, 22), (63, 19.5), (70, 22.5), (75, 21)]),
]
# open yards (cx, cz, rx, rz): flat ground, no trees
YARDS = [(45, 5, 9, 6), (45, 85, 9, 6), (46, 47, 15, 13), (45, 23, 12, 7), (75, 50, 8, 13), (20, 42, 6, 12)]


def catmull(pts, step=0.05):
    p = np.array(pts, np.float64)
    p = np.vstack([2 * p[0] - p[1], p, 2 * p[-1] - p[-2]])
    out = []
    for i in range(1, len(p) - 2):
        p0, p1, p2, p3 = p[i - 1], p[i], p[i + 1], p[i + 2]
        n = max(2, int(np.linalg.norm(p2 - p1) / step))
        t = np.linspace(0, 1, n, endpoint=False)[:, None]
        out.append(0.5 * ((2 * p1) + (-p0 + p2) * t + (2 * p0 - 5 * p1 + 4 * p2 - p3) * t ** 2 +
                          (-p0 + 3 * p1 - 3 * p2 + p3) * t ** 3))
    return np.vstack(out)


def value_noise(period_m, seed):
    r = np.random.default_rng(seed)
    n = int(W_M / period_m) + 3
    g = r.uniform(-1.0, 1.0, (n, n))
    u = np.arange(NX) * V / period_m
    i0 = np.floor(u).astype(int)
    t = u - i0
    t = t * t * (3 - 2 * t)
    a = g[i0][:, i0] * (1 - t)[:, None] * (1 - t)[None, :] + g[i0 + 1][:, i0] * t[:, None] * (1 - t)[None, :]
    b = g[i0][:, i0 + 1] * (1 - t)[:, None] * t[None, :] + g[i0 + 1][:, i0 + 1] * t[:, None] * t[None, :]
    return a + b


def smooth01(x):
    x = np.clip(x, 0.0, 1.0)
    return x * x * (3 - 2 * x)


def main():
    print('compound: %d x %d x %d voxels' % (NX, NY, NZ))
    X, Z = np.meshgrid(np.arange(NX) * V + V / 2, np.arange(NZ) * V + V / 2, indexing='ij')
    # -- the lanes' distance field
    lane_mask = np.zeros((NX, NZ), bool)
    lane_w = np.zeros((NX, NZ))
    for hw, pts in LANES:
        c = catmull(pts)
        ix = np.clip((c[:, 0] / V).astype(int), 0, NX - 1)
        iz = np.clip((c[:, 1] / V).astype(int), 0, NZ - 1)
        m = np.zeros((NX, NZ), bool)
        m[ix, iz] = True
        d = ndimage.distance_transform_edt(~m) * V
        lane_mask |= d <= hw
        lane_w = np.maximum(lane_w, smooth01((hw + 3.5 - d) / 3.5))
    path_d = ndimage.distance_transform_edt(~lane_mask) * V
    yard = np.zeros((NX, NZ), bool)
    for cx, cz, rx, rz in YARDS:
        yard |= ((X - cx) / rx) ** 2 + ((Z - cz) / rz) ** 2 <= 1.0
    open_ = lane_mask | yard
    open_d = ndimage.distance_transform_edt(~open_) * V
    # -- the ground: humps off the open ground, a rim all round
    n = (0.55 * value_noise(18, 1) + 0.3 * value_noise(9, 2) + 0.15 * value_noise(4.5, 3))
    hump = (1.6 + 1.6 * n) * smooth01((open_d - 0.6) / 5.0)                 # up to ~3.2 m, 0 on the open ground
    edge = np.minimum.reduce([X, Z, W_M - X, W_M - Z])
    rim = 5.2 * smooth01((7.0 - edge) / 7.0) * (0.85 + 0.15 * value_noise(6, 4))
    if NORIM:
        # (set into Diablo, fps_map8: no wall round it -- the mountain's own ground meets it; the humps ease out to the
        #  edge instead, so the blend starts from the floor)
        rim = 0.0 * rim
        hump = hump * smooth01((edge - 1.0) / 6.0)
    h_m = np.maximum(hump, rim)
    h = np.round(h_m / V).astype(np.int32)                                   # voxels over the floor's top
    h[open_ & (edge > 7.0)] = 0
    # -- the surface's colours
    # (MUTED: the level's exposure lifts these ~2x -- the first cut's lanes read as orange sand in a checker, its yards
    #  near white; earthier, closer together, and laid in PATCHES -- low-frequency noise -- with only a light speckle)
    TERR = {
        'floor': (74, 64, 52), 'dirt1': (92, 80, 64), 'dirt2': (84, 73, 59), 'dirt3': (99, 87, 70),
        'gravel': (94, 91, 85), 'duff1': (66, 55, 43), 'duff2': (73, 61, 47), 'moss': (76, 78, 54),
        'needles': (86, 68, 50), 'soil': (62, 51, 41), 'gravel2': (84, 82, 77),
    }
    tnames = list(TERR)
    tidx = {k: i for i, k in enumerate(tnames)}
    noise_hi = rng.random((NX, NZ))
    patch = 0.6 * value_noise(3.0, 11) + 0.4 * value_noise(1.2, 12) + 0.35 * (noise_hi - 0.5)
    surf = np.where(patch > 0.05, tidx['duff2'], tidx['duff1']).astype(np.int32)
    mossy = value_noise(5, 9) + 0.3 * (noise_hi - 0.5) > 0.3
    surf[mossy] = tidx['moss']
    needles = value_noise(2.5, 13) + 0.3 * (noise_hi - 0.5) > 0.35
    surf[needles & ~mossy] = tidx['needles']
    yard_s = yard & ~lane_mask
    surf[yard_s] = np.where(patch[yard_s] > 0.1, tidx['gravel'], np.where(patch[yard_s] > -0.2, tidx['gravel2'], tidx['dirt2']))
    lm = lane_mask
    surf[lm] = np.where(patch[lm] > 0.15, tidx['dirt3'], np.where(patch[lm] > -0.15, tidx['dirt1'], tidx['dirt2']))
    # (the edge of a path: a scatter of both)
    fringe = (path_d > 0) & (path_d < 0.6) & (noise_hi < 0.5)
    surf[fringe] = tidx['dirt2']

    # -- THE ASSETS
    G = np.zeros((NX, NY, NZ), np.uint8)       # 0 air; filled after the palette is known
    COL = {}                                    # (x,y,z) chunks of colour: kept as a dense array of rgb only where solid
    rgbgrid = np.zeros((NX, NY, NZ, 3), np.uint8)
    solid = np.zeros((NX, NY, NZ), bool)
    cache = {}
    footprints = np.zeros((NX, NZ), bool)
    for kind, cx, cz, yaw, sink in PLACE:
        if kind not in cache:
            a, s, fc, cr, rp = KINDS[kind][:5]
            cache[kind] = load_asset(a, s, fc, cr, rp, KINDS[kind][5] if len(KINDS[kind]) > 5 else None)
            print('  %-10s %d x %d x %d' % (kind, *cache[kind][0].shape))
        occ, col = cache[kind]
        sx, sy, sz = occ.shape
        th = np.radians(yaw)
        c, s = np.cos(th), np.sin(th)
        R = int(np.ceil(0.5 * np.hypot(sx, sz))) + 1
        gx0, gz0 = int(cx / V) - R, int(cz / V) - R
        tx, tz = np.meshgrid(np.arange(2 * R + 1), np.arange(2 * R + 1), indexing='ij')
        # the target column's middle relative to the centre -> the source's (inverse turn)
        rx, rz = (tx - R + 0.5), (tz - R + 0.5)
        ux = c * rx + s * rz + sx / 2.0
        uz = -s * rx + c * rz + sz / 2.0
        ix, iz = np.floor(ux).astype(int), np.floor(uz).astype(int)
        ok = (ix >= 0) & (ix < sx) & (iz >= 0) & (iz < sz)
        gx, gz = tx + gx0, tz + gz0
        ok &= (gx >= 0) & (gx < NX) & (gz >= 0) & (gz < NZ)
        ix, iz, gx, gz = ix[ok], iz[ok], gx[ok], gz[ok]
        cols_occ = occ[ix, :, iz]                         # (k, sy)
        anyc = cols_occ.any(1)
        ix, iz, gx, gz, cols_occ = ix[anyc], iz[anyc], gx[anyc], gz[anyc], cols_occ[anyc]
        # SEATED: its bottom on the LOWEST ground under its footprint, sunk `sink` m into it
        base = GROUND + int(h[gx, gz].min()) - int(round(sink / V))
        for j in range(sy):
            y = base + j
            if y < 0 or y >= NY:
                continue
            on = cols_occ[:, j]
            if not on.any():
                continue
            solid[gx[on], y, gz[on]] = True
            rgbgrid[gx[on], y, gz[on]] = col[ix[on], j, iz[on]]
        footprints[gx, gz] = True
        # (the ground under it is flattened to its base: no hump through its floor)
        h[gx, gz] = np.minimum(h[gx, gz], max(0, base - GROUND))
    print('  assets placed: %d solid voxels' % int(solid.sum()))

    # -- THE TREES (fps_map5's: run.bat's pines, boughs under KCLEAR trimmed off the trunk)
    # (the red fir 008 left out, 11-14: the trim under KCLEAR cuts its trunk through -- its crown came away, 17 stumps)
    PICK = ['004_western-white-pine_11m', '009_lodgepole-pine_09m', '020_lodgepole-pine_16m',
            '022_lodgepole-pine_16m', '077_white-fir_18m', '090_ponderosa-pine_16m']
    KCLEAR = 2.2
    models = []
    for stem in PICK:
        p = glob.glob(os.path.join(TREES, '*', stem + '.vox'))[0]
        size, xyzi, pal = read_vox(p)
        rgb = pal[np.maximum(xyzi[:, 3].astype(np.int32) - 1, 0)]
        xs, ys, zs = xyzi[:, 0].astype(np.int32), xyzi[:, 1].astype(np.int32), xyzi[:, 2].astype(np.int32)
        low = zs < 5
        tcx, tcy = (xs[low].mean(), ys[low].mean()) if low.any() else (size[0] / 2, size[1] / 2)
        keep = ~((zs < int(KCLEAR / V)) & (np.hypot(xs - tcx, ys - tcy) > 3.5))
        # NOTHING FLOATS (user 2026-11-14: "floating voxels here" -- a crown's stray needles): only what is joined FACE TO
        # FACE to the trunk stays (the pine models hold specks touching the crown by a corner or not at all; in the wood
        # they are drawn as a model, in a level every voxel is the map's own and hangs where it is)
        xs, ys, zs, rgb = xs[keep], ys[keep], zs[keep], rgb[keep]
        occ = np.zeros((int(xs.max()) + 1, int(ys.max()) + 1, int(zs.max()) + 1), bool)
        occ[xs, ys, zs] = True
        # (joined at all -- a corner counts: face-only cut the red fir's whole crown off at 1.4 m, 17 stumps; the
        #  floating specks are apart by a gap, and still go)
        lbl, _n = ndimage.label(occ, structure=np.ones((3, 3, 3), bool))
        trunk = lbl[xs[zs == zs.min()], ys[zs == zs.min()], zs[zs == zs.min()]]
        main = np.bincount(trunk[trunk > 0]).argmax()
        on = lbl[xs, ys, zs] == main
        print('  tree %-28s %d stray voxels dropped' % (stem, int((~on).sum())))
        models.append((xs[on] - int(round(tcx)), ys[on] - int(round(tcy)), zs[on], rgb[on]))
    # spots: off the open ground and the assets, 4.2 m apart, denser on the humps
    cand = np.argwhere((open_d > 2.2) & ~ndimage.binary_dilation(footprints, iterations=25) & (edge > 1.5) & (edge < W_M))
    rng.shuffle(cand)
    taken = []
    grid = {}
    for cx_, cz_ in cand:
        x, z = cx_ * V, cz_ * V
        k = (int(x // 4.2), int(z // 4.2))
        near = False
        for dx in (-1, 0, 1):
            for dz in (-1, 0, 1):
                for (px, pz) in grid.get((k[0] + dx, k[1] + dz), ()):
                    if (px - x) ** 2 + (pz - z) ** 2 < 4.2 ** 2:
                        near = True
                        break
        if near:
            continue
        grid.setdefault(k, []).append((x, z))
        taken.append((cx_, cz_))
    print('  trees: %d' % len(taken))
    tree_list = []   # (x, z, foot row, height, crown radius) voxels -> <level>.trees (World::fellLevelTrees)
    for i, (tx_, tz_) in enumerate(taken):
        mx, my, mz, mrgb = models[rng.integers(len(models))]
        # a quarter turn at random, the trunk 0.3 m into the lowest ground round it
        q = rng.integers(4)
        ax_, az_ = (mx, my) if q == 0 else (-my, mx) if q == 1 else (-mx, -my) if q == 2 else (my, -mx)
        gx = tx_ + ax_
        gz = tz_ + az_
        r0 = np.clip([tx_ - 3, tx_ + 4, tz_ - 3, tz_ + 4], 0, NX)
        base = GROUND + int(h[r0[0]:r0[1], r0[2]:r0[3]].min()) - 3
        gy = base + mz
        ok = (gx >= 0) & (gx < NX) & (gz >= 0) & (gz < NZ) & (gy >= 0) & (gy < NY)
        solid[gx[ok], gy[ok], gz[ok]] = True
        rgbgrid[gx[ok], gy[ok], gz[ok]] = mrgb[ok]
        tree_list.append((int(tx_), int(tz_), int(base), int(mz.max()) + 1, int(np.ceil(np.hypot(mx, my).max()))))

    # -- THE PALETTE: the assets' and trees' colours k-means'd to KCOL, the ground's own before them
    sel = np.argwhere(solid)
    allrgb = rgbgrid[sel[:, 0], sel[:, 1], sel[:, 2]].astype(np.float32)
    samp = allrgb[rng.choice(len(allrgb), min(400000, len(allrgb)), replace=False)]
    cent = samp[rng.choice(len(samp), KCOL, replace=False)]
    for _ in range(14):
        lab = np.concatenate([((samp[i:i + 50000, None, :] - cent[None]) ** 2).sum(2).argmin(1) for i in range(0, len(samp), 50000)])
        for k in range(KCOL):
            m = samp[lab == k]
            if len(m):
                cent[k] = m.mean(0)
    cols = [tone(TERR[n]) for n in tnames] + [tone(tuple(c)) for c in cent]
    base_i = len(tnames) + 1
    lab = np.concatenate([((allrgb[i:i + 200000, None, :] - cent[None]) ** 2).sum(2).argmin(1) for i in range(0, len(allrgb), 200000)])
    G[sel[:, 0], sel[:, 1], sel[:, 2]] = (base_i + lab).astype(np.uint8)
    # -- THE GROUND under everything: the floor rows, then each column up to its height, the surface colour on top
    G[:, :GROUND, :] = np.where(G[:, :GROUND, :] > 0, G[:, :GROUND, :], tidx['floor'] + 1)
    top = GROUND + h                                    # rows GROUND..top-1 are ground; the top one wears `surf`
    for y in range(GROUND, GROUND + int(h.max()) + 1):
        col = (h > (y - GROUND))
        under = col & (G[:, y, :] == 0)
        is_top = (top - 1 == y)
        G[:, y, :][under & ~is_top] = tidx['soil'] + 1
        G[:, y, :][under & is_top] = (surf + 1)[under & is_top]
    # the floor row's top (h == 0): the surface colour on the last floor row
    flat = h == 0
    rowc = G[:, GROUND - 1, :]
    repl = flat & (rowc == tidx['floor'] + 1)
    rowc[repl] = (surf + 1)[repl]
    print('  palette: %d colours (%d ground + %d k-means)' % (len(cols), len(tnames), KCOL))
    # -- out
    # THE LAMPS (World::dressLevel reads <level>.bulbs: "map x y z", metres from the map's corner, y over its ground):
    # two hung inside the walk-in ruin, along its length -- a level's rooms are black without them
    LEVEL = os.path.join(ROOT, 'game', 'assets', 'level')
    bulbs = []
    for kind, cx, cz, yaw, _s in PLACE:
        if kind != 'ruin':
            continue
        c, s = np.cos(np.radians(yaw)), np.sin(np.radians(yaw))
        for d in (-4.5, 4.5):
            lx, lz = cx + c * d, cz + s * d
            # UP UNDER THE CEILING (user 2026-11-14: "put the lightbulbs higher up towards the cieling. they are
            # hanging too low" -- they hung at 2.7 m): the first solid over the floor above the lamp, less 0.5 m
            gx, gz = int(lx / V), int(lz / V)
            col_ = solid[gx, GROUND + 5:, gz]
            ceil_row = GROUND + 5 + int(np.argmax(col_)) if col_.any() else GROUND + 40
            ly = max(2.4, (ceil_row - GROUND) * V - 0.5)
            bulbs.append((lx, ly, lz))
            print('  lamp at (%.1f, %.1f) %.2f m up (the ceiling %.2f m)' % (lx, lz, ly, (ceil_row - GROUND) * V))
    spawn = (int(45.0 / V), int(6.0 / V))
    if NORIM:
        # (for fps_map8: the compound set into the Diablo patch -- it writes the level and its lamps and trees itself)
        np.savez_compressed(os.path.join(SRC, 'compound_map_norim.npz'), g=G, cols=np.array(cols, np.uint8),
                            spawn=np.array(spawn), bulbs=np.array(bulbs, np.float64), trees=np.array(tree_list, np.int32))
        print('wrote compound_map_norim.npz')
        return
    with open(os.path.join(LEVEL, 'fpsmaps.bulbs'), 'w', newline='\n') as f:
        f.write('# fps.bat\'s lamps (tools/fps_map7.py): map x y z -- metres from the map corner, y over its ground\n')
        for lx, ly, lz in bulbs:
            f.write('compound %.2f %.2f %.2f\n' % (lx, ly, lz))
    # THE TREES' LIST (World::fellLevelTrees: a cut one comes down whole and goes over, as in run.bat)
    with open(os.path.join(LEVEL, 'fpsmaps.trees'), 'w', newline='\n') as f:
        f.write('# fps.bat\'s trees (tools/fps_map7.py): map x z foot_row height crown_radius -- grid voxels from the map corner\n')
        for t in tree_list:
            f.write('compound %d %d %d %d %d\n' % t)
    np.savez_compressed(os.path.join(SRC, 'compound_map.npz'), g=G, cols=np.array(cols, np.uint8), spawn=np.array(spawn))
    # the plan: top-down
    s = G > 0
    tp = np.where(s.any(1), NY - 1 - np.argmax(s[:, ::-1, :], axis=1), 0)
    flatc = np.take_along_axis(G, tp[:, None, :], 1)[:, 0, :]
    pal = np.array([(20, 20, 22)] + cols, np.uint8)
    img = pal[flatc] * (0.55 + 0.45 * (tp / float(NY)))[:, :, None]
    Image.fromarray(np.transpose(img.astype(np.uint8), (1, 0, 2))[::-1]).save(os.path.join(SRC, 'compound_plan.png'))
    print('wrote compound_map.npz + compound_plan.png')


def read_vox(p):
    b = open(p, 'rb').read()
    i, size, xyzi, pal = 20, None, None, None
    while i < len(b):
        cid = b[i:i + 4]
        n, _m = struct.unpack('<ii', b[i + 4:i + 12])
        body = b[i + 12:i + 12 + n]
        if cid == b'SIZE' and size is None:
            size = struct.unpack('<iii', body[:12])
        elif cid == b'XYZI' and xyzi is None:
            k = struct.unpack('<i', body[:4])[0]
            xyzi = np.frombuffer(body[4:4 + 4 * k], np.uint8).reshape(k, 4)
        elif cid == b'RGBA':
            pal = np.frombuffer(body[:1024], np.uint8).reshape(256, 4)[:, :3].astype(np.int32)
        i += 12 + n
    return size, xyzi, pal


if __name__ == '__main__':
    main()
