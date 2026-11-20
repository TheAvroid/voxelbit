"""ROAD WATER: the photo's "water" beside a road that is not water (user 2026-11-19, North Cascades at Marblemount, world
-11061 4628: a turquoise strip lying the length of WA 20 and a 3 ha "pond" round a parking loop -- the cover classifier
reads asphalt and gravel as water). osm_roads.py's asphalt rule takes blobs under 2 ha; these are bigger -- but they
stand at the ROAD's height, metres over the river they are beside, and real water lies at the bottom of its valley.

A water body (8-connected cover class 5) that
  - touches a road's 6 m corridor,
  - is under 20 ha (a lake never goes: Diablo, Gorge, Ross are far over),
  - and whose median ground stands more than DROP m over other water within REACH m of it
is made land: each cell the class and colour of the nearest land cell. COVER ONLY -- the DEM is not touched (the
.vbdem has later passes on it: dem_seams). Then vbtiles rebuilds the .vbtile -- NEVER while a game has it open.

  road_water.py --bake <dir>/bake/dia50 [--dry]                 (--dry: count and list, write nothing)
  road_water.py --bake <...> --undo                              (the cells back from <bake>.vbcov.roadwater-undo.npz)
"""
import os
import subprocess
import sys
import struct
import numpy as np
from scipy import ndimage

TOOLS = os.path.dirname(os.path.abspath(__file__))
TILE, HALO = 4000, 700
DROP, REACH, MAXA = 4.0, 300, 200000


def arg(k, d=None):
    return sys.argv[sys.argv.index(k) + 1] if k in sys.argv else d


BAKE = arg('--bake')
DRY = '--dry' in sys.argv
UNDO = BAKE + '.vbcov.roadwater-undo.npz'


def near_mask(seg, shape, x0, z0, pad):
    m = np.zeros(shape, bool)
    for x1, z1, x2, z2, half, _, _, _ in seg:
        r = half + pad
        i0 = max(0, int(min(x1, x2) - r - x0)); i1 = min(shape[1] - 1, int(max(x1, x2) + r - x0) + 1)
        j0 = max(0, int(min(z1, z2) - r - z0)); j1 = min(shape[0] - 1, int(max(z1, z2) + r - z0) + 1)
        if i1 < i0 or j1 < j0:
            continue
        CX, CZ = np.meshgrid(x0 + np.arange(i0, i1 + 1) + 0.5, z0 + np.arange(j0, j1 + 1) + 0.5)
        dx, dz = x2 - x1, z2 - z1
        tt = np.clip(((CX - x1) * dx + (CZ - z1) * dz) / max(dx * dx + dz * dz, 1e-6), 0, 1)
        m[j0:j1 + 1, i0:i1 + 1] |= (CX - (x1 + dx * tt)) ** 2 + (CZ - (z1 + dz * tt)) ** 2 <= r * r
    return m


def main():
    W = int(round(((os.path.getsize(BAKE + '.vbcov') - 210) / 2) ** 0.5))
    if '--undo' in sys.argv:
        u = np.load(UNDO)
        cov = np.memmap(BAKE + '.vbcov', np.uint8, 'r+', 210, (2, W, W))
        flat = cov.reshape(2, -1)
        flat[0, u['idx']] = u['old']
        cov.flush(); del cov, flat
        os.rename(UNDO, UNDO + '.undone')
        print('undo: %d cells back' % len(u['idx']))
        retile()
        return
    if os.path.exists(UNDO) and not DRY:
        sys.exit('already applied (%s) -- --undo first' % UNDO)
    if not DRY and not tile_free():
        sys.exit('the .vbtile is open (a game?) -- nothing written; run again once it is closed')
    with open(BAKE + '.vbroads', 'rb') as f:
        assert f.read(8) == b'VBROADS1'
        n = struct.unpack('<i', f.read(4))[0]
        seg = np.frombuffer(f.read(n * 32), '<f4').reshape(n, 8)
    bx = np.stack([np.minimum(seg[:, 0], seg[:, 2]) - seg[:, 4], np.maximum(seg[:, 0], seg[:, 2]) + seg[:, 4],
                   np.minimum(seg[:, 1], seg[:, 3]) - seg[:, 4], np.maximum(seg[:, 1], seg[:, 3]) + seg[:, 4]], 1)
    cov = np.memmap(BAKE + '.vbcov', np.uint8, 'r' if DRY else 'r+', 210, (2, W, W))
    dem = np.memmap(BAKE + '.vbdem', np.float32, 'r', 104, (W, W))
    idx_all, old_all, found = [], [], {}
    for z0 in range(0, W, TILE):
        for x0 in range(0, W, TILE):
            z1, x1 = min(W, z0 + TILE), min(W, x0 + TILE)
            za, zb, xa, xb = max(0, z0 - HALO), min(W, z1 + HALO), max(0, x0 - HALO), min(W, x1 + HALO)
            mx0, mz0 = xa - W / 2, za - W / 2
            k = (bx[:, 1] > mx0) & (bx[:, 0] < xb - W / 2) & (bx[:, 3] > mz0) & (bx[:, 2] < zb - W / 2)
            if not k.any():
                continue
            c0 = np.array(cov[0, za:zb, xa:xb])
            water = (c0 >> 4) == 5
            if not water.any():
                continue
            D = np.array(dem[za:zb, xa:xb])
            lab, nl = ndimage.label(water, np.ones((3, 3), bool))
            area = np.bincount(lab.ravel(), minlength=nl + 1)
            corridor = near_mask(seg[k], c0.shape, mx0, mz0, 6.0)
            on = np.bincount(lab[corridor & water], minlength=nl + 1)
            cut = np.zeros(nl + 1, bool)
            for side, sl in zip((za > 0, zb < W, xa > 0, xb < W), (lab[0], lab[-1], lab[:, 0], lab[:, -1])):
                if side:
                    cut[np.unique(sl)] = True
            cand = (on > 0) & (area < MAXA) & ~cut
            cand[0] = False
            if not cand.any():
                continue
            HZ, HX = c0.shape
            changed = np.zeros(c0.shape, bool)
            for t, sl in enumerate(ndimage.find_objects(lab), 1):
                if sl is None or not cand[t]:
                    continue
                mine = lab[sl] == t
                level = float(np.median(D[sl][mine]))
                j0, j1 = max(0, sl[0].start - REACH), min(HZ, sl[0].stop + REACH)
                i0, i1 = max(0, sl[1].start - REACH), min(HX, sl[1].stop + REACH)
                box_l = lab[j0:j1, i0:i1]
                other = (box_l > 0) & (box_l != t)
                if not other.any():
                    continue
                low = float(np.percentile(D[j0:j1, i0:i1][other], 5))
                if level - low <= DROP:
                    continue
                # the land round it, nearest cell's class + colour
                g0, g1 = max(0, sl[0].start - 24), min(HZ, sl[0].stop + 24)
                h0, h1 = max(0, sl[1].start - 24), min(HX, sl[1].stop + 24)
                box = c0[g0:g1, h0:h1]
                me = lab[g0:g1, h0:h1] == t
                land = (box >> 4) != 5
                if not land.any():
                    continue
                jj, ii = ndimage.distance_transform_edt(~land, return_distances=False, return_indices=True)
                box[me] = box[jj[me], ii[me]]
                changed[g0:g1, h0:h1] |= me
                cy, cx = (sl[0].start + sl[0].stop) // 2 + za - W // 2, (sl[1].start + sl[1].stop) // 2 + xa - W // 2
                found[(cx // 10, cy // 10)] = (int(area[t]), level, low, cx, cy)
            core = (slice(z0 - za, z1 - za), slice(x0 - xa, x1 - xa))
            ch = changed[core]
            if ch.any():
                jz, ix = np.nonzero(ch)
                gidx = (jz + z0).astype(np.int64) * W + (ix + x0)
                idx_all.append(gidx)
                old_all.append(np.array(cov[0, z0:z1, x0:x1])[ch])
                if not DRY:
                    cov[0, z0:z1, x0:x1] = c0[core]
    total = sum(len(a) for a in idx_all)
    print('bodies made land: %d, cells %d' % (len(found), total))
    for v in sorted(found.values(), reverse=True)[:40]:
        print('  %7d m2  level %.1f  water below %.1f  at world %d %d' % v)
    if DRY or not total:
        return
    cov.flush(); del cov
    np.savez(UNDO, idx=np.concatenate(idx_all), old=np.concatenate(old_all))
    retile()


def tile_free():
    tile = BAKE + '.vbtile'
    try:   # (a running game holds it open: then it cannot be renamed -- and must not be rewritten)
        os.rename(tile, tile + '.rw-check'); os.rename(tile + '.rw-check', tile)
        return True
    except OSError:
        return False


def retile():
    tile = BAKE + '.vbtile'
    if not tile_free():
        sys.exit('the .vbtile is open (a game?) -- cover written, run vbtiles later: %s' % tile)
    r = subprocess.run([os.path.join(TOOLS, 'vbtiles.exe'), BAKE + '.vbdem', BAKE + '.vbcov', tile], capture_output=True, text=True)
    print('vbtiles exit %d %s' % (r.returncode, (r.stdout.strip().splitlines() or [''])[-1]))


if __name__ == '__main__':
    main()
