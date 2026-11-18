// ---------------------------------------------------------------------------
// understorygen.h -- THE FOREST'S UNDERSTORY, grown from a seed.
//
// (user 2026-11-17: "we need better terrain then just simply green and brown patches" -> the ecological floor, phase 3,
//  "continue with the understory plants"): the plants that stand on a mountain forest's floor between the trees, the
// same on every map, placed by TreeStream::genFlowers from the floor's own wetness and the lidar crowns' cover
// (ClipGround::floorWetAt / crownCoverAt). 10 cm voxels, z up, the model's z = 0 row on the ground.
//   SWORD FERN   a rosette of arching fronds, 0.6-1.0 m, ladder-cut leaflets -- the damp shade
//   HUCKLEBERRY  a twiggy shrub 0.5-1.1 m, small leaves, the odd red one, blue-black berries -- the woods' middle
//   BEARGRASS    a tussock of wiry grey-green leaves, some with a tall stalk and its cream club of flowers -- dry, open woods
//   KINNIKINNICK a low glossy mat with red berries -- the dry rises and the sunny edges
//   SEDGE        a tuft of thin arching blue-green blades -- the wet hollows, in the woods and the meadows
//   PINECONES    fallen cones lying on their sides, two to five strewn together (user, the same day: "add pinecones to
//                the forest floor") -- under the crowns, in pinegen's generatePinecone browns
// Header-only, deterministic: model i of kCount is always the same.
// ---------------------------------------------------------------------------
#pragma once

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <vector>

#include "voxel/vox.h"

namespace v2 {
namespace understorygen {

enum Plant : int { kFern = 0, kHuckle = 1, kBeargrass = 2, kKinnik = 3, kSedge = 4, kCones = 5, kPlants = 6 };
// the models, in order: a plant's variants together (species index = the model's index)
inline constexpr int kVariants[kPlants] = {3, 3, 3, 2, 2, 3};
inline constexpr int kCount = 3 + 3 + 3 + 2 + 2 + 3;
inline int firstOf(int plant) {
    int f = 0;
    for (int p = 0; p < plant; ++p) f += kVariants[p];
    return f;
}
inline const char *name(int plant) {
    static const char *kN[kPlants] = {"sword fern", "huckleberry", "beargrass", "kinnikinnick", "sedge", "pinecones"};
    return plant >= 0 && plant < kPlants ? kN[plant] : "?";
}

namespace detail {
inline uint32_t hash(uint32_t a, uint32_t b) {
    uint32_t h = a * 374761393u + b * 668265263u + 0x5EEDu;
    h = (h ^ (h >> 13)) * 1274126177u;
    return h ^ (h >> 16);
}
struct Rng {
    uint32_t s;
    float next() {
        s = s * 1664525u + 1013904223u;
        return float((s >> 8) & 0xFFFFu) / 65535.0f;
    }
};
// a model with room for a plant `half` metres round its middle and `tall` metres up
struct Grid {
    VoxModel m;
    int cx = 0, cy = 0;
    Grid(float half, float tall) {
        m.sx = m.sy = 2 * int(std::ceil(half / 0.1f)) + 1;
        m.sz = int(std::ceil(tall / 0.1f)) + 1;
        m.m.assign(size_t(m.sx) * size_t(m.sy) * size_t(m.sz), 0);
        cx = m.sx / 2, cy = m.sy / 2;
    }
    // at metres (x, y) from the middle, z up from the ground; keep: don't overwrite a voxel already set
    void put(float x, float y, float z, uint8_t c, bool keep = false) {
        const int i = cx + int(std::lround(x / 0.1f)), j = cy + int(std::lround(y / 0.1f)), k = int(std::floor(z / 0.1f));
        if (i < 0 || j < 0 || k < 0 || i >= m.sx || j >= m.sy || k >= m.sz) return;
        uint8_t &v = m.m[size_t(i) + size_t(j) * size_t(m.sx) + size_t(k) * size_t(m.sx) * size_t(m.sy)];
        if (keep && v) return;
        v = c;
    }
};
inline void pal(VoxModel &m, int i, uint8_t r, uint8_t g, uint8_t b) { m.pal[size_t(i - 1)] = {r, g, b, 255}; }

// SWORD FERN: 7..11 fronds out of a crown, each rising and arching over (its rachis), the leaflets either side a ladder
// (every other step, so the frond reads cut, not a ribbon), widest a third along and narrowing to the tip
inline VoxModel fern(int v) {
    const float H = 0.55f + 0.2f * float(v), L = 0.6f + 0.18f * float(v);
    Grid g(L + 0.2f, H + 0.2f);
    pal(g.m, 1, 44, 74, 28);    // rachis
    pal(g.m, 2, 38, 88, 30);    // leaflet, dark
    pal(g.m, 3, 56, 114, 38);   // leaflet
    pal(g.m, 4, 86, 142, 50);   // leaflet, light
    pal(g.m, 5, 118, 160, 60);  // the new growth at a tip
    Rng r{hash(0xFE70u, uint32_t(v))};
    const int n = 7 + int(r.next() * 4.99f);
    for (int f = 0; f < n; ++f) {
        const float a = 6.2831853f * (float(f) + 0.6f * r.next()) / float(n);
        const float len = L * (0.75f + 0.25f * r.next()), up = H * (0.8f + 0.2f * r.next());
        const float dx = std::cos(a), dy = std::sin(a);
        const uint8_t leaf = uint8_t(2 + int(r.next() * 2.99f));
        const int steps = int(len / 0.05f);
        for (int s = 0; s <= steps; ++s) {
            const float t = float(s) / float(steps);
            const float out = len * t;
            const float z = up * std::sin(t * 3.14159f * 0.8f);   // (up to its top 0.6 along, then over: the tip at 0.6 up)
            const float x = dx * out, y = dy * out;
            g.put(x, y, z, t > 0.88f ? 5 : 1);
            if (t < 0.08f || (s % 2) == 1) continue;   // (the ladder)
            const float w = 0.24f * std::sin(3.14159f * std::min(1.0f, t * 1.25f)) * (1.0f - 0.35f * t);
            for (float o = 0.06f; o <= w; o += 0.06f)
                for (int side = -1; side <= 1; side += 2) {
                    const float px = x - dy * o * float(side), py = y + dx * o * float(side);
                    const float pz = std::max(0.0f, z - 0.25f * o);   // (the leaflets droop a little)
                    g.put(px, py, pz, t > 0.88f ? 5 : leaf, true);
                }
        }
    }
    return g.m;
}

// HUCKLEBERRY: 4..7 thin stems from the root, leaning out and branching once; leaves in loose clumps along their upper
// two thirds (about half the voxels of each clump), the odd one turned red; a few blue-black berries on the outside
inline VoxModel huckle(int v) {
    const float H = 0.5f + 0.3f * float(v);
    Grid g(0.5f + 0.25f * float(v), H + 0.3f);
    pal(g.m, 1, 104, 58, 38);   // stem
    pal(g.m, 2, 72, 120, 38);   // leaf
    pal(g.m, 3, 98, 146, 48);   // leaf, light
    pal(g.m, 4, 150, 64, 40);   // a red leaf
    pal(g.m, 5, 46, 36, 84);    // berry
    pal(g.m, 6, 74, 44, 104);   // berry, bloom
    Rng r{hash(0x4CC1Eu, uint32_t(v))};
    const int n = 4 + int(r.next() * 3.99f);
    for (int s = 0; s < n; ++s) {
        const float a = 6.2831853f * r.next(), lean = 0.25f + 0.45f * r.next();
        const float h = H * (0.7f + 0.3f * r.next());
        const float dx = std::cos(a) * lean, dy = std::sin(a) * lean;
        const int steps = int(h / 0.05f);
        for (int k = 0; k <= steps; ++k) {
            const float t = float(k) / float(steps);
            const float x = dx * h * t, y = dy * h * t, z = h * t;
            g.put(x, y, z, 1);
            if (t > 0.3f && (k % 3) == 0) {   // a clump
                const float rad = 0.12f + 0.1f * r.next();
                for (float ox = -rad; ox <= rad; ox += 0.1f)
                    for (float oy = -rad; oy <= rad; oy += 0.1f)
                        for (float oz = -rad * 0.7f; oz <= rad * 0.7f; oz += 0.1f) {
                            if (ox * ox + oy * oy + oz * oz > rad * rad || r.next() > 0.55f) continue;
                            const float q = r.next();
                            const bool outer = ox * ox + oy * oy > 0.5f * rad * rad;
                            const uint8_t c = outer && q < 0.07f ? uint8_t(5 + (q < 0.03f ? 1 : 0)) : q < 0.12f ? 4 : q < 0.55f ? 2 : 3;
                            g.put(x + ox, y + oy, z + oz, c, true);
                        }
            }
        }
    }
    return g.m;
}

// BEARGRASS: a tussock of 30..45 wiry leaves fanning up and out from one crown, grey-green, the outer ones dried tan;
// variants 1 and 2 hold one or two stalks up out of it, each topped with the cream club of its flowers (a tapered dome)
inline VoxModel beargrass(int v) {
    const float T = 0.45f, stalk = 1.15f + 0.15f * float(v);
    Grid g(0.55f, v ? stalk + 0.15f : T + 0.15f);
    pal(g.m, 1, 96, 110, 58);    // leaf
    pal(g.m, 2, 118, 128, 70);   // leaf, light
    pal(g.m, 3, 142, 136, 88);   // leaf, dried
    pal(g.m, 4, 112, 126, 74);   // stalk
    pal(g.m, 5, 236, 230, 204);  // flowers
    pal(g.m, 6, 214, 206, 172);  // flowers, shaded
    Rng r{hash(0xBEA6u, uint32_t(v))};
    const int n = 30 + int(r.next() * 15.99f);
    for (int l = 0; l < n; ++l) {
        const float a = 6.2831853f * r.next(), spread = 0.15f + 0.35f * r.next();
        const float len = T * (0.7f + 0.3f * r.next());
        const uint8_t c = spread > 0.42f ? 3 : r.next() < 0.5f ? 1 : 2;
        for (float t = 0.0f; t <= 1.0f; t += 0.1f) {
            const float out = spread * len * t * (1.0f + 0.8f * t);   // (curving over as it goes)
            const float z = len * (t - 0.35f * t * t * spread / 0.5f);
            g.put(std::cos(a) * out, std::sin(a) * out, std::max(0.0f, z), c, true);
        }
    }
    for (int s = 0; s < v; ++s) {
        const float ox = s ? 0.12f : -0.05f, oy = s ? -0.08f : 0.06f, top = stalk - 0.12f * float(s);
        for (float z = 0.0f; z < top - 0.35f; z += 0.1f) g.put(ox, oy, z, 4);
        for (float z = top - 0.35f; z <= top; z += 0.1f) {
            const float w = 0.14f * std::sqrt(std::max(0.0f, (top - z) / 0.35f));
            for (float x = -w; x <= w + 1e-3f; x += 0.1f)
                for (float y = -w; y <= w + 1e-3f; y += 0.1f)
                    if (x * x + y * y <= w * w + 1e-3f) g.put(ox + x, oy + y, z, r.next() < 0.3f ? 6 : 5);
        }
    }
    return g.m;
}

// KINNIKINNICK: a low mat, one or two voxels deep, its outline a lobed blob; glossy dark leaves, a bronze patch where
// the sun has turned them, and red berries sitting on top
inline VoxModel kinnik(int v) {
    const float R = 0.5f + 0.3f * float(v);
    Grid g(R + 0.1f, 0.3f);
    pal(g.m, 1, 34, 66, 28);    // leaf, dark
    pal(g.m, 2, 50, 88, 36);    // leaf
    pal(g.m, 3, 108, 70, 40);   // bronze
    pal(g.m, 4, 186, 30, 28);   // berry
    Rng r{hash(0x4144Eu, uint32_t(v))};
    const float ph1 = 6.28f * r.next(), ph2 = 6.28f * r.next();
    for (float x = -R; x <= R; x += 0.1f)
        for (float y = -R; y <= R; y += 0.1f) {
            const float a = std::atan2(y, x), d = std::sqrt(x * x + y * y);
            const float edge = R * (0.75f + 0.15f * std::sin(3.0f * a + ph1) + 0.1f * std::sin(5.0f * a + ph2));
            if (d > edge || r.next() < 0.08f) continue;
            const float q = r.next();
            g.put(x, y, 0.0f, q < 0.12f ? 3 : q < 0.6f ? 1 : 2);
            if (d < edge * 0.7f && r.next() < 0.45f) g.put(x, y, 0.1f, r.next() < 0.1f ? 4 : 2);
        }
    return g.m;
}

// SEDGE: 16..26 thin blades from one tuft, rising and arching out, blue-green with paler straw tips
inline VoxModel sedge(int v) {
    const float T = 0.32f + 0.14f * float(v);
    Grid g(0.4f, T + 0.15f);
    pal(g.m, 1, 72, 108, 70);    // blade, blue-green
    pal(g.m, 2, 96, 128, 64);    // blade
    pal(g.m, 3, 148, 146, 92);   // tip
    Rng r{hash(0x5ED6Eu, uint32_t(v))};
    const int n = 16 + int(r.next() * 10.99f);
    for (int b = 0; b < n; ++b) {
        const float a = 6.2831853f * r.next(), spread = 0.1f + 0.5f * r.next(), len = T * (0.75f + 0.25f * r.next());
        const uint8_t c = r.next() < 0.6f ? 1 : 2;
        for (float t = 0.0f; t <= 1.0f; t += 0.08f) {
            const float out = spread * len * t * (1.0f + t);
            const float z = len * (t - 0.4f * t * t * spread);
            g.put(std::cos(a) * out, std::sin(a) * out, std::max(0.0f, z), t > 0.85f ? 3 : c, true);
        }
    }
    return g.m;
}
// PINECONES: 2, 3 or 5 cones strewn within ~0.4 m, each lying on its side along one of eight headings -- the tip a
// voxel, the body two or three long and the scales standing a voxel up off its middle, a dark underside -- in the browns
// of pinegen's hanging cone (generatePinecone)
inline VoxModel cones(int v) {
    Grid g(0.5f, 0.3f);
    static const uint8_t kB[7][3] = {{96, 68, 43}, {102, 73, 47}, {109, 78, 50}, {121, 89, 57}, {127, 94, 61}, {134, 99, 64}, {140, 104, 68}};
    for (int i = 0; i < 7; ++i) pal(g.m, i + 1, kB[i][0], kB[i][1], kB[i][2]);
    pal(g.m, 8, 70, 50, 34);   // the shadowed underside
    Rng r{hash(0xC0E5u, uint32_t(v))};
    const int n = v == 0 ? 2 : v == 1 ? 3 : 5;
    static const int kDir[8][2] = {{1, 0}, {1, 1}, {0, 1}, {-1, 1}, {-1, 0}, {-1, -1}, {0, -1}, {1, -1}};
    for (int c = 0; c < n; ++c) {
        const float a = 6.2831853f * r.next(), d = c == 0 ? 0.0f : 0.15f + 0.25f * r.next();
        const float bx = d * std::cos(a), by = d * std::sin(a);
        const int *dir = kDir[int(r.next() * 7.99f)];
        const int len = 2 + int(r.next() * 1.99f);   // the body, 2..3 voxels, then the tip
        for (int s = 0; s <= len; ++s) {
            const float x = bx + 0.1f * float(dir[0] * s), y = by + 0.1f * float(dir[1] * s);
            const bool tip = s == len;
            g.put(x, y, 0.0f, tip ? 3 : (r.next() < 0.4f ? 8 : uint8_t(1 + int(r.next() * 3.99f))));
            if (!tip && s > 0 && r.next() < 0.8f) g.put(x, y, 0.1f, uint8_t(4 + int(r.next() * 2.99f)));   // the scales up off it
        }
    }
    return g.m;
}
}  // namespace detail

// model i (0..kCount-1): the plant's own grower and its variant
inline VoxModel model(int i) {
    int p = 0, v = i;
    while (p < kPlants - 1 && v >= kVariants[p]) v -= kVariants[p], ++p;
    switch (p) {
    case kFern: return detail::fern(v);
    case kHuckle: return detail::huckle(v);
    case kBeargrass: return detail::beargrass(v);
    case kKinnik: return detail::kinnik(v);
    case kSedge: return detail::sedge(v);
    default: return detail::cones(v);
    }
}
inline int plantOf(int i) {
    int p = 0, v = i;
    while (p < kPlants - 1 && v >= kVariants[p]) v -= kVariants[p], ++p;
    return p;
}

}  // namespace understorygen
}  // namespace v2
