# mesh2vox.py -- a textured glTF/GLB/OBJ, voxelised at the game's 10 cm into a MagicaVoxel .vox.
#
#   py -3.13 mesh2vox.py <in.gltf> <out.vox> [voxelM=0.1] [subM=0.01] [metalFrac=0.3] [rings]
#
# (user 2026-11-01: "find me a high quality barrel on the internet, and voxelize it to our resolution.
#  then put it inside a .vox file" -- then the same for a chest.)
#
# WHY NOT glb2vox.cpp: it takes each material's flat baseColorFactor and ignores textures, and a scanned
# or PBR prop (Poly Haven) carries ALL its colour in the base-colour texture -- the factor is white.
#
# OCCUPANCY IS MEASURED, NOT TOUCHED. Binning surface points straight into 10 cm cells sets every cell the
# skin grazes, which bloats a 74 cm barrel to 9-10 voxels wide. Instead the mesh is solidified on a fine
# grid (subM, 1 cm), and a 10 cm voxel is kept when at least half of it is inside.
# COLOUR is the mean (in linear light) of texture samples on the surface inside each voxel; voxels with no
# surface of their own (the filled interior) take their nearest coloured neighbour.
# HEIGHT SNAPS TO WHOLE VOXELS. A 0.87 m barrel leaves a 7 cm top layer that only the stave rim reaches, so
# it came out as four stray voxels; the model is scaled uniformly (a few %) so its height is a whole number
# of voxels. Each horizontal slice is also hole-filled, so a recessed lid (barrel head inside its chime) is
# solid rather than a cup.
# METAL STAYS VISIBLE. A 5 cm hoop in a 10 cm voxel averages into the wood and the barrel loses its hoops.
# The glTF metallicRoughness texture (blue = metal) says which samples are metal; a voxel whose surface is
# at least metalFrac metal takes the metal samples' colour, otherwise the non-metal ones'.
# "rings" (barrels): a hoop goes all the way round, but each 10 cm voxel catches a different slice of it and
# per-voxel tests leave a broken ring -- so the test is per horizontal layer, over that layer's side voxels.
# Model scale is the file's own metres (after the snap); glTF is y-up, the .vox is z-up, base at z = 0.
import struct
import sys

import numpy as np
import trimesh
from scipy import ndimage


def srgb2lin(c):
    return np.where(c <= 0.04045, c / 12.92, ((c + 0.055) / 1.055) ** 2.4)


def lin2srgb(c):
    return np.where(c <= 0.0031308, c * 12.92, 1.055 * np.power(np.clip(c, 0, 1), 1 / 2.4) - 0.055)


def surface_samples(mesh, spacing):
    """Points on every triangle at ~spacing, with their sRGB colour from the texture (or vertex/face colour)."""
    pts, cols, mets = [], [], []
    meshes = mesh.dump() if isinstance(mesh, trimesh.Scene) else [mesh]
    for m in meshes:
        n = max(int(m.area / (spacing * spacing) * 2), 1000)
        p, fi = trimesh.sample.sample_surface(m, n, seed=0x5EED)
        vis = m.visual
        if isinstance(vis, trimesh.visual.TextureVisuals) and vis.uv is not None:
            mat = vis.material
            img = getattr(mat, "baseColorTexture", None) or getattr(mat, "image", None)
            mr = getattr(mat, "metallicRoughnessTexture", None)
            bary = trimesh.triangles.points_to_barycentric(m.triangles[fi], p)
            uv = (vis.uv[m.faces[fi]] * bary[:, :, None]).sum(1)
            if img is not None:
                c = trimesh.visual.uv_to_color(uv, img)[:, :3].astype(np.float64) / 255
            else:
                c = np.ones((len(p), 3))
            fac = getattr(mat, "baseColorFactor", None)
            if fac is not None:
                c = c * (np.asarray(fac[:3], np.float64) / (255 if np.max(fac) > 1 else 1))
            if mr is not None:
                mt = trimesh.visual.uv_to_color(uv, mr)[:, 2].astype(np.float64) / 255
            else:
                mt = np.full(len(p), float(getattr(mat, "metallicFactor", 0) or 0))
        else:
            c = vis.to_color().face_colors[fi][:, :3].astype(np.float64) / 255
            mt = np.zeros(len(p))
        pts.append(p)
        cols.append(c)
        mets.append(mt)
    return np.vstack(pts), np.vstack(cols), np.concatenate(mets)


def main():
    src, dst = sys.argv[1], sys.argv[2]
    vox = float(sys.argv[3]) if len(sys.argv) > 3 else 0.1
    sub = float(sys.argv[4]) if len(sys.argv) > 4 else 0.01
    metal_frac = float(sys.argv[5]) if len(sys.argv) > 5 else 0.3
    rings = len(sys.argv) > 6 and sys.argv[6] == "rings"
    k = int(round(vox / sub))

    scene = trimesh.load(src, force="scene")
    # y-up -> z-up: (x, y, z) -> (x, -z, y)
    yup2zup = np.array([[1, 0, 0, 0], [0, 0, -1, 0], [0, 1, 0, 0], [0, 0, 0, 1]], float)
    scene.apply_transform(yup2zup)
    lo, hi = scene.bounds
    print(f"{src}: {hi - lo} m, {sum(len(g.faces) for g in scene.geometry.values())} tris")
    h = hi[2] - lo[2]
    snap = max(round(h / vox), 1) * vox / h
    scene.apply_transform(trimesh.transformations.scale_matrix(snap))
    lo, hi = scene.bounds
    print(f"height snapped x{snap:.3f} -> {hi - lo} m")

    # Fine solid, on a grid one voxel wider than the model on every horizontal side; base on a cell boundary.
    dims = np.ceil((hi - lo) / vox - 1e-6).astype(int)
    big = dims + np.array([2, 2, 0])
    origin_f = lo - np.array([vox, vox, 0])
    combined = scene.to_geometry()
    fine = combined.voxelized(pitch=sub).fill()
    fidx = np.floor((fine.points - origin_f) / sub).astype(int)
    shape_f = big * k
    keep = np.all((fidx >= 0) & (fidx < shape_f), axis=1)
    occ_f = np.zeros(shape_f, bool)
    occ_f[tuple(fidx[keep].T)] = True
    for z in range(shape_f[2]):
        occ_f[:, :, z] = ndimage.binary_fill_holes(occ_f[:, :, z])

    # THE GRID OFFSET IS CHOSEN, NOT CENTRED. A 0.51 m deep chest centred in 6 cells leaves both edge rows
    # under half full and comes out 0.4 m deep; sliding the grid (in subM steps) to the offset whose coarse
    # solid best overlaps the fine one keeps the real footprint.
    best = None
    for ox in range(k):
        for oy in range(k):
            sl = occ_f[ox:ox + (big[0] - 1) * k, oy:oy + (big[1] - 1) * k]
            fr = sl.reshape(big[0] - 1, k, big[1] - 1, k, big[2], k).mean(axis=(1, 3, 5))
            oc = fr >= 0.5
            up = oc.repeat(k, 0).repeat(k, 1).repeat(k, 2)
            iou = (up & sl).sum() / (up | sl).sum()
            if best is None or iou > best[0]:
                best = (iou, ox, oy, oc)
    iou, ox, oy, occ = best
    nz = np.argwhere(occ)
    a, b = nz.min(0), nz.max(0) + 1
    a[2], b[2] = 0, occ.shape[2]
    occ = occ[a[0]:b[0], a[1]:b[1], a[2]:b[2]]
    dims = np.array(occ.shape)
    origin = origin_f + np.array([ox * sub + a[0] * vox, oy * sub + a[1] * vox, 0])
    print(f"grid {tuple(int(d) for d in dims)} voxels of {vox * 100:.0f} cm, {occ.sum()} solid, IoU {iou:.3f}")

    # Colour from the surface, in linear light.
    p, c, mt = surface_samples(scene, sub * 0.5)
    vi = np.clip(np.floor((p - origin) / vox).astype(int), 0, dims - 1)
    flat = np.ravel_multi_index(vi.T, dims)
    lin = srgb2lin(c)
    nv = np.prod(dims)
    ismet = mt >= 0.5
    sums = [np.zeros((nv, 3)), np.zeros((nv, 3))]
    cnts = []
    for j, sel in enumerate((~ismet, ismet)):
        np.add.at(sums[j], flat[sel], lin[sel])
        cnts.append(np.bincount(flat[sel], minlength=nv).astype(float))
    cnt = cnts[0] + cnts[1]
    have = cnt > 0
    frac = np.where(have, cnts[1] / np.maximum(cnt, 1), 0)
    use = (frac >= metal_frac).astype(int)
    if rings:
        # Per layer, over the side voxels (solid with an empty neighbour in the same layer): a hoop either
        # goes all the way round or is not there.
        o = np.pad(occ, ((1, 1), (1, 1), (0, 0)))
        side = occ & ~(o[2:, 1:-1] & o[:-2, 1:-1] & o[1:-1, 2:] & o[1:-1, :-2])
        side = side.ravel() & have
        layer = np.unravel_index(np.arange(nv), dims)[2]
        use[:] = 0
        for z in range(dims[2]):
            s = side & (layer == z)
            lf = cnts[1][s].sum() / max(cnt[s].sum(), 1)
            print(f"  layer {z}: metal {lf:.2f}")
            if lf >= metal_frac:
                use[s] = 1
                mean = sums[1][s].sum(0) / max(cnts[1][s].sum(), 1)
                bare = s & (cnts[1] == 0)
                sums[1][bare], cnts[1][bare] = mean, 1
    col = np.zeros((nv, 3))
    for j in (0, 1):
        sel = have & (use == j)
        col[sel] = sums[j][sel] / cnts[j][sel, None]
    print(f"{int((have & (use == 1)).sum())} metal voxels of {int(have.sum())} with surface")
    have = have.reshape(dims)
    col = col.reshape(*dims, 3)
    # Interior / uncoloured solid voxels: nearest coloured cell.
    _, near = ndimage.distance_transform_edt(~have, return_indices=True)
    col = col[near[0], near[1], near[2]]

    srgb = np.clip(np.round(lin2srgb(col) * 255), 0, 255).astype(np.uint8)
    xyz = np.argwhere(occ)
    rgb = srgb[occ]
    # Palette: only colours voxels actually wear; merge to <= 255 if needed.
    q = 1
    while True:
        key = (rgb // q) * q + q // 2 if q > 1 else rgb
        uniq, inv = np.unique(key, axis=0, return_inverse=True)
        if len(uniq) <= 255:
            break
        q += 1
    # Each palette entry = mean of the real colours mapped to it.
    pal = np.zeros((len(uniq), 3))
    np.add.at(pal, inv.ravel(), rgb.astype(float))
    pal = np.round(pal / np.bincount(inv.ravel())[:, None]).astype(np.uint8)
    print(f"{len(xyz)} voxels, {len(pal)} colours (merge step {q})")
    write_vox(dst, dims, xyz, inv.ravel() + 1, pal)


def chunk(cid, content, children=b""):
    return cid + struct.pack("<ii", len(content), len(children)) + content + children


def write_vox(path, dims, xyz, ci, pal):
    assert max(dims) <= 256
    size = chunk(b"SIZE", struct.pack("<iii", *[int(d) for d in dims]))
    data = struct.pack("<i", len(xyz)) + b"".join(
        struct.pack("<BBBB", int(x), int(y), int(z), int(i)) for (x, y, z), i in zip(xyz, ci))
    xyzi = chunk(b"XYZI", data)
    rgba = bytearray()
    for i in range(256):
        if i < len(pal):
            rgba += bytes([*pal[i], 255])
        else:
            rgba += bytes([0, 0, 0, 255])
    main = chunk(b"MAIN", b"", size + xyzi + chunk(b"RGBA", bytes(rgba)))
    with open(path, "wb") as f:
        f.write(b"VOX " + struct.pack("<i", 150) + main)
    print("wrote", path)


if __name__ == "__main__":
    main()
