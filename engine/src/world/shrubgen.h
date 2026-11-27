// ---------------------------------------------------------------------------
// shrubgen.h -- THE MONTANE CHAPARRAL OF THE TAHOE BASIN, GROWN FROM A SEED.
//
// Between the pines on the dry granite round Lake Tahoe and up into the
// Desolation Wilderness the ground is not grass: it is montane chaparral, a
// knee-to-chest-high evergreen scrub of a handful of species that every hiker
// there walks through. This grows six of them as ordinary VoxModels -- the same
// Z-up, 10 cm, palette-indexed grids the .vox loader returns -- in TWENTY-FOUR
// slots (kSgSlots):
//
//     std::vector<VoxModel> generateSierraShrubs(uint32_t seed);  // exactly kSgShrubCount, slot order
//     bool shrubGenSelfCheck(const VoxModel &, std::string *why);
//
// GPU-free, header-only, stdlib only, deterministic in `seed`. The conventions
// are pinegen.h's, copied rather than shared (every name here is Sg-prefixed
// and lives in v2::shrubgen, so the two headers can sit in one translation
// unit); tests/shrubgen_probe.cpp checks the contract over 21 seeds and draws
// the set.
//
// THE SPECIES, AND WHAT EACH HAS TO READ AS AT TEN CENTIMETRES A VOXEL
//   GREENLEAF MANZANITA  Arctostaphylos patula. A rounded mound 0.8-1.8 m tall
//               and wider than tall, from a knobby basal BURL. Several crooked,
//               twisting stems of smooth, glossy mahogany bark -- the thing a
//               manzanita is known by -- with a grey dead one or two among them;
//               stiff bright yellow-green leaves held upright in dense clusters
//               at the branch ENDS only, so the crown is a shell and the red
//               stems show inside it. Some slots carry the pink urn flowers.
//   PINEMAT MANZANITA    A. nevadensis. A prostrate mat 0.2-0.45 m tall and up
//               to 2.5 m across: red-brown stems trail over the ground from one
//               root (and root again where they touch it), their ends turning
//               up, under a dense cover of small dark-green leaves.
//   HUCKLEBERRY OAK      Quercus vacciniifolia. A dense, low, spreading mound
//               of many fine grey-brown twigs and small dull grey-green leaves,
//               leafy right through; the densest thing in the set.
//   BUSH CHINQUAPIN      Chrysolepis sempervirens. A rounded, dense shrub,
//               leaves dark olive on top and GOLDEN beneath -- so the underside
//               and the lower silhouette fleck gold -- with clusters of spiny
//               golden-brown burs out on the crown.
//   MOUNTAIN WHITETHORN  Ceanothus cordulatus. Flat-topped and spreading; a
//               rigid, intricately branched frame of PALE whitish-grey stems
//               ending in spines, only thinly clothed in small pale blue-green
//               leaves, so the frame is what you see. One slot is in its white
//               flower.
//   RED MOUNTAIN HEATHER Phyllodoce breweri. A low mat 0.12-0.35 m of short
//               upright shoots packed with needle-like dark green leaves, tipped
//               with clusters of rose-pink bells -- on the wet ledges and lake
//               shores of the high country.
//
// HOW THEY ARE GROWN. The woody ones are SPACE COLONISATION (Runions et al.
// 2007): attraction points are scattered in the shrub's envelope -- a SHELL for
// the manzanita, whose leaves are only at the ends, the whole volume for the
// oak -- and the stems grow toward them from a few main stems pre-grown out of
// the base, branching wherever two groups of points pull apart. That gives the
// thing a hand-written branching rule never does: stems that fill the shape
// without crossing, forking where the crown needs them. Stem radius is the
// pipe model (radius ~ sqrt of the tips it feeds), so the main stems are thick
// low down and every twig is one voxel. The mats are the same growth confined
// to the ground plane, with leaves stacked on the stems.
//
// WHAT THE ENGINE RELIES ON, AND HOW EACH IS GUARANTEED
//   * NOTHING FLOATS: after growing, a 26-connected flood from the z=0 layer
//     keeps what it reaches and deletes the rest (sgFinish, as pgFinish).
//   * THE z=0 LAYER IS WOOD ONLY -- burl, root crown, trailing stems -- never a
//     leaf, flower or bur; sgFinish strips anything else there before the flood.
//   * THE BASE IS CENTRED, AND THE CROP SYMMETRIC ABOUT IT, so every width is
//     ODD and the scatter can stand a model at (x - sx/2, z - sy/2). A mat's
//     trailing stems lie on z=0 and could pull the base's centroid off centre;
//     sgFinish lifts the outermost ones on the heavy side to z=1 until it
//     sits within a small fraction of a voxel budget (see sgBalanceBase).
//   * COLOURS BY ROLE, AND THE PALETTE ORDER IS THE ROLE. Every model's palette
//     is laid out in three bands, and the self-check enforces it, so "which
//     voxels are wood" is a checked property rather than a guess:
//         WOOD     first    never green: g + 5 <= max(r, b)
//         LEAVES   next     green-dominant: g >= max(r, b) + 8
//         ACCENTS  last     flowers, burs, golden undersides: never green
//                           (g + 5 <= max(r, b)), and chromatic except the
//                           whitethorn's white flowers, which are white
//     The margins are voxelworld.h's classifier (c[1] > c[0] && c[1] > c[2])
//     with room either side, so a palette match cannot flip a colour's class.
//   * AT MOST 12 COLOURS A MODEL, and each model carries its own table. They
//     are the plants' own colours, chosen new for this set, not borrowed.
//   * WOOD WINS: a leaf write never overwrites anything, an accent write only a
//     leaf, a wood write everything -- so stems run unbroken through the
//     foliage and a flower is never painted onto a stem.
//
// MEASURED (tests/shrubgen_probe.cpp, g++ -O2, one thread): all twenty-four in
// ~7.5 ms; 23 voxels (the smallest heather) to ~2,000 (the largest manzanita
// and chinquapin); 5-12 colours a model; the contract holds over 25 seeds.
// ---------------------------------------------------------------------------
#pragma once

#include "voxel/vox.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <cstdlib>
#include <string>
#include <vector>

namespace v2 {

namespace shrubgen {

enum SgSpecies : int {
    kSgGreenleafManzanita = 0,
    kSgPinematManzanita = 1,
    kSgHuckleberryOak = 2,
    kSgBushChinquapin = 3,
    kSgWhitethorn = 4,
    kSgRedHeather = 5
};
inline constexpr int kSgShrubCount = 24;

inline constexpr float kSgPi = 3.14159265358979f;

// -- small vector ------------------------------------------------------------
struct SgV3 {
    float x = 0, y = 0, z = 0;
};
inline SgV3 operator+(SgV3 a, SgV3 b) { return {a.x + b.x, a.y + b.y, a.z + b.z}; }
inline SgV3 operator-(SgV3 a, SgV3 b) { return {a.x - b.x, a.y - b.y, a.z - b.z}; }
inline SgV3 operator*(SgV3 a, float s) { return {a.x * s, a.y * s, a.z * s}; }
inline float sgDot(SgV3 a, SgV3 b) { return a.x * b.x + a.y * b.y + a.z * b.z; }
inline float sgLen(SgV3 a) { return std::sqrt(sgDot(a, a)); }
inline SgV3 sgNorm(SgV3 a) {
    const float l = sgLen(a);
    return l > 1e-6f ? a * (1.0f / l) : SgV3{0, 0, 1};
}
inline SgV3 sgCross(SgV3 a, SgV3 b) { return {a.y * b.z - a.z * b.y, a.z * b.x - a.x * b.z, a.x * b.y - a.y * b.x}; }

// -- hashing, rng, noise -------------------------------------------------------
inline uint32_t sgHash(uint32_t a) {  // lowbias32
    a ^= a >> 16;
    a *= 0x7feb352du;
    a ^= a >> 15;
    a *= 0x846ca68bu;
    a ^= a >> 16;
    return a;
}
inline uint32_t sgHash3(int x, int y, int z, uint32_t s) {
    return sgHash(uint32_t(x) * 0x8da6b343u ^
                  sgHash(uint32_t(y) * 0xd8163841u ^ sgHash(uint32_t(z) * 0xcb1ab31fu ^ s)));
}
inline float sgHashF(uint32_t h) { return float(h >> 8) * (1.0f / 16777216.0f); }
inline float sgHashF3(int x, int y, int z, uint32_t s) { return sgHashF(sgHash3(x, y, z, s)); }

struct SgRng {
    uint64_t s;
    explicit SgRng(uint64_t seed) : s(seed * 0x9E3779B97F4A7C15ull + 0x2545F4914F6CDD1Dull) {}
    uint32_t next() {
        uint64_t z = (s += 0x9E3779B97F4A7C15ull);
        z = (z ^ (z >> 30)) * 0xBF58476D1CE4E5B9ull;
        z = (z ^ (z >> 27)) * 0x94D049BB133111EBull;
        return uint32_t((z ^ (z >> 31)) >> 32);
    }
    float f() { return sgHashF(next()); }
    float range(float a, float b) { return a + (b - a) * f(); }
    int irange(int a, int b) { return a + int(next() % uint32_t(b - a + 1)); }  // inclusive
};

// 3D value noise in [0,1], smooth-stepped trilinear.
inline float sgNoise3(float x, float y, float z, uint32_t s) {
    const float fx0 = std::floor(x), fy0 = std::floor(y), fz0 = std::floor(z);
    const int xi = int(fx0), yi = int(fy0), zi = int(fz0);
    float fx = x - fx0, fy = y - fy0, fz = z - fz0;
    fx = fx * fx * (3 - 2 * fx);
    fy = fy * fy * (3 - 2 * fy);
    fz = fz * fz * (3 - 2 * fz);
    auto L = [&](int a, int b, int c) { return sgHashF(sgHash3(xi + a, yi + b, zi + c, s)); };
    const float x00 = L(0, 0, 0) + (L(1, 0, 0) - L(0, 0, 0)) * fx;
    const float x10 = L(0, 1, 0) + (L(1, 1, 0) - L(0, 1, 0)) * fx;
    const float x01 = L(0, 0, 1) + (L(1, 0, 1) - L(0, 0, 1)) * fx;
    const float x11 = L(0, 1, 1) + (L(1, 1, 1) - L(0, 1, 1)) * fx;
    const float y0 = x00 + (x10 - x00) * fy, y1 = x01 + (x11 - x01) * fy;
    return y0 + (y1 - y0) * fz;
}

// -- colours -------------------------------------------------------------------
// Each checked against its band's margin in the comment beside it:
// wood/accent need g + 5 <= max(r, b), leaves g >= max(r, b) + 8.
struct SgCol {
    uint8_t r, g, b;
};
// GREENLEAF MANZANITA: smooth mahogany bark, its sunlit gloss, the dark in the
// crooks, the burl, and the silver-grey of a dead stem.
inline constexpr SgCol kSgMzBark{124, 40, 30};    // 45 <= 124
inline constexpr SgCol kSgMzGloss{164, 68, 46};   // 73 <= 164
inline constexpr SgCol kSgMzDark{82, 30, 26};     // 35 <= 82
inline constexpr SgCol kSgMzBurl{98, 56, 42};     // 61 <= 98
inline constexpr SgCol kSgMzDead{142, 134, 132};  // 139 <= 142
inline constexpr SgCol kSgMzDead2{104, 96, 98};   // 101 <= 104
// ...its leaves, bright yellow-green and a little glaucous, dark to light.
inline constexpr SgCol kSgMzLeaf0{88, 122, 46};   // 122 >= 96
inline constexpr SgCol kSgMzLeaf1{112, 146, 58};  // 146 >= 120
inline constexpr SgCol kSgMzLeaf2{136, 166, 70};  // 166 >= 144
inline constexpr SgCol kSgMzLeaf3{160, 186, 90};  // 186 >= 168
// ...and the urn flowers: A. patula's are pink, the buds deeper.
inline constexpr SgCol kSgMzFlower{228, 146, 170};  // 151 <= 228; chroma 82 > 76
inline constexpr SgCol kSgMzBud{196, 96, 128};      // 101 <= 196
// PINEMAT MANZANITA: the same red bark, a little browner; small dark leaves.
inline constexpr SgCol kSgPmBark{112, 42, 32};
inline constexpr SgCol kSgPmGloss{146, 62, 42};
inline constexpr SgCol kSgPmDark{78, 34, 28};
inline constexpr SgCol kSgPmLeaf0{42, 72, 36};   // 72 >= 50
inline constexpr SgCol kSgPmLeaf1{56, 88, 44};   // 88 >= 64
inline constexpr SgCol kSgPmLeaf2{70, 104, 52};  // 104 >= 78
inline constexpr SgCol kSgPmLeaf3{88, 120, 62};  // 120 >= 96
// HUCKLEBERRY OAK: grey-brown twigs; small dull grey-green leaves.
inline constexpr SgCol kSgOkTwig0{92, 80, 76};     // 85 <= 92
inline constexpr SgCol kSgOkTwig1{118, 104, 96};   // 109 <= 118
inline constexpr SgCol kSgOkTwig2{142, 128, 122};  // 133 <= 142
inline constexpr SgCol kSgOkLeaf0{72, 88, 64};     // 88 >= 80
inline constexpr SgCol kSgOkLeaf1{90, 106, 80};    // 106 >= 98
inline constexpr SgCol kSgOkLeaf2{108, 124, 96};   // 124 >= 116
inline constexpr SgCol kSgOkLeaf3{128, 142, 112};  // 142 >= 136
// BUSH CHINQUAPIN: smooth grey-brown bark; dark olive leaves; the golden
// scurf of their undersides; the burs.
inline constexpr SgCol kSgChBark0{86, 68, 58};    // 73 <= 86
inline constexpr SgCol kSgChBark1{112, 86, 70};   // 91 <= 112
inline constexpr SgCol kSgChBark2{134, 108, 90};  // 113 <= 134
inline constexpr SgCol kSgChLeaf0{52, 72, 30};    // 72 >= 60
inline constexpr SgCol kSgChLeaf1{66, 88, 36};    // 88 >= 74
inline constexpr SgCol kSgChLeaf2{82, 104, 44};   // 104 >= 90
inline constexpr SgCol kSgChLeaf3{98, 118, 54};   // 118 >= 106
inline constexpr SgCol kSgChGold{210, 172, 70};   // 177 <= 210; chroma 140 > 70
inline constexpr SgCol kSgChGold2{180, 140, 54};  // 145 <= 180
inline constexpr SgCol kSgChBur{152, 104, 42};    // 109 <= 152
inline constexpr SgCol kSgChBur2{118, 78, 34};    // 83 <= 118
// MOUNTAIN WHITETHORN: chalky whitish-grey stems, greyer and darker at the
// base; pale blue-green leaves; white flowers (white, so NOT chromatic).
inline constexpr SgCol kSgWtStem0{206, 204, 210};  // 209 <= 210
inline constexpr SgCol kSgWtStem1{178, 175, 184};  // 180 <= 184
inline constexpr SgCol kSgWtStem2{146, 140, 150};  // 145 <= 150
inline constexpr SgCol kSgWtStem3{112, 104, 110};  // 109 <= 112
inline constexpr SgCol kSgWtLeaf0{100, 132, 116};  // 132 >= 124
inline constexpr SgCol kSgWtLeaf1{120, 152, 136};  // 152 >= 144
inline constexpr SgCol kSgWtLeaf2{140, 170, 156};  // 170 >= 164
inline constexpr SgCol kSgWtFlower{244, 242, 250}; // 247 <= 250
inline constexpr SgCol kSgWtFlower2{236, 228, 222};// 233 <= 236
// RED MOUNTAIN HEATHER: red-brown creeping stems; dark needle leaves; the
// rose-pink to magenta bells.
inline constexpr SgCol kSgHtStem0{118, 62, 44};
inline constexpr SgCol kSgHtStem1{86, 46, 36};
inline constexpr SgCol kSgHtLeaf0{34, 70, 38};   // 70 >= 46
inline constexpr SgCol kSgHtLeaf1{46, 88, 46};   // 88 >= 54
inline constexpr SgCol kSgHtLeaf2{60, 104, 54};  // 104 >= 68
inline constexpr SgCol kSgHtBell0{214, 64, 142};   // 69 <= 214
inline constexpr SgCol kSgHtBell1{234, 110, 174};  // 115 <= 234
inline constexpr SgCol kSgHtBell2{168, 36, 104};   // 41 <= 168

// Wood colours are added first, leaves next, accents last; the grid's
// firstLeaf and firstAccent split them.
struct SgPal {
    std::vector<std::array<uint8_t, 3>> c;
    uint8_t add(SgCol k) {
        c.push_back({k.r, k.g, k.b});
        return uint8_t(c.size());
    }
    uint8_t next() const { return uint8_t(c.size() + 1); }
};

// -- the working grid ----------------------------------------------------------
// Coordinates handed to put() are RELATIVE to the base: x,y centred on it, z = 0
// at the ground. Anything outside the box is dropped, so the box IS the slot's
// size limit.
struct SgGrid {
    int nx, ny, nz, cx, cy;
    uint8_t firstLeaf = 255, firstAccent = 255;
    std::vector<uint8_t> v;
    SgGrid(int halfX, int halfY, int height)
        : nx(2 * halfX + 1), ny(2 * halfY + 1), nz(height), cx(halfX), cy(halfY),
          v(size_t(nx) * ny * nz, 0) {}
    size_t idx(int gx, int gy, int gz) const { return size_t(gx) + size_t(gy) * nx + size_t(gz) * nx * ny; }
    bool in(int x, int y, int z) const {
        const int gx = x + cx, gy = y + cy;
        return gx >= 0 && gy >= 0 && z >= 0 && gx < nx && gy < ny && z < nz;
    }
    uint8_t get(int x, int y, int z) const { return in(x, y, z) ? v[idx(x + cx, y + cy, z)] : 0; }
    bool wood(uint8_t c) const { return c && c < firstLeaf; }
    bool leaf(uint8_t c) const { return c >= firstLeaf && c < firstAccent; }
    bool accent(uint8_t c) const { return c >= firstAccent; }
    // WOOD WINS: wood overwrites anything, an accent only air or a leaf, a
    // leaf only air.
    void put(int x, int y, int z, uint8_t c) {
        if (!c || !in(x, y, z)) return;
        uint8_t &d = v[idx(x + cx, y + cy, z)];
        if (wood(c)) d = c;
        else if (accent(c)) {
            if (!d || leaf(d)) d = c;
        } else if (!d) {
            d = c;
        }
    }
    void set(int x, int y, int z, uint8_t c) {  // unconditional
        if (in(x, y, z)) v[idx(x + cx, y + cy, z)] = c;
    }
    void putf(SgV3 p, uint8_t c) { put(int(std::lround(p.x)), int(std::lround(p.y)), int(std::lround(p.z)), c); }
};

// A 26-connected polyline: steps of <= 0.5 voxel on every axis.
template <class F>
inline void sgLine(SgV3 a, SgV3 b, F &&plot) {
    const SgV3 d = b - a;
    const float m = std::max({std::fabs(d.x), std::fabs(d.y), std::fabs(d.z)});
    const int n = int(std::ceil(m * 2.0f)) + 1;
    for (int i = 0; i <= n; ++i) {
        const SgV3 p = a + d * (float(i) / float(n));
        plot(int(std::lround(p.x)), int(std::lround(p.y)), int(std::lround(p.z)), float(i) / float(n));
    }
}

// Tapered capsule a->b, radius ra->rb (+0.35 so r=0 is still the line itself).
template <class C>
inline void sgLimb(SgGrid &g, SgV3 a, SgV3 b, float ra, float rb, C &&colour) {
    sgLine(a, b, [&](int x, int y, int z, float) { g.put(x, y, z, colour(x, y, z)); });
    if (std::max(ra, rb) < 0.5f) return;  // a one-voxel line: done
    const float rm = std::max(ra, rb) + 1.0f;
    const int x0 = int(std::floor(std::min(a.x, b.x) - rm)), x1 = int(std::ceil(std::max(a.x, b.x) + rm));
    const int y0 = int(std::floor(std::min(a.y, b.y) - rm)), y1 = int(std::ceil(std::max(a.y, b.y) + rm));
    const int z0 = int(std::floor(std::min(a.z, b.z) - rm)), z1 = int(std::ceil(std::max(a.z, b.z) + rm));
    const SgV3 ab = b - a;
    const float l2 = std::max(1e-6f, sgDot(ab, ab));
    for (int z = z0; z <= z1; ++z)
        for (int y = y0; y <= y1; ++y)
            for (int x = x0; x <= x1; ++x) {
                const SgV3 p{float(x), float(y), float(z)};
                const float t = std::clamp(sgDot(p - a, ab) / l2, 0.0f, 1.0f);
                const SgV3 dd = p - (a + ab * t);
                const float r = ra + (rb - ra) * t + 0.35f;
                if (sgDot(dd, dd) <= r * r) g.put(x, y, z, colour(x, y, z));
            }
}

// -- THE BASE STAYS ON THE CENTRE ---------------------------------------------
// The scatter stands a model by its box, so the z=0 footprint has to sit on the
// box's centre. A burl does by construction; a MAT's trailing stems lie on the
// ground all the way out and a few long ones on one side pull the footprint's
// centroid over. Rather than forbid a mat its stems, the outermost ground
// voxels on the heavy side are lifted to z=1 -- a stem arching a hand's width
// over a stone -- one at a time until the centroid is within 40% of the
// self-check's tolerance. Lifting keeps them 26-connected to the voxels they
// came from, and the burl (within 2 voxels of the centre) is never touched.
inline void sgBalanceBase(SgGrid &g) {
    const float tolX = 0.4f * std::max(1.0f, 0.1f * float(g.nx));
    const float tolY = 0.4f * std::max(1.0f, 0.1f * float(g.ny));
    for (int guard = 0; guard < 4096; ++guard) {
        double sx = 0, sy = 0;
        long n = 0;
        for (int y = 0; y < g.ny; ++y)
            for (int x = 0; x < g.nx; ++x)
                if (g.v[g.idx(x, y, 0)]) sx += x - g.cx, sy += y - g.cy, ++n;
        if (!n) return;
        const float mx = float(sx / double(n)), my = float(sy / double(n));
        if (std::fabs(mx) <= tolX && std::fabs(my) <= tolY) return;
        int bx = -1, by = -1;
        float best = 0.0f;
        for (int y = 0; y < g.ny; ++y)
            for (int x = 0; x < g.nx; ++x) {
                if (!g.v[g.idx(x, y, 0)]) continue;
                const int dx = x - g.cx, dy = y - g.cy;
                if (dx * dx + dy * dy <= 4) continue;
                const float s = float(dx) * mx + float(dy) * my;
                if (s > best) best = s, bx = x, by = y;
            }
        if (bx < 0) return;
        uint8_t &c0 = g.v[g.idx(bx, by, 0)];
        if (g.nz > 1) g.v[g.idx(bx, by, 1)] = c0;  // wood wins over what was there
        c0 = 0;
    }
}

// Strip everything but wood off z=0, centre the base, keep the 26-connected
// component(s) reached from z=0, crop symmetric about the base, emit.
inline VoxModel sgFinish(SgGrid &g, const SgPal &pal) {
    const int nx = g.nx, ny = g.ny, nz = g.nz;
    for (int y = 0; y < ny; ++y)
        for (int x = 0; x < nx; ++x) {
            uint8_t &c = g.v[g.idx(x, y, 0)];
            if (c && !g.wood(c)) c = 0;
        }
    sgBalanceBase(g);
    std::vector<uint32_t> stack;
    stack.reserve(1 << 12);
    for (int y = 0; y < ny; ++y)
        for (int x = 0; x < nx; ++x) {
            const size_t i = g.idx(x, y, 0);
            if (g.v[i]) {
                g.v[i] |= 0x80;
                stack.push_back(uint32_t(i));
            }
        }
    const size_t sxy = size_t(nx) * ny;
    while (!stack.empty()) {
        const uint32_t i = stack.back();
        stack.pop_back();
        const int z = int(i / sxy), y = int((i % sxy) / nx), x = int(i % nx);
        for (int dz = -1; dz <= 1; ++dz) {
            const int zz = z + dz;
            if (zz < 0 || zz >= nz) continue;
            for (int dy = -1; dy <= 1; ++dy) {
                const int yy = y + dy;
                if (yy < 0 || yy >= ny) continue;
                for (int dx = -1; dx <= 1; ++dx) {
                    const int xx = x + dx;
                    if (xx < 0 || xx >= nx) continue;
                    const size_t j = g.idx(xx, yy, zz);
                    const uint8_t c = g.v[j];
                    if (c && !(c & 0x80)) {
                        g.v[j] = uint8_t(c | 0x80);
                        stack.push_back(uint32_t(j));
                    }
                }
            }
        }
    }
    int mnx = nx, mxx = -1, mny = ny, mxy = -1, mxz = -1;
    for (int z = 0; z < nz; ++z)
        for (int y = 0; y < ny; ++y)
            for (int x = 0; x < nx; ++x) {
                uint8_t &c = g.v[g.idx(x, y, z)];
                if (!(c & 0x80)) {
                    c = 0;
                    continue;
                }
                c &= 0x7f;
                mnx = std::min(mnx, x), mxx = std::max(mxx, x);
                mny = std::min(mny, y), mxy = std::max(mxy, y);
                mxz = std::max(mxz, z);
            }
    VoxModel m;
    for (size_t i = 0; i < pal.c.size() && i < 255; ++i)
        m.pal[i] = {pal.c[i][0], pal.c[i][1], pal.c[i][2], 255};
    if (mxx < 0) {  // cannot happen for a grown shrub (the base is always there)
        m.sx = m.sy = m.sz = 1;
        m.m.assign(1, 1);
        return m;
    }
    const int hx = std::max(g.cx - mnx, mxx - g.cx), hy = std::max(g.cy - mny, mxy - g.cy);
    m.sx = 2 * hx + 1;
    m.sy = 2 * hy + 1;
    m.sz = mxz + 1;
    m.m.assign(size_t(m.sx) * m.sy * m.sz, 0);
    for (int z = 0; z < m.sz; ++z)
        for (int y = 0; y < m.sy; ++y)
            for (int x = 0; x < m.sx; ++x)
                m.m[size_t(x) + size_t(y) * m.sx + size_t(z) * m.sx * m.sy] =
                    g.v[g.idx(x + g.cx - hx, y + g.cy - hy, z)];
    return m;
}

// ============================================================================
// THE ENVELOPE -- the shape the crown fills
// ============================================================================
// A superellipsoid split at zc: the part above has its own half-height and
// exponent (a big ezUp flattens the top -- the whitethorn), the part below its
// own (a shallow `down` lifts the crown's underside off the ground). val() <= 1
// is inside; inside(p, s) tests the envelope scaled by s about (0, 0, zc), so a
// SHELL of relative thickness t is inside(p, 1) && !inside(p, 1 - t).
struct SgEnv {
    float rx = 1, ry = 1, zc = 0, up = 1, down = 1, ex = 2, ezUp = 2, ezDown = 2, zMin = 0;
    float val(SgV3 p) const {
        const float q = p.x * p.x / (rx * rx) + p.y * p.y / (ry * ry);
        const float dz = p.z - zc;
        const float hz = dz > 0 ? up : down;
        return std::pow(q, ex * 0.5f) + std::pow(std::fabs(dz) / std::max(0.2f, hz), dz > 0 ? ezUp : ezDown);
    }
    bool inside(SgV3 p, float s = 1.0f) const {
        const SgV3 c{0, 0, zc};
        return val(c + (p - c) * (1.0f / s)) <= 1.0f;
    }
    float q(SgV3 p) const { return p.x * p.x / (rx * rx) + p.y * p.y / (ry * ry); }
};

// Attraction points, uniformly `dens` per cubic voxel over the envelope's box,
// kept where they fall in the shell (shell >= 1: the whole volume) and pass
// `keep`.
template <class F>
inline std::vector<SgV3> sgAttractors(SgRng &r, const SgEnv &e, float shell, float dens, F &&keep) {
    const float zTop = e.zc + e.up;
    const float vol = 4.0f * e.rx * e.ry * std::max(1.0f, zTop - e.zMin);
    const int tries = int(vol * dens);
    std::vector<SgV3> a;
    a.reserve(size_t(tries / 2 + 1));
    for (int i = 0; i < tries; ++i) {
        const SgV3 p{r.range(-e.rx, e.rx), r.range(-e.ry, e.ry), r.range(e.zMin, zTop)};
        if (!e.inside(p)) continue;
        if (shell < 1.0f && e.inside(p, 1.0f - shell)) continue;
        if (!keep(p)) continue;
        a.push_back(p);
    }
    return a;
}

// ============================================================================
// SPACE COLONISATION
// ============================================================================
struct SgNode {
    SgV3 p;
    int parent = -1;
    int depth = 0;
    int kids = 0;
    int tips = 0;   // twig ends this node feeds (the pipe model)
    int stem = 0;   // which main stem it belongs to
    float r = 0;
};

struct SgGrow {
    float step = 1.1f, influence = 5.0f, kill = 1.6f;
    int iters = 120;
    SgV3 bias{};         // added to every step: phototropism up, gravity down
    float wiggle = 0.3f; // the smooth crook in every stem (a noise field)
    float jitter = 0.1f; // and a per-step one
    float stiff = 0.25f; // how much a node keeps its parent's heading
    float zLo = 0, zHi = 1e9f;
    uint32_t noise = 0;
};

// Grows `nodes` toward `attr` in place. The classic cost is attractors x nodes
// per round; this keeps each attractor's nearest node and compares it only with
// the nodes added since, which is the same answer (nodes are never removed) at
// attractors x total nodes over the whole run.
inline void sgColonize(std::vector<SgNode> &nodes, const std::vector<SgV3> &attr, const SgGrow &gp, SgRng &r) {
    const size_t na = attr.size();
    std::vector<int> nearI(na, -1);
    std::vector<float> nearD(na, 1e30f);
    std::vector<uint8_t> alive(na, 1);
    std::vector<SgV3> sum;
    std::vector<int> cnt;
    size_t fresh = 0;
    const float k2 = gp.kill * gp.kill, i2 = gp.influence * gp.influence;
    for (int it = 0; it < gp.iters; ++it) {
        const size_t nn = nodes.size();
        for (size_t a = 0; a < na; ++a) {
            if (!alive[a]) continue;
            for (size_t j = fresh; j < nn; ++j) {
                const SgV3 d = attr[a] - nodes[j].p;
                const float d2 = sgDot(d, d);
                if (d2 < nearD[a]) nearD[a] = d2, nearI[a] = int(j);
            }
            if (nearD[a] < k2) alive[a] = 0;
        }
        fresh = nn;
        sum.assign(nn, SgV3{});
        cnt.assign(nn, 0);
        for (size_t a = 0; a < na; ++a)
            if (alive[a] && nearI[a] >= 0 && nearD[a] < i2) {
                const int j = nearI[a];
                sum[size_t(j)] = sum[size_t(j)] + sgNorm(attr[a] - nodes[size_t(j)].p);
                ++cnt[size_t(j)];
            }
        bool grew = false;
        for (size_t i = 0; i < nn; ++i) {
            if (!cnt[i]) continue;
            const SgNode &n = nodes[i];
            SgV3 d = sgNorm(sum[i]);
            if (n.parent >= 0 && gp.stiff > 0.0f)
                d = sgNorm(d * (1.0f - gp.stiff) + sgNorm(n.p - nodes[size_t(n.parent)].p) * gp.stiff);
            const SgV3 w{sgNoise3(n.p.x * 0.28f, n.p.y * 0.28f, n.p.z * 0.28f, gp.noise) - 0.5f,
                         sgNoise3(n.p.x * 0.28f, n.p.y * 0.28f, n.p.z * 0.28f, gp.noise ^ 0x51edu) - 0.5f,
                         sgNoise3(n.p.x * 0.28f, n.p.y * 0.28f, n.p.z * 0.28f, gp.noise ^ 0xa3c1u) - 0.5f};
            const SgV3 j{r.range(-gp.jitter, gp.jitter), r.range(-gp.jitter, gp.jitter), r.range(-gp.jitter, gp.jitter)};
            d = sgNorm(d + gp.bias + w * (2.0f * gp.wiggle) + j);
            SgV3 q = n.p + d * gp.step;
            q.z = std::clamp(q.z, gp.zLo, gp.zHi);
            if (sgLen(q - n.p) < 0.35f) continue;
            SgNode c;
            c.p = q, c.parent = int(i), c.depth = n.depth + 1, c.stem = n.stem;
            nodes.push_back(c);
            ++nodes[i].kids;
            grew = true;
        }
        if (!grew) break;
    }
}

// Pipe model: a node's radius grows with the square root of the twig ends it
// feeds. Children always come after their parent in `nodes`.
inline void sgPipe(std::vector<SgNode> &nodes, float rTip, float rMax) {
    for (SgNode &n : nodes) n.tips = 0;
    for (size_t k = nodes.size(); k-- > 0;) {
        SgNode &n = nodes[k];
        if (!n.kids) n.tips += 1;
        if (n.parent >= 0) nodes[size_t(n.parent)].tips += n.tips;
    }
    for (SgNode &n : nodes) n.r = std::min(rMax, rTip * std::sqrt(float(n.tips)));
}

// One main stem out of the base: a crooked walk that starts at `from` along
// azimuth `az`, elevation `el`, and wanders by `crook` radians a step. Stops
// at `len` voxels or where it would leave the envelope scaled by `stay`.
inline void sgMainStem(std::vector<SgNode> &nodes, SgRng &r, SgV3 from, float az, float el, float len, float crook,
                       int stem, const SgEnv &e, float stay, float zLo, int parent = -1) {
    SgV3 p = from;
    int prev = parent;
    SgNode n0;
    n0.p = p, n0.parent = prev, n0.depth = prev >= 0 ? nodes[size_t(prev)].depth + 1 : 0, n0.stem = stem;
    if (prev >= 0) ++nodes[size_t(prev)].kids;
    nodes.push_back(n0);
    prev = int(nodes.size() - 1);
    for (float s = 1.0f; s <= len; s += 1.0f) {
        az += r.range(-crook, crook);
        el = std::clamp(el + r.range(-crook, crook) * 0.7f, -0.2f, 1.45f);
        const SgV3 d{std::cos(az) * std::cos(el), std::sin(az) * std::cos(el), std::sin(el)};
        SgV3 q = p + d;
        q.z = std::max(q.z, zLo);
        if (!e.inside(q, stay) && s > 2.0f) break;
        SgNode n;
        n.p = q, n.parent = prev, n.depth = nodes[size_t(prev)].depth + 1, n.stem = stem;
        ++nodes[size_t(prev)].kids;
        nodes.push_back(n);
        prev = int(nodes.size() - 1);
        p = q;
    }
}

// A knobby dome of wood at the foot: the manzanita's burl, the root crown of
// the rest. The centre column is always solid.
inline void sgBurl(SgGrid &g, float rb, int h, uint8_t c, uint8_t c2, uint32_t s) {
    const int ri = int(std::ceil(rb)) + 1;
    for (int z = 0; z <= h; ++z) {
        const float rz = rb * (1.0f - 0.35f * float(z) / float(std::max(1, h)));
        for (int dy = -ri; dy <= ri; ++dy)
            for (int dx = -ri; dx <= ri; ++dx) {
                const float d = std::sqrt(float(dx * dx + dy * dy));
                const float knob = 0.75f + 0.5f * sgNoise3(dx * 0.8f, dy * 0.8f, z * 0.8f, s);
                if (d > rz * knob && (dx || dy)) continue;
                g.put(dx, dy, z, sgHashF3(dx, dy, z, s ^ 0x77u) < 0.25f ? c2 : c);
            }
    }
}

// A leaf cluster: an ellipsoid, rh across and rv tall, with holes in it,
// clipped to the envelope grown by `clip`. colour(z, dzNorm, hash) picks the
// shade.
template <class C>
inline void sgCluster(SgGrid &g, SgV3 c, float rh, float rv, float dens, uint32_t s, const SgEnv *env, float clip,
                      C &&colour) {
    const int ih = int(std::ceil(rh)), iv = int(std::ceil(rv));
    const int px = int(std::lround(c.x)), py = int(std::lround(c.y)), pz = int(std::lround(c.z));
    for (int dz = -iv; dz <= iv; ++dz)
        for (int dy = -ih; dy <= ih; ++dy)
            for (int dx = -ih; dx <= ih; ++dx) {
                const int X = px + dx, Y = py + dy, Z = pz + dz;
                const float fx = float(X) - c.x, fy = float(Y) - c.y, fz = float(Z) - c.z;
                const float q = (fx * fx + fy * fy) / (rh * rh) + fz * fz / (rv * rv);
                if (q > 1.0f) continue;
                const uint32_t h = sgHash3(X, Y, Z, s);
                if (sgHashF(h) > dens * (1.0f - 0.35f * q) + 0.12f) continue;
                if (env && !env->inside(SgV3{float(X), float(Y), float(Z)}, clip)) continue;
                g.put(X, Y, Z, colour(Z, fz / std::max(0.5f, rv), h));
            }
}

// ============================================================================
// THE SLOTS
// ============================================================================
// TWENTY-FOUR, in the fixed order the engine indexes them by: 6 greenleaf
// manzanita, 4 pinemat manzanita, 5 huckleberry oak, 3 bush chinquapin, 3
// mountain whitethorn, 3 red mountain heather. Sizes are the species' real
// ranges, spread across the slots; wM is the x width, dM the y. `bloom` puts
// the flowers on (the heather always: the bells are how it reads).
struct SgSlot {
    int species;
    float hM, wM, dM;
    bool bloom;
};
inline constexpr std::array<SgSlot, kSgShrubCount> kSgSlots{{
    {kSgGreenleafManzanita, 0.8f, 1.5f, 1.4f, false},
    {kSgGreenleafManzanita, 1.0f, 1.9f, 1.7f, true},
    {kSgGreenleafManzanita, 1.2f, 2.2f, 2.0f, false},
    {kSgGreenleafManzanita, 1.4f, 2.5f, 2.3f, false},
    {kSgGreenleafManzanita, 1.6f, 2.8f, 2.5f, true},
    {kSgGreenleafManzanita, 1.8f, 3.0f, 2.7f, false},
    {kSgPinematManzanita, 0.2f, 1.0f, 0.9f, false},
    {kSgPinematManzanita, 0.3f, 1.5f, 1.3f, true},
    {kSgPinematManzanita, 0.35f, 2.0f, 1.8f, false},
    {kSgPinematManzanita, 0.45f, 2.5f, 2.2f, false},
    {kSgHuckleberryOak, 0.4f, 1.0f, 0.9f, false},
    {kSgHuckleberryOak, 0.6f, 1.4f, 1.3f, false},
    {kSgHuckleberryOak, 0.8f, 1.8f, 1.6f, false},
    {kSgHuckleberryOak, 1.0f, 2.2f, 2.0f, false},
    {kSgHuckleberryOak, 1.2f, 2.5f, 2.3f, false},
    {kSgBushChinquapin, 0.8f, 1.0f, 0.95f, false},
    {kSgBushChinquapin, 1.3f, 1.5f, 1.4f, false},
    {kSgBushChinquapin, 1.8f, 2.0f, 1.8f, false},
    {kSgWhitethorn, 0.6f, 1.2f, 1.1f, false},
    {kSgWhitethorn, 1.0f, 1.8f, 1.6f, true},
    {kSgWhitethorn, 1.5f, 2.4f, 2.1f, false},
    {kSgRedHeather, 0.15f, 0.6f, 0.55f, true},
    {kSgRedHeather, 0.25f, 1.0f, 0.9f, true},
    {kSgRedHeather, 0.35f, 1.5f, 1.3f, true},
}};

inline int sgSpeciesOf(int slot) {
    return slot >= 0 && slot < kSgShrubCount ? kSgSlots[size_t(slot)].species : kSgGreenleafManzanita;
}

inline const char *sgSpeciesName(int species) {
    switch (species) {
        case kSgGreenleafManzanita: return "greenleaf manzanita";
        case kSgPinematManzanita: return "pinemat manzanita";
        case kSgHuckleberryOak: return "huckleberry oak";
        case kSgBushChinquapin: return "bush chinquapin";
        case kSgWhitethorn: return "mountain whitethorn";
        case kSgRedHeather: return "red mountain heather";
        default: return "?";
    }
}

// Half-width in voxels (the box is 2h+1 wide) and height for a slot.
inline int sgHalf(float m) { return std::max(2, int(m * 10.0f) / 2); }
inline int sgHeight(float m) { return std::max(2, int(std::lround(m * 10.0f))); }

// Four shades of a green ramp from a 0..1 brightness.
struct SgRamp {
    std::array<uint8_t, 4> c{};
    int n = 0;
    uint8_t at(float s) const { return c[size_t(std::clamp(int(s * float(n)), 0, n - 1))]; }
};

// ============================================================================
// GREENLEAF MANZANITA
// ============================================================================
inline VoxModel sgManzanita(uint32_t seed, const SgSlot &sl) {
    SgRng r(seed);
    const int hx = sgHalf(sl.wM), hy = sgHalf(sl.dM), nz = sgHeight(sl.hM);
    const float H = float(nz - 1);
    SgPal pal;
    const uint8_t cBark = pal.add(kSgMzBark), cGloss = pal.add(kSgMzGloss), cDark = pal.add(kSgMzDark);
    const uint8_t cBurl = pal.add(kSgMzBurl), cDead = pal.add(kSgMzDead), cDead2 = pal.add(kSgMzDead2);
    const uint8_t firstLeaf = pal.next();
    SgRamp gr;
    gr.c = {pal.add(kSgMzLeaf0), pal.add(kSgMzLeaf1), pal.add(kSgMzLeaf2), pal.add(kSgMzLeaf3)}, gr.n = 4;
    const uint8_t firstAccent = pal.next();
    const uint8_t cFlower = sl.bloom ? pal.add(kSgMzFlower) : 0, cBud = sl.bloom ? pal.add(kSgMzBud) : 0;
    SgGrid g(hx, hy, nz);
    g.firstLeaf = firstLeaf, g.firstAccent = firstAccent;
    const uint32_t hs = sgHash(seed ^ 0x3a7c11u);

    // THE MOUND: widest at ~40% of the height, a rounded top, sides that come
    // down toward the ground at the edge. Leaves only in the outer shell -- a
    // manzanita carries them at the ends of the branches -- and none low in
    // the middle, so the burl and the stems are seen under and inside it.
    SgEnv e;
    e.rx = float(hx) - 0.4f, e.ry = float(hy) - 0.4f;
    e.zc = H * r.range(0.36f, 0.44f), e.up = H - e.zc + 0.2f, e.down = e.zc - 0.5f;
    e.ezUp = r.range(1.8f, 2.4f), e.zMin = std::max(1.5f, H * 0.1f);

    // the burl
    const float rb = 1.3f + H * 0.06f;
    sgBurl(g, rb, H > 11.0f ? 2 : 1, cBurl, cDark, hs);

    // THE MAIN STEMS: several out of the burl, splaying low and wide before
    // they turn up, and twisting as they go -- the crook is large; a
    // manzanita stem is never straight for long. (Steeper, the first set read
    // as a small tree on one trunk.)
    std::vector<SgNode> nodes;
    const int ns = r.irange(4, 6) + (H > 12.0f ? 1 : 0);
    const float phi0 = r.range(0.0f, 2.0f * kSgPi);
    for (int k = 0; k < ns; ++k) {
        const float az = phi0 + 2.0f * kSgPi * float(k) / float(ns) + r.range(-0.4f, 0.4f);
        const SgV3 from{std::cos(az) * rb * 0.6f, std::sin(az) * rb * 0.6f, 1.0f};
        sgMainStem(nodes, r, from, az, r.range(0.28f, 0.75f), H * r.range(0.35f, 0.6f), 0.3f, k, e, 0.92f, 1.0f);
    }
    const auto attr = sgAttractors(r, e, 0.34f, 0.14f * std::clamp(10.0f / H, 1.0f, 1.5f), [&](SgV3 p) { return p.z >= e.zc || e.q(p) >= 0.35f; });
    SgGrow gp;
    gp.step = 1.1f, gp.influence = std::max(4.5f, 0.32f * float(std::max(hx, hy))), gp.kill = 1.7f;
    gp.bias = {0, 0, 0.1f}, gp.wiggle = 0.5f, gp.jitter = 0.15f, gp.stiff = 0.3f;
    gp.zLo = 1.0f, gp.zHi = H, gp.noise = hs ^ 0x1234u;
    sgColonize(nodes, attr, gp, r);
    sgPipe(nodes, 0.1f, 0.55f + H * 0.022f);
    for (SgNode &n : nodes)  // the main stems stay stout to the fork
        if (n.depth < 6) n.r = std::max(n.r, 0.55f - 0.04f * float(n.depth));

    // DEAD WOOD: silver-grey stems in the crown are as much a manzanita as the
    // red ones -- a side branch or two, and now and then a whole main stem on
    // an older plant. A dead branch keeps its limbs but has lost its twigs, so
    // it is drawn only down to the nodes still feeding three tips, and its
    // part of the crown is a gap with grey showing in it. WHOLE STEMS WERE
    // TOO MUCH: at one in six a stem, the first set had half its big plants
    // grey from above.
    std::vector<uint8_t> dead(nodes.size(), 0);
    int deadStem = -1;
    if (ns >= 5 && r.f() < 0.12f) deadStem = r.irange(0, ns - 1);
    std::vector<uint8_t> pick(nodes.size(), 0);
    const int maxTips = std::max(6, nodes.empty() ? 6 : nodes[0].tips / 2);
    for (int want = r.irange(1, 2) + (H > 12.0f ? 1 : 0), guard = 0; want > 0 && guard < 60 && !nodes.empty();
         ++guard) {
        const size_t j = size_t(r.irange(0, int(nodes.size()) - 1));
        if (nodes[j].depth >= 3 && nodes[j].tips >= 4 && nodes[j].tips <= maxTips) pick[j] = 1, --want;
    }
    for (size_t i = 0; i < nodes.size(); ++i) {
        const SgNode &n = nodes[i];
        dead[i] = n.stem == deadStem || pick[i] || (n.parent >= 0 && dead[size_t(n.parent)]);
    }
    for (size_t i = 0; i < nodes.size(); ++i) {
        const SgNode &n = nodes[i];
        if (n.parent < 0) continue;
        const bool dd = dead[i];
        if (dd && n.tips < 3) continue;  // the twigs are gone
        const SgNode &p = nodes[size_t(n.parent)];
        sgLimb(g, p.p, n.p, p.r, n.r, [&](int x, int y, int z) -> uint8_t {
            const float h = sgHashF3(x, y, z, hs ^ 0x99u);
            if (dd) return h < 0.3f ? cDead2 : cDead;
            return h < 0.1f ? cDark : cBark;
        });
    }

    // LEAVES: dense upright clusters at the branch ends, bright in the sun on
    // top, darker in the crown's own shade underneath.
    for (size_t i = 0; i < nodes.size(); ++i) {
        const SgNode &n = nodes[i];
        if (dead[i] || n.tips > 2 || n.depth < 3) continue;
        const float rh = r.range(0.9f, 1.5f) * (H > 10.0f ? 1.1f : 1.0f);
        sgCluster(g, n.p + SgV3{0, 0, 0.4f}, rh, rh * 1.35f, 0.8f, hs ^ uint32_t(i * 7919u), &e, 1.1f,
                  [&](int z, float dzn, uint32_t h) {
                      return gr.at(0.1f + 0.62f * float(z) / H + 0.3f * dzn + (sgHashF(h) - 0.5f) * 0.45f);
                  });
    }
    // FLOWERS: nodding clusters of pink urns under the ends of the upper shoots.
    if (sl.bloom)
        for (size_t i = 0; i < nodes.size(); ++i) {
            const SgNode &n = nodes[i];
            if (dead[i] || n.kids || n.p.z < e.zc * 0.8f || r.f() > 0.3f) continue;
            const SgV3 out = sgNorm(SgV3{n.p.x, n.p.y, 0.0f});
            const SgV3 f = n.p + out * 1.2f + SgV3{0, 0, -0.6f};
            g.putf(f, r.f() < 0.25f ? cBud : cFlower);
            if (r.f() < 0.6f) g.putf(f + SgV3{0, 0, -1.0f}, cFlower);
            if (r.f() < 0.35f) g.putf(f + out * 1.0f, cFlower);
        }
    // THE GLOSS: smooth manzanita bark shines where the sky sees it.
    for (int z = 0; z < nz; ++z)
        for (int y = -hy; y <= hy; ++y)
            for (int x = -hx; x <= hx; ++x)
                if (g.get(x, y, z) == cBark && !g.wood(g.get(x, y, z + 1)) && sgHashF3(x, y, z, hs ^ 0x6105u) < 0.55f)
                    g.set(x, y, z, cGloss);
    return sgFinish(g, pal);
}

// ============================================================================
// THE MATS -- pinemat manzanita and red mountain heather
// ============================================================================
// Both are one root and stems that trail out over the ground from it,
// branching: space colonisation confined to z = 0 toward points scattered over
// a ragged ellipse. The difference is what stands on the stems.
inline std::vector<SgNode> sgTrailingStems(SgRng &r, int hx, int hy, float dens, float crook, uint32_t ns,
                                           float &rx, float &ry) {
    rx = float(hx) - 0.3f, ry = float(hy) - 0.3f;
    std::vector<SgNode> nodes;
    SgNode root;
    root.p = {0, 0, 0}, root.stem = 0;
    nodes.push_back(root);
    const int n = r.irange(5, 8);
    const float phi0 = r.range(0.0f, 2.0f * kSgPi);
    SgEnv flat;
    flat.rx = rx, flat.ry = ry, flat.zc = 0, flat.up = 1, flat.down = 1;
    for (int k = 0; k < n; ++k) {
        const float az = phi0 + 2.0f * kSgPi * float(k) / float(n) + r.range(-0.3f, 0.3f);
        const float len = std::max(1.0f, std::min(rx, ry) * r.range(0.25f, 0.45f));
        SgV3 p{0, 0, 0};
        int prev = 0;
        float a = az;
        for (float s = 1.0f; s <= len; s += 1.0f) {
            a += r.range(-crook, crook);
            p = p + SgV3{std::cos(a), std::sin(a), 0.0f};
            SgNode c;
            c.p = p, c.parent = prev, c.depth = nodes[size_t(prev)].depth + 1, c.stem = k;
            ++nodes[size_t(prev)].kids;
            nodes.push_back(c);
            prev = int(nodes.size() - 1);
        }
    }
    // the points: a ragged ellipse, so the mat's edge is lobed, not drawn
    // with compasses
    std::vector<SgV3> attr;
    const int tries = int(4.0f * rx * ry * dens);
    for (int i = 0; i < tries; ++i) {
        const SgV3 p{r.range(-rx, rx), r.range(-ry, ry), 0.0f};
        const float ang = std::atan2(p.y / ry, p.x / rx);
        const float edge = 0.72f + 0.28f * sgNoise3(std::cos(ang) * 1.6f, std::sin(ang) * 1.6f, 0.0f, ns);
        if (flat.q(p) > edge * edge) continue;
        attr.push_back(p);
    }
    SgGrow gp;
    gp.step = 1.0f, gp.influence = 4.5f, gp.kill = 1.05f, gp.bias = {0, 0, 0};
    gp.wiggle = 0.45f, gp.jitter = 0.15f, gp.stiff = 0.3f, gp.zLo = 0.0f, gp.zHi = 0.0f, gp.noise = ns;
    sgColonize(nodes, attr, gp, r);
    return nodes;
}

inline VoxModel sgPinemat(uint32_t seed, const SgSlot &sl) {
    SgRng r(seed);
    const int hx = sgHalf(sl.wM), hy = sgHalf(sl.dM), nz = sgHeight(sl.hM);
    const float H = float(nz - 1);
    SgPal pal;
    const uint8_t cBark = pal.add(kSgPmBark), cGloss = pal.add(kSgPmGloss), cDark = pal.add(kSgPmDark);
    const uint8_t firstLeaf = pal.next();
    SgRamp gr;
    gr.c = {pal.add(kSgPmLeaf0), pal.add(kSgPmLeaf1), pal.add(kSgPmLeaf2), pal.add(kSgPmLeaf3)}, gr.n = 4;
    const uint8_t firstAccent = pal.next();
    const uint8_t cFlower = sl.bloom ? pal.add(kSgMzFlower) : 0, cBud = sl.bloom ? pal.add(kSgMzBud) : 0;
    SgGrid g(hx, hy, nz);
    g.firstLeaf = firstLeaf, g.firstAccent = firstAccent;
    const uint32_t hs = sgHash(seed ^ 0x9e11a7u);

    float rx = 0, ry = 0;
    std::vector<SgNode> nodes = sgTrailingStems(r, hx, hy, 0.5f, 0.3f, hs, rx, ry);
    sgPipe(nodes, 0.1f, 0.6f);
    SgEnv shape;
    shape.rx = rx, shape.ry = ry;
    // the root crown
    sgBurl(g, 1.2f, 1, cDark, cBark, hs);
    for (const SgNode &n : nodes)
        if (n.parent >= 0)
            sgLimb(g, nodes[size_t(n.parent)].p, n.p, 0.0f, 0.0f, [&](int x, int y, int z) -> uint8_t {
                return sgHashF3(x, y, z, hs ^ 0x31u) < 0.15f ? cDark : cBark;
            });
    // THE ENDS TURN UP: a pinemat's trailing stems ascend at the tips, a hand's
    // breadth, carrying the leaves; and a few runners at the rim run on bare.
    std::vector<SgV3> tips;
    for (const SgNode &n : nodes) {
        if (n.kids || n.parent < 0) continue;
        const SgV3 d = sgNorm(n.p - nodes[size_t(n.parent)].p);
        const float q = shape.q(n.p);
        if (q > 0.55f && r.f() < 0.3f) {
            const SgV3 e = n.p + SgV3{d.x, d.y, 0.0f} * r.range(1.0f, 2.2f);
            sgLine(n.p, e, [&](int x, int y, int z, float) { g.put(x, y, z, cBark); });
            continue;
        }
        const SgV3 e = n.p + SgV3{d.x * 0.8f, d.y * 0.8f, std::min(H, r.range(1.0f, 2.0f))};
        sgLine(n.p, e, [&](int x, int y, int z, float) { g.put(x, y, z, cBark); });
        tips.push_back(e);
    }
    // LEAVES: a dense cover stacked over the stems, highest in the middle of
    // the mat and thinning to one layer at the edge, the top layer lit.
    auto column = [&](int x, int y, float bump) {
        const SgV3 p{float(x), float(y), 0.0f};
        const float q = shape.q(p);
        const float prof = std::pow(std::max(0.0f, 1.0f - q), 0.9f);
        const float nh = sgNoise3(x * 0.33f, y * 0.33f, 0.0f, hs ^ 0x4c1u);
        const int top = std::clamp(int(std::lround(1.0f + (H - 1.0f) * prof * (0.55f + 0.6f * nh) + bump)), 1, int(H));
        for (int z = 1; z <= top; ++z) {
            const float h = sgHashF3(x, y, z, hs ^ 0x7au);
            const float s = z == top ? 0.55f + 0.45f * h : 0.1f + 0.4f * h + 0.2f * float(z) / H;
            g.put(x, y, z, gr.at(s));
        }
    };
    for (const SgNode &n : nodes) {
        if (sgLen(n.p) < 1.5f) continue;
        const int px = int(std::lround(n.p.x)), py = int(std::lround(n.p.y));
        for (int dy = -1; dy <= 1; ++dy)
            for (int dx = -1; dx <= 1; ++dx)
                if ((!dx && !dy) || sgHashF3(px + dx, py + dy, 5, hs ^ 0x1eafu) < 0.72f) column(px + dx, py + dy, 0.0f);
    }
    for (const SgV3 &t : tips) {
        const int px = int(std::lround(t.x)), py = int(std::lround(t.y));
        for (int dy = -1; dy <= 1; ++dy)
            for (int dx = -1; dx <= 1; ++dx) column(px + dx, py + dy, 0.4f);
    }
    // a few nodding pink urns on the flowering slot
    if (sl.bloom)
        for (int y = -hy; y <= hy; ++y)
            for (int x = -hx; x <= hx; ++x)
                for (int z = nz - 1; z >= 1; --z) {
                    const uint8_t c = g.get(x, y, z);
                    if (!c) continue;
                    if (g.leaf(c) && sgHashF3(x, y, 0, hs ^ 0xf10u) < 0.05f)
                        g.put(x, y, z, sgHashF3(x, y, 1, hs ^ 0xf10u) < 0.3f ? cBud : cFlower);
                    break;
                }
    for (int z = 0; z < nz; ++z)
        for (int y = -hy; y <= hy; ++y)
            for (int x = -hx; x <= hx; ++x)
                if (g.get(x, y, z) == cBark && !g.get(x, y, z + 1) && sgHashF3(x, y, z, hs ^ 0x6105u) < 0.5f)
                    g.set(x, y, z, cGloss);
    return sgFinish(g, pal);
}

inline VoxModel sgHeather(uint32_t seed, const SgSlot &sl) {
    SgRng r(seed);
    const int hx = sgHalf(sl.wM), hy = sgHalf(sl.dM), nz = sgHeight(sl.hM);
    const float H = float(nz - 1);
    SgPal pal;
    const uint8_t cStem = pal.add(kSgHtStem0), cStem2 = pal.add(kSgHtStem1);
    const uint8_t firstLeaf = pal.next();
    SgRamp gr;
    gr.c = {pal.add(kSgHtLeaf0), pal.add(kSgHtLeaf1), pal.add(kSgHtLeaf2), 0}, gr.n = 3;
    const uint8_t firstAccent = pal.next();
    const uint8_t b0 = pal.add(kSgHtBell0), b1 = pal.add(kSgHtBell1), b2 = pal.add(kSgHtBell2);
    SgGrid g(hx, hy, nz);
    g.firstLeaf = firstLeaf, g.firstAccent = firstAccent;
    const uint32_t hs = sgHash(seed ^ 0x4ea7e5u);

    float rx = 0, ry = 0;
    std::vector<SgNode> nodes = sgTrailingStems(r, hx, hy, 1.0f, 0.4f, hs, rx, ry);
    SgEnv shape;
    shape.rx = rx, shape.ry = ry;
    sgBurl(g, 0.8f, 0, cStem2, cStem, hs);
    for (const SgNode &n : nodes)
        if (n.parent >= 0)
            sgLimb(g, nodes[size_t(n.parent)].p, n.p, 0.0f, 0.0f, [&](int x, int y, int z) -> uint8_t {
                return sgHashF3(x, y, z, hs ^ 0x31u) < 0.3f ? cStem2 : cStem;
            });
    // THE SHOOTS: short, upright, packed along the creeping stems -- a column
    // of needle-leaves on every cell beside a stem, a few higher than the
    // rest, the tallest in the middle of the mat.
    std::vector<int> topZ(size_t((2 * hx + 1) * (2 * hy + 1)), 0);
    for (const SgNode &n : nodes) {
        const int px = int(std::lround(n.p.x)), py = int(std::lround(n.p.y));
        for (int dy = -1; dy <= 1; ++dy)
            for (int dx = -1; dx <= 1; ++dx) {
                const int x = px + dx, y = py + dy;
                if (!g.in(x, y, 0) || sgHashF3(x, y, 3, hs ^ 0x5e1u) > 0.8f) continue;
                const float q = shape.q(SgV3{float(x), float(y), 0});
                const float prof = std::pow(std::max(0.0f, 1.0f - q), 0.4f);
                const float nh = sgHashF3(x, y, 4, hs ^ 0x5e2u);
                const int top = std::clamp(int(std::lround(0.6f + H * prof * (0.55f + 0.6f * nh))), 1, int(H));
                int &t = topZ[size_t((x + hx) + (y + hy) * (2 * hx + 1))];
                t = std::max(t, top);
            }
    }
    for (int y = -hy; y <= hy; ++y)
        for (int x = -hx; x <= hx; ++x) {
            const int top = topZ[size_t((x + hx) + (y + hy) * (2 * hx + 1))];
            for (int z = 1; z <= top; ++z)
                g.put(x, y, z, gr.at(0.2f + 0.5f * float(z) / H + 0.4f * sgHashF3(x, y, z, hs ^ 0x7au)));
            // THE BELLS: clusters of rose-pink to magenta bells at the shoot
            // tips; some nod over the side of the shoot.
            if (top >= 1 && sgHashF3(x, y, 9, hs ^ 0xb311u) < 0.38f) {
                const float h = sgHashF3(x, y, 10, hs ^ 0xb311u);
                g.put(x, y, top, h < 0.45f ? b0 : (h < 0.8f ? b1 : b2));
                if (top >= 2 && sgHashF3(x, y, 11, hs ^ 0xb311u) < 0.25f) {
                    const int d = int(sgHash3(x, y, 12, hs) & 3u);
                    const int ox = d == 0 ? 1 : (d == 1 ? -1 : 0), oy = d == 2 ? 1 : (d == 3 ? -1 : 0);
                    if (!g.get(x + ox, y + oy, top - 1)) g.put(x + ox, y + oy, top - 1, h < 0.5f ? b1 : b0);
                }
            }
        }
    return sgFinish(g, pal);
}

// ============================================================================
// THE MOUNDS -- huckleberry oak, bush chinquapin, mountain whitethorn
// ============================================================================
inline VoxModel sgOak(uint32_t seed, const SgSlot &sl) {
    SgRng r(seed);
    const int hx = sgHalf(sl.wM), hy = sgHalf(sl.dM), nz = sgHeight(sl.hM);
    const float H = float(nz - 1);
    SgPal pal;
    const uint8_t t0 = pal.add(kSgOkTwig0), t1 = pal.add(kSgOkTwig1), t2 = pal.add(kSgOkTwig2);
    const uint8_t firstLeaf = pal.next();
    SgRamp gr;
    gr.c = {pal.add(kSgOkLeaf0), pal.add(kSgOkLeaf1), pal.add(kSgOkLeaf2), pal.add(kSgOkLeaf3)}, gr.n = 4;
    SgGrid g(hx, hy, nz);
    g.firstLeaf = firstLeaf, g.firstAccent = pal.next();
    const uint32_t hs = sgHash(seed ^ 0x0a4c0u);

    // A LOW SPREADING MOUND, widest low down, leafy through its whole depth.
    SgEnv e;
    e.rx = float(hx) - 0.3f, e.ry = float(hy) - 0.3f;
    e.zc = H * r.range(0.25f, 0.35f), e.up = H - e.zc + 0.2f, e.down = e.zc - 0.3f;
    e.ezUp = r.range(1.7f, 2.2f), e.zMin = 1.0f;
    sgBurl(g, 1.2f + H * 0.04f, 0, t0, t1, hs);
    // many stems from a clonal base: it spreads by rhizome, so they rise all
    // round a small patch and fan outward low
    std::vector<SgNode> nodes;
    const int ns = r.irange(6, 9);
    const float phi0 = r.range(0.0f, 2.0f * kSgPi);
    for (int k = 0; k < ns; ++k) {
        const float az = phi0 + 2.0f * kSgPi * float(k) / float(ns) + r.range(-0.3f, 0.3f);
        const float rr = r.range(0.4f, 1.3f);
        sgMainStem(nodes, r, SgV3{std::cos(az) * rr, std::sin(az) * rr, 0.0f}, az, r.range(0.35f, 0.9f),
                   std::max(2.0f, H * 0.35f), 0.25f, k, e, 0.95f, 0.0f);
    }
    const auto attr = sgAttractors(r, e, 0.75f, 0.28f, [](SgV3) { return true; });
    SgGrow gp;
    gp.step = 1.0f, gp.influence = std::max(3.5f, 0.3f * float(std::max(hx, hy))), gp.kill = 1.3f;
    gp.bias = {0, 0, 0.05f}, gp.wiggle = 0.35f, gp.jitter = 0.2f, gp.stiff = 0.2f;
    gp.zLo = 1.0f, gp.zHi = H, gp.noise = hs ^ 0x9u;
    sgColonize(nodes, attr, gp, r);
    sgPipe(nodes, 0.08f, 0.4f + H * 0.02f);
    for (const SgNode &n : nodes)
        if (n.parent >= 0) {
            const SgNode &p = nodes[size_t(n.parent)];
            sgLimb(g, p.p, n.p, p.r, n.r, [&](int x, int y, int z) -> uint8_t {
                const float h = sgHashF3(x, y, z, hs ^ 0x99u);
                return h < 0.3f ? t0 : (h < 0.8f ? t1 : t2);
            });
        }
    // LEAVES ON EVERYTHING past the base: small leaves, many, the whole mound.
    for (size_t i = 0; i < nodes.size(); ++i) {
        const SgNode &n = nodes[i];
        if (n.depth < 2 || n.tips > 30) continue;
        const float rh = r.range(1.0f, 1.5f);
        sgCluster(g, n.p, rh, rh * 0.85f, 0.85f, hs ^ uint32_t(i * 2654435761u), &e, 1.06f,
                  [&](int z, float dzn, uint32_t h) {
                      return gr.at(0.12f + 0.55f * float(z) / H + 0.25f * dzn + (sgHashF(h) - 0.5f) * 0.5f);
                  });
    }
    return sgFinish(g, pal);
}

inline VoxModel sgChinquapin(uint32_t seed, const SgSlot &sl) {
    SgRng r(seed);
    const int hx = sgHalf(sl.wM), hy = sgHalf(sl.dM), nz = sgHeight(sl.hM);
    const float H = float(nz - 1);
    SgPal pal;
    const uint8_t w0 = pal.add(kSgChBark0), w1 = pal.add(kSgChBark1), w2 = pal.add(kSgChBark2);
    const uint8_t firstLeaf = pal.next();
    SgRamp gr;
    gr.c = {pal.add(kSgChLeaf0), pal.add(kSgChLeaf1), pal.add(kSgChLeaf2), pal.add(kSgChLeaf3)}, gr.n = 4;
    const uint8_t firstAccent = pal.next();
    const uint8_t cGold = pal.add(kSgChGold), cGold2 = pal.add(kSgChGold2);
    const uint8_t cBur = pal.add(kSgChBur), cBur2 = pal.add(kSgChBur2);
    SgGrid g(hx, hy, nz);
    g.firstLeaf = firstLeaf, g.firstAccent = firstAccent;
    const uint32_t hs = sgHash(seed ^ 0xc41c4u);

    // ROUNDED AND DENSE, taller for its width than the manzanita, the crown
    // coming low at the sides.
    SgEnv e;
    e.rx = float(hx) - 0.3f, e.ry = float(hy) - 0.3f;
    e.zc = H * r.range(0.42f, 0.5f), e.up = H - e.zc + 0.2f, e.down = e.zc - 1.0f;
    e.ezUp = r.range(1.9f, 2.4f), e.zMin = std::max(1.5f, H * 0.08f);
    sgBurl(g, 1.1f + H * 0.05f, H > 10.0f ? 1 : 0, w0, w1, hs);
    std::vector<SgNode> nodes;
    const int ns = r.irange(3, 5) + (H > 12.0f ? 1 : 0);
    const float phi0 = r.range(0.0f, 2.0f * kSgPi);
    for (int k = 0; k < ns; ++k) {
        const float az = phi0 + 2.0f * kSgPi * float(k) / float(ns) + r.range(-0.4f, 0.4f);
        sgMainStem(nodes, r, SgV3{std::cos(az) * 0.6f, std::sin(az) * 0.6f, 0.0f}, az, r.range(0.8f, 1.2f),
                   H * r.range(0.3f, 0.45f), 0.2f, k, e, 0.9f, 0.0f);
    }
    const auto attr = sgAttractors(r, e, 0.5f, 0.2f * std::clamp(12.0f / H, 1.0f, 1.8f), [](SgV3) { return true; });
    SgGrow gp;
    gp.step = 1.1f, gp.influence = std::max(4.0f, 0.35f * float(std::max(hx, hy))), gp.kill = 1.5f;
    gp.bias = {0, 0, 0.1f}, gp.wiggle = 0.3f, gp.jitter = 0.15f, gp.stiff = 0.3f;
    gp.zLo = 1.0f, gp.zHi = H, gp.noise = hs ^ 0x9u;
    sgColonize(nodes, attr, gp, r);
    sgPipe(nodes, 0.1f, 0.45f + H * 0.02f);
    for (const SgNode &n : nodes)
        if (n.parent >= 0) {
            const SgNode &p = nodes[size_t(n.parent)];
            sgLimb(g, p.p, n.p, p.r, n.r, [&](int x, int y, int z) -> uint8_t {
                const float h = sgHashF3(x, y, z, hs ^ 0x99u);
                return h < 0.25f ? w0 : (h < 0.85f ? w1 : w2);
            });
        }
    for (size_t i = 0; i < nodes.size(); ++i) {
        const SgNode &n = nodes[i];
        if (n.depth < (H < 10.0f ? 2 : 3) || n.tips > 8) continue;
        const float rh = r.range(1.2f, 1.8f);
        sgCluster(g, n.p, rh, rh * 0.85f, 0.9f, hs ^ uint32_t(i * 2654435761u), &e, 1.07f,
                  [&](int z, float dzn, uint32_t h) {
                      return gr.at(0.05f + 0.6f * float(z) / H + 0.3f * dzn + (sgHashF(h) - 0.5f) * 0.45f);
                  });
    }
    // THE GOLDEN UNDERSIDES: a chinquapin leaf is dark above and gold-scurfy
    // beneath, and the shrub shows it wherever the underside faces you -- the
    // whole underneath of the crown, and flecks round the lower silhouette
    // where leaves are tipped by the wind.
    for (int z = 1; z < nz; ++z)
        for (int y = -hy; y <= hy; ++y)
            for (int x = -hx; x <= hx; ++x) {
                const uint8_t c = g.get(x, y, z);
                if (!g.leaf(c)) continue;
                const float h = sgHashF3(x, y, z, hs ^ 0x601du);
                const bool under = !g.get(x, y, z - 1);
                const bool side = !g.get(x + 1, y, z) || !g.get(x - 1, y, z) || !g.get(x, y + 1, z) || !g.get(x, y - 1, z);
                const bool top = !g.get(x, y, z + 1);
                float p = 0.0f;
                if (under) p = 0.6f;
                else if (side && !top) p = float(z) < e.zc ? 0.2f : 0.08f;
                if (h < p) g.set(x, y, z, sgHashF3(x, y, z, hs ^ 0x602du) < 0.6f ? cGold : cGold2);
            }
    // THE BURS: clusters of spiny golden-brown burs out on the crown, at the
    // ends of the upper shoots.
    const int nb = 2 + int(H / 4.0f) + r.irange(0, 2);
    for (int b = 0, guard = 0; b < nb && guard < 400; ++guard) {
        const SgNode &n = nodes[size_t(r.irange(0, int(nodes.size()) - 1))];
        if (n.kids || n.p.z < e.zc * 0.7f) continue;
        ++b;
        const SgV3 out = sgNorm(SgV3{n.p.x, n.p.y, (n.p.z - e.zc) * 0.6f});
        const SgV3 c = n.p + out * 1.0f;
        g.putf(n.p, cBur2);  // the stalk end, so the cluster is on wood
        const int nburs = r.irange(1, 3);
        for (int k = 0; k < nburs; ++k) {
            const SgV3 q = c + SgV3{float(r.irange(-1, 1)), float(r.irange(-1, 1)), float(r.irange(-1, 0))} * 0.8f;
            g.putf(q, k == 0 ? cBur : (r.f() < 0.5f ? cBur : cBur2));
            // spines: a bur is a ball of them, and at this scale they are the
            // gold points round it
            for (int s = 0; s < 2; ++s) {
                const SgV3 d{float(r.irange(-1, 1)), float(r.irange(-1, 1)), float(r.irange(-1, 1))};
                g.putf(q + d, cGold2);
            }
        }
    }
    return sgFinish(g, pal);
}

inline VoxModel sgWhitethorn(uint32_t seed, const SgSlot &sl) {
    SgRng r(seed);
    const int hx = sgHalf(sl.wM), hy = sgHalf(sl.dM), nz = sgHeight(sl.hM);
    const float H = float(nz - 1);
    SgPal pal;
    const uint8_t s0 = pal.add(kSgWtStem0), s1 = pal.add(kSgWtStem1), s2 = pal.add(kSgWtStem2),
                  s3 = pal.add(kSgWtStem3);
    const uint8_t firstLeaf = pal.next();
    SgRamp gr;
    gr.c = {pal.add(kSgWtLeaf0), pal.add(kSgWtLeaf1), pal.add(kSgWtLeaf2), 0}, gr.n = 3;
    const uint8_t firstAccent = pal.next();
    const uint8_t cFl = sl.bloom ? pal.add(kSgWtFlower) : 0, cFl2 = sl.bloom ? pal.add(kSgWtFlower2) : 0;
    SgGrid g(hx, hy, nz);
    g.firstLeaf = firstLeaf, g.firstAccent = firstAccent;
    const uint32_t hs = sgHash(seed ^ 0x3171eu);

    // FLAT-TOPPED AND SPREADING: a high ezUp squares off the top, a wide
    // ex squares the plan a little, and the crown carries on nearly to the
    // ground at the sides.
    SgEnv e;
    e.rx = float(hx) - 0.3f, e.ry = float(hy) - 0.3f;
    e.zc = H * r.range(0.5f, 0.6f), e.up = H - e.zc + 0.2f, e.down = e.zc - 0.8f;
    e.ex = 2.4f, e.ezUp = r.range(4.0f, 6.0f), e.zMin = 1.0f;
    sgBurl(g, 1.0f + H * 0.04f, 0, s3, s2, hs);
    std::vector<SgNode> nodes;
    const int ns = r.irange(3, 5) + (H > 10.0f ? 1 : 0);
    const float phi0 = r.range(0.0f, 2.0f * kSgPi);
    for (int k = 0; k < ns; ++k) {
        const float az = phi0 + 2.0f * kSgPi * float(k) / float(ns) + r.range(-0.4f, 0.4f);
        sgMainStem(nodes, r, SgV3{std::cos(az) * 0.5f, std::sin(az) * 0.5f, 0.0f}, az, r.range(0.45f, 0.95f),
                   H * r.range(0.35f, 0.5f), 0.08f, k, e, 0.9f, 0.0f);
    }
    // Points through the whole volume, but sparse -- an intricate frame, not a
    // dense crown -- and a denser skin over the upper part, which is what makes
    // the flat top a surface rather than a few twigs that reach it. Small
    // plants get a higher density, or a 60 cm whitethorn is three sticks.
    const float dz = std::clamp(12.0f / H, 1.0f, 2.2f);
    std::vector<SgV3> attr = sgAttractors(r, e, 1.0f, 0.05f * dz, [](SgV3) { return true; });
    for (const SgV3 &p : sgAttractors(r, e, 0.25f, 0.1f * dz, [&](SgV3 p) { return p.z > e.zc * 0.8f; }))
        attr.push_back(p);
    SgGrow gp;
    gp.step = 1.4f, gp.influence = std::max(4.5f, 0.35f * float(std::max(hx, hy))), gp.kill = 1.9f;
    gp.bias = {0, 0, 0.04f}, gp.wiggle = 0.1f, gp.jitter = 0.05f, gp.stiff = 0.55f;  // RIGID
    gp.zLo = 1.0f, gp.zHi = H, gp.noise = hs ^ 0x9u;
    sgColonize(nodes, attr, gp, r);
    sgPipe(nodes, 0.1f, 0.45f + H * 0.02f);
    for (const SgNode &n : nodes)
        if (n.parent >= 0) {
            const SgNode &p = nodes[size_t(n.parent)];
            const float rr = n.r;
            sgLimb(g, p.p, n.p, p.r, n.r, [&](int x, int y, int z) -> uint8_t {
                // older, thicker stems are greyer; the young ones chalk white
                const float h = sgHashF3(x, y, z, hs ^ 0x99u);
                if (rr > 0.45f) return h < 0.5f ? s2 : s3;
                if (rr > 0.25f) return h < 0.6f ? s1 : s2;
                return h < 0.5f ? s0 : s1;
            });
        }
    // SPINES: every short side twig is a thorn -- stiff, straight, at a wide
    // angle to its stem -- and every twig end is sharp.
    for (size_t i = 0; i < nodes.size(); ++i) {
        const SgNode &n = nodes[i];
        if (n.parent < 0 || n.depth < 2) continue;
        const SgV3 d = sgNorm(n.p - nodes[size_t(n.parent)].p);
        if (!n.kids) {
            sgLine(n.p, n.p + d * r.range(0.8f, 1.5f), [&](int x, int y, int z, float) { g.put(x, y, z, s0); });
            continue;
        }
        if (r.f() > 0.22f) continue;
        const SgV3 side = sgNorm(sgCross(d, SgV3{r.range(-1, 1), r.range(-1, 1), r.range(-1, 1)}));
        const SgV3 sp = sgNorm(side * 0.85f + d * 0.3f + SgV3{0, 0, 0.2f});
        sgLine(n.p, n.p + sp * r.range(1.0f, 1.8f), [&](int x, int y, int z, float) { g.put(x, y, z, s0); });
    }
    // LEAVES, SPARSE: small pale blue-green leaves in little bunches along
    // the outer twigs; the frame shows through everywhere.
    for (size_t i = 0; i < nodes.size(); ++i) {
        const SgNode &n = nodes[i];
        if (n.depth < 2 || n.tips > 10 || n.p.z < H * 0.2f || r.f() > 0.8f) continue;
        sgCluster(g, n.p + SgV3{0, 0, 0.5f}, 1.2f, 0.9f, 0.62f, hs ^ uint32_t(i * 2654435761u), &e, 1.1f,
                  [&](int z, float dzn, uint32_t h) {
                      return gr.at(0.15f + 0.5f * float(z) / H + 0.25f * dzn + (sgHashF(h) - 0.5f) * 0.5f);
                  });
    }
    // WHITE FLOWERS: dense round panicles on the upper twig ends.
    if (sl.bloom)
        for (size_t i = 0; i < nodes.size(); ++i) {
            const SgNode &n = nodes[i];
            if (n.kids || n.p.z < e.zc || r.f() > 0.3f) continue;
            sgCluster(g, n.p + SgV3{0, 0, 0.5f}, 1.1f, 0.9f, 0.9f, hs ^ uint32_t(i * 40503u), nullptr, 1.0f,
                      [&](int, float, uint32_t h) { return sgHashF(h >> 3) < 0.7f ? cFl : cFl2; });
        }
    return sgFinish(g, pal);
}

}  // namespace shrubgen

// Twenty-four shrubs, in slot order (see kSgSlots). Each has its own seed and
// its own grid; small enough that one thread grows the set.
inline std::vector<VoxModel> generateSierraShrubs(uint32_t seed) {
    using namespace shrubgen;
    std::vector<VoxModel> out;
    out.reserve(kSgSlots.size());
    for (size_t i = 0; i < kSgSlots.size(); ++i) {
        const SgSlot &sl = kSgSlots[i];
        const uint32_t s = sgHash(seed * 31u + 0x5B00u + uint32_t(i));
        switch (sl.species) {
            case kSgGreenleafManzanita: out.push_back(sgManzanita(s, sl)); break;
            case kSgPinematManzanita: out.push_back(sgPinemat(s, sl)); break;
            case kSgHuckleberryOak: out.push_back(sgOak(s, sl)); break;
            case kSgBushChinquapin: out.push_back(sgChinquapin(s, sl)); break;
            case kSgWhitethorn: out.push_back(sgWhitethorn(s, sl)); break;
            default: out.push_back(sgHeather(s, sl)); break;
        }
    }
    return out;
}

// The contract, checked:
//   * odd widths, a grid the size it claims, at most 12 colours;
//   * every used colour clearly leaf (g >= max(r,b)+8) or clearly not
//     (g+5 <= max(r,b));
//   * THE PALETTE IN BANDS -- wood, then leaves, then accents -- with at least
//     one of the first two, so a colour's role is its position;
//   * a non-empty z=0 layer of WOOD only, its centroid within max(1, 10%) of
//     the x/y centre;
//   * one 26-connected component reached from z=0.
inline bool shrubGenSelfCheck(const VoxModel &m, std::string *why) {
    auto fail = [&](const std::string &s) {
        if (why) *why = s;
        return false;
    };
    if (m.sx < 1 || m.sy < 1 || m.sz < 1) return fail("empty dimensions");
    if ((m.sx & 1) == 0 || (m.sy & 1) == 0) return fail("crop is not symmetric (even width)");
    const size_t sxy = size_t(m.sx) * m.sy, n = sxy * m.sz;
    if (m.m.size() != n) return fail("grid size mismatch");
    auto isLeafCol = [&](int c) {
        const auto &p = m.pal[size_t(c - 1)];
        return p[1] >= std::max(p[0], p[2]) + 8;
    };
    auto isDryCol = [&](int c) {
        const auto &p = m.pal[size_t(c - 1)];
        return p[1] + 5 <= std::max(p[0], p[2]);
    };
    // the bands, over the entries the model defines (alpha > 0)
    int firstLeaf = 0, phase = 0;
    int band[256] = {};
    for (int c = 1; c < 256; ++c) {
        if (!m.pal[size_t(c - 1)][3]) continue;
        const bool lf = isLeafCol(c);
        if (phase == 0 && lf) phase = 1, firstLeaf = c;
        else if (phase == 1 && !lf) phase = 2;
        else if (phase == 2 && lf) return fail("palette bands out of order (a leaf entry after an accent)");
        band[c] = phase;
    }
    bool used[256] = {};
    size_t total = 0;
    for (uint8_t c : m.m)
        if (c) used[c] = true, ++total;
    if (!total) return fail("no voxels");
    int colours = 0, woodC = 0, leafC = 0;
    for (int c = 1; c < 256; ++c) {
        if (!used[c]) continue;
        ++colours;
        if (!m.pal[size_t(c - 1)][3]) return fail("colour " + std::to_string(c) + " is not in the palette");
        if (!isLeafCol(c) && !isDryCol(c))
            return fail("colour " + std::to_string(c) + " is neither clearly leaf nor clearly not");
        woodC += band[c] == 0;
        leafC += band[c] == 1;
    }
    if (colours > 12) return fail("uses " + std::to_string(colours) + " colours (> 12)");
    if (!woodC) return fail("needs at least one wood colour");
    if (!leafC || !firstLeaf) return fail("needs at least one leaf colour");
    double sx0 = 0, sy0 = 0;
    size_t base = 0;
    for (int y = 0; y < m.sy; ++y)
        for (int x = 0; x < m.sx; ++x) {
            const uint8_t c = m.m[size_t(x) + size_t(y) * m.sx];
            if (!c) continue;
            if (band[c] != 0) return fail("a non-wood voxel on the z=0 layer");
            sx0 += x, sy0 += y, ++base;
        }
    if (!base) return fail("z=0 layer is empty");
    sx0 /= double(base), sy0 /= double(base);
    const double tx = std::max(1.0, 0.1 * m.sx), ty = std::max(1.0, 0.1 * m.sy);
    if (std::fabs(sx0 - (m.sx - 1) * 0.5) > tx || std::fabs(sy0 - (m.sy - 1) * 0.5) > ty)
        return fail("base is off the x/y centre");
    std::vector<uint8_t> seen(n, 0);
    std::vector<uint32_t> st;
    for (size_t i = 0; i < sxy; ++i)
        if (m.m[i]) seen[i] = 1, st.push_back(uint32_t(i));
    size_t reached = st.size();
    while (!st.empty()) {
        const uint32_t i = st.back();
        st.pop_back();
        const int z = int(i / sxy), y = int((i % sxy) / m.sx), x = int(i % m.sx);
        for (int dz = -1; dz <= 1; ++dz)
            for (int dy = -1; dy <= 1; ++dy)
                for (int dx = -1; dx <= 1; ++dx) {
                    const int xx = x + dx, yy = y + dy, zz = z + dz;
                    if (xx < 0 || yy < 0 || zz < 0 || xx >= m.sx || yy >= m.sy || zz >= m.sz) continue;
                    const size_t j = size_t(xx) + size_t(yy) * m.sx + size_t(zz) * sxy;
                    if (m.m[j] && !seen[j]) seen[j] = 1, ++reached, st.push_back(uint32_t(j));
                }
    }
    if (reached != total) return fail(std::to_string(total - reached) + " voxels not connected to the base");
    if (why) why->clear();
    return true;
}


// ============================================================================
// THE COLORADO SET (the Kebler prototype, 2026-10-10, user: "what about the
// bushes from the lidar?"). The lidar's shrubs (tools/lpc2trees --layer shrubs:
// tops 0.5-2.2 m standing on leaves) are drawn as the shrubs of the Elk
// Mountains, picked by LANDFIRE's vegetation type where each stands
// (world/treestream.cpp):
//   GAMBEL OAK         Quercus gambelii. Clonal thickets, 1-3 m here: many stems
//                      from one root, a dense dark-green crown; in September a
//                      few leaves already rust.
//   MOUNTAIN BIG SAGEBRUSH  Artemisia tridentata vaseyana. A rounded, silvery
//                      grey-green shrub 0.5-1.2 m on a short twisted trunk.
//   WILLOW             Salix. Along the creeks and wet meadows: many upright
//                      red-brown stems, narrow yellow-green leaves.
//   COMMON JUNIPER     Juniperus communis. A low spreading evergreen mat under
//                      the spruce and fir, blue-green.
//   SNOWBERRY / SERVICEBERRY  The aspens' understory shrubs: a loose green
//                      mound; the snowberry carries its white berries.
//   ANTELOPE BITTERBRUSH  Purshia tridentata (user 2026-10-23, the Great Basin
//                      side of the 60 km Tahoe). Sagebrush's partner on the dry
//                      east slopes: an irregular, open, many-stemmed shrub
//                      0.6-2.5 m, wider than tall, small dull olive leaves grey
//                      underneath.
//   CURL-LEAF MOUNTAIN MAHOGANY  Cercocarpus ledifolius. A small tree or tall
//                      shrub 2-6 m on the rocky ridges above the sagebrush: a
//                      few upright twisted stems, a rounded crown of dark
//                      leathery leaves, silvery feathered seed plumes.
// Every colour one the world's table already holds (the palette is full).
// All grown by the huckleberry oak's space colonisation above (sgOak), with
// the species' own envelope, stem angles and colours; the contract
// (shrubGenSelfCheck) is the same.
// ============================================================================
namespace shrubgen {

// ...AND THE SIERRA'S OWN, NO STAND-INS (user 2026-10-25: "check the shrubs too, no stand in shrubs either"): what the
// chaparral, the conifer floor, the creeks and the low west slope really grow, where the set above lent its nearest:
//   TOBACCO BRUSH      Ceanothus velutinus, "sticky laurel" -- Tahoe's commonest chaparral shrub: a dense rounded mound
//                      1-2 m, wider than tall, glossy dark green varnished leaves, a few white flower heads.
//   BITTER CHERRY      Prunus emarginata. Thickets 1-5 m of slender upright reddish-brown stems, bright green leaves.
//   MOUNTAIN MISERY    Chamaebatia foliolosa, "bear clover": a low carpet 0.2-0.6 m under the west slope's pines,
//                      fern-like resinous yellow-green leaves.
//   DEER BRUSH         Ceanothus integerrimus. Open, arching, 1-4 m, light green stems and leaves, pale flower plumes.
//   MOUNTAIN ALDER     Alnus incana ssp. tenuifolia. Clumps 2-9 m of smooth grey stems on the creeks and wet meadows,
//                      dark green leaves.
//   CREEK DOGWOOD      Cornus sericea, red-osier: 1.5-4 m, many stems of bright RED twigs, green leaves, white berries.
//   WHITELEAF MANZANITA  Arctostaphylos viscida. 1-4 m, smooth twisted red-mahogany stems, pale glaucous grey leaves.
//   CHAMISE            Adenostoma fasciculatum. 0.6-2.5 m, many stiff stems, dark olive needle-like leaf clusters,
//                      white flower sprays -- the dry chaparral at the west end.
// ...AND BIG SUR'S (user 2026-11-04: "make sure to get new data for the trees, foilage"): LANDFIRE 7128, Northern
// California Coastal Scrub, is COYOTE BRUSH's (its BpS description, Jepson eFlora):
//   COYOTE BRUSH       Baccharis pilularis. A dense rounded mound 1-3 m of many stiff grey-brown stems, small toothed
//                      bright green leaves, the female plants' white fluffy seed heads in autumn; on the windy bluffs a
//                      low prostrate mat.
// Every colour one the world's table already holds (the Sierra chaparral's and the pines' own).
// ...AND THE NORTH CASCADES' (user 2026-11-27, "do everything in one go": dia100's forests drew sagebrush and snowberry
// under western hemlock -- its LANDFIRE types had no row here). Their BpS descriptions and the Pojar & MacKinnon flora:
//   VINE MAPLE         Acer circinatum. 2-8 m, many ARCHING, sprawling stems, often rooting where they touch; bright green
//                      palmate leaves of 7-9 lobes -- the understorey of the west slope's hemlock and fir, the talus.
//   SALAL              Gaultheria shallon. A dense low thicket 0.3-2 m of zig-zag red-brown stems, LEATHERY glossy dark green
//                      oval leaves, pinkish-white urn flowers -- the lowland forest floor.
//   DEVIL'S CLUB       Oplopanax horridus. 1-3 m, a few THICK pale spiny stems, upright, crowned by HUGE maple-like leaves
//                      (20-40 cm) and a cone of bright red berries -- the wet seeps and creek bottoms.
//   SITKA ALDER        Alnus viridis ssp. sinuata, slide alder. 1-5 m, many stems BOWED DOWNSLOPE by the snow, glossy dark
//                      green leaves -- the avalanche chutes and wet subalpine slopes.
enum CoSpecies : int { kCoGambelOak = 0, kCoSagebrush = 1, kCoWillow = 2, kCoJuniper = 3, kCoSnowberry = 4,
                       kCoBitterbrush = 5, kCoMahogany = 6, kCoTobaccoBrush = 7, kCoBitterCherry = 8, kCoMisery = 9,
                       kCoDeerBrush = 10, kCoMtnAlder = 11, kCoDogwood = 12, kCoWhiteleafMz = 13, kCoChamise = 14,
                       kCoCoyoteBrush = 15, kCoVineMaple = 16, kCoSalal = 17, kCoDevilsClub = 18, kCoSitkaAlder = 19 };
// (16..19, the North Cascades', take groups 26..29 -- TreeStream::coGroup: 31..39 are full, 30 is the desert's and the
//  Sierra's chaparral ends at 25)
inline constexpr int kCoSpeciesCount = 20;
inline constexpr int kCoFirstPnw = 16;

struct CoLook {
    SgCol twig[3];
    SgCol leaf[4];
    SgCol accent;           // turning leaves / berries (r == 0: none)
    float accentP;          // the share of leaf voxels it takes
    float elLo, elHi;       // the main stems' elevation off the ground (radians)
    float rrLo, rrHi;       // ...and how far from the middle they rise
    float zcLo, zcHi;       // the crown's widest point, a share of the height
    float ezUp;             // how square the top is
    float dens;             // attraction points a cubic voxel
    float leafR;            // a leaf cluster's radius, voxels
    int stemsLo, stemsHi;
    float narrow;           // the crown's width as a share of the box (willow: upright)
};

inline const CoLook &coLook(int sp) {
    static const CoLook k[kCoSpeciesCount] = {
        // GAMBEL OAK
        {{{92, 80, 72}, {116, 102, 90}, {138, 124, 110}},
         {{50, 78, 34}, {64, 94, 42}, {80, 110, 50}, {98, 126, 60}},
         {168, 78, 30}, 0.08f, 0.45f, 1.0f, 0.4f, 1.3f, 0.35f, 0.45f, 2.0f, 0.30f, 1.3f, 7, 10, 1.0f},
        // SAGEBRUSH
        {{{96, 88, 80}, {120, 112, 100}, {142, 134, 120}},
         {{112, 128, 104}, {128, 142, 118}, {146, 158, 134}, {164, 174, 150}},
         {0, 0, 0}, 0.0f, 0.5f, 1.05f, 0.1f, 0.5f, 0.4f, 0.5f, 1.8f, 0.34f, 1.0f, 3, 5, 1.0f},
        // WILLOW
        {{{120, 62, 44}, {140, 78, 52}, {100, 56, 42}},
         {{92, 124, 50}, {110, 140, 60}, {128, 156, 74}, {144, 168, 90}},
         {0, 0, 0}, 0.0f, 1.1f, 1.4f, 0.2f, 0.9f, 0.55f, 0.65f, 1.6f, 0.20f, 1.1f, 8, 12, 0.75f},
        // COMMON JUNIPER
        {{{104, 74, 60}, {126, 92, 72}, {84, 62, 52}},
         {{46, 74, 60}, {58, 88, 70}, {72, 102, 84}, {88, 116, 100}},
         {0, 0, 0}, 0.0f, 0.15f, 0.45f, 0.3f, 1.0f, 0.25f, 0.35f, 2.4f, 0.38f, 1.2f, 5, 8, 1.0f},
        // SNOWBERRY / SERVICEBERRY
        {{{104, 90, 78}, {128, 112, 96}, {86, 74, 66}},
         {{66, 98, 44}, {82, 114, 52}, {100, 130, 62}, {118, 144, 76}},
         {238, 228, 226}, 0.04f, 0.6f, 1.15f, 0.3f, 1.0f, 0.4f, 0.5f, 1.8f, 0.24f, 1.2f, 5, 8, 0.9f},
        // ANTELOPE BITTERBRUSH: sagebrush's twigs, the leaves olive and grey (the oak's and the sagebrush's own)
        // (dull grey-green, dark to a grey top -- the common juniper's and the sagebrush's own; olive beside grey read
        //  as camouflage and the olive snapped to lime, 2026-10-23 renders)
        {{{96, 88, 80}, {120, 112, 100}, {86, 74, 66}},
         {{58, 88, 70}, {72, 102, 84}, {88, 116, 100}, {112, 128, 104}},
         {0, 0, 0}, 0.0f, 0.6f, 1.15f, 0.1f, 0.6f, 0.45f, 0.55f, 1.6f, 0.28f, 0.9f, 5, 8, 1.0f},
        // CURL-LEAF MOUNTAIN MAHOGANY: a few upright stems, a dark leathery crown, the silver seed plumes
        {{{92, 80, 72}, {116, 102, 90}, {86, 74, 66}},
         {{46, 74, 60}, {50, 78, 34}, {58, 88, 70}, {64, 94, 42}},
         {178, 175, 184}, 0.05f, 1.15f, 1.4f, 0.1f, 0.5f, 0.6f, 0.72f, 1.4f, 0.12f, 1.0f, 2, 4, 0.95f},
        // TOBACCO BRUSH: a dense rounded mound, the glossy dark leaves (the red heather's and pinemat's greens), white heads
        {{{86, 68, 58}, {112, 86, 70}, {118, 104, 96}},
         {{34, 70, 38}, {46, 88, 46}, {56, 88, 44}, {60, 104, 54}},
         {236, 228, 222}, 0.03f, 0.5f, 1.1f, 0.2f, 0.8f, 0.45f, 0.55f, 1.8f, 0.32f, 1.2f, 5, 9, 1.0f},
        // BITTER CHERRY: upright slender reddish stems, a thicket, bright green leaves
        {{{118, 62, 44}, {86, 46, 36}, {112, 86, 70}},
         {{88, 122, 46}, {105, 143, 51}, {112, 146, 58}, {136, 166, 70}},
         {0, 0, 0}, 0.0f, 1.15f, 1.4f, 0.2f, 0.9f, 0.55f, 0.7f, 1.5f, 0.18f, 1.0f, 6, 10, 0.8f},
        // MOUNTAIN MISERY: a low flat carpet of fern-like yellow-green
        {{{86, 68, 58}, {112, 86, 70}, {134, 108, 90}},
         {{98, 118, 54}, {105, 143, 51}, {112, 146, 58}, {136, 166, 70}},
         {0, 0, 0}, 0.0f, 0.15f, 0.4f, 0.3f, 1.2f, 0.35f, 0.5f, 2.6f, 0.45f, 1.0f, 6, 10, 1.0f},
        // DEER BRUSH: open, arching, light green, pale flower plumes
        {{{118, 104, 96}, {142, 128, 122}, {112, 86, 70}},
         {{112, 146, 58}, {136, 166, 70}, {160, 186, 90}, {134, 167, 89}},
         {244, 242, 250}, 0.06f, 0.9f, 1.3f, 0.3f, 1.0f, 0.55f, 0.65f, 1.4f, 0.16f, 1.0f, 4, 7, 0.95f},
        // MOUNTAIN ALDER: smooth grey stems in a clump, dark green leaves
        {{{112, 104, 110}, {146, 140, 150}, {74, 74, 79}},
         {{52, 72, 30}, {66, 88, 36}, {82, 115, 47}, {82, 104, 44}},
         {0, 0, 0}, 0.0f, 1.1f, 1.4f, 0.2f, 0.9f, 0.55f, 0.7f, 1.5f, 0.16f, 1.4f, 5, 9, 0.85f},
        // CREEK DOGWOOD: many bright red stems, green leaves, white berries
        {{{118, 62, 44}, {124, 40, 30}, {164, 68, 46}},
         {{88, 122, 46}, {82, 115, 47}, {112, 146, 58}, {105, 143, 51}},
         {236, 228, 222}, 0.03f, 1.0f, 1.35f, 0.2f, 1.0f, 0.5f, 0.62f, 1.6f, 0.20f, 1.2f, 8, 12, 0.9f},
        // WHITELEAF MANZANITA: twisted red-mahogany stems, pale glaucous grey leaves, a few pink bells
        {{{124, 40, 30}, {164, 68, 46}, {82, 30, 26}},
         {{100, 132, 116}, {120, 152, 136}, {140, 170, 156}, {128, 142, 112}},
         {228, 146, 170}, 0.03f, 0.7f, 1.2f, 0.2f, 0.7f, 0.5f, 0.6f, 1.5f, 0.22f, 1.1f, 3, 5, 1.0f},
        // CHAMISE: many stiff stems, dark olive needle-leaf clusters, white flower sprays
        {{{92, 80, 76}, {118, 104, 96}, {86, 68, 58}},
         {{42, 72, 36}, {56, 88, 44}, {66, 88, 36}, {72, 88, 64}},
         {236, 228, 222}, 0.04f, 0.95f, 1.3f, 0.1f, 0.6f, 0.5f, 0.6f, 1.6f, 0.20f, 0.9f, 8, 14, 0.9f},
        // COYOTE BRUSH: a dense rounded mound of many stiff grey-brown stems, small bright green leaves, white seed heads
        {{{104, 96, 84}, {128, 118, 102}, {88, 78, 66}},
         {{58, 92, 38}, {72, 108, 44}, {88, 122, 52}, {66, 98, 46}},
         {232, 228, 214}, 0.03f, 0.7f, 1.25f, 0.2f, 0.8f, 0.45f, 0.55f, 1.7f, 0.30f, 1.0f, 8, 14, 1.0f},
        // VINE MAPLE: many arching green-brown stems, an open spreading crown of bright green palmate leaves
        {{{110, 96, 74}, {92, 104, 64}, {126, 112, 86}},
         {{78, 120, 44}, {94, 136, 52}, {112, 150, 62}, {130, 164, 78}},
         {0, 0, 0}, 0.0f, 0.7f, 1.25f, 0.2f, 1.0f, 0.55f, 0.7f, 1.4f, 0.16f, 1.4f, 5, 9, 0.95f},
        // SALAL: a dense low thicket, zig-zag red-brown stems, leathery glossy dark green leaves, pale urn flowers
        {{{112, 70, 52}, {134, 88, 62}, {96, 60, 46}},
         {{32, 66, 34}, {44, 82, 40}, {56, 96, 46}, {70, 108, 56}},
         {226, 206, 210}, 0.03f, 0.35f, 1.0f, 0.3f, 1.1f, 0.4f, 0.5f, 1.8f, 0.36f, 1.1f, 8, 14, 1.0f},
        // DEVIL'S CLUB: a few thick pale spiny upright stems, the huge leaves high on them, a cone of red berries
        {{{150, 132, 100}, {128, 112, 86}, {170, 152, 118}},
         {{70, 118, 40}, {86, 134, 48}, {104, 150, 58}, {122, 164, 72}},
         {196, 40, 32}, 0.04f, 1.2f, 1.45f, 0.1f, 0.6f, 0.7f, 0.82f, 1.2f, 0.12f, 2.0f, 2, 5, 0.95f},
        // SITKA ALDER: many grey stems bowed low, glossy dark green leaves
        {{{112, 104, 110}, {146, 140, 150}, {90, 88, 92}},
         {{48, 82, 32}, {60, 98, 38}, {76, 112, 46}, {92, 126, 58}},
         {0, 0, 0}, 0.0f, 0.5f, 1.0f, 0.2f, 1.0f, 0.5f, 0.62f, 1.6f, 0.18f, 1.4f, 6, 11, 1.0f},
    };
    return k[std::clamp(sp, 0, kCoSpeciesCount - 1)];
}

inline const char *coSpeciesName(int sp) {
    switch (sp) {
        case kCoGambelOak: return "gambel oak";
        case kCoSagebrush: return "big sagebrush";
        case kCoWillow: return "willow";
        case kCoJuniper: return "common juniper";
        case kCoBitterbrush: return "antelope bitterbrush";
        case kCoMahogany: return "curl-leaf mountain mahogany";
        case kCoTobaccoBrush: return "tobacco brush";
        case kCoBitterCherry: return "bitter cherry";
        case kCoMisery: return "mountain misery";
        case kCoDeerBrush: return "deer brush";
        case kCoMtnAlder: return "mountain alder";
        case kCoDogwood: return "creek dogwood";
        case kCoWhiteleafMz: return "whiteleaf manzanita";
        case kCoChamise: return "chamise";
        case kCoCoyoteBrush: return "coyote brush";
        case kCoVineMaple: return "vine maple";
        case kCoSalal: return "salal";
        case kCoDevilsClub: return "devil's club";
        case kCoSitkaAlder: return "Sitka alder";
        default: return "snowberry";
    }
}

struct CoSlot {
    int species;
    float hM, wM;
};
// (bitterbrush and mahogany, 2026-10-23, appended: every slot before them keeps its index and its seed; the Sierra's
//  own eight, 2026-10-25, the same way)
inline constexpr std::array<CoSlot, 68> kCoSlots{{   // (Big Sur's coyote brush, 2026-11-04, appended: 53..55; the North Cascades' four, 2026-11-27: 56..67)
    {kCoGambelOak, 0.8f, 1.4f},  {kCoGambelOak, 1.2f, 1.9f},  {kCoGambelOak, 1.6f, 2.4f},  {kCoGambelOak, 2.1f, 2.8f},
    {kCoSagebrush, 0.5f, 0.8f},  {kCoSagebrush, 0.7f, 1.1f},  {kCoSagebrush, 0.9f, 1.4f},  {kCoSagebrush, 1.2f, 1.7f},
    {kCoWillow, 1.0f, 1.0f},     {kCoWillow, 1.5f, 1.4f},     {kCoWillow, 2.1f, 1.9f},
    {kCoJuniper, 0.4f, 1.4f},    {kCoJuniper, 0.6f, 2.0f},    {kCoJuniper, 0.8f, 2.6f},
    {kCoSnowberry, 0.6f, 0.9f},  {kCoSnowberry, 0.9f, 1.3f},  {kCoSnowberry, 1.3f, 1.8f},  {kCoSnowberry, 1.8f, 2.2f},
    {kCoSnowberry, 2.2f, 2.4f},
    {kCoBitterbrush, 0.6f, 1.0f}, {kCoBitterbrush, 0.9f, 1.5f}, {kCoBitterbrush, 1.3f, 2.0f}, {kCoBitterbrush, 1.8f, 2.6f},
    {kCoMahogany, 2.0f, 2.0f},    {kCoMahogany, 3.0f, 2.8f},    {kCoMahogany, 4.0f, 3.5f},    {kCoMahogany, 5.0f, 4.2f},
    {kCoTobaccoBrush, 0.8f, 1.2f}, {kCoTobaccoBrush, 1.3f, 1.9f}, {kCoTobaccoBrush, 1.8f, 2.6f}, {kCoTobaccoBrush, 2.4f, 3.2f},
    {kCoBitterCherry, 1.5f, 1.4f}, {kCoBitterCherry, 2.5f, 2.2f}, {kCoBitterCherry, 3.5f, 2.8f},
    {kCoMisery, 0.3f, 1.6f},       {kCoMisery, 0.45f, 2.2f},      {kCoMisery, 0.6f, 3.0f},
    {kCoDeerBrush, 1.2f, 1.4f},    {kCoDeerBrush, 2.0f, 2.2f},    {kCoDeerBrush, 3.0f, 3.0f},
    {kCoMtnAlder, 2.0f, 2.0f},     {kCoMtnAlder, 3.5f, 3.0f},     {kCoMtnAlder, 5.0f, 4.0f},
    {kCoDogwood, 1.2f, 1.4f},      {kCoDogwood, 2.0f, 2.0f},      {kCoDogwood, 3.0f, 2.8f},
    {kCoWhiteleafMz, 1.0f, 1.2f},  {kCoWhiteleafMz, 1.8f, 2.0f},  {kCoWhiteleafMz, 2.8f, 2.8f},  {kCoWhiteleafMz, 3.8f, 3.4f},
    {kCoChamise, 0.8f, 1.0f},      {kCoChamise, 1.4f, 1.6f},      {kCoChamise, 2.2f, 2.2f},
    {kCoCoyoteBrush, 0.5f, 1.6f},  {kCoCoyoteBrush, 1.3f, 1.8f},  {kCoCoyoteBrush, 2.4f, 2.6f},
    {kCoVineMaple, 2.0f, 2.4f},    {kCoVineMaple, 3.5f, 3.6f},    {kCoVineMaple, 5.0f, 4.8f},
    {kCoSalal, 0.5f, 1.2f},        {kCoSalal, 0.9f, 1.8f},        {kCoSalal, 1.5f, 2.4f},
    {kCoDevilsClub, 1.2f, 1.4f},   {kCoDevilsClub, 2.0f, 2.0f},   {kCoDevilsClub, 2.8f, 2.6f},
    {kCoSitkaAlder, 1.5f, 2.2f},   {kCoSitkaAlder, 2.8f, 3.4f},   {kCoSitkaAlder, 4.0f, 4.4f},
}};

inline VoxModel coShrub(uint32_t seed, const CoSlot &sl) {
    const CoLook &k = coLook(sl.species);
    SgRng r(seed);
    const int hx = sgHalf(sl.wM), hy = sgHalf(sl.wM * 0.92f), nz = sgHeight(sl.hM);
    const float H = float(nz - 1);
    SgPal pal;
    const uint8_t t0 = pal.add(k.twig[0]), t1 = pal.add(k.twig[1]), t2 = pal.add(k.twig[2]);
    const uint8_t firstLeaf = pal.next();
    SgRamp gr;
    gr.c = {pal.add(k.leaf[0]), pal.add(k.leaf[1]), pal.add(k.leaf[2]), pal.add(k.leaf[3])}, gr.n = 4;
    const uint8_t firstAccent = pal.next();
    const uint8_t acc = k.accent.r ? pal.add(k.accent) : 0;
    SgGrid g(hx, hy, nz);
    g.firstLeaf = firstLeaf, g.firstAccent = firstAccent;
    const uint32_t hs = sgHash(seed ^ 0xC0105u);

    SgEnv e;
    e.rx = (float(hx) - 0.3f) * k.narrow, e.ry = (float(hy) - 0.3f) * k.narrow;
    e.zc = H * r.range(k.zcLo, k.zcHi), e.up = H - e.zc + 0.2f, e.down = std::max(0.5f, e.zc - 0.3f);
    e.ezUp = k.ezUp, e.zMin = 1.0f;
    // A MOUNTAIN MAHOGANY IS A SMALL TREE (user 2026-10-23: "fix the three weak ones" -- it grew as a green egg on the
    // ground): its crown is the top 60-65% of it, open and lumpy, on a few bare twisted stems
    const bool tree = sl.species == kCoMahogany;
    const SgEnv eStem = e;   // (the stems climb through the whole shape -- the crown's envelope stopped them at the foot)
    if (tree) e.zMin = H * 0.36f, e.down = std::max(0.5f, e.zc - e.zMin);
    sgBurl(g, 1.0f + H * 0.04f, 0, t0, t1, hs);
    std::vector<SgNode> nodes;
    const int ns = r.irange(k.stemsLo, k.stemsHi);
    const float phi0 = r.range(0.0f, 2.0f * kSgPi);
    for (int s = 0; s < ns; ++s) {
        const float az = phi0 + 2.0f * kSgPi * float(s) / float(ns) + r.range(-0.3f, 0.3f);
        const float rr = r.range(k.rrLo, k.rrHi);
        sgMainStem(nodes, r, SgV3{std::cos(az) * rr, std::sin(az) * rr, 0.0f}, az, r.range(k.elLo, k.elHi),
                   std::max(2.0f, H * (tree ? 0.6f : 0.4f)), tree ? 0.32f : 0.25f, s, tree ? eStem : e, 0.95f, 0.0f);
    }
    // (the tree's crown in clumps: attraction only where a coarse noise is high)
    const auto attr = sgAttractors(r, e, tree ? 1.0f : 0.75f, k.dens, [&](SgV3 q) {
        return !tree || sgNoise3(q.x * 0.22f, q.y * 0.22f, q.z * 0.22f, hs ^ 0x3Au) > 0.42f;
    });
    SgGrow gp;
    gp.step = 1.0f, gp.influence = std::max(3.5f, 0.3f * float(std::max(hx, hy))), gp.kill = 1.3f;
    gp.bias = {0, 0, sl.species == kCoWillow ? 0.25f : 0.05f}, gp.wiggle = 0.35f, gp.jitter = 0.2f, gp.stiff = 0.2f;
    gp.zLo = 1.0f, gp.zHi = H, gp.noise = hs ^ 0x9u;
    sgColonize(nodes, attr, gp, r);
    sgPipe(nodes, 0.08f, 0.4f + H * 0.02f);
    for (const SgNode &n : nodes)
        if (n.parent >= 0) {
            const SgNode &p = nodes[size_t(n.parent)];
            sgLimb(g, p.p, n.p, p.r, n.r, [&](int x, int y, int z) -> uint8_t {
                const float h = sgHashF3(x, y, z, hs ^ 0x99u);
                return h < 0.3f ? t0 : (h < 0.8f ? t1 : t2);
            });
        }
    for (size_t i = 0; i < nodes.size(); ++i) {
        const SgNode &n = nodes[i];
        if (n.depth < 2 || n.tips > 30) continue;
        if (tree && n.p.z < e.zMin) continue;   // (no leaves on the bare stems)
        const float rh = r.range(k.leafR * 0.8f, k.leafR * 1.25f);
        sgCluster(g, n.p, rh, rh * 0.85f, tree ? 0.7f : 0.85f, hs ^ uint32_t(i * 2654435761u), &e, 1.06f,
                  [&](int z, float dzn, uint32_t h) {
                      if (acc && sgHashF(sgHash(h ^ 0xACC5u)) < k.accentP) return acc;
                      return gr.at(0.12f + 0.55f * float(z) / H + 0.25f * dzn + (sgHashF(h) - 0.5f) * 0.5f);
                  });
    }
    return sgFinish(g, pal);
}

}  // namespace shrubgen

// The Colorado set, in slot order (kCoSlots); coSpeciesOfSlot names each.
inline std::vector<VoxModel> generateColoradoShrubs(uint32_t seed) {
    using namespace shrubgen;
    std::vector<VoxModel> out;
    out.reserve(kCoSlots.size());
    for (size_t i = 0; i < kCoSlots.size(); ++i) out.push_back(coShrub(sgHash(seed * 37u + 0xC0B0u + uint32_t(i)), kCoSlots[i]));
    return out;
}

}  // namespace v2
