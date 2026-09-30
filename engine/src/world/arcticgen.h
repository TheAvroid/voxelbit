// arcticgen.h -- the Arctic's winter shrubs, grown at load.
//
// (user 2026-09-29: "use the point cloud data" for the Toolik block, which is
//  snow and ice now.) What stands above the snow on the North Slope in winter
// is shrub: diamond-leaf and felt-leaf willow along the water tracks and
// streams, dwarf birch on the tussock flats -- leafless, springy stems from
// one base, red-brown and grey, forking into twigs, with snow caught on their
// upper sides. NEON's point cloud gives each one's place and height
// (tools/lpc2trees --min-h 0.5); these are the models it is planted as, in
// height slots from 0.6 to 3.4 m. Built on desertgen's voxel kit.
#pragma once

#include <cmath>
#include <vector>

#include "world/desertgen.h"

namespace v2 {
namespace arcticgen {

using namespace desertgen;

// The slots' heights, metres: the measured shrubs are mostly 1-1.5 m. The last
// five are MOUNTAIN BIRCH (fjellbjork, Betula pubescens czerepanovii) -- the
// Lyngen valleys' tree line, several crooked white stems from one base,
// leafless in winter -- for the taller crowns Kartverket's surface minus
// ground finds there (2026-09-29, the Jaegervatnet block).
inline constexpr float kShrubH[] = {0.6f, 0.8f, 1.0f, 1.15f, 1.3f, 1.5f, 1.75f, 2.1f, 2.6f, 3.3f,
                                    4.2f, 5.2f, 6.4f, 7.8f, 9.5f};
inline constexpr int kBirchFrom = 10;
inline constexpr int kShrubCount = int(sizeof(kShrubH) / sizeof(kShrubH[0]));

// One stem and its forks, recursively: each fork lighter, shorter and bent up.
template <class Bark>
inline void acStem(DgGrid &g, DgRng &r, DgV3 a, DgV3 dir, float len, float rad, int depth, Bark bark,
                   std::vector<DgV3> *tips) {
    const DgV3 b = a + dir * len;
    dgCapsule(g, a, b, rad, std::max(0.5f, rad * 0.6f), bark);
    if (depth <= 0 || len < 2.5f) {
        tips->push_back(b);
        return;
    }
    const int forks = r.i(2, 3);
    for (int k = 0; k < forks; ++k) {
        const float t = r.r(0.45f, 0.9f);
        const DgV3 p = a + (b - a) * t;
        DgV3 d{dir.x + r.r(-0.6f, 0.6f), dir.y + r.r(-0.6f, 0.6f), dir.z + r.r(0.1f, 0.5f)};
        const float n = std::sqrt(d.x * d.x + d.y * d.y + d.z * d.z);
        d = d * (1.0f / std::max(1e-3f, n));
        acStem(g, r, p, d, len * r.r(0.45f, 0.65f), std::max(0.5f, rad * 0.7f), depth - 1, bark, tips);
    }
}

// WILLOW (variant 0) is taller and more upright; DWARF BIRCH (variant 1) is
// lower, wider and twiggier, its stems darker.
inline VoxModel acShrub(float hM, int variant, uint32_t seed) {
    DgRng r(seed);
    const int H = std::max(5, dgVox(hM));
    const float W = float(H) * (variant ? 0.75f : 0.5f);
    DgGrid g(int(W) + 4, H + 4);
    // WINTER BARK READS DARK in low arctic sun: deep red-brown and grey, the
    // young twigs only a little redder (the first cut was sunlit salmon).
    const uint8_t b0 = variant ? g.pal.add(62, 44, 38, kDgWood) : g.pal.add(84, 50, 42, kDgWood);     // red-brown
    const uint8_t b1 = variant ? g.pal.add(58, 54, 52, kDgWood) : g.pal.add(88, 84, 80, kDgWood);     // grey
    const uint8_t b2 = g.pal.add(98, 56, 44, kDgWood);                                                  // young twig
    const uint8_t sn0 = g.pal.add(236, 240, 246, kDgLeaf), sn1 = g.pal.add(222, 230, 240, kDgLeaf);    // caught snow
    auto bark = [&](int x, int y, int z, float t, float) {
        const float h = dgHashF3(x, y, z, seed);
        return t > 0.7f ? b2 : (h < 0.55f ? b0 : b1);
    };
    std::vector<DgV3> tips;
    const int stems = variant ? r.i(4, 6) : r.i(3, 5);   // open, twiggy -- not a blob
    for (int k = 0; k < stems; ++k) {
        const float a = r.r(0.0f, 6.2832f);
        const float lean = variant ? r.r(0.45f, 0.9f) : r.r(0.15f, 0.5f);
        DgV3 dir{std::cos(a) * lean, std::sin(a) * lean, 1.0f};
        const float n = std::sqrt(dir.x * dir.x + dir.y * dir.y + dir.z * dir.z);
        dir = dir * (1.0f / n);
        const DgV3 base{r.r(-0.8f, 0.8f), r.r(-0.8f, 0.8f), 0.0f};
        acStem(g, r, base, dir, float(H) * r.r(0.55f, 0.85f), 0.55f, H > 18 ? 2 : 1, bark, &tips);
    }
    // SNOW CAUGHT ON THE UPPER SIDES: a voxel of snow on some of the stems'
    // uppermost cells (air above), more of it low down where drift builds.
    const std::vector<uint8_t> wood = g.v;
    for (int z = 0; z + 1 < g.Z; ++z)
        for (int y = 0; y < g.Y; ++y)
            for (int x = 0; x < g.X; ++x) {
                if (!wood[g.id(x, y, z)] || wood[g.id(x, y, z + 1)]) continue;
                const float keep = 0.38f - 0.2f * float(z) / float(g.Z);
                if (dgHashF3(x, y, z, seed ^ 0x5A0Eu) < keep)
                    g.put(x, y, z + 1, dgHashF3(x, y, z, seed ^ 0x77u) < 0.5f ? sn0 : sn1);
            }
    return dgFinish(g);
}

// MOUNTAIN BIRCH: two to four crooked stems from one base, leaning out and
// bending back up; white bark with black lenticel marks, going grey-brown in
// the twigs; forks all the way up; snow on the upper sides.
inline VoxModel acBirch(float hM, uint32_t seed) {
    DgRng r(seed);
    const int H = std::max(8, dgVox(hM));
    const float W = float(H) * 0.7f;
    DgGrid g(int(W) + 6, H + 4);
    const uint8_t w0 = g.pal.add(226, 224, 216, kDgWood), w1 = g.pal.add(206, 204, 196, kDgWood);   // white bark
    const uint8_t mk = g.pal.add(48, 44, 42, kDgWood);                                              // the black marks
    const uint8_t tw = g.pal.add(92, 64, 52, kDgWood), tw2 = g.pal.add(70, 56, 50, kDgWood);         // twigs
    const uint8_t sn0 = g.pal.add(236, 240, 246, kDgLeaf), sn1 = g.pal.add(222, 230, 240, kDgLeaf);
    auto bark = [&](int x, int y, int z, float t, float) {
        const float h = dgHashF3(x, y, z, seed);
        if (t > 0.72f) return h < 0.5f ? tw : tw2;
        return h < 0.14f ? mk : (h < 0.6f ? w0 : w1);
    };
    std::vector<DgV3> tips;
    const int stems = r.i(2, 4);
    for (int k = 0; k < stems; ++k) {
        const float a = r.r(0.0f, 6.2832f);
        const float lean = r.r(0.25f, 0.6f);
        // a crooked stem: three segments, each bending back toward upright
        DgV3 p{r.r(-0.6f, 0.6f), r.r(-0.6f, 0.6f), 0.0f};
        DgV3 dir{std::cos(a) * lean, std::sin(a) * lean, 1.0f};
        float rad = std::max(0.7f, float(H) * 0.028f) * (k == 0 ? 1.0f : 0.8f);
        const float len = float(H) * r.r(0.75f, 0.95f) / 3.0f;
        for (int sgm = 0; sgm < 3; ++sgm) {
            const float n = std::sqrt(dir.x * dir.x + dir.y * dir.y + dir.z * dir.z);
            dir = dir * (1.0f / n);
            if (sgm < 2) {
                const DgV3 b = p + dir * len;
                dgCapsule(g, p, b, rad, rad * 0.8f, bark);
                // side branches off this segment
                const int nb = r.i(1, 3);
                for (int q = 0; q < nb; ++q) {
                    const DgV3 at = p + (b - p) * r.r(0.3f, 0.9f);
                    const float ba = r.r(0.0f, 6.2832f);
                    DgV3 bd{std::cos(ba), std::sin(ba), r.r(0.4f, 1.0f)};
                    const float bn = std::sqrt(bd.x * bd.x + bd.y * bd.y + bd.z * bd.z);
                    acStem(g, r, at, bd * (1.0f / bn), len * r.r(0.5f, 0.8f), std::max(0.5f, rad * 0.45f), 2, bark, &tips);
                }
                p = b;
                rad *= 0.8f;
                dir = DgV3{dir.x * 0.5f + r.r(-0.25f, 0.25f), dir.y * 0.5f + r.r(-0.25f, 0.25f), 1.0f};
            } else {
                acStem(g, r, p, dir, len * 1.1f, rad, 3, bark, &tips);   // the crown forks out
            }
        }
    }
    const std::vector<uint8_t> wood = g.v;
    for (int z = 0; z + 1 < g.Z; ++z)
        for (int y = 0; y < g.Y; ++y)
            for (int x = 0; x < g.X; ++x) {
                if (!wood[g.id(x, y, z)] || wood[g.id(x, y, z + 1)]) continue;
                if (dgHashF3(x, y, z, seed ^ 0x5A0Eu) < 0.30f)
                    g.put(x, y, z + 1, dgHashF3(x, y, z, seed ^ 0x77u) < 0.5f ? sn0 : sn1);
            }
    return dgFinish(g);
}

inline VoxModel acGrowShrub(int k, uint32_t seed) {
    if (k >= kBirchFrom) return acBirch(kShrubH[k], seed ^ (uint32_t(k) * 0x9E3779B9u));
    // the low half dwarf birch, the tall half willow; a mix in the middle
    const int variant = (k < 3) ? 1 : (k >= 6 ? 0 : (k & 1));
    return acShrub(kShrubH[k], variant, seed ^ (uint32_t(k) * 0x9E3779B9u));
}

}  // namespace arcticgen
}  // namespace v2
