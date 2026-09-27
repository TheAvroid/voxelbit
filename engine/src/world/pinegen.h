// ---------------------------------------------------------------------------
// pinegen.h -- A SIERRA NEVADA PINE FOREST, GROWN INSTEAD OF LOADED.
//
// The pine band is being rebuilt as the forest round Lake Tahoe and the
// Desolation Wilderness: Jeffrey pine, lodgepole pine and western white pine on
// granite, with some red fir. This grows those four species procedurally as
// ordinary VoxModels -- the same Z-up, 10 cm, palette-indexed grids the .vox
// loader returns -- in the nine SLOTS the hand-made pine9/pine_1..9.vox filled,
// at the same sizes, so the density and spacing tuning (and everything else
// that is positional into the pine range) still holds. The .vox files stay on
// disk, unused.
//
// GPU-free, header-only, stdlib only, deterministic in `seed`.
//
//     std::vector<VoxModel> generatePines(uint32_t seed);   // exactly 9, slot order
//     VoxModel generatePinecone(uint32_t seed);              // one 3x3x5 cone
//     bool pineGenSelfCheck(const VoxModel &, std::string *why);
//
// THE SLOTS -- the box each is grown in is the hand-made pine's size
//     0  lodgepole     pine_1  71 x 70 x 264
//     1  Jeffrey       pine_2  82 x 75 x 258
//     2  Jeffrey       pine_3  94 x 86 x 296
//     3  white pine    pine_4  84 x 84 x 276
//     4  red fir       pine_5  90 x 87 x 285
//     5  Jeffrey       pine_6  90 x 87 x 305
//     6  white pine    pine_7  79 x 75 x 247
//     7  lodgepole     pine_8  61 x 59 x 227
//     8  lodgepole     pine_9  73 x 72 x 238
// The crop is symmetric about the trunk, so every width is ODD and never more
// than the box; the height is the box's to the voxel. A crown that fell short
// of 94% of the box on an axis gets one more branch out to the wall, so every
// dimension lands within 90-100% of its slot (tests/pinegen_probe.cpp checks
// 21 seeds). MEASURED over 12 seeds: 10k-19k voxels for a lodgepole, 20k-37k
// for the Jeffrey and white pines, 28k-53k for the fir, against 23k-38k for
// the hand-made set; 60-75 ms for all nine, single-threaded, -O2.
//
// THE SPECIES
//   JEFFREY     straight thick trunk, cinnamon-orange bark in big vertical
//               plates with dark recessed fissures; self-pruned, so the lower
//               ~40% is bare but for a few grey snags; an OPEN, irregular crown
//               (a quarter of the whorl branches are missing) of long limbs that
//               sag and then sweep up, ending in upturned bottle-brush tufts.
//   LODGEPOLE   slender straight grey-brown trunk with thin scaly bark, a
//               narrow short crown in the top ~45%, and the dead lower branches
//               it keeps in a stand -- many grey stubs, and the lowest whorls of
//               the crown dead.
//   WHITE PINE  small checkered plates below, smooth grey above; distinct whorls
//               of long horizontal branches that curve up at the ends, a little
//               narrower crown than the Jeffrey.
//   RED FIR     dense symmetric spire, whorls of layered flat sprays to low down
//               (not tufts: a fir's needles line the twig), deep red-brown
//               furrowed bark below, grey above.
//
// WHAT THE ENGINE RELIES ON, AND HOW EACH IS GUARANTEED (the conventions of the
// earlier treegen.h, which grew the tropical set the same way)
//   * NOTHING FLOATS: after growing, a 26-connected flood from the z=0 layer
//     keeps what it reaches and deletes the rest.
//   * z=0 is the trunk foot, and the crop is SYMMETRIC about it in x and y, so
//     the base sits at (sx/2, sy/2).
//   * Needles are green-dominant (g >= max(r,b)+8), bark never is
//     (g+5 <= max(r,b)) -- voxelworld.h's classifier is c[1]>c[0]&&c[1]>c[2],
//     and a colour near that line would flip class under the palette match.
//   * Wood wins over needles: a needle write never overwrites anything, a wood
//     write always does, so limbs run unbroken through the tufts.
//   * A SMALL PALETTE, AND MOSTLY COLOURS THE TABLE ALREADY HOLDS. The global
//     colour table is 255 entries and has been full before. Every model uses
//     <= 10 colours; the pine9 bark ramp, pine9 needle greens and the
//     birch/oak greens are reused EXACTLY. Five colours are new to the table
//     (see kPgNewColours below): the Jeffrey/fir cinnamon and red-brown, the
//     fissure dark, and two blue-greens.
//
// Every helper lives in v2::pinegen and every type is Pg-prefixed: v2 already
// has an Rng and a dozen other common names.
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

namespace pinegen {

inline constexpr float kPgPi = 3.14159265358979f;

// -- small vector ------------------------------------------------------------
struct PgV3 {
    float x = 0, y = 0, z = 0;
};
inline PgV3 operator+(PgV3 a, PgV3 b) { return {a.x + b.x, a.y + b.y, a.z + b.z}; }
inline PgV3 operator-(PgV3 a, PgV3 b) { return {a.x - b.x, a.y - b.y, a.z - b.z}; }
inline PgV3 operator*(PgV3 a, float s) { return {a.x * s, a.y * s, a.z * s}; }
inline float pgDot(PgV3 a, PgV3 b) { return a.x * b.x + a.y * b.y + a.z * b.z; }
inline float pgLen(PgV3 a) { return std::sqrt(pgDot(a, a)); }
inline PgV3 pgNorm(PgV3 a) {
    const float l = pgLen(a);
    return l > 1e-6f ? a * (1.0f / l) : PgV3{0, 0, 1};
}
inline PgV3 pgBez(PgV3 a, PgV3 c, PgV3 b, float t) {
    const float u = 1.0f - t;
    return a * (u * u) + c * (2.0f * u * t) + b * (t * t);
}
inline PgV3 pgBezTan(PgV3 a, PgV3 c, PgV3 b, float t) {
    return pgNorm((c - a) * (2.0f * (1.0f - t)) + (b - c) * (2.0f * t));
}

// -- hashing, rng, noise -------------------------------------------------------
inline uint32_t pgHash(uint32_t a) {  // lowbias32
    a ^= a >> 16;
    a *= 0x7feb352du;
    a ^= a >> 15;
    a *= 0x846ca68bu;
    a ^= a >> 16;
    return a;
}
inline uint32_t pgHash3(int x, int y, int z, uint32_t s) {
    return pgHash(uint32_t(x) * 0x8da6b343u ^
                  pgHash(uint32_t(y) * 0xd8163841u ^ pgHash(uint32_t(z) * 0xcb1ab31fu ^ s)));
}
inline float pgHashF(uint32_t h) { return float(h >> 8) * (1.0f / 16777216.0f); }

struct PgRng {
    uint64_t s;
    explicit PgRng(uint64_t seed) : s(seed * 0x9E3779B97F4A7C15ull + 0x632BE59BD9B4E019ull) {}
    uint32_t next() {
        uint64_t z = (s += 0x9E3779B97F4A7C15ull);
        z = (z ^ (z >> 30)) * 0xBF58476D1CE4E5B9ull;
        z = (z ^ (z >> 27)) * 0x94D049BB133111EBull;
        return uint32_t((z ^ (z >> 31)) >> 32);
    }
    float f() { return pgHashF(next()); }
    float range(float a, float b) { return a + (b - a) * f(); }
    int irange(int a, int b) { return a + int(next() % uint32_t(b - a + 1)); }  // inclusive
    PgV3 unit() {  // roughly uniform direction
        for (int i = 0; i < 8; ++i) {
            const PgV3 v{range(-1, 1), range(-1, 1), range(-1, 1)};
            const float l2 = pgDot(v, v);
            if (l2 > 0.05f && l2 <= 1.0f) return v * (1.0f / std::sqrt(l2));
        }
        return {0, 0, 1};
    }
};

// 3D value noise in [0,1], smooth-stepped trilinear.
inline float pgNoise3(float x, float y, float z, uint32_t s) {
    const float fx0 = std::floor(x), fy0 = std::floor(y), fz0 = std::floor(z);
    const int xi = int(fx0), yi = int(fy0), zi = int(fz0);
    float fx = x - fx0, fy = y - fy0, fz = z - fz0;
    fx = fx * fx * (3 - 2 * fx);
    fy = fy * fy * (3 - 2 * fy);
    fz = fz * fz * (3 - 2 * fz);
    auto L = [&](int a, int b, int c) { return pgHashF(pgHash3(xi + a, yi + b, zi + c, s)); };
    const float x00 = L(0, 0, 0) + (L(1, 0, 0) - L(0, 0, 0)) * fx;
    const float x10 = L(0, 1, 0) + (L(1, 1, 0) - L(0, 1, 0)) * fx;
    const float x01 = L(0, 0, 1) + (L(1, 0, 1) - L(0, 0, 1)) * fx;
    const float x11 = L(0, 1, 1) + (L(1, 1, 1) - L(0, 1, 1)) * fx;
    const float y0 = x00 + (x10 - x00) * fy, y1 = x01 + (x11 - x01) * fy;
    return y0 + (y1 - y0) * fz;
}

// -- colours -------------------------------------------------------------------
struct PgCol {
    uint8_t r, g, b;
};
// Already in the table: the pine9 bark ramp (also the oak and cherry bark) ...
inline constexpr PgCol kPgW0{94, 73, 53}, kPgW1{112, 86, 63}, kPgW2{129, 99, 72}, kPgW3{146, 113, 82};
// ... the birch's dark grey (dead wood; g+5 <= b exactly) ...
inline constexpr PgCol kPgGrey{74, 74, 79};
// ... the pine9 needles (yellow-olive: the lodgepole) ...
inline constexpr PgCol kPgN0{58, 83, 0}, kPgN1{74, 98, 2}, kPgN2{87, 112, 5}, kPgN4{102, 119, 23};
// ... and the birch/oak greens.
inline constexpr PgCol kPgB0{80, 112, 47}, kPgB2{107, 141, 77}, kPgB4{82, 115, 47};
// NEW to the table -- five colours, all more than kModelMatch (16) from any
// entry above, so they mint rather than fold:
inline constexpr PgCol kPgOrange{170, 102, 64};   // Jeffrey plate, cinnamon
inline constexpr PgCol kPgRedBrown{138, 80, 54};  // Jeffrey plate / red fir ridge
inline constexpr PgCol kPgFissure{60, 44, 36};    // the dark in the fissures
inline constexpr PgCol kPgBG0{40, 72, 52};        // deep blue-green needle
inline constexpr PgCol kPgBG1{58, 92, 68};        // blue-green needle
inline constexpr std::array<PgCol, 5> kPgNewColours{kPgOrange, kPgRedBrown, kPgFissure, kPgBG0, kPgBG1};

// Wood colours are added first, needles after; the grid's firstLeaf splits them.
struct PgPal {
    std::vector<std::array<uint8_t, 3>> c;
    uint8_t add(PgCol k) {
        c.push_back({k.r, k.g, k.b});
        return uint8_t(c.size());
    }
};

// -- the working grid ----------------------------------------------------------
// Coordinates handed to put() are RELATIVE to the trunk foot: x,y centred on
// it, z = 0 at the ground. Anything outside the box is dropped, so the box IS
// the slot's size limit.
struct PgGrid {
    int nx, ny, nz, cx, cy;
    uint8_t firstLeaf = 255;
    std::vector<uint8_t> v;
    PgGrid(int halfX, int halfY, int height)
        : nx(2 * halfX + 1), ny(2 * halfY + 1), nz(height), cx(halfX), cy(halfY),
          v(size_t(nx) * ny * nz, 0) {}
    size_t idx(int gx, int gy, int gz) const { return size_t(gx) + size_t(gy) * nx + size_t(gz) * nx * ny; }
    void put(int x, int y, int z, uint8_t c) {
        const int gx = x + cx, gy = y + cy;
        if (gx < 0 || gy < 0 || z < 0 || gx >= nx || gy >= ny || z >= nz || !c) return;
        uint8_t &d = v[idx(gx, gy, z)];
        if (c >= firstLeaf) {
            if (!d) d = c;  // a needle never overwrites
        } else {
            d = c;  // wood always does
        }
    }
    void putf(PgV3 p, uint8_t c) { put(int(std::lround(p.x)), int(std::lround(p.y)), int(std::lround(p.z)), c); }
};

// A 26-connected polyline: steps of <= 0.5 voxel on every axis.
template <class F>
inline void pgLine(PgV3 a, PgV3 b, F &&plot) {
    const PgV3 d = b - a;
    const float m = std::max({std::fabs(d.x), std::fabs(d.y), std::fabs(d.z)});
    const int n = int(std::ceil(m * 2.0f)) + 1;
    for (int i = 0; i <= n; ++i) {
        const PgV3 p = a + d * (float(i) / float(n));
        plot(int(std::lround(p.x)), int(std::lround(p.y)), int(std::lround(p.z)), float(i) / float(n));
    }
}

// Tapered capsule a->b, radius ra->rb (+0.35 so r=0 is still the line itself).
inline void pgLimb(PgGrid &g, PgV3 a, PgV3 b, float ra, float rb, uint8_t c) {
    pgLine(a, b, [&](int x, int y, int z, float) { g.put(x, y, z, c); });
    if (std::max(ra, rb) < 0.5f) return;  // a one-voxel line: done
    const float rm = std::max(ra, rb) + 1.0f;
    const int x0 = int(std::floor(std::min(a.x, b.x) - rm)), x1 = int(std::ceil(std::max(a.x, b.x) + rm));
    const int y0 = int(std::floor(std::min(a.y, b.y) - rm)), y1 = int(std::ceil(std::max(a.y, b.y) + rm));
    const int z0 = int(std::floor(std::min(a.z, b.z) - rm)), z1 = int(std::ceil(std::max(a.z, b.z) + rm));
    const PgV3 ab = b - a;
    const float l2 = std::max(1e-6f, pgDot(ab, ab));
    for (int z = z0; z <= z1; ++z)
        for (int y = y0; y <= y1; ++y)
            for (int x = x0; x <= x1; ++x) {
                const PgV3 p{float(x), float(y), float(z)};
                const float t = std::clamp(pgDot(p - a, ab) / l2, 0.0f, 1.0f);
                const PgV3 dd = p - (a + ab * t);
                const float r = ra + (rb - ra) * t + 0.35f;
                if (pgDot(dd, dd) <= r * r) g.put(x, y, z, c);
            }
}

// Keep the 26-connected component(s) reached from z=0, delete the rest, crop
// symmetric about the trunk foot, and emit the model.
inline VoxModel pgFinish(PgGrid &g, const PgPal &pal) {
    const int nx = g.nx, ny = g.ny, nz = g.nz;
    std::vector<uint32_t> stack;
    stack.reserve(1 << 16);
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
    if (mxx < 0) {  // cannot happen for a grown tree; keep the contract anyway
        m.sx = m.sy = m.sz = 1;
        m.m.assign(1, 0);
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
// SPECIES
// ============================================================================
enum PgKind : int { kPgJeffrey = 0, kPgLodgepole = 1, kPgWhitePine = 2, kPgRedFir = 3 };

inline const char *pgKindName(int k) {
    switch (k) {
        case kPgJeffrey: return "Jeffrey pine";
        case kPgLodgepole: return "lodgepole pine";
        case kPgWhitePine: return "western white pine";
        case kPgRedFir: return "red fir";
        default: return "?";
    }
}

struct PgSpecies {
    float r0a, r0b;            // trunk radius at breast height, voxels
    float baseA, baseB;        // lowest live whorl, fraction of H
    float gapA, gapB;          // whorl spacing, voxels
    int nbA, nbB;              // branches per whorl
    float skip;                // chance a whorl branch is missing
    float lenExp;              // crown profile (1-u)^lenExp
    float jitA, jitB;          // per-branch length factor
    float pitchLo, pitchHi;    // initial slope (dz per horizontal) bottom..top of crown
    float dip, rise;           // sag in the middle, upturn at the tip (fractions of L)
    float twigUp, twigLen, twigGap;
    float tuftLen;
    int tuftN;
    bool spray;                // fir: needles line the twigs, flat
    int snagA, snagB;          // dead stubs on the bare trunk
    float deadFrac;            // bottom fraction of the crown whose branches may be dead
    float deadChance;
    float rMax;                // thickest branch radius
    float reach;               // fraction of the box the longest branch reaches
    float twigFrom;            // needles only on the branch beyond this fraction
};

inline PgSpecies pgSpecies(int kind) {
    PgSpecies s{};
    switch (kind) {
        case kPgJeffrey:
            s = {3.6f, 4.4f, 0.36f, 0.46f, 7.5f, 11.5f, 3, 5, 0.33f, 0.55f, 0.55f, 1.1f, -0.25f, 0.65f,
                 0.16f, 0.34f, 0.75f, 5.0f, 3.4f, 3.6f, 16, false, 3, 6, 0.10f, 0.35f, 1.5f, 1.0f, 0.5f};
            break;
        case kPgLodgepole:
            s = {2.3f, 2.9f, 0.52f, 0.60f, 5.0f, 7.5f, 4, 5, 0.12f, 0.8f, 0.72f, 1.0f, -0.2f, 0.45f,
                 0.20f, 0.20f, 0.45f, 3.5f, 2.6f, 2.6f, 11, false, 10, 18, 0.25f, 0.6f, 0.9f, 1.0f, 0.3f};
            break;
        case kPgWhitePine:
            s = {3.0f, 3.5f, 0.30f, 0.38f, 8.5f, 12.0f, 4, 5, 0.2f, 0.7f, 0.8f, 1.05f, -0.08f, 0.3f,
                 0.10f, 0.35f, 0.35f, 4.0f, 2.8f, 3.0f, 13, false, 3, 6, 0.10f, 0.4f, 1.1f, 1.0f, 0.4f};
            break;
        default:  // red fir
            s = {3.5f, 4.1f, 0.10f, 0.16f, 5.0f, 7.0f, 5, 6, 0.05f, 1.0f, 0.78f, 1.04f, -0.32f, 0.12f,
                 0.12f, 0.12f, 0.10f, 5.0f, 2.4f, 2.0f, 0, true, 2, 4, 0.12f, 0.5f, 1.1f, 1.0f, 0.1f};
            break;
    }
    return s;
}

// One tree, grown in a box of (2*hx+1) x (2*hy+1) x H.
inline VoxModel pgTree(uint32_t seed, int kind, int hx, int hy, int H) {
    const PgSpecies sp = pgSpecies(kind);
    PgRng r(seed);
    PgPal pal;

    // -- palette: wood first, then needles, dark to light --------------------
    uint8_t cA = 0, cB = 0, cC = 0, cFis = 0, cDead = 0, cLimb = 0, cLimb2 = 0;
    std::vector<uint8_t> greens;
    switch (kind) {
        case kPgJeffrey:
            cA = pal.add(kPgOrange), cB = pal.add(kPgRedBrown), cC = pal.add(kPgW3);
            cFis = pal.add(kPgFissure), cDead = pal.add(kPgGrey), cLimb = pal.add(kPgW0);
            cLimb2 = cB;
            break;
        case kPgLodgepole:
            cA = pal.add(kPgW2), cB = pal.add(kPgW1), cC = pal.add(kPgW3);
            cDead = pal.add(kPgGrey), cLimb = pal.add(kPgW0), cFis = cLimb, cLimb2 = cB;
            break;
        case kPgWhitePine:
            cA = pal.add(kPgW0), cB = pal.add(kPgGrey), cC = pal.add(kPgW1);
            cFis = pal.add(kPgFissure), cDead = cB, cLimb = cA, cLimb2 = cC;
            break;
        default:
            cA = pal.add(kPgRedBrown), cB = pal.add(kPgW1), cC = pal.add(kPgW0);
            cFis = pal.add(kPgFissure), cDead = pal.add(kPgGrey), cLimb = cC, cLimb2 = cB;
            break;
    }
    const uint8_t firstLeaf = uint8_t(pal.c.size() + 1);
    switch (kind) {
        case kPgJeffrey:
            greens = {pal.add(kPgBG0), pal.add(kPgBG1), pal.add(kPgB4), pal.add(kPgB2)};
            break;
        case kPgLodgepole:
            greens = {pal.add(kPgN0), pal.add(kPgN1), pal.add(kPgN2), pal.add(kPgN4)};
            break;
        case kPgWhitePine:
            greens = {pal.add(kPgBG0), pal.add(kPgBG1), pal.add(kPgB0), pal.add(kPgB2)};
            break;
        default:
            greens = {pal.add(kPgBG0), pal.add(kPgBG1), pal.add(kPgB4), pal.add(kPgN1)};
            break;
    }
    const int nG = int(greens.size());
    auto green = [&](float s) { return greens[size_t(std::clamp(int(s * nG), 0, nG - 1))]; };

    PgGrid g(hx, hy, H);
    g.firstLeaf = firstLeaf;

    // -- the trunk -------------------------------------------------------------
    const float r0 = r.range(sp.r0a, sp.r0b);
    const float zTop = float(H) - r.range(2.0f, 3.5f);  // the leader tuft fills the rest
    const float crownBase = float(H) * r.range(sp.baseA, sp.baseB);
    const float wa = r.range(0.4f, 1.6f), wf1 = r.range(0.015f, 0.03f), wf2 = r.range(0.012f, 0.025f);
    const float wp1 = r.range(0.0f, 6.28f), wp2 = r.range(0.0f, 6.28f);
    auto centre = [&](float z) {
        const float fade = std::min(1.0f, z / 30.0f);  // the foot stays on the centre
        return PgV3{wa * fade * (std::sin(z * wf1 + wp1) - std::sin(wp1)),
                    wa * fade * (std::sin(z * wf2 + wp2) - std::sin(wp2)), z};
    };
    auto radius = [&](float z) {
        const float t = std::clamp(z / zTop, 0.0f, 1.0f);
        return 0.3f + (r0 - 0.3f) * std::pow(1.0f - t, 0.85f) + r0 * 0.4f * std::exp(-z / (r0 * 1.3f));
    };

    // Bark: plates on an unrolled cylinder of fixed circumference, so a plate
    // is a plate all the way up and the seam at +-pi is just another fissure.
    const uint32_t bs = pgHash(seed ^ 0xb5297a4du);
    struct PlateSpec {
        float pw, ph, fu, fv;
        bool relief;
    };
    PlateSpec ps{};
    switch (kind) {
        case kPgJeffrey: ps = {4.6f, 11.0f, 0.24f, 0.13f, true}; break;
        case kPgWhitePine: ps = {3.0f, 3.4f, 0.26f, 0.24f, true}; break;
        case kPgRedFir: ps = {3.8f, 17.0f, 0.32f, 0.06f, true}; break;
        default: ps = {3.0f, 5.0f, 0.0f, 0.0f, false}; break;
    }
    const int ncol = std::max(5, int(std::lround(2.0f * kPgPi * r0 / std::max(1.0f, ps.pw))));
    const float smoothAbove = kind == kPgWhitePine ? crownBase + 10.0f
                              : kind == kPgRedFir ? float(H) * 0.55f
                                                  : 1e9f;
    // returns the colour, and whether this column of the surface is recessed
    auto bark = [&](int X, int Y, int z, float fx, float fy, bool *fissure) -> uint8_t {
        *fissure = false;
        if (kind == kPgLodgepole || float(z) > smoothAbove) {
            const float n = pgNoise3(X * 0.45f, Y * 0.45f, z * 0.2f, bs);
            const uint32_t h = pgHash3(X, Y, z, bs);
            if (kind == kPgLodgepole) {
                if (pgHashF(h) < 0.06f) return cC;
                return n > 0.64f ? cDead : (n < 0.3f ? cB : cA);
            }
            if (kind == kPgWhitePine) return n > 0.4f ? cB : cC;  // smooth grey
            return n > 0.45f ? cDead : cB;                         // fir: grey upper bole
        }
        const float th = std::atan2(fy, fx) + kPgPi;  // 0..2pi
        const float cu = th / (2.0f * kPgPi) * float(ncol);
        const int col = int(cu) % ncol;
        const float fu = cu - std::floor(cu);
        const float off = pgHashF(pgHash(uint32_t(col) * 0x9e3779b9u ^ bs)) * ps.ph;
        const float cv = (float(z) + off) / ps.ph;
        const int row = int(std::floor(cv));
        const float fv = cv - std::floor(cv);
        if (fu < ps.fu || fv < ps.fv) {
            *fissure = true;
            return cFis;
        }
        const float h = pgHashF(pgHash3(col, row, 7, bs));
        const float fleck = pgHashF(pgHash3(X, Y, z, bs ^ 0x51u));
        switch (kind) {
            case kPgJeffrey:
                if (fleck < 0.08f) return cB;
                return h < 0.48f ? cA : (h < 0.84f ? cB : cC);
            case kPgWhitePine:
                return h < 0.45f ? cB : (h < 0.82f ? cA : cC);
            default:  // red fir
                if (fleck < 0.06f) return cC;
                return h < 0.62f ? cA : (h < 0.9f ? cB : cC);
        }
    };

    for (int z = 0; z <= int(zTop); ++z) {
        const PgV3 c = centre(float(z));
        const float rad = radius(float(z));
        const int ri = int(std::ceil(rad)) + 1;
        const int X0 = int(std::lround(c.x)), Y0 = int(std::lround(c.y));
        for (int dy = -ri; dy <= ri; ++dy)
            for (int dx = -ri; dx <= ri; ++dx) {
                const int X = X0 + dx, Y = Y0 + dy;
                const float fx = float(X) - c.x, fy = float(Y) - c.y;
                const float d = std::sqrt(fx * fx + fy * fy);
                if (d > rad + 0.3f) continue;
                bool fis = false;
                const uint8_t col = bark(X, Y, z, fx, fy, &fis);
                // a fissure is the plate's edge sunk one voxel -- relief, not paint
                if (fis && ps.relief && rad > 2.2f && d > rad - 0.7f) continue;
                g.put(X, Y, z, col);
            }
    }

    // -- needle tufts (pines) ----------------------------------------------------
    // A bottle-brush: strands of needles radiating forward and up from a twig
    // end, round a small dark core. Strands are lines, so the tuft is always
    // connected to its twig and always has light through it.
    auto tuft = [&](PgV3 p, PgV3 f, float len, int n, float bright, uint32_t h) {
        PgRng tr(h);
        for (int dz = -1; dz <= 1; ++dz)
            for (int dy = -1; dy <= 1; ++dy)
                for (int dx = -1; dx <= 1; ++dx)
                    if (std::abs(dx) + std::abs(dy) + std::abs(dz) <= 1 && tr.f() < 0.8f)
                        g.putf(p + PgV3{float(dx), float(dy), float(dz)}, green(bright - 0.3f));
        for (int i = 0; i < n; ++i) {
            const PgV3 u = tr.unit();
            const PgV3 d = pgNorm(f * 0.9f + u * 1.05f + PgV3{0, 0, sp.twigUp * 0.6f});
            const float l = len * tr.range(0.55f, 1.0f);
            const float base = bright + 0.3f * d.z + tr.range(-0.2f, 0.2f);
            const PgV3 s = p - f * tr.range(0.0f, 1.5f);
            pgLine(s, s + d * l, [&](int x, int y, int z, float t) { g.put(x, y, z, green(base + 0.25f * t)); });
        }
    };
    // A fir spray: needles in two flat ranks either side of the twig, and a
    // shorter rank curving up off its top. Lined along the whole twig.
    auto spray = [&](PgV3 a, PgV3 b, float bright, uint32_t h) {
        const PgV3 d = pgNorm(b - a);
        PgV3 side = pgNorm(PgV3{-d.y, d.x, 0});
        const float L = pgLen(b - a);
        const int n = std::max(1, int(L * 1.5f));
        for (int i = 0; i <= n; ++i) {
            const float t = float(i) / float(n);
            const PgV3 p = a + (b - a) * t;
            const int w = t > 0.85f ? 1 : 2;
            for (int sg = -1; sg <= 1; sg += 2)
                for (int k = 1; k <= w; ++k) {
                    const uint32_t hh = pgHash(h + uint32_t(i * 8 + k * 2 + (sg > 0)));
                    if (pgHashF(hh) > 0.75f) continue;
                    const PgV3 q = p + side * (float(sg) * float(k)) + PgV3{0, 0, k == w ? 0.35f : 0.0f};
                    g.putf(q, green(bright + (pgHashF(hh >> 3) - 0.5f) * 0.5f));
                }
            if (pgHashF(pgHash(h ^ uint32_t(i * 131))) < 0.55f) g.putf(p + PgV3{0, 0, 1}, green(bright + 0.3f));
            if (t > 0.2f && t < 0.8f && pgHashF(pgHash(h ^ uint32_t(i * 173))) < 0.25f)
                g.putf(p + PgV3{0, 0, 2}, green(bright + 0.4f));
            if (pgHashF(pgHash(h ^ uint32_t(i * 257))) < 0.3f) g.putf(p + PgV3{0, 0, -1}, green(bright - 0.35f));
        }
    };

    // -- a branch: sag, then sweep up; twigs along its outer part ---------------
    // `u` is the height in the crown (0 bottom, 1 top); `dead` makes it a grey
    // skeleton with twig stubs and no needles.
    uint32_t hs = pgHash(seed ^ 0x3c6ef372u);
    auto boxReach = [&](float az) {  // distance to the box edge along az
        const float c = std::cos(az), s = std::sin(az);
        return 1.0f / std::sqrt(c * c / float(hx * hx) + s * s / float(hy * hy));
    };
    float reachX = 0.0f, reachY = 0.0f;  // furthest live tip from the axis, per axis
    auto branch = [&](PgV3 A, float az, float L, float u, bool dead, float rb, bool fork) {
        const PgV3 h{std::cos(az), std::sin(az), 0};
        const float pitch = sp.pitchLo + (sp.pitchHi - sp.pitchLo) * u + r.range(-0.12f, 0.12f);
        const float dip = L * sp.dip * (1.0f - 0.6f * u) * r.range(0.6f, 1.3f);
        const float rise = L * (sp.rise + 0.25f * u) * r.range(0.7f, 1.3f) * (dead ? 0.3f : 1.0f);
        PgV3 B = A + h * L + PgV3{0, 0, L * pitch + rise};
        B.z = std::min(B.z, float(H) - 1.5f - sp.tuftLen);  // no tuft sheared flat by the box top
        const PgV3 C = A + h * (L * 0.5f) + PgV3{0, 0, L * pitch * 0.5f - dip};
        if (!dead) {
            reachX = std::max(reachX, std::fabs(B.x));
            reachY = std::max(reachY, std::fabs(B.y));
        }
        const uint8_t wc = dead ? cDead : (u < 0.35f && rb > 0.9f ? cLimb2 : cLimb);
        const int nseg = std::max(2, int(L / 4.0f));
        for (int i = 0; i < nseg; ++i) {
            const float t0 = float(i) / nseg, t1 = float(i + 1) / nseg;
            pgLimb(g, pgBez(A, C, B, t0), pgBez(A, C, B, t1), rb * (1.0f - 0.8f * t0), rb * (1.0f - 0.8f * t1), wc);
        }
        const float bright = 0.25f + 0.45f * u;
        // twigs
        const float tw0 = dead ? 0.4f : (L > 14.0f ? sp.twigFrom : 0.1f);
        const float arc = L * 1.05f;
        const float gap = sp.twigGap * r.range(0.85f, 1.15f);
        int side = (r.next() & 1) ? 1 : -1;
        for (float s = tw0 * arc; s < arc - 1.0f; s += gap) {
            const float t = s / arc;
            const PgV3 p = pgBez(A, C, B, t);
            const PgV3 tan = pgBezTan(A, C, B, t);
            const PgV3 perp = pgNorm(PgV3{-tan.y, tan.x, 0});
            side = -side;
            const float a = r.range(0.7f, 1.25f);
            const PgV3 td = pgNorm(tan * std::cos(a) + perp * (std::sin(a) * float(side)) +
                                   PgV3{0, 0, sp.twigUp * r.range(0.5f, 1.2f)});
            // a fir's sprays are a flat fan, longest mid-branch; a pine's
            // twigs shorten toward the tip
            const float along = sp.spray ? 0.45f + 0.55f * std::sin(kPgPi * t) : 1.0f - 0.45f * t;
            const float tl = sp.twigLen * r.range(0.6f, 1.15f) * along * std::min(1.0f, 0.4f + L / 25.0f);
            const PgV3 e = p + td * (dead ? tl * 0.5f : tl);
            pgLine(p, e, [&](int x, int y, int z, float) { g.put(x, y, z, dead ? cDead : cLimb); });
            if (dead) continue;
            hs = pgHash(hs + 1u);
            if (sp.spray) {
                spray(p, e, bright, hs);
            } else {
                tuft(e, td, sp.tuftLen, sp.tuftN, bright, hs);
                if (tl > 3.0f && pgHashF(hs >> 5) < 0.5f)
                    tuft(p + td * (tl * 0.5f), td, sp.tuftLen * 0.7f, sp.tuftN / 2, bright - 0.1f, hs ^ 0x77u);
            }
        }
        if (dead) return;
        const PgV3 tipDir = pgNorm(pgBezTan(A, C, B, 1.0f) + PgV3{0, 0, 0.4f});
        hs = pgHash(hs + 1u);
        if (sp.spray) {
            spray(pgBez(A, C, B, 0.4f), B, bright, hs);
            spray(B, B + tipDir * 2.5f, bright + 0.1f, hs ^ 9u);
            pgLine(B, B + tipDir * 2.5f, [&](int x, int y, int z, float) { g.put(x, y, z, cLimb); });
        } else {
            tuft(B, tipDir, sp.tuftLen * 1.15f, sp.tuftN + 4, bright + 0.1f, hs);
        }
        // long lower limbs fork once or twice: the pines' clumps are forks
        if (fork && L > 16.0f && !sp.spray) {
            const int nf = L > 26.0f ? 2 : 1;
            for (int k = 0; k < nf; ++k) {
                const float t = r.range(0.4f, 0.7f);
                const PgV3 p = pgBez(A, C, B, t);
                const float faz = az + r.range(0.35f, 0.8f) * ((k & 1) ? -1.0f : 1.0f);
                const float fl = L * (1.0f - t) * r.range(0.55f, 0.85f);
                const PgV3 fh{std::cos(faz), std::sin(faz), 0};
                const PgV3 fb = p + fh * fl + PgV3{0, 0, fl * (0.35f + sp.rise)};
                const PgV3 fc = p + fh * (fl * 0.5f) + PgV3{0, 0, -fl * 0.05f};
                const float fr = std::max(0.0f, rb * 0.4f);
                pgLimb(g, p, fc, fr, fr * 0.6f, cLimb);
                pgLimb(g, fc, fb, fr * 0.6f, 0.0f, cLimb);
                for (float s = 0.3f; s < 1.0f; s += gap / std::max(4.0f, fl)) {
                    const PgV3 q = pgBez(p, fc, fb, s);
                    const PgV3 tn = pgBezTan(p, fc, fb, s);
                    side = -side;
                    const PgV3 pr = pgNorm(PgV3{-tn.y, tn.x, 0});
                    const PgV3 td = pgNorm(tn * 0.5f + pr * (0.85f * float(side)) + PgV3{0, 0, sp.twigUp});
                    const PgV3 e = q + td * (sp.twigLen * r.range(0.5f, 0.9f));
                    pgLine(q, e, [&](int x, int y, int z, float) { g.put(x, y, z, cLimb); });
                    hs = pgHash(hs + 1u);
                    tuft(e, td, sp.tuftLen, sp.tuftN, bright, hs);
                }
                hs = pgHash(hs + 1u);
                tuft(fb, pgNorm(fh + PgV3{0, 0, 0.8f}), sp.tuftLen * 1.1f, sp.tuftN + 2, bright + 0.1f, hs);
            }
        }
    };

    // -- whorls ------------------------------------------------------------------
    const float crownTop = zTop - 2.0f;
    const float roundTop = kind == kPgJeffrey ? r.range(1.0f, 2.2f) : 1.0f;
    auto spawn = [&](float z, float az, float jit, bool mayDie) {
        const float u = std::clamp((z - crownBase) / (crownTop - crownBase), 0.0f, 1.0f);
        const float rad = radius(z);
        float prof = std::pow(std::max(0.0f, 1.0f - std::pow(u, roundTop)), sp.lenExp);
        prof = std::max(prof, 0.06f);
        // jit <= 0: told to reach the box; <= -2: right to its wall
        const float edge = jit <= -2.0f ? boxReach(az) - 1.5f : boxReach(az) * sp.reach - sp.tuftLen * 0.7f - 1.0f;
        if (jit <= 0.0f) prof = 1.0f, jit = 1.0f;
        const float L = std::max(2.5f, edge * prof * jit - rad * 0.5f);
        const bool dead = mayDie && u < sp.deadFrac && r.f() < sp.deadChance;
        const float rb = std::min({sp.rMax, 0.25f + L * 0.03f, rad * 0.6f});
        const PgV3 A = centre(z) + PgV3{std::cos(az), std::sin(az), 0} * (rad * 0.5f);
        branch(A, az, dead ? L * r.range(0.4f, 0.75f) : L, u, dead, rb, true);
    };
    float z = crownBase;
    float azW = r.range(0.0f, 6.28f);
    while (z < crownTop) {
        const float u = std::clamp((z - crownBase) / (crownTop - crownBase), 0.0f, 1.0f);
        const int nb = r.irange(sp.nbA, sp.nbB);
        azW += 2.39996f;  // golden turn between whorls
        for (int k = 0; k < nb; ++k) {
            if (r.f() < sp.skip * (u > 0.85f ? 0.3f : 1.0f)) continue;
            const float az = azW + 6.2832f * float(k) / float(nb) + r.range(-0.35f, 0.35f);
            spawn(z, az, r.range(sp.jitA, sp.jitB), true);
        }
        z += r.range(sp.gapA, sp.gapB) * (1.0f - 0.45f * u);
    }
    // THE SLOT'S WIDTH IS A PROMISE. The crop is symmetric, so one long branch
    // either side of the axis sets the width; if the random whorls fell short
    // on an axis, one more full-length branch goes out along it, low in the
    // crown where the crown is widest.
    for (int axis = 0; axis < 2; ++axis) {
        const float want = (float(axis == 0 ? hx : hy) * sp.reach - sp.tuftLen * 0.7f - 1.0f) * 0.97f;
        if ((axis == 0 ? reachX : reachY) >= want) continue;
        const float zz = crownBase + (crownTop - crownBase) * r.range(0.06f, 0.22f);
        const float az = (axis == 0 ? 0.0f : 1.5708f) + ((r.next() & 1) ? kPgPi : 0.0f) + r.range(-0.15f, 0.15f);
        spawn(zz, az, -1.0f, false);
    }
    // ...and checked on the voxels themselves, since a tuft that curls upward
    // adds less width than its length: if the grown crown is still short of
    // 94% of the box on an axis, a branch goes right to the box wall.
    for (int axis = 0; axis < 2; ++axis)
        for (int tries = 0; tries < 3; ++tries) {
            int ext = 0;
            for (int zz = 0; zz < g.nz; ++zz)
                for (int yy = 0; yy < g.ny; ++yy)
                    for (int xx = 0; xx < g.nx; ++xx)
                        if (g.v[g.idx(xx, yy, zz)])
                            ext = std::max(ext, axis == 0 ? std::abs(xx - g.cx) : std::abs(yy - g.cy));
            const int half = axis == 0 ? hx : hy;
            if (float(ext) >= float(half) * 0.94f) break;
            const float zz = crownBase + (crownTop - crownBase) * r.range(0.05f, 0.3f);
            const float az = (axis == 0 ? 0.0f : 1.5708f) + ((r.next() & 1) ? kPgPi : 0.0f) + r.range(-0.1f, 0.1f);
            spawn(zz, az, -2.0f, false);
        }

    // -- the leader --------------------------------------------------------------
    {
        const PgV3 top = centre(zTop);
        const PgV3 tip = top + PgV3{0, 0, float(H) - 1.0f - zTop};
        pgLimb(g, top, tip, 0.3f, 0.0f, cLimb);
        hs = pgHash(hs + 1u);
        if (sp.spray) {
            // a fir's leader is a bare spike with a ring of short sprays under it
            for (int k = 0; k < 4; ++k) {
                const float a = 1.5708f * float(k) + 0.4f;
                const PgV3 p = top + PgV3{0, 0, -1.0f};
                spray(p, p + PgV3{std::cos(a) * 2.5f, std::sin(a) * 2.5f, 1.0f}, 0.8f, hs + uint32_t(k));
            }
        } else {
            tuft(tip - PgV3{0, 0, 1.0f}, PgV3{0, 0, 1}, sp.tuftLen, sp.tuftN + 4, 0.75f, hs);
        }
    }

    // -- dead snags on the bare trunk ---------------------------------------------
    const int ns = r.irange(sp.snagA, sp.snagB);
    for (int i = 0; i < ns; ++i) {
        const float sz = crownBase * r.range(0.22f, 1.0f);
        const float az = r.range(0.0f, 6.28f);
        const float rad = radius(sz);
        const PgV3 A = centre(sz) + PgV3{std::cos(az), std::sin(az), 0} * (rad * 0.6f);
        const float L = rad + r.range(2.0f, kind == kPgLodgepole ? 11.0f : 7.0f);
        const PgV3 B = A + PgV3{std::cos(az) * L, std::sin(az) * L, L * r.range(-0.45f, 0.1f)};
        pgLimb(g, A, B, r.range(0.3f, 0.7f), 0.0f, cDead);
        if (L > 7.0f && r.f() < 0.5f) {  // a broken side twig
            const PgV3 p = A + (B - A) * r.range(0.5f, 0.8f);
            const float a2 = az + r.range(0.5f, 1.0f) * ((r.next() & 1) ? 1.0f : -1.0f);
            pgLine(p, p + PgV3{std::cos(a2) * 3.0f, std::sin(a2) * 3.0f, r.range(-1.0f, 1.5f)},
                   [&](int x, int y, int zz, float) { g.put(x, y, zz, cDead); });
        }
    }
    return pgFinish(g, pal);
}

// ============================================================================
// THE SLOTS
// ============================================================================
struct PgSlot {
    int sx, sy, sz;
    int kind;
};
// The sizes of pine9/pine_1..9.vox, which the engine's density and spacing
// tuning was done against.
inline constexpr std::array<PgSlot, 9> kPgSlots{{
    {71, 70, 264, kPgLodgepole},
    {82, 75, 258, kPgJeffrey},
    {94, 86, 296, kPgJeffrey},
    {84, 84, 276, kPgWhitePine},
    {90, 87, 285, kPgRedFir},
    {90, 87, 305, kPgJeffrey},
    {79, 75, 247, kPgWhitePine},
    {61, 59, 227, kPgLodgepole},
    {73, 72, 238, kPgLodgepole},
}};

}  // namespace pinegen

// Nine pines, in slot order (see the table at the top of this file).
inline std::vector<VoxModel> generatePines(uint32_t seed) {
    using namespace pinegen;
    std::vector<VoxModel> out;
    out.reserve(kPgSlots.size());
    for (size_t i = 0; i < kPgSlots.size(); ++i) {
        const PgSlot &s = kPgSlots[i];
        out.push_back(pgTree(pgHash(seed * 31u + 0x5100u + uint32_t(i)), s.kind, (s.sx - 1) / 2, (s.sy - 1) / 2, s.sz));
    }
    return out;
}

// One small cone, 3 x 3 x 5: the tip at z=0 on the centre column, rings of
// scales at z=1..3, the stalk at z=4 -- the pinecone.vox layout, which is hung
// by its TOP from a perch. Uses pinecone.vox's own seven browns.
inline VoxModel generatePinecone(uint32_t seed) {
    using namespace pinegen;
    PgRng r(pgHash(seed ^ 0xc0e5eedu));
    const PgCol browns[7] = {{96, 68, 43},  {102, 73, 47}, {109, 78, 50}, {121, 89, 57},
                             {127, 94, 61}, {134, 99, 64}, {140, 104, 68}};
    VoxModel m;
    m.sx = m.sy = 3;
    m.sz = 5;
    m.m.assign(45, 0);
    for (int i = 0; i < 7; ++i) m.pal[size_t(i)] = {browns[i].r, browns[i].g, browns[i].b, 255};
    auto set = [&](int x, int y, int z, int shade) {
        m.m[size_t(x) + size_t(y) * 3 + size_t(z) * 9] = uint8_t(std::clamp(shade, 0, 6) + 1);
    };
    set(1, 1, 0, r.irange(3, 5));  // tip
    set(1, 1, 4, r.irange(2, 3));  // stalk
    const int nbr[4][2] = {{1, 0}, {0, 1}, {2, 1}, {1, 2}};
    const int corner[4][2] = {{0, 0}, {2, 0}, {0, 2}, {2, 2}};
    for (int z = 1; z <= 3; ++z) {
        set(1, 1, z, r.irange(3, 5));  // core
        // the widest ring is in the middle; the lower ring may lose a scale
        const int drop = z == 1 && r.f() < 0.5f ? r.irange(0, 3) : -1;
        for (int k = 0; k < 4; ++k) {
            if (k == drop) continue;
            // scales lighter at their tips, darker in the lower ring
            set(nbr[k][0], nbr[k][1], z, (z == 1 ? 0 : 2) + r.irange(0, 4));
        }
        if (z == 2)
            for (int k = 0; k < 4; ++k)
                if (r.f() < 0.35f) set(corner[k][0], corner[k][1], z, r.irange(1, 4));
    }
    return m;
}

// The contract, checked: one 26-connected component reached from z=0; a
// non-empty z=0 layer of bark near the x/y centre; every colour clearly needle
// (g >= max(r,b)+8) or clearly bark (g+5 <= max(r,b)), at least one bark and --
// for anything tree-sized -- at least one needle colour; at most 12 colours.
inline bool pineGenSelfCheck(const VoxModel &m, std::string *why) {
    auto fail = [&](const std::string &s) {
        if (why) *why = s;
        return false;
    };
    if (m.sx < 1 || m.sy < 1 || m.sz < 1) return fail("empty dimensions");
    if ((m.sx & 1) == 0 || (m.sy & 1) == 0) return fail("crop is not symmetric (even width)");
    const size_t sxy = size_t(m.sx) * m.sy, n = sxy * m.sz;
    if (m.m.size() != n) return fail("grid size mismatch");
    bool used[256] = {};
    size_t total = 0;
    for (uint8_t c : m.m)
        if (c) used[c] = true, ++total;
    if (!total) return fail("no voxels");
    int colours = 0, leafC = 0, barkC = 0;
    bool isLeaf[256] = {};
    for (int c = 1; c < 256; ++c) {
        if (!used[c]) continue;
        ++colours;
        const auto &p = m.pal[size_t(c - 1)];
        const int mx = std::max(p[0], p[2]);
        if (p[1] >= mx + 8) isLeaf[c] = true, ++leafC;
        else if (p[1] + 5 <= mx) ++barkC;
        else return fail("colour " + std::to_string(c) + " is neither clearly needle nor clearly bark");
    }
    if (colours > 12) return fail("uses " + std::to_string(colours) + " colours (> 12)");
    if (!barkC) return fail("needs at least one bark colour");
    if (!leafC && m.sz >= 32) return fail("a tree needs at least one needle colour");
    double sx0 = 0, sy0 = 0;
    size_t base = 0;
    for (int y = 0; y < m.sy; ++y)
        for (int x = 0; x < m.sx; ++x) {
            const uint8_t c = m.m[size_t(x) + size_t(y) * m.sx];
            if (!c) continue;
            if (isLeaf[c]) return fail("needle voxel on the z=0 layer");
            sx0 += x, sy0 += y, ++base;
        }
    if (!base) return fail("z=0 layer is empty");
    sx0 /= double(base), sy0 /= double(base);
    const double tx = std::max(1.0, 0.1 * m.sx), ty = std::max(1.0, 0.1 * m.sy);
    if (std::fabs(sx0 - (m.sx - 1) * 0.5) > tx || std::fabs(sy0 - (m.sy - 1) * 0.5) > ty)
        return fail("trunk base is off the x/y centre");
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
    if (reached != total)
        return fail(std::to_string(total - reached) + " voxels not connected to the base");
    if (why) why->clear();
    return true;
}

}  // namespace v2
