// ---------------------------------------------------------------------------
// basaltgen.h -- THE OASIS'S ROCK: Kualoa's lava, grown from a seed.
//
// (user 2026-10-25: "add a custom oasis to the desert ... a small lush tropical island spot in the desert ... gather the
//  lidar data from the old v1.7 build to build all the assets. the rocks too")
//
// v1.7's tropics (Kualoa, windward Oahu, 2026-10-01: "I want to see procedurally generated rocks on the shore", a
// photograph of a tide pool in dark pitted lava) grew its shore rock in islandfloorgen.h's ifBasalt -- that function
// and its 18 slots, here on their own (the rest of that floor set, and oakfloorgen.h under it, stay retired; ifBasalt
// needed only their palette helper). Oahu's shore rock is old Ko'olau basalt: near-black to dark brown-grey,
// VESICULAR (pitted with gas holes), breaking along joints into blocky facets, worn round where water works it; a
// SALT crust white on the tops and, at the foot where the water reaches, a band of yellow-orange and green algae.
// Three shapes: 0 a rounded boulder or cobble, 1 an angular column-jointed block, 2 a low LEDGE, wide and flat-topped,
// pocked with basins. Header-only, deterministic in the seed.
// ---------------------------------------------------------------------------
#pragma once

#include <algorithm>
#include <cmath>
#include <vector>

#include "world/pinegen.h"

namespace v2 {
namespace basaltgen {
using namespace ::v2::pinegen;

struct Slot {
    float size;   // height, metres
    float wide;   // footprint across, metres
    int variant;  // 0 boulder, 1 jointed block, 2 ledge
};
// (islandfloorgen's kIfSlots 40..57, the BASALT set, as they were)
inline constexpr Slot kSlots[] = {
    {0.25f, 0.35f, 0}, {0.3f, 0.5f, 0}, {0.4f, 0.6f, 1}, {0.5f, 0.8f, 0}, {0.6f, 0.9f, 1}, {0.7f, 1.2f, 0},
    {0.9f, 1.3f, 1},   {1.0f, 1.6f, 0}, {1.2f, 1.8f, 1}, {1.5f, 2.2f, 0}, {1.8f, 2.4f, 1}, {2.2f, 3.0f, 0},
    {0.5f, 2.8f, 2},   {0.6f, 3.6f, 2}, {0.8f, 4.4f, 2}, {0.4f, 2.0f, 2}, {2.6f, 3.4f, 1}, {0.35f, 0.45f, 1},
};
inline constexpr int kCount = int(sizeof(kSlots) / sizeof(kSlots[0]));

inline float noise3(float x, float y, float z, uint32_t seed) {   // value noise, -1..1
    const int ix = int(std::floor(x)), iy = int(std::floor(y)), iz = int(std::floor(z));
    const float fx = x - float(ix), fy = y - float(iy), fz = z - float(iz);
    auto h = [&](int a, int b, int c) {
        return pgHashF(pgHash(uint32_t(a) * 0x8DA6B343u ^ uint32_t(b) * 0xD8163841u ^ uint32_t(c) * 0xCB1AB31Fu ^ seed)) * 2.0f - 1.0f;
    };
    auto sm = [](float t) { return t * t * (3.0f - 2.0f * t); };
    const float ux = sm(fx), uy = sm(fy), uz = sm(fz);
    auto lx = [&](int b, int c) { return h(ix, b, c) + (h(ix + 1, b, c) - h(ix, b, c)) * ux; };
    const float a0 = lx(iy, iz) + (lx(iy + 1, iz) - lx(iy, iz)) * uy;
    const float a1 = lx(iy, iz + 1) + (lx(iy + 1, iz + 1) - lx(iy, iz + 1)) * uy;
    return a0 + (a1 - a0) * uz;
}

// (the model's z = 0 row IS the ground: the buried part of the stone is already cut off at it)
inline VoxModel grow(int k, uint32_t seed) {
    const Slot &sl = kSlots[size_t(k)];
    PgRng r(seed);
    const int v = sl.variant;
    const float Rx = sl.wide * 5.0f * r.range(0.85f, 1.1f), Ry = sl.wide * 5.0f * r.range(0.65f, 1.0f);
    const float Rz = sl.size * 10.0f;
    const int half = int(std::max(Rx, Ry)) + 3;
    PgGrid g(half, half, int(Rz) + 3);
    PgPal pal;
    const uint8_t b0 = pal.add(PgCol{48, 42, 40}), b1 = pal.add(PgCol{62, 55, 52}), b2 = pal.add(PgCol{78, 70, 66});
    const uint8_t b3 = pal.add(PgCol{36, 31, 30}), wea = pal.add(PgCol{96, 84, 74}), salt = pal.add(PgCol{214, 204, 190});
    const uint8_t algaeO = pal.add(PgCol{182, 140, 64}), algaeO2 = pal.add(PgCol{150, 112, 52});
    g.firstLeaf = uint8_t(pal.c.size() + 1);
    const uint8_t algaeG = pal.add(PgCol{64, 96, 52});
    const float ang = r.range(0.0f, kPgPi);
    const float ca = std::cos(ang), sa = std::sin(ang);
    // the joint planes of a blocky stone: a few cuts at random normals
    struct Cut { PgV3 n; float d; };
    std::vector<Cut> cuts;
    const int nc = v == 1 ? r.irange(5, 8) : v == 2 ? r.irange(2, 4) : r.irange(0, 2);
    for (int c = 0; c < nc; ++c) {
        const float th = r.range(0.0f, 2.0f * kPgPi), el = v == 1 ? r.range(-0.2f, 0.9f) : r.range(0.3f, 1.2f);
        cuts.push_back({PgV3{std::cos(th) * std::cos(el), std::sin(th) * std::cos(el), std::sin(el)}, r.range(0.62f, 0.9f)});
    }
    // how much of the stone's vertical extent is under the sand: the visible height is Rz, so the vertical semi-axis
    // A and centre cz put the top at Rz
    const float sink = v == 2 ? 0.45f : 0.25f;
    const float A = Rz / (2.0f - 2.0f * sink), cz = A * (1.0f - 2.0f * sink);
    const uint32_t ns = seed ^ 0xBA5A17u;
    const int Z = int(Rz) + 2;
    std::vector<uint8_t> solid(size_t(2 * half + 1) * size_t(2 * half + 1) * size_t(Z + 1), 0);
    auto at = [&](int x, int y, int z) -> uint8_t & {
        return solid[(size_t(z) * size_t(2 * half + 1) + size_t(y + half)) * size_t(2 * half + 1) + size_t(x + half)];
    };
    for (int z = 0; z <= Z; ++z)
        for (int y = -half; y <= half; ++y)
            for (int x = -half; x <= half; ++x) {
                // the stone's own frame: rotated about z, centred on its ellipsoid
                const float lx = (float(x) * ca + float(y) * sa) / std::max(1.0f, Rx);
                const float ly = (-float(x) * sa + float(y) * ca) / std::max(1.0f, Ry);
                const float lz = (float(z) + 0.5f - cz) / std::max(1.0f, A);
                float d;
                if (v == 2) {   // a ledge: a superellipse in plan, flat on top
                    d = std::pow(std::pow(std::fabs(lx), 4.0f) + std::pow(std::fabs(ly), 4.0f), 0.25f);
                    d = std::max(d, std::fabs(lz) * 1.15f);
                } else {
                    d = std::sqrt(lx * lx + ly * ly + lz * lz);
                }
                // weathering: lumps at two scales, finer on the small ones
                const float sc = 1.0f / std::max(2.0f, std::min(Rx, Rz) * 0.6f);
                d += 0.16f * noise3(float(x) * sc, float(y) * sc, float(z) * sc, ns) +
                     0.06f * noise3(float(x) * sc * 3.0f, float(y) * sc * 3.0f, float(z) * sc * 3.0f, ns ^ 77u);
                for (const Cut &c : cuts) d = std::max(d, (lx * c.n.x + ly * c.n.y + lz * c.n.z) / c.d);
                if (d <= 1.0f) at(x, y, z) = 1;
            }
    // the ledge's basins: shallow round pockets in its top
    if (v == 2) {
        const int nb = r.irange(2, 5);
        for (int c = 0; c < nb; ++c) {
            const float bx = r.range(-Rx * 0.6f, Rx * 0.6f), by = r.range(-Ry * 0.6f, Ry * 0.6f), br = r.range(2.0f, std::max(2.5f, Rx * 0.3f));
            for (int z = Z; z >= 1; --z)
                for (int y = -half; y <= half; ++y)
                    for (int x = -half; x <= half; ++x) {
                        const float dd = std::sqrt((float(x) - bx) * (float(x) - bx) + (float(y) - by) * (float(y) - by));
                        if (dd > br) continue;
                        const int top = Z - int(1.0f + 2.0f * (1.0f - dd / br));
                        if (z > top) at(x, y, z) = 0;
                    }
        }
    }
    // the base must rest on the ground row: anything solid above an empty column foot is let down
    for (int y = -half; y <= half; ++y)
        for (int x = -half; x <= half; ++x) {
            bool any = false;
            for (int z = 1; z <= Z; ++z) any |= at(x, y, z) != 0;
            if (any) at(x, y, 0) = 1;
        }
    // colour: exposed voxels only matter, so every voxel is coloured by its height and a hash
    for (int z = 0; z <= Z; ++z)
        for (int y = -half; y <= half; ++y)
            for (int x = -half; x <= half; ++x) {
                if (!at(x, y, z)) continue;
                const bool open = z == Z || x == -half || x == half || y == -half || y == half || !at(x + 1, y, z) ||
                                  !at(x - 1, y, z) || !at(x, y + 1, z) || !at(x, y - 1, z) || (z < Z && !at(x, y, z + 1));
                const uint32_t hh = pgHash(uint32_t(x + 1000) * 0x9E3779B1u ^ uint32_t(y + 1000) * 0x85EBCA6Bu ^ uint32_t(z) * 0xC2B2AE35u ^ seed);
                const float u = pgHashF(hh);
                // VESICLES: a surface voxel left out here and there -- the pits
                if (open && z > 0 && u < 0.10f && z < Z - 1) continue;
                const float hz = float(z) / float(std::max(1, Z));
                uint8_t col;
                const float n = noise3(float(x) * 0.25f, float(y) * 0.25f, float(z) * 0.25f, ns ^ 5u);
                if (open && !(z < Z && at(x, y, z + 1)) && u > 0.86f) col = salt;                                 // salt on a top
                else if (hz < 0.28f && open && u < 0.30f) col = u < 0.12f ? algaeO : u < 0.22f ? algaeO2 : algaeG;  // the water line
                else if (n > 0.35f) col = wea;                                                                       // a weathered patch
                else col = u < 0.25f ? b3 : u < 0.55f ? b0 : u < 0.85f ? b1 : b2;
                g.put(x, y, z, col);
            }
    return pgFinish(g, pal);
}

}  // namespace basaltgen
}  // namespace v2
