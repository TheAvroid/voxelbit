// ---------------------------------------------------------------------------
// expand.h -- packed quads back into the VoxMesh gpu/world.h already builds
// BLASes from.
//
// THIS IS THE SEAM THAT LETS THE BRICK PATH DRIVE THE ENGINE TODAY, and it is
// deliberately the boring half of the rewrite. The 8-byte PackedQuad exists so
// that a compute shader on the far side of the bus can expand it to four
// vertices, and that is where the 19.4x upload saving lives. But the expansion
// is the SAME arithmetic wherever it runs, and doing it on the CPU first buys
// something the shader cannot:
//
//   the brick mesher replaces meshChunk with NO shader work, NO BLAS change
//   and NO change to what crosses the bus -- so if the world comes out wrong,
//   the fault is in the bricks and not in a new GPU path that landed the same
//   day.
//
// The 2x triangle saving is real through this path because it comes from the
// MERGE, not from the packing. Only the upload saving waits for the shader.
//
// ---------------------------------------------------------------------------
// THE WINDING IS COPIED FROM voxelworld.h AND MUST STAY COPIED.
//
// Each of the six cases below is the same vertex order VoxelTerrain's own voxel
// pass emits. That is not stylistic: the tracer derives a geometric normal from
// the triangle, and a face wound the other way is a surface lit from inside --
// it renders black rather than missing, which is the kind of fault that gets
// blamed on a material. tests/voxel_expand_test.cpp checks every quad's
// cross-product against its face:: direction for exactly this reason.
// ---------------------------------------------------------------------------
#pragma once

#include "world/voxelworld.h"
#include "voxel/quad.h"
#include "voxel/store.h"
#include "voxel/grasscut.h"

#include <climits>
#include <cstdint>
#include <unordered_map>

namespace v2 {
namespace vox {

// ---------------------------------------------------------------------------
// One brick's quads, in world metres.
//
// The two extents come off the quad by the plane table in mesher.h: W lies
// along the ROW axis and H along the BIT axis, and which world axis each of
// those is depends on the direction. Getting this pair swapped transposes the
// world in a way that looks like a broken terrain generator, so it is written
// out per direction rather than folded into a table.
// ---------------------------------------------------------------------------
inline void expandBrick(const Brick &b, int bx, int by, int bz, VoxMesh *out) {
    const float s = VOXEL_M;
    const int i0 = bx * BRICK_VOX, j0 = bz * BRICK_VOX, k0 = by * BRICK_VOX;

    for (PackedQuad q : b.quads) {
        const uint8_t dir = quadDir(q), mtl = quadMaterial(q), str = quadStrand(q);
        const int w = quadW(q), h = quadH(q);
        const int lx = quadX(q), ly = quadY(q), lz = quadZ(q);

        int spanX = 1, spanY = 1, spanZ = 1;
        switch (dir) {
            case face::POS_Y:
            case face::NEG_Y: spanZ = w; spanX = h; break;
            case face::POS_X:
            case face::NEG_X: spanZ = w; spanY = h; break;
            default: spanX = w; spanY = h; break;  // POS_Z, NEG_Z
        }

        // EVERY CORNER FROM ITS OWN INTEGER (user 2026-09-27: "there are slits
        // in the voxels: like seems"). x1 used to be x0 + span * s -- two
        // roundings -- while the neighbour starting at that edge computed it
        // as one product. The vertices are in WORLD metres, and at x = -8000
        // (the Appalachian block) a float step is half a millimetre: the two
        // copies of one edge disagreed, and the sky showed through the gap
        // as hairlines along the merged rows. Integer first, one rounding:
        // every quad that shares an edge now writes the same float for it.
        const float x0 = float(i0 + lx) * s, x1 = float(i0 + lx + spanX) * s;
        const float y0 = float(k0 + ly) * s, y1 = float(k0 + ly + spanY) * s;
        const float z0 = float(j0 + lz) * s, z1 = float(j0 + lz + spanZ) * s;

        switch (dir) {
            case face::POS_Y:
                out->addQuad({x0, y1, z0}, {x0, y1, z1}, {x1, y1, z1}, {x1, y1, z0}, mtl, dir, str);
                break;
            case face::NEG_Y:
                out->addQuad({x0, y0, z0}, {x1, y0, z0}, {x1, y0, z1}, {x0, y0, z1}, mtl, dir, str);
                break;
            case face::POS_X:
                out->addQuad({x1, y0, z0}, {x1, y1, z0}, {x1, y1, z1}, {x1, y0, z1}, mtl, dir, str);
                break;
            case face::NEG_X:
                out->addQuad({x0, y0, z0}, {x0, y0, z1}, {x0, y1, z1}, {x0, y1, z0}, mtl, dir, str);
                break;
            case face::POS_Z:
                out->addQuad({x0, y0, z1}, {x1, y0, z1}, {x1, y1, z1}, {x0, y1, z1}, mtl, dir, str);
                break;
            default:
                out->addQuad({x0, y0, z0}, {x0, y1, z0}, {x1, y1, z0}, {x1, y0, z0}, mtl, dir, str);
                break;
        }
    }
}

// ---------------------------------------------------------------------------
// Every resident brick of one chunk, as a single VoxMesh -- a drop-in for what
// VoxelTerrain::meshChunk returns.
//
// THE SEARCH RANGE IS THE WORLD'S, NOT A GUESS. Bricks exist only where the
// surface test kept one or an edit created one, and both are sparse; walking
// the full signed range would be 2 million lookups a chunk. The store is asked
// for its own vertical extent instead.
// ---------------------------------------------------------------------------
inline VoxMesh expandChunk(const BrickStore &store, int cx, int cz) {
    VoxMesh m;
    int byLo, byHi;
    if (!store.chunkYRange(cx, cz, &byLo, &byHi)) return m;

    // Measured at roughly 1.5 quads a column on this terrain before the merge;
    // after it a chunk is about 34k quads, so this is the observed size rather
    // than a doubling guess.
    // EXACTLY WHAT IT WILL HOLD (2026-10-02). This reserved a flat 34,000
    // quads, and a wood's chunk with its grass strands is often past that --
    // so the three arrays regrew partway through, copying everything so far
    // (memmove was 5% of a mesh worker's time). Counting first is one pass
    // over the brick headers.
    size_t quads = 0;
    static const bool genOld = std::getenv("V2_GEN_OLD") != nullptr;   // A/B: the flat 34,000
    if (genOld) quads = 34000;
    else
    for (int sz = 0; sz < CHUNK_BRICKS; ++sz)
        for (int sx = 0; sx < CHUNK_BRICKS; ++sx)
            for (int by = byLo; by <= byHi; ++by)
                if (const Brick *b = store.find(cx * CHUNK_BRICKS + sx, by, cz * CHUNK_BRICKS + sz))
                    quads += b->quads.size();
    m.position.reserve(quads * 4);
    m.index.reserve(quads * 6);
    m.tri.reserve(quads * 2);

    for (int sz = 0; sz < CHUNK_BRICKS; ++sz)
        for (int sx = 0; sx < CHUNK_BRICKS; ++sx)
            for (int by = byLo; by <= byHi; ++by) {
                const int bx = cx * CHUNK_BRICKS + sx, bz = cz * CHUNK_BRICKS + sz;
                if (const Brick *b = store.find(bx, by, bz)) expandBrick(*b, bx, by, bz, &m);
            }
    return m;
}

// One face of a run of voxels, in world voxel coordinates: the same corners
// expandBrick writes. (vx, vy, vz) is the run's lowest voxel; (nx, ny, nz) its
// size in voxels along each axis.
inline void emitFace(VoxMesh *out, uint8_t dir, uint8_t mtl, uint8_t str, int vx, int vy, int vz, int nx, int ny,
                     int nz) {
    const float s = VOXEL_M;
    const float x0 = float(vx) * s, x1 = float(vx + nx) * s;
    const float y0 = float(vy) * s, y1 = float(vy + ny) * s;
    const float z0 = float(vz) * s, z1 = float(vz + nz) * s;
    switch (dir) {
        case face::POS_Y: out->addQuad({x0, y1, z0}, {x0, y1, z1}, {x1, y1, z1}, {x1, y1, z0}, mtl, dir, str); break;
        case face::NEG_Y: out->addQuad({x0, y0, z0}, {x1, y0, z0}, {x1, y0, z1}, {x0, y0, z1}, mtl, dir, str); break;
        case face::POS_X: out->addQuad({x1, y0, z0}, {x1, y1, z0}, {x1, y1, z1}, {x1, y0, z1}, mtl, dir, str); break;
        case face::NEG_X: out->addQuad({x0, y0, z0}, {x0, y0, z1}, {x0, y1, z1}, {x0, y1, z0}, mtl, dir, str); break;
        case face::POS_Z: out->addQuad({x0, y0, z1}, {x1, y0, z1}, {x1, y1, z1}, {x0, y1, z1}, mtl, dir, str); break;
        default: out->addQuad({x0, y0, z0}, {x0, y1, z0}, {x1, y1, z0}, {x1, y0, z0}, mtl, dir, str); break;
    }
}

// -- THE CHUNK, WITH THE GRASS NEAR THE EYE CUT OUT TO MOVE (2026-10-05) -----
// See voxel/grasscut.h. Every brick outside the disc expands as expandChunk
// does. Inside it, the ground and water quads do too, and the STRAND quads
// (b.strands onward) are split one column at a time: a column whose blade is
// at least kGrassMinRows tall is cut at its bottom third -- below the cut stays
// in the ground, at and above goes into its patch -- and the cut gets caps.
// The greedy mesher merged faces across rows and across blades, so a strand
// quad is first broken into one-column runs; a run that straddles the cut is
// split at it. Leaning ears belong to the column they stand in.
inline VoxMesh expandChunkCut(BrickStore &store, int cx, int cz, const GrassCut &cut,
                              std::vector<GrassPatchMesh> *patches) {
    VoxMesh m;
    int byLo, byHi;
    if (!store.chunkYRange(cx, cz, &byLo, &byHi)) return m;
    struct ColCut {
        int nb = 0;                  // layers; 0: this column is not cut
        int b[kGrassLayers] = {};    // world row each layer starts at, ascending
        bool lo[kGrassLayers] = {}, hi[kGrassLayers] = {};
        uint8_t mLo[kGrassLayers] = {}, sLo[kGrassLayers] = {}, mHi[kGrassLayers] = {}, sHi[kGrassLayers] = {};
        int seg(int y) const {       // -1: the fixed bottom (the ground's mesh)
            int s = -1;
            for (int k = 0; k < nb; ++k)
                if (y >= b[k]) s = k;
            return s;
        }
    };
    std::unordered_map<uint64_t, ColCut> cols;
    std::unordered_map<uint64_t, size_t> patchAt;
    auto key2 = [](int a, int b) { return (uint64_t(uint32_t(a)) << 32) | uint32_t(b); };
    const float r2 = cut.r * cut.r;
    auto patchFor = [&](int i, int j, int layer) -> GrassPatchMesh & {
        const int pi = floorDivI(i, kGrassPatch), pj = floorDivI(j, kGrassPatch);
        const uint64_t k = (key2(pi, pj) << 2) | uint64_t(layer);
        auto it = patchAt.find(k);
        if (it == patchAt.end()) {
            it = patchAt.emplace(k, patches->size()).first;
            patches->emplace_back();
            patches->back().pi = pi, patches->back().pj = pj, patches->back().layer = layer;
        }
        return (*patches)[it->second];
    };
    for (int sz = 0; sz < CHUNK_BRICKS; ++sz)
        for (int sx = 0; sx < CHUNK_BRICKS; ++sx) {
            const int bx = cx * CHUNK_BRICKS + sx, bz = cz * CHUNK_BRICKS + sz;
            const int i0 = bx * BRICK_VOX, j0 = bz * BRICK_VOX;
            // does this brick column touch the disc at all?
            const float nx = clampf(cut.x, float(i0) * VOXEL_M, float(i0 + BRICK_VOX) * VOXEL_M);
            const float nz = clampf(cut.z, float(j0) * VOXEL_M, float(j0 + BRICK_VOX) * VOXEL_M);
            const bool touches = (nx - cut.x) * (nx - cut.x) + (nz - cut.z) * (nz - cut.z) <= r2;
            const ColumnStack *st = nullptr;
            for (int by = byLo; by <= byHi; ++by) {
                const Brick *b = store.find(bx, by, bz);
                if (!b) continue;
                if (!touches || b->strands >= b->quads.size()) {
                    expandBrick(*b, bx, by, bz, &m);
                    continue;
                }
                if (!st) st = &store.columnStack(bx, bz);
                const int k0 = by * BRICK_VOX;
                auto colCut = [&](int lx, int lz) -> ColCut & {
                    const int i = i0 + lx, j = j0 + lz;
                    auto it = cols.find(key2(i, j));
                    if (it != cols.end()) return it->second;
                    ColCut c;
                    const float dx = (float(i) + 0.5f) * VOXEL_M - cut.x, dz = (float(j) + 0.5f) * VOXEL_M - cut.z;
                    const int rows = st->rowsAt(lx, lz);
                    if (dx * dx + dz * dz <= r2 && rows >= kGrassMinRows) {
                        int lo = 0, hi = 0;
                        VoxelTerrain::bladeSpan(st->heightAt(lx, lz), rows, &lo, &hi);
                        const int span = std::max(rows, hi - lo);
                        const int fixedRows = std::max(1, span / 4);
                        const int mov = std::max(1, span - fixedRows);
                        c.nb = std::min(kGrassLayers, mov);
                        for (int k = 0; k < c.nb; ++k) c.b[k] = lo + fixedRows + (k * mov) / c.nb;
                    }
                    return cols.emplace(key2(i, j), c).first->second;
                };
                for (size_t qi = 0; qi < b->quads.size(); ++qi) {
                    const PackedQuad q = b->quads[qi];
                    const uint8_t dir = quadDir(q), mtl = quadMaterial(q), str = quadStrand(q);
                    const int w = quadW(q), h = quadH(q);
                    const int lx = quadX(q), ly = quadY(q), lz = quadZ(q);
                    if (qi < b->strands) {   // ground and water: as ever
                        int spanX = 1, spanY = 1, spanZ = 1;
                        switch (dir) {
                            case face::POS_Y:
                            case face::NEG_Y: spanZ = w; spanX = h; break;
                            case face::POS_X:
                            case face::NEG_X: spanZ = w; spanY = h; break;
                            default: spanX = w; spanY = h; break;
                        }
                        emitFace(&m, dir, mtl, str, i0 + lx, k0 + ly, j0 + lz, spanX, spanY, spanZ);
                        continue;
                    }
                    // a strand quad, one column-run at a time
                    auto run = [&](int x, int z, int y0, int y1) {   // local column, local rows [y0, y1)
                        ColCut &cc = colCut(x, z);
                        const int wy0 = k0 + y0, wy1 = k0 + y1;
                        if (cc.nb == 0) {
                            emitFace(&m, dir, mtl, str, i0 + x, wy0, j0 + z, 1, wy1 - wy0, 1);
                            return;
                        }
                        // what the caps at each joint will need: this blade's look either side of it
                        if (dir != face::POS_Y && dir != face::NEG_Y)
                            for (int k = 0; k < cc.nb; ++k) {
                                const int yb = cc.b[k];
                                if (wy0 <= yb - 1 && yb - 1 < wy1) cc.lo[k] = true, cc.mLo[k] = mtl, cc.sLo[k] = str;
                                if (wy0 <= yb && yb < wy1) cc.hi[k] = true, cc.mHi[k] = mtl, cc.sHi[k] = str;
                            }
                        // the run split at every joint: the fixed bottom to the ground, each layer to its patch
                        for (int y = wy0; y < wy1;) {
                            int end = wy1;
                            for (int k = 0; k < cc.nb; ++k)
                                if (cc.b[k] > y) {
                                    end = std::min(end, cc.b[k]);
                                    break;
                                }
                            const int sg = cc.seg(y);
                            if (sg < 0) {
                                emitFace(&m, dir, mtl, str, i0 + x, y, j0 + z, 1, end - y, 1);
                            } else {
                                GrassPatchMesh &p = patchFor(i0 + x, j0 + z, sg);
                                emitFace(&p.mesh, dir, mtl, str, i0 + x, y, j0 + z, 1, end - y, 1);
                                p.ax += (float(i0 + x) + 0.5f) * VOXEL_M;
                                p.ay += 0.5f * float(y + end) * VOXEL_M;
                                p.az += (float(j0 + z) + 0.5f) * VOXEL_M;
                                p.frac += float(sg + 1) / float(cc.nb);
                                ++p.n;
                            }
                            y = end;
                        }
                    };
                    switch (dir) {
                        case face::POS_Y:
                        case face::NEG_Y:
                            for (int x = lx; x < lx + h; ++x)
                                for (int z = lz; z < lz + w; ++z) run(x, z, ly, ly + 1);
                            break;
                        case face::POS_X:
                        case face::NEG_X:
                            for (int z = lz; z < lz + w; ++z) run(lx, z, ly, ly + h);
                            break;
                        default:
                            for (int x = lx; x < lx + w; ++x) run(x, lz, ly, ly + h);
                            break;
                    }
                }
            }
        }
    // THE CAPS: at every joint, the top of what is under it and the bottom of the layer above
    for (const auto &kv : cols) {
        const ColCut &cc = kv.second;
        const int i = int(int32_t(uint32_t(kv.first >> 32))), j = int(int32_t(uint32_t(kv.first)));
        for (int k = 0; k < cc.nb; ++k) {
            if (!cc.lo[k] || !cc.hi[k]) continue;
            VoxMesh *under = k == 0 ? &m : &patchFor(i, j, k - 1).mesh;
            emitFace(under, face::POS_Y, cc.mLo[k], cc.sLo[k], i, cc.b[k] - 1, j, 1, 1, 1);
            emitFace(&patchFor(i, j, k).mesh, face::NEG_Y, cc.mHi[k], cc.sHi[k], i, cc.b[k], j, 1, 1, 1);
        }
    }
    for (GrassPatchMesh &p : *patches)
        if (p.n > 0) p.ax /= float(p.n), p.ay /= float(p.n), p.az /= float(p.n), p.frac /= float(p.n);
    return m;
}

}  // namespace vox
}  // namespace v2
