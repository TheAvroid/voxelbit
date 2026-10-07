// ---------------------------------------------------------------------------
// grasscut.h -- THE GRASS NEAR THE EYE, CUT OUT TO MOVE (2026-10-05).
//
// (user, after the plants and the trees swayed in the NVIDIA Flow wind: "what
// about the grass" -- ON THE GRID, wind-sway-on-grid-rule.)
//
// Grass is not decor: its blades are voxels of the GROUND's own mesh (the
// StrandColumns source, voxel/columns.h), built into the chunk's one structure.
// So the chunk assembly (expandChunkCut, voxel/expand.h) cuts them: inside a disc
// round the eye, every blade at least kGrassMinRows tall keeps its bottom third
// in the ground mesh and its TOP goes into a small patch mesh -- kGrassPatch x
// kGrassPatch columns, ~40 cm -- that World::tickSway steps whole voxels in the
// wind like the plants' pieces. Caps are added where the cut opened a face (the
// stub's top, the tip's bottom), so neither half shows a hole when the tip moves.
//
// The disc is set by the World (setGrassCut) and read ONCE per chunk build by the
// mesher's workers (grassCutNow), so a chunk's ground and its patches always come
// from the same cut: they cannot disagree.
// ---------------------------------------------------------------------------
#pragma once

#include <atomic>
#include <cstdint>
#include <cstring>
#include <vector>

#include "world/voxelworld.h"

namespace v2 {
namespace vox {

struct GrassCut {
    bool on = false;
    float x = 0.0f, z = 0.0f, r = 0.0f;   // metres
};

inline std::atomic<bool> gGrassCutOn{false};
inline std::atomic<float> gGrassCutX{0.0f}, gGrassCutZ{0.0f}, gGrassCutR{0.0f};

inline GrassCut grassCutNow() {
    GrassCut c;
    c.on = gGrassCutOn.load(std::memory_order_acquire);
    c.x = gGrassCutX.load(std::memory_order_relaxed);
    c.z = gGrassCutZ.load(std::memory_order_relaxed);
    c.r = gGrassCutR.load(std::memory_order_relaxed);
    return c;
}
inline void setGrassCut(bool on, float x, float z, float r) {
    gGrassCutX.store(x, std::memory_order_relaxed);
    gGrassCutZ.store(z, std::memory_order_relaxed);
    gGrassCutR.store(r, std::memory_order_relaxed);
    gGrassCutOn.store(on, std::memory_order_release);
}

constexpr int kGrassPatch = 4;     // columns a side: ~40 cm of meadow moves together
constexpr int kGrassMinRows = 3;   // a shorter blade stays in the ground
// LAYERS (user 2026-10-05: "you just cut the strand in half and only sway the
// top half. I want multiple layers swaying in the grass"): above its fixed
// bottom quarter a blade is cut into up to kGrassLayers stacked layers, each
// its own patch, each moving further than the one under it -- a bend, not a
// slide.
constexpr int kGrassLayers = 3;

// One patch: its tips, in WORLD metres (the ground's own frame -- the terrain
// instance has no transform), and the middle of what moves.
struct GrassPatchMesh {
    int pi = 0, pj = 0;   // patch coordinates: floor(column / kGrassPatch)
    int layer = 0;        // 0 the lowest moving layer
    VoxMesh mesh;
    float ax = 0.0f, ay = 0.0f, az = 0.0f;
    float frac = 0.0f;    // how far up the moving blade it is, (layer + 1) / layers, averaged
    int n = 0;            // voxel faces in it, for the middle
    uint64_t hash = 0;    // its mesh and middle (grassPatchHash): equal = the same blades
};

// A patch's identity for a re-cut (World::buildGrassPatches keeps an identical
// one's structure). Worked out ON THE MESHER'S WORKER, a word at a time -- a
// byte-at-a-time FNV on the main thread was ~4 us a patch, 1200 a chunk.
inline uint64_t grassPatchHash(const GrassPatchMesh &pm) {
    uint64_t h = 0x9E3779B97F4A7C15ull ^ pm.mesh.position.size() ^ (uint64_t(pm.mesh.index.size()) << 32);
    auto mix = [&h](const void *p, size_t n) {
        const uint8_t *b = static_cast<const uint8_t *>(p);
        size_t i = 0;
        for (; i + 8 <= n; i += 8) {
            uint64_t w;
            std::memcpy(&w, b + i, 8);
            h = (h ^ w) * 0xFF51AFD7ED558CCDull;
            h ^= h >> 32;
        }
        uint64_t w = 0;
        std::memcpy(&w, b + i, n - i);
        h = (h ^ w ^ uint64_t(n)) * 0xC4CEB9FE1A85EC53ull;
        h ^= h >> 29;
    };
    mix(pm.mesh.position.data(), pm.mesh.position.size() * sizeof(Vec3));
    mix(pm.mesh.index.data(), pm.mesh.index.size() * sizeof(uint32_t));
    mix(pm.mesh.tri.data(), pm.mesh.tri.size() * sizeof(uint16_t));
    const float f[4] = {pm.ax, pm.ay, pm.az, pm.frac};
    mix(f, sizeof(f));
    return h ? h : 1;   // 0 means "not worked out"
}

}  // namespace vox
}  // namespace v2
