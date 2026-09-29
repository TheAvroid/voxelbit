// ---------------------------------------------------------------------------
// desertgen.h -- THE SONORAN DESERT'S PLANTS, GROWN FROM A SEED.
//
// (user 2026-09-28: "implement the desert. use a real desert. make sure that
//  the cactus and any shrubs are procedurally generated.")
//
// The measured desert block is the Ajo Range bajada in Organ Pipe Cactus
// National Monument, Arizona -- LANDFIRE calls nine-tenths of it "Sonoran
// Paloverde-Mixed Cacti Desert Scrub". What grows there, from the NPS plant
// lists and the monument's own descriptions, and what each has to read as at
// ten centimetres a voxel:
//
//   CACTI (decor kind 7, World::cacti_)
//   SAGUARO        Carnegiea gigantea. A pleated green column 30-75 cm across,
//                  2-13 m tall, 12-24 ribs with pale spine clusters along the
//                  crests, a woolly tan crown, corky grey bark at the foot of an
//                  old one. Arms start at 2-3 m on plants over ~5 m: out a
//                  little, an elbow, then straight up. Gila woodpecker "boots"
//                  are dark holes in the trunk. White flowers crown it in May.
//   SAGUARO RIBS   The woody skeleton a dead saguaro leaves standing: a ring of
//                  grey rods, some snapped short.
//   ORGAN PIPE     Stenocereus thurberi. Many slim dark stems from one base,
//                  splayed out then upright, 2-6 m; this monument is named for it.
//   TEDDY-BEAR     Cylindropuntia bigelovii. A dark trunk under a dense crown of
//     CHOLLA       short joints so thick with straw-silver spines it glows; the
//                  dead joints lie black round its foot.
//   CHAIN-FRUIT    C. fulgida. Taller, a tree of longer grey-green joints, the
//     CHOLLA       fruit hanging from the tips in chains.
//   PRICKLY PEAR   Opuntia engelmannii. A clump of flat blue-green pads,
//                  magenta fruit on the rims.
//   BARREL         Ferocactus wislizeni. A fat ribbed barrel leaning south,
//                  hooked red spines, a ring of yellow fruit on top.
//   OCOTILLO       Fouquieria splendens. A vase of 10-30 unbranched grey whips,
//                  leafy green after rain, red flower spikes at the tips.
//
//   SHRUBS (decor kind 8, World::shrubs_)
//   CREOSOTE       Larrea tridentata. An open vase of thin dark stems, small
//                  glossy olive leaves at the ends, yellow flowers and white
//                  fuzzy seed balls.
//   BURSAGE        Ambrosia deltoidea. A knee-high grey-green mound.
//   BRITTLEBUSH    Encelia farinosa. A silver-white dome, yellow daisies held
//                  up above it on bare stalks.
//   JOJOBA         Simmondsia chinensis. A dense rounded grey-green shrub.
//   GALLETA        Pleuraphis rigida. A straw-coloured bunchgrass tussock.
//
//   TREES (kind 0, the end of World::pines_ -- see ChunkMesher::desertTreeBase)
//   PALO VERDE     Parkinsonia microphylla. Green bark on everything, a short
//                  trunk splitting into many stems, a broad twiggy crown.
//   IRONWOOD       Olneya tesota. A thick dark-grey trunk, a dense rounded
//                  blue-grey-green crown; lavender flowers in May.
//   MESQUITE       Prosopis velutina. Leaning dark shaggy trunks, an open
//                  feathery crown, straw bean pods.
//
// THE CONTRACT IS shrubgen.h's (see its header), so the loaders need nothing
// new: Z-up 10 cm VoxModels; nothing floats (a 26-connected flood from z = 0
// keeps what it reaches); the z = 0 layer is wood only; the base is centred and
// the crop symmetric about it, so every width is odd; a model's palette is laid
// out WOOD, then LEAVES (green-dominant), then ACCENTS; a wood write wins over
// everything, an accent only over a leaf, a leaf only over air.
//
// Header-only, stdlib only, GPU-free, deterministic in the seed.
//
//     std::vector<VoxModel> generateDesertCacti(uint32_t seed);   // kCactusCount, slot order
//     std::vector<VoxModel> generateDesertShrubs(uint32_t seed);  // kShrubCount
//     std::vector<VoxModel> generateDesertTrees(uint32_t seed);   // kTreeCount
//     VoxModel dgGrow(const DgSlot &, uint32_t seed);
// ---------------------------------------------------------------------------
#pragma once

#include "voxel/vox.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <string>
#include <vector>

namespace v2 {

namespace desertgen {

enum DgSpecies : int {
    kDgSaguaro = 0,
    kDgSaguaroRibs,
    kDgOrganPipe,
    kDgTeddyCholla,
    kDgChainCholla,
    kDgPricklyPear,
    kDgBarrel,
    kDgOcotillo,
    kDgCreosote,
    kDgBursage,
    kDgBrittlebush,
    kDgJojoba,
    kDgGalleta,
    kDgPaloVerde,
    kDgIronwood,
    kDgMesquite,
    kDgSpeciesCount
};

// One slot: the species, the height it is grown to, and a variant knob (arms
// for a saguaro, flowering for the rest -- see each grower).
struct DgSlot {
    int species;
    float heightM;
    int variant;
};

inline constexpr DgSlot kCactusSlots[] = {
    {kDgSaguaro, 1.4f, 0},  {kDgSaguaro, 2.4f, 0},  {kDgSaguaro, 3.4f, 0},  {kDgSaguaro, 4.6f, 1},
    {kDgSaguaro, 5.8f, 2},  {kDgSaguaro, 7.2f, 3},  {kDgSaguaro, 8.6f, 4},  {kDgSaguaro, 10.0f, 5},
    {kDgSaguaro, 11.6f, 7}, {kDgSaguaro, 6.6f, 1},  {kDgSaguaroRibs, 4.2f, 0},
    {kDgOrganPipe, 2.8f, 0}, {kDgOrganPipe, 4.4f, 1},
    {kDgTeddyCholla, 0.9f, 0}, {kDgTeddyCholla, 1.25f, 0}, {kDgTeddyCholla, 1.6f, 0},
    {kDgChainCholla, 1.9f, 0}, {kDgChainCholla, 2.7f, 1},
    {kDgPricklyPear, 0.9f, 0}, {kDgPricklyPear, 1.3f, 1},
    {kDgBarrel, 0.6f, 0}, {kDgBarrel, 1.2f, 1},
    {kDgOcotillo, 3.6f, 1}, {kDgOcotillo, 4.6f, 2}, {kDgOcotillo, 5.6f, 0}};
inline constexpr int kCactusCount = int(sizeof(kCactusSlots) / sizeof(kCactusSlots[0]));

inline constexpr DgSlot kShrubSlots[] = {
    {kDgCreosote, 0.9f, 0},    {kDgCreosote, 1.3f, 1},    {kDgCreosote, 1.7f, 0},  {kDgCreosote, 2.2f, 1},
    {kDgBursage, 0.35f, 0},    {kDgBursage, 0.5f, 0},     {kDgBursage, 0.7f, 0},
    {kDgBrittlebush, 0.5f, 0}, {kDgBrittlebush, 0.7f, 1}, {kDgBrittlebush, 0.9f, 1},
    {kDgJojoba, 0.9f, 0},      {kDgJojoba, 1.4f, 1},
    {kDgGalleta, 0.5f, 0},     {kDgGalleta, 0.75f, 0}};
inline constexpr int kShrubCount = int(sizeof(kShrubSlots) / sizeof(kShrubSlots[0]));

inline constexpr DgSlot kTreeSlots[] = {
    {kDgPaloVerde, 3.0f, 0}, {kDgPaloVerde, 4.2f, 1}, {kDgPaloVerde, 5.5f, 0},
    {kDgIronwood, 4.0f, 0},  {kDgIronwood, 5.8f, 1},  {kDgIronwood, 7.5f, 0},
    {kDgMesquite, 3.6f, 0},  {kDgMesquite, 5.5f, 1},  {kDgMesquite, 7.5f, 0}};
inline constexpr int kTreeCount = int(sizeof(kTreeSlots) / sizeof(kTreeSlots[0]));

inline int cactusSpeciesOf(int k) { return (k >= 0 && k < kCactusCount) ? kCactusSlots[k].species : -1; }
inline int shrubSpeciesOf(int k) { return (k >= 0 && k < kShrubCount) ? kShrubSlots[k].species : -1; }
inline int treeSpeciesOf(int k) { return (k >= 0 && k < kTreeCount) ? kTreeSlots[k].species : -1; }

// -- maths, hashing, noise ------------------------------------------------------
inline constexpr float kDgPi = 3.14159265358979f;
struct DgV3 {
    float x = 0.0f, y = 0.0f, z = 0.0f;
};
inline DgV3 operator+(DgV3 a, DgV3 b) { return {a.x + b.x, a.y + b.y, a.z + b.z}; }
inline DgV3 operator-(DgV3 a, DgV3 b) { return {a.x - b.x, a.y - b.y, a.z - b.z}; }
inline DgV3 operator*(DgV3 a, float s) { return {a.x * s, a.y * s, a.z * s}; }
inline float dgDot(DgV3 a, DgV3 b) { return a.x * b.x + a.y * b.y + a.z * b.z; }
inline float dgLen(DgV3 a) { return std::sqrt(dgDot(a, a)); }
inline DgV3 dgNorm(DgV3 a) {
    const float l = dgLen(a);
    return l > 1e-6f ? a * (1.0f / l) : DgV3{0.0f, 0.0f, 1.0f};
}
inline DgV3 dgCross(DgV3 a, DgV3 b) { return {a.y * b.z - a.z * b.y, a.z * b.x - a.x * b.z, a.x * b.y - a.y * b.x}; }

inline uint32_t dgHash(uint32_t a) {  // lowbias32
    a ^= a >> 16;
    a *= 0x7feb352du;
    a ^= a >> 15;
    a *= 0x846ca68bu;
    a ^= a >> 16;
    return a;
}
inline uint32_t dgHash3(int x, int y, int z, uint32_t s) {
    return dgHash(uint32_t(x) * 0x8da6b343u ^ dgHash(uint32_t(y) * 0xd8163841u ^ dgHash(uint32_t(z) * 0xcb1ab31fu ^ s)));
}
inline float dgUnit(uint32_t h) { return float(h >> 8) * (1.0f / 16777216.0f); }
inline float dgHashF3(int x, int y, int z, uint32_t s) { return dgUnit(dgHash3(x, y, z, s)); }

struct DgRng {
    uint32_t s;
    explicit DgRng(uint32_t seed) : s(dgHash(seed ^ 0x9E3779B9u) | 1u) {}
    uint32_t next() {
        s ^= s << 13;
        s ^= s >> 17;
        s ^= s << 5;
        return s;
    }
    float u() { return dgUnit(next()); }
    float r(float a, float b) { return a + (b - a) * u(); }
    int i(int a, int b) { return a + int(u() * float(b - a + 1)) % (b - a + 1); }
};

// Smooth value noise, -1..1.
inline float dgNoise(float x, float y, float z, uint32_t s) {
    const int ix = int(std::floor(x)), iy = int(std::floor(y)), iz = int(std::floor(z));
    const float fx = x - float(ix), fy = y - float(iy), fz = z - float(iz);
    const float ux = fx * fx * (3.0f - 2.0f * fx), uy = fy * fy * (3.0f - 2.0f * fy), uz = fz * fz * (3.0f - 2.0f * fz);
    auto h = [&](int a, int b, int c) { return dgHashF3(ix + a, iy + b, iz + c, s) * 2.0f - 1.0f; };
    const float x00 = h(0, 0, 0) + (h(1, 0, 0) - h(0, 0, 0)) * ux, x10 = h(0, 1, 0) + (h(1, 1, 0) - h(0, 1, 0)) * ux;
    const float x01 = h(0, 0, 1) + (h(1, 0, 1) - h(0, 0, 1)) * ux, x11 = h(0, 1, 1) + (h(1, 1, 1) - h(0, 1, 1)) * ux;
    const float y0 = x00 + (x10 - x00) * uy, y1 = x01 + (x11 - x01) * uy;
    return y0 + (y1 - y0) * uz;
}

// -- the palette, by role -------------------------------------------------------
enum DgRole : uint8_t { kDgAir = 0, kDgWood = 1, kDgLeaf = 2, kDgAccent = 3 };
struct DgPal {
    std::vector<std::array<uint8_t, 3>> c;
    std::vector<uint8_t> role;
    uint8_t add(int r, int g, int b, DgRole ro) {
        c.push_back({uint8_t(r), uint8_t(g), uint8_t(b)});
        role.push_back(uint8_t(ro));
        return uint8_t(c.size());   // 1-based
    }
};

// -- the grid -------------------------------------------------------------------
// x, y across (the model's centre at (cx, cy)), z up from the ground at z = 0.
struct DgGrid {
    int X = 0, Y = 0, Z = 0;
    float cx = 0.0f, cy = 0.0f;
    std::vector<uint8_t> v;   // palette index, 1-based; 0 air
    DgPal pal;
    DgGrid(int halfW, int height) {
        X = Y = 2 * halfW + 1;
        Z = height;
        cx = cy = float(halfW) + 0.5f;
        v.assign(size_t(X) * size_t(Y) * size_t(Z), 0);
    }
    size_t id(int x, int y, int z) const { return size_t(x) + size_t(y) * size_t(X) + size_t(z) * size_t(X) * size_t(Y); }
    bool in(int x, int y, int z) const { return x >= 0 && y >= 0 && z >= 0 && x < X && y < Y && z < Z; }
    uint8_t roleAt(size_t i) const { return v[i] ? pal.role[size_t(v[i]) - 1] : uint8_t(kDgAir); }
    // WOOD WINS: wood over everything, an accent over a leaf, a leaf over air.
    void put(int x, int y, int z, uint8_t col) {
        if (!in(x, y, z) || col == 0) return;
        const size_t i = id(x, y, z);
        const uint8_t r0 = roleAt(i), r = pal.role[size_t(col) - 1];
        if (r == kDgWood || r0 == kDgAir || (r == kDgAccent && r0 == kDgLeaf)) v[i] = col;
    }
    // Model coordinates (voxel units, origin at the base centre) -> cell.
    void putM(float x, float y, float z, uint8_t col) {
        put(int(std::floor(x + cx)), int(std::floor(y + cy)), int(std::floor(z)), col);
    }
    bool solid(int x, int y, int z) const { return in(x, y, z) && v[id(x, y, z)] != 0; }
};

// A sphere-swept segment (radius from ra at a to rb at b), coloured by `col`,
// which gets the cell and the parameter t along the segment.
template <class ColFn>
inline void dgCapsule(DgGrid &g, DgV3 a, DgV3 b, float ra, float rb, ColFn col) {
    const float rmax = std::max(std::max(ra, rb), 0.55f);
    const int x0 = int(std::floor(std::min(a.x, b.x) - rmax + g.cx)) - 1, x1 = int(std::ceil(std::max(a.x, b.x) + rmax + g.cx)) + 1;
    const int y0 = int(std::floor(std::min(a.y, b.y) - rmax + g.cy)) - 1, y1 = int(std::ceil(std::max(a.y, b.y) + rmax + g.cy)) + 1;
    const int z0 = int(std::floor(std::min(a.z, b.z) - rmax)) - 1, z1 = int(std::ceil(std::max(a.z, b.z) + rmax)) + 1;
    const DgV3 ab = b - a;
    const float L2 = std::max(1e-6f, dgDot(ab, ab));
    for (int z = std::max(0, z0); z <= std::min(g.Z - 1, z1); ++z)
        for (int y = std::max(0, y0); y <= std::min(g.Y - 1, y1); ++y)
            for (int x = std::max(0, x0); x <= std::min(g.X - 1, x1); ++x) {
                const DgV3 p{float(x) + 0.5f - g.cx, float(y) + 0.5f - g.cy, float(z) + 0.5f};
                const float t = std::clamp(dgDot(p - a, ab) / L2, 0.0f, 1.0f);
                const DgV3 q = a + ab * t;
                const float r = std::max(0.55f, ra + (rb - ra) * t);
                const DgV3 d = p - q;
                if (dgDot(d, d) <= r * r) g.put(x, y, z, col(x, y, z, t, dgLen(d) / r));
            }
}
inline void dgCapsule(DgGrid &g, DgV3 a, DgV3 b, float ra, float rb, uint8_t c) {
    dgCapsule(g, a, b, ra, rb, [c](int, int, int, float, float) { return c; });
}

// A clump of foliage: an ellipsoid (radii rx = ry, rz) filled at `density`,
// thinner toward its rim; `pick` chooses a colour from the height in the clump
// (0 bottom .. 1 top) and a hash.
// `blob` (swampgen's big crowns): the keep test is a smooth noise threshold
// instead of a per-voxel coin, so foliage comes in solid lumps with gaps between
// -- and a fraction of the surface (salt-and-pepper leaves are the most
// triangles a crown can cost).
template <class PickFn>
inline void dgClump(DgGrid &g, DgV3 c, float r, float rz, float density, uint32_t seed, PickFn pick, bool blob = false) {
    if (blob) {
        const int x0 = int(std::floor(c.x - r + g.cx)), x1 = int(std::ceil(c.x + r + g.cx));
        const int y0 = int(std::floor(c.y - r + g.cy)), y1 = int(std::ceil(c.y + r + g.cy));
        const int z0 = int(std::floor(c.z - rz)), z1 = int(std::ceil(c.z + rz));
        for (int z = std::max(0, z0); z <= std::min(g.Z - 1, z1); ++z)
            for (int y = std::max(0, y0); y <= std::min(g.Y - 1, y1); ++y)
                for (int x = std::max(0, x0); x <= std::min(g.X - 1, x1); ++x) {
                    const float dx = (float(x) + 0.5f - g.cx - c.x) / r, dy = (float(y) + 0.5f - g.cy - c.y) / r;
                    const float dz = (float(z) + 0.5f - c.z) / rz;
                    const float d2 = dx * dx + dy * dy + dz * dz;
                    if (d2 > 1.0f) continue;
                    const float n = 0.5f + 0.5f * dgNoise(float(x) * 0.28f, float(y) * 0.28f, float(z) * 0.28f, seed);
                    if (n * (1.15f - 0.55f * d2) < 1.0f - density) continue;
                    g.put(x, y, z, pick(0.5f + 0.5f * dz, dgHashF3(x, y, z, seed ^ 0xC1u)));
                }
        return;
    }
    const int x0 = int(std::floor(c.x - r + g.cx)), x1 = int(std::ceil(c.x + r + g.cx));
    const int y0 = int(std::floor(c.y - r + g.cy)), y1 = int(std::ceil(c.y + r + g.cy));
    const int z0 = int(std::floor(c.z - rz)), z1 = int(std::ceil(c.z + rz));
    for (int z = std::max(0, z0); z <= std::min(g.Z - 1, z1); ++z)
        for (int y = std::max(0, y0); y <= std::min(g.Y - 1, y1); ++y)
            for (int x = std::max(0, x0); x <= std::min(g.X - 1, x1); ++x) {
                const float dx = (float(x) + 0.5f - g.cx - c.x) / r, dy = (float(y) + 0.5f - g.cy - c.y) / r;
                const float dz = (float(z) + 0.5f - c.z) / rz;
                const float d2 = dx * dx + dy * dy + dz * dz;
                if (d2 > 1.0f) continue;
                const float n = 0.5f + 0.5f * dgNoise(float(x) * 0.45f, float(y) * 0.45f, float(z) * 0.45f, seed);
                const float keep = density * (1.0f - 0.45f * d2) * (0.7f + 0.6f * n);
                const uint32_t h = dgHash3(x, y, z, seed ^ 0xC1u);
                if (dgUnit(h) >= keep) continue;
                g.put(x, y, z, pick(0.5f + 0.5f * dz, dgUnit(dgHash(h))));
            }
}

// -- finishing: z = 0 wood only, nothing floats, centred odd crop, role order ----
inline VoxModel dgFinish(DgGrid &g) {
    VoxModel m;
    // 1. the z = 0 layer is wood only
    for (int y = 0; y < g.Y; ++y)
        for (int x = 0; x < g.X; ++x) {
            const size_t i = g.id(x, y, 0);
            if (g.v[i] && g.roleAt(i) != kDgWood) g.v[i] = 0;
        }
    // 2. nothing floats: a 26-connected flood from the z = 0 layer
    std::vector<uint8_t> seen(g.v.size(), 0);
    std::vector<int> st;
    for (int y = 0; y < g.Y; ++y)
        for (int x = 0; x < g.X; ++x)
            if (g.v[g.id(x, y, 0)]) {
                seen[g.id(x, y, 0)] = 1;
                st.push_back(int(g.id(x, y, 0)));
            }
    if (st.empty()) return m;
    const int sxy = g.X * g.Y;
    while (!st.empty()) {
        const int i = st.back();
        st.pop_back();
        const int z = i / sxy, y = (i % sxy) / g.X, x = i % g.X;
        for (int dz = -1; dz <= 1; ++dz)
            for (int dy = -1; dy <= 1; ++dy)
                for (int dx = -1; dx <= 1; ++dx) {
                    const int nx = x + dx, ny = y + dy, nz = z + dz;
                    if (!g.in(nx, ny, nz)) continue;
                    const size_t j = g.id(nx, ny, nz);
                    if (!g.v[j] || seen[j]) continue;
                    seen[j] = 1;
                    st.push_back(int(j));
                }
    }
    for (size_t i = 0; i < g.v.size(); ++i)
        if (!seen[i]) g.v[i] = 0;
    // 3. the base's centre, and a crop symmetric about it
    double bxs = 0.0, bys = 0.0;
    int bn = 0;
    for (int y = 0; y < g.Y; ++y)
        for (int x = 0; x < g.X; ++x)
            if (g.v[g.id(x, y, 0)]) bxs += x, bys += y, ++bn;
    const int bx = int(std::lround(bxs / bn)), by = int(std::lround(bys / bn));
    int hx = 0, hy = 0, top = 0;
    for (int z = 0; z < g.Z; ++z)
        for (int y = 0; y < g.Y; ++y)
            for (int x = 0; x < g.X; ++x)
                if (g.v[g.id(x, y, z)]) {
                    hx = std::max(hx, std::abs(x - bx));
                    hy = std::max(hy, std::abs(y - by));
                    top = std::max(top, z);
                }
    // 4. the palette in role order: wood, leaves, accents
    const int nc = int(g.pal.c.size());
    std::vector<uint8_t> remap(size_t(nc) + 1, 0);
    int next = 1;
    for (uint8_t ro : {uint8_t(kDgWood), uint8_t(kDgLeaf), uint8_t(kDgAccent)})
        for (int k = 0; k < nc; ++k)
            if (g.pal.role[size_t(k)] == ro) {
                remap[size_t(k) + 1] = uint8_t(next);
                m.pal[size_t(next) - 1] = {g.pal.c[size_t(k)][0], g.pal.c[size_t(k)][1], g.pal.c[size_t(k)][2], 255};
                ++next;
            }
    m.sx = 2 * hx + 1;
    m.sy = 2 * hy + 1;
    m.sz = top + 1;
    m.m.assign(size_t(m.sx) * size_t(m.sy) * size_t(m.sz), 0);
    for (int z = 0; z <= top; ++z)
        for (int y = by - hy; y <= by + hy; ++y)
            for (int x = bx - hx; x <= bx + hx; ++x) {
                if (!g.in(x, y, z)) continue;
                const uint8_t c = g.v[g.id(x, y, z)];
                if (!c) continue;
                m.m[size_t(x - (bx - hx)) + size_t(y - (by - hy)) * size_t(m.sx) + size_t(z) * size_t(m.sx) * size_t(m.sy)] =
                    remap[c];
            }
    return m;
}

inline int dgVox(float metres) { return std::max(1, int(std::lround(metres * 10.0f))); }

// ===========================================================================
// SAGUARO
// ===========================================================================
struct DgSaguaroCols {
    uint8_t bark0, bark1, bark2, skin0, skin1, skin2, skin3, spine, wool, hole, flower, flowerC, fruit;
};

// A column of the pleated skin between a and b (both on the axis), radius R.
// The ribs are a cosine of the angle round the axis's own local frame.
inline void dgPleated(DgGrid &g, DgV3 a, DgV3 b, float R, int ribs, float twist, const DgSaguaroCols &c, uint32_t seed,
                      int footZ) {
    const DgV3 ax = dgNorm(b - a);
    const DgV3 ref = std::fabs(ax.z) < 0.9f ? DgV3{0.0f, 0.0f, 1.0f} : DgV3{1.0f, 0.0f, 0.0f};
    const DgV3 e1 = dgNorm(dgCross(ax, ref)), e2 = dgCross(ax, e1);
    const float Rm = R * 1.14f;
    dgCapsule(g, a, b, Rm, Rm, [&](int x, int y, int z, float, float) -> uint8_t {
        const DgV3 p{float(x) + 0.5f - g.cx, float(y) + 0.5f - g.cy, float(z) + 0.5f};
        const DgV3 d = p - a;
        const float along = dgDot(d, ax);
        const DgV3 rad = d - ax * along;
        const float rr = dgLen(rad);
        const float th = std::atan2(dgDot(rad, e2), dgDot(rad, e1));
        const float rib = std::cos(float(ribs) * th + twist);
        const float rEff = R * (1.0f + 0.12f * rib);
        if (rr > rEff) return 0;
        const float h = dgHashF3(x, y, z, seed);
        if (z < footZ) return h < 0.5f ? c.bark0 : (h < 0.8f ? c.bark1 : c.bark2);
        if (rr < rEff - 1.3f) return c.skin1;   // the inside
        if (rib > 0.55f) return h < 0.16f ? c.spine : (h < 0.6f ? c.skin3 : c.skin2);
        if (rib < -0.35f) return h < 0.7f ? c.skin0 : c.skin1;
        return h < 0.55f ? c.skin1 : c.skin2;
    });
}

// A rounded, woolly cap of radius R on top of the column ending at `top`.
inline void dgCap(DgGrid &g, DgV3 top, float R, const DgSaguaroCols &c, uint32_t seed, int bloom) {
    for (int dz = -int(R) - 1; dz <= int(R) + 1; ++dz)
        for (int dy = -int(R) - 2; dy <= int(R) + 2; ++dy)
            for (int dx = -int(R) - 2; dx <= int(R) + 2; ++dx) {
                const float z = top.z + float(dz);
                const float ddx = float(dx), ddy = float(dy), ddz = float(dz) + 0.5f;
                if (ddz < 0.0f) continue;
                const float d2 = (ddx * ddx + ddy * ddy) / (R * R) + (ddz * ddz) / (R * R * 0.7f);
                if (d2 > 1.0f) continue;
                const int X = int(std::floor(top.x + ddx + g.cx)), Y = int(std::floor(top.y + ddy + g.cy)), Z = int(std::floor(z));
                const float h = dgHashF3(X, Y, Z, seed ^ 0xCA9u);
                const bool apex = ddz > R * 0.45f;
                uint8_t col = apex ? (h < 0.65f ? c.wool : c.skin3) : (h < 0.5f ? c.skin2 : c.skin1);
                g.put(X, Y, Z, col);
                // THE CROWN OF FLOWERS (May): white, a yellow heart, round the apex.
                if (bloom > 0 && apex && d2 > 0.35f && h > 0.7f) {
                    g.put(X, Y, Z + 1, h > 0.93f ? c.flowerC : (bloom > 1 && h < 0.78f ? c.fruit : c.flower));
                }
            }
}

inline VoxModel dgSaguaro(float hM, int arms, uint32_t seed) {
    DgRng r(seed);
    const int H = dgVox(hM);
    const float R = std::clamp(1.7f + hM * 0.16f, 1.9f, 3.6f) * r.r(0.92f, 1.08f);
    DgGrid g(int(R * 2.0f) + 6 + (arms > 0 ? int(R * 3.0f) + 8 : 0), H + int(R) + 6);
    DgSaguaroCols c;
    c.bark0 = g.pal.add(118, 106, 92, kDgWood);
    c.bark1 = g.pal.add(96, 86, 76, kDgWood);
    c.bark2 = g.pal.add(140, 128, 110, kDgWood);
    c.skin0 = g.pal.add(50, 66, 46, kDgLeaf);
    c.skin1 = g.pal.add(64, 82, 56, kDgLeaf);
    c.skin2 = g.pal.add(76, 94, 64, kDgLeaf);
    c.skin3 = g.pal.add(90, 108, 74, kDgLeaf);
    c.spine = g.pal.add(176, 164, 138, kDgAccent);
    c.wool = g.pal.add(170, 146, 104, kDgAccent);
    c.hole = g.pal.add(40, 34, 30, kDgAccent);
    c.flower = g.pal.add(240, 236, 222, kDgAccent);
    c.flowerC = g.pal.add(226, 196, 84, kDgAccent);
    c.fruit = g.pal.add(186, 44, 48, kDgAccent);
    const int ribs = r.i(13, 19);
    const float twist = r.r(0.0f, 6.28f);
    // A LITTLE LEAN AND A SLOW WANDER, so a stand of them is not a row of posts.
    const float lean = r.r(0.0f, 0.035f), leanA = r.r(0.0f, 6.28f);
    const bool old = hM > 4.0f;
    const int bloom = (dgHash(seed ^ 0xB10u) & 3u) == 0u ? 1 + int(dgHash(seed ^ 0xB11u) & 1u) : 0;
    const float capR = R;
    const float shaftTop = float(H) - capR * 0.8f;
    auto axisAt = [&](float z) {
        const float w = 0.6f * std::sin(z * 0.035f + twist);
        return DgV3{std::cos(leanA) * lean * z + w * 0.3f, std::sin(leanA) * lean * z, z};
    };
    const int seg = 6;
    for (float z = 0.0f; z < shaftTop; z += float(seg)) {
        const float z2 = std::min(shaftTop, z + float(seg));
        // the base swells a touch and the young ones are fat for their height
        const float Rz = R * (z < 6.0f ? 0.94f + 0.01f * z : 1.0f);
        // THE FOOT IS BARK: corky on an old one, one layer on a young one (the
        // z = 0 layer is wood only -- see the contract).
        dgPleated(g, axisAt(z), axisAt(z2), Rz, ribs, twist, c, seed, old ? 3 : 1);
    }
    dgCap(g, axisAt(shaftTop), capR * 0.98f, c, seed, bloom);
    // -- THE ARMS: out, an elbow, then up; attached 2-3 m up and above.
    const float armBase = std::max(float(dgVox(2.2f)), float(H) * 0.34f);
    for (int a = 0; a < arms; ++a) {
        const float za = std::min(float(H) * 0.72f, armBase + r.r(0.0f, float(H) * 0.3f));
        const float phi = (6.2831853f * float(a)) / float(std::max(1, arms)) + r.r(-0.6f, 0.6f);
        const DgV3 out{std::cos(phi), std::sin(phi), 0.0f};
        const float Ra = std::max(1.55f, R * r.r(0.68f, 0.82f));
        const DgV3 root = axisAt(za);
        const float reach = R + r.r(3.0f, 7.0f);
        const bool droop = r.u() < 0.12f;
        const DgV3 knee = root + out * reach + DgV3{0.0f, 0.0f, droop ? -r.r(2.0f, 5.0f) : r.r(0.5f, 2.0f)};
        const float up = std::min(float(H) - za + (droop ? 0.0f : -1.0f), float(H) * r.r(0.2f, 0.5f));
        const DgV3 elbow = knee + out * r.r(1.0f, 2.5f) + DgV3{0.0f, 0.0f, r.r(2.0f, 4.0f)};
        const DgV3 tip = elbow + out * r.r(0.0f, 1.0f) + DgV3{0.0f, 0.0f, std::max(4.0f, up)};
        dgPleated(g, root, knee, Ra, ribs - 4, twist + float(a), c, seed ^ uint32_t(a * 77), 0);
        dgPleated(g, knee, elbow, Ra, ribs - 4, twist + float(a), c, seed ^ uint32_t(a * 77), 0);
        dgPleated(g, elbow, tip, Ra, ribs - 4, twist + float(a), c, seed ^ uint32_t(a * 77), 0);
        dgCap(g, tip, Ra * 0.98f, c, seed ^ uint32_t(a * 131), bloom);
    }
    // -- GILA WOODPECKER HOLES ("boots") on the old ones.
    if (old) {
        const int holes = r.i(0, 3);
        for (int k = 0; k < holes; ++k) {
            const float z = r.r(float(dgVox(2.5f)), float(H) * 0.8f);
            const float phi = r.r(0.0f, 6.28f);
            const DgV3 p = axisAt(z) + DgV3{std::cos(phi) * (R + 0.2f), std::sin(phi) * (R + 0.2f), 0.0f};
            for (int dz = 0; dz < 2; ++dz)
                for (int dd = -1; dd <= 0; ++dd) {
                    const float px = p.x - std::cos(phi) * float(-dd), py = p.y - std::sin(phi) * float(-dd);
                    const int X = int(std::floor(px + g.cx)), Y = int(std::floor(py + g.cy)), Z = int(z) + dz;
                    if (g.solid(X, Y, Z)) g.v[g.id(X, Y, Z)] = c.hole;
                }
        }
    }
    return dgFinish(g);
}

// The skeleton a dead saguaro leaves: a ring of woody rods, some snapped.
inline VoxModel dgSaguaroRibs(float hM, uint32_t seed) {
    DgRng r(seed);
    const int H = dgVox(hM);
    DgGrid g(12, H + 4);
    const uint8_t w0 = g.pal.add(150, 132, 108, kDgWood), w1 = g.pal.add(122, 106, 88, kDgWood),
                  w2 = g.pal.add(172, 158, 134, kDgWood), w3 = g.pal.add(92, 80, 68, kDgWood);
    const int n = r.i(10, 14);
    const float R = r.r(2.2f, 3.0f);
    for (int k = 0; k < n; ++k) {
        const float a = 6.2831853f * float(k) / float(n) + r.r(-0.1f, 0.1f);
        const float len = float(H) * (r.u() < 0.35f ? r.r(0.25f, 0.7f) : r.r(0.85f, 1.0f));
        const DgV3 b{std::cos(a) * R, std::sin(a) * R, 0.0f};
        const DgV3 t = b + DgV3{std::cos(a) * r.r(-1.0f, 2.5f) + r.r(-1.0f, 1.0f), std::sin(a) * r.r(-1.0f, 2.5f), len};
        dgCapsule(g, b, t, 0.6f, 0.5f, [&](int x, int y, int z, float, float) {
            const float h = dgHashF3(x, y, z, seed);
            return h < 0.4f ? w0 : (h < 0.7f ? w1 : (h < 0.9f ? w2 : w3));
        });
    }
    // the corky foot that still holds them together
    dgCapsule(g, {0.0f, 0.0f, 0.0f}, {0.0f, 0.0f, 3.0f}, R + 0.9f, R + 0.6f, [&](int x, int y, int z, float, float d) {
        return d > 0.7f ? (dgHashF3(x, y, z, seed ^ 5u) < 0.5f ? w3 : w1) : uint8_t(0);
    });
    return dgFinish(g);
}

// ===========================================================================
// ORGAN PIPE -- many slim stems from one base, splayed out then upright
// ===========================================================================
inline VoxModel dgOrganPipe(float hM, int flowering, uint32_t seed) {
    DgRng r(seed);
    const int H = dgVox(hM);
    DgGrid g(int(float(H) * 0.35f) + 6, H + 5);
    const uint8_t base0 = g.pal.add(104, 92, 80, kDgWood), base1 = g.pal.add(84, 74, 66, kDgWood);
    const uint8_t s0 = g.pal.add(52, 66, 50, kDgLeaf), s1 = g.pal.add(62, 78, 58, kDgLeaf),
                  s2 = g.pal.add(72, 88, 64, kDgLeaf), s3 = g.pal.add(84, 98, 72, kDgLeaf);
    const uint8_t spine = g.pal.add(64, 52, 48, kDgAccent), wool = g.pal.add(150, 132, 116, kDgAccent),
                  flw = g.pal.add(226, 204, 214, kDgAccent), flw2 = g.pal.add(196, 150, 176, kDgAccent);
    const int n = r.i(7, 15);
    for (int k = 0; k < n; ++k) {
        const float a = r.r(0.0f, 6.28f);
        const float b0 = r.r(0.0f, 2.2f);
        const float spread = r.r(3.5f, float(H) * 0.28f);
        const float hs = float(H) * r.r(0.55f, 1.0f);
        const float Rs = r.r(1.05f, 1.45f);
        const DgV3 out{std::cos(a), std::sin(a), 0.0f};
        DgV3 prev = out * b0;
        const int steps = 12;
        for (int s = 1; s <= steps; ++s) {
            const float t = float(s) / float(steps);
            const float z = hs * t;
            const float off = b0 + spread * (1.0f - std::exp(-z / (hs * 0.18f)));
            const DgV3 p = out * off + DgV3{0.0f, 0.0f, z};
            dgCapsule(g, prev, p, Rs, Rs, [&](int x, int y, int zz, float, float d) -> uint8_t {
                const float h = dgHashF3(x, y, zz, seed ^ uint32_t(k));
                if (zz < 2) return h < 0.6f ? base0 : base1;
                if (d > 0.75f && h < 0.14f) return spine;
                return h < 0.25f ? s0 : (h < 0.55f ? s1 : (h < 0.85f ? s2 : s3));
            });
            prev = p;
        }
        // a woolly tip, and in flower a few lavender-white trumpets below it
        g.putM(prev.x, prev.y, prev.z + 1.0f, wool);
        if (flowering)
            for (int f = 0; f < 3; ++f) {
                const float fa = r.r(0.0f, 6.28f);
                g.putM(prev.x + std::cos(fa) * 1.6f, prev.y + std::sin(fa) * 1.6f, prev.z - r.r(0.0f, 3.0f),
                       r.u() < 0.6f ? flw : flw2);
            }
    }
    return dgFinish(g);
}

// ===========================================================================
// CHOLLAS -- a trunk under a crown of joints
// ===========================================================================
inline void dgJoints(DgGrid &g, DgRng &r, DgV3 p, DgV3 dir, int depth, float segLen, float jr, uint8_t *cols, int ncol,
                     uint32_t seed, std::vector<DgV3> *tips) {
    const DgV3 q = p + dir * (segLen * r.r(0.8f, 1.25f));
    dgCapsule(g, p, q, jr, jr * 0.9f, [&](int x, int y, int z, float, float) {
        return cols[size_t(dgHash3(x, y, z, seed) % uint32_t(ncol))];
    });
    if (depth <= 0) {
        if (tips) tips->push_back(q);
        return;
    }
    const int kids = r.u() < 0.6f ? 2 : (r.u() < 0.5f ? 1 : 3);
    for (int k = 0; k < kids; ++k) {
        DgV3 d = dir + DgV3{r.r(-0.9f, 0.9f), r.r(-0.9f, 0.9f), r.r(-0.3f, 0.6f)};
        d.z = std::max(d.z, -0.2f);
        dgJoints(g, r, q, dgNorm(d), depth - 1, segLen, jr, cols, ncol, seed ^ uint32_t(k + 1) * 97u, tips);
    }
}

inline VoxModel dgCholla(float hM, bool teddy, int variant, uint32_t seed) {
    DgRng r(seed);
    const int H = dgVox(hM);
    DgGrid g(int(float(H) * 0.6f) + 6, H + 6);
    const uint8_t t0 = g.pal.add(58, 50, 44, kDgWood), t1 = g.pal.add(78, 66, 54, kDgWood),
                  t2 = g.pal.add(40, 36, 34, kDgWood), dead = g.pal.add(96, 80, 60, kDgWood);
    uint8_t crown[5];
    uint8_t fruit = 0;
    if (teddy) {
        // THE STRAW-SILVER GLOW: spines, not skin, are what you see.
        crown[0] = g.pal.add(214, 204, 150, kDgAccent);
        crown[1] = g.pal.add(234, 226, 184, kDgAccent);
        crown[2] = g.pal.add(196, 182, 124, kDgAccent);
        crown[3] = g.pal.add(170, 156, 104, kDgAccent);
        crown[4] = g.pal.add(142, 150, 96, kDgLeaf);
    } else {
        crown[0] = g.pal.add(116, 138, 94, kDgLeaf);
        crown[1] = g.pal.add(134, 152, 108, kDgLeaf);
        crown[2] = g.pal.add(100, 122, 84, kDgLeaf);
        crown[3] = g.pal.add(176, 172, 138, kDgAccent);
        crown[4] = g.pal.add(150, 164, 118, kDgLeaf);
        fruit = g.pal.add(106, 132, 76, kDgLeaf);
    }
    const float trunkH = float(H) * (teddy ? r.r(0.35f, 0.5f) : r.r(0.3f, 0.45f));
    const float tr = teddy ? 1.1f : r.r(1.2f, 1.6f);
    const DgV3 top{r.r(-1.0f, 1.0f), r.r(-1.0f, 1.0f), trunkH};
    dgCapsule(g, {0.0f, 0.0f, 0.0f}, top, tr, tr * 0.85f, [&](int x, int y, int z, float, float) {
        const float h = dgHashF3(x, y, z, seed ^ 0x77u);
        return h < 0.45f ? t0 : (h < 0.8f ? t1 : t2);
    });
    // dead joints still clinging to the trunk, dark
    for (int k = 0; k < 6; ++k) {
        const float z = r.r(2.0f, trunkH);
        const float a = r.r(0.0f, 6.28f);
        g.putM(top.x * z / trunkH + std::cos(a) * (tr + 0.8f), top.y * z / trunkH + std::sin(a) * (tr + 0.8f), z, t2);
    }
    std::vector<DgV3> tips;
    const int mains = teddy ? r.i(3, 5) : r.i(3, 6);
    const float seg = teddy ? r.r(1.6f, 2.2f) : r.r(2.6f, 3.6f);
    const int depth = std::max(2, int((float(H) - trunkH) / (seg * 0.9f)));
    for (int k = 0; k < mains; ++k) {
        const float a = r.r(0.0f, 6.28f);
        const DgV3 d = dgNorm({std::cos(a) * 0.8f, std::sin(a) * 0.8f, r.r(0.4f, 1.0f)});
        dgJoints(g, r, top, d, std::min(depth, teddy ? 4 : 4), seg, teddy ? 1.25f : 0.95f, crown, 5,
                 seed ^ uint32_t(k) * 0x5157u, &tips);
    }
    // the chain-fruit's hanging chains
    if (!teddy)
        for (size_t k = 0; k < tips.size(); ++k) {
            if (dgUnit(dgHash(seed ^ uint32_t(k) * 31u)) > (variant ? 0.6f : 0.4f)) continue;
            const int len = 2 + int(dgHash(seed + uint32_t(k)) % 5u);
            DgV3 p = tips[k];
            for (int s = 0; s < len; ++s) {
                p = p + DgV3{r.r(-0.4f, 0.4f), r.r(-0.4f, 0.4f), -1.0f};
                if (p.z < 3.0f) break;
                g.putM(p.x, p.y, p.z, fruit);
            }
        }
    // the joints that fell: dark, lying round its foot
    const int fallen = teddy ? r.i(6, 16) : r.i(2, 6);
    for (int k = 0; k < fallen; ++k) {
        const float a = r.r(0.0f, 6.28f), d = r.r(tr + 1.0f, float(H) * 0.35f + 2.0f);
        const float x = std::cos(a) * d, y = std::sin(a) * d;
        g.putM(x, y, 0.0f, r.u() < 0.5f ? t2 : dead);
        if (r.u() < 0.5f) g.putM(x + 1.0f, y, 0.0f, dead);
    }
    return dgFinish(g);
}

// ===========================================================================
// PRICKLY PEAR -- flat pads on pads
// ===========================================================================
inline void dgPad(DgGrid &g, DgV3 c, float yaw, float tilt, float a, float b, uint8_t *cols, uint8_t spine, uint32_t seed) {
    // local frame: u across the pad, v up the pad, w through it
    const DgV3 u{std::cos(yaw), std::sin(yaw), 0.0f};
    const DgV3 w0{-std::sin(yaw), std::cos(yaw), 0.0f};
    const DgV3 v = dgNorm(DgV3{0.0f, 0.0f, 1.0f} * std::cos(tilt) + w0 * std::sin(tilt));
    const DgV3 w = dgCross(u, v);
    const float R = std::max(a, b) + 1.0f;
    for (int dz = -int(R); dz <= int(R); ++dz)
        for (int dy = -int(R); dy <= int(R); ++dy)
            for (int dx = -int(R); dx <= int(R); ++dx) {
                const DgV3 p{float(dx), float(dy), float(dz)};
                const float pu = dgDot(p, u), pv = dgDot(p, v), pw = dgDot(p, w);
                if (std::fabs(pw) > 0.62f) continue;
                if ((pu * pu) / (a * a) + (pv * pv) / (b * b) > 1.0f) continue;
                const int X = int(std::floor(c.x + p.x + g.cx)), Y = int(std::floor(c.y + p.y + g.cy)),
                          Z = int(std::floor(c.z + p.z));
                const float h = dgHashF3(X, Y, Z, seed);
                g.put(X, Y, Z, h < 0.1f ? spine : cols[size_t(dgHash3(X, Y, Z, seed ^ 3u) % 3u)]);
            }
}

inline VoxModel dgPricklyPear(float hM, int variant, uint32_t seed) {
    DgRng r(seed);
    const int H = dgVox(hM);
    DgGrid g(H + 8, H + 6);
    const uint8_t wood0 = g.pal.add(132, 110, 76, kDgWood), wood1 = g.pal.add(108, 92, 66, kDgWood);
    uint8_t cols[3] = {g.pal.add(86, 110, 90, kDgLeaf), g.pal.add(98, 122, 100, kDgLeaf), g.pal.add(76, 98, 80, kDgLeaf)};
    const uint8_t spine = g.pal.add(206, 192, 150, kDgAccent), fruit = g.pal.add(146, 38, 92, kDgAccent),
                  fruit2 = g.pal.add(172, 60, 112, kDgAccent);
    struct P {
        DgV3 top;
        float yaw;
        int depth;
    };
    std::vector<P> open;
    const int roots = r.i(2, 4);
    for (int k = 0; k < roots; ++k) {
        const float a = r.r(0.0f, 6.28f);
        const DgV3 base{std::cos(a) * r.r(0.0f, 2.0f), std::sin(a) * r.r(0.0f, 2.0f), 0.0f};
        dgCapsule(g, base, base + DgV3{0.0f, 0.0f, 2.0f}, 1.0f, 0.8f, [&](int x, int y, int z, float, float) {
            return dgHashF3(x, y, z, seed) < 0.5f ? wood0 : wood1;
        });
        open.push_back({base + DgV3{0.0f, 0.0f, 1.5f}, r.r(0.0f, 6.28f), 0});
    }
    int pads = 0;
    while (!open.empty() && pads < 40) {
        P p = open.front();
        open.erase(open.begin());
        const float a = r.r(1.8f, 2.8f), b = r.r(2.3f, 3.3f);
        const float tilt = r.r(-0.55f, 0.55f);
        const DgV3 c = p.top + DgV3{0.0f, 0.0f, b * 0.85f};
        if (c.z + b > float(H) + 2.0f) continue;
        dgPad(g, c, p.yaw, tilt, a, b, cols, spine, seed ^ uint32_t(pads) * 0x3141u);
        ++pads;
        // fruit on the rim of the top pads
        if (c.z + b > float(H) * 0.6f && variant > 0)
            for (int f = 0; f < 3; ++f)
                if (r.u() < 0.6f) g.putM(c.x + std::cos(p.yaw) * r.r(-a, a) * 0.7f, c.y + std::sin(p.yaw) * r.r(-a, a) * 0.7f,
                                         c.z + b, r.u() < 0.5f ? fruit : fruit2);
        const int kids = r.u() < 0.6f ? 2 : (r.u() < 0.5f ? 3 : 1);
        for (int k = 0; k < kids; ++k) {
            // off the top rim, or off a shoulder -- which is what spreads a clump
            const bool shoulder = r.u() < 0.5f;
            const float side = (shoulder ? (r.u() < 0.5f ? -0.85f : 0.85f) : r.r(-0.5f, 0.5f)) * a;
            const float up = shoulder ? r.r(0.0f, 0.5f) * b - b * 0.6f : b * 0.8f;
            const DgV3 edge = c + DgV3{std::cos(p.yaw) * side, std::sin(p.yaw) * side, up};
            open.push_back({edge, p.yaw + r.r(0.5f, 2.6f), p.depth + 1});
        }
    }
    return dgFinish(g);
}

// ===========================================================================
// BARREL -- a fat ribbed barrel leaning south, hooked red spines
// ===========================================================================
inline VoxModel dgBarrel(float hM, int variant, uint32_t seed) {
    DgRng r(seed);
    const int H = dgVox(hM);
    const float R = std::clamp(float(H) * 0.3f, 2.2f, 3.4f);
    DgGrid g(int(R) + int(float(H) * 0.3f) + 5, H + 6);
    const uint8_t base0 = g.pal.add(116, 104, 88, kDgWood), base1 = g.pal.add(94, 84, 72, kDgWood);
    const uint8_t b0 = g.pal.add(66, 86, 58, kDgLeaf), b1 = g.pal.add(78, 98, 66, kDgLeaf),
                  b2 = g.pal.add(90, 108, 74, kDgLeaf);
    const uint8_t sp0 = g.pal.add(160, 74, 54, kDgAccent), sp1 = g.pal.add(178, 164, 148, kDgAccent),
                  sp2 = g.pal.add(128, 58, 46, kDgAccent);
    const uint8_t fr = g.pal.add(224, 190, 66, kDgAccent), fl = g.pal.add(228, 124, 52, kDgAccent);
    const int ribs = r.i(18, 24);
    const float lean = r.r(0.08f, 0.22f);   // toward the sun: the "compass barrel"
    for (int z = 0; z < H; ++z) {
        const float t = float(z) / float(std::max(1, H - 1));
        const float Rz = R * (0.82f + 0.3f * std::sin(t * kDgPi * 0.95f + 0.1f)) * (t > 0.85f ? 1.0f - (t - 0.85f) * 3.0f : 1.0f);
        const float ox = lean * float(z);
        for (int y = -int(R) - 3; y <= int(R) + 3; ++y)
            for (int x = -int(R) - 3; x <= int(R) + 3; ++x) {
                const float dx = float(x) + 0.5f, dy = float(y) + 0.5f;
                const float th = std::atan2(dy, dx);
                const float rib = std::cos(float(ribs) * th);
                const float rr = std::sqrt(dx * dx + dy * dy);
                const float rEff = Rz * (1.0f + 0.11f * rib);
                if (rr > rEff) continue;
                const int X = int(std::floor(float(x) + ox + g.cx)), Y = int(std::floor(float(y) + g.cy));
                const float h = dgHashF3(X, Y, z, seed);
                uint8_t col;
                if (z < 2) col = h < 0.5f ? base0 : base1;
                else if (rr > rEff - 1.2f && rib > 0.4f) col = h < 0.45f ? sp0 : (h < 0.7f ? sp1 : (h < 0.85f ? sp2 : b2));
                else col = h < 0.4f ? b0 : (h < 0.8f ? b1 : b2);
                g.put(X, Y, z, col);
            }
    }
    // the crown: a ring of yellow fruit (or orange flowers) round the top
    const float ox = lean * float(H - 1);
    for (int k = 0; k < 12; ++k) {
        const float a = 6.2831853f * float(k) / 12.0f;
        if (r.u() < 0.35f) continue;
        g.putM(ox + std::cos(a) * R * 0.5f, std::sin(a) * R * 0.5f, float(H), variant ? fr : fl);
    }
    return dgFinish(g);
}

// ===========================================================================
// OCOTILLO -- a vase of unbranched whips
// ===========================================================================
inline VoxModel dgOcotillo(float hM, int variant, uint32_t seed) {
    // variant: 0 bare, 1 leafy, 2 bare in flower
    DgRng r(seed);
    const int H = dgVox(hM);
    DgGrid g(int(float(H) * 0.45f) + 5, H + 5);
    const uint8_t c0 = g.pal.add(126, 114, 98, kDgWood), c1 = g.pal.add(104, 94, 82, kDgWood),
                  c2 = g.pal.add(146, 134, 116, kDgWood);
    const uint8_t l0 = g.pal.add(100, 136, 56, kDgLeaf), l1 = g.pal.add(120, 152, 68, kDgLeaf);
    const uint8_t f0 = g.pal.add(214, 62, 40, kDgAccent), f1 = g.pal.add(238, 100, 52, kDgAccent);
    const int n = r.i(12, 26);
    for (int k = 0; k < n; ++k) {
        const float a = r.r(0.0f, 6.28f);
        const float lean = r.r(0.08f, 0.5f);
        const float len = float(H) * r.r(0.65f, 1.0f);
        const DgV3 b{std::cos(a) * r.r(0.0f, 1.8f), std::sin(a) * r.r(0.0f, 1.8f), 0.0f};
        const DgV3 d = dgNorm({std::cos(a) * lean, std::sin(a) * lean, 1.0f});
        const DgV3 bow{r.r(-0.08f, 0.08f), r.r(-0.08f, 0.08f), 0.0f};
        DgV3 prev = b;
        const int steps = 8;
        for (int s = 1; s <= steps; ++s) {
            const float t = float(s) / float(steps);
            const DgV3 p = b + d * (len * t) + bow * (len * t * t);
            dgCapsule(g, prev, p, 0.62f, 0.55f, [&](int x, int y, int z, float, float) {
                const float h = dgHashF3(x, y, z, seed);
                return h < 0.5f ? c0 : (h < 0.85f ? c1 : c2);
            });
            if (variant == 1 && t > 0.15f)
                for (int q = 0; q < 3; ++q)
                    if (r.u() < 0.7f) g.putM(p.x + r.r(-1.2f, 1.2f), p.y + r.r(-1.2f, 1.2f), p.z - r.r(0.0f, 3.0f),
                                             r.u() < 0.5f ? l0 : l1);
            prev = p;
        }
        if (variant == 2 && r.u() < 0.8f)
            for (int q = 0; q < 4; ++q) g.putM(prev.x, prev.y, prev.z + float(q), q % 2 ? f1 : f0);
    }
    return dgFinish(g);
}

// ===========================================================================
// SHRUBS
// ===========================================================================
inline VoxModel dgCreosote(float hM, int variant, uint32_t seed) {
    DgRng r(seed);
    const int H = dgVox(hM);
    DgGrid g(int(float(H) * 0.7f) + 5, H + 4);
    const uint8_t s0 = g.pal.add(86, 78, 68, kDgWood), s1 = g.pal.add(110, 100, 86, kDgWood),
                  s2 = g.pal.add(62, 56, 50, kDgWood);
    const uint8_t l0 = g.pal.add(68, 90, 42, kDgLeaf), l1 = g.pal.add(84, 106, 50, kDgLeaf),
                  l2 = g.pal.add(100, 122, 58, kDgLeaf);
    const uint8_t fl = g.pal.add(232, 202, 62, kDgAccent), fuzz = g.pal.add(222, 218, 204, kDgAccent);
    const int stems = r.i(8, 16);
    auto stemCol = [&](int x, int y, int z, float, float) {
        const float h = dgHashF3(x, y, z, seed);
        return h < 0.5f ? s0 : (h < 0.85f ? s1 : s2);
    };
    auto leaf = [&](float t, float h) -> uint8_t {
        if (h < 0.04f && variant) return fl;
        if (h < 0.07f) return fuzz;
        return t > 0.6f ? (h < 0.5f ? l2 : l1) : (h < 0.5f ? l1 : l0);
    };
    for (int k = 0; k < stems; ++k) {
        const float a = r.r(0.0f, 6.28f);
        const float tilt = r.r(0.3f, 0.75f);
        const DgV3 b{std::cos(a) * r.r(0.0f, 1.5f), std::sin(a) * r.r(0.0f, 1.5f), 0.0f};
        DgV3 d = dgNorm({std::cos(a) * tilt, std::sin(a) * tilt, 1.0f});
        const float len = float(H) * r.r(0.55f, 0.95f);
        DgV3 p = b;
        const int forks = 3;
        for (int f = 0; f < forks; ++f) {
            const DgV3 q = p + d * (len / float(forks));
            dgCapsule(g, p, q, f == 0 ? 0.8f : 0.6f, 0.55f, stemCol);
            if (f >= 1) dgClump(g, q, r.r(1.4f, 2.4f), r.r(1.1f, 1.8f), 0.55f, seed ^ uint32_t(k * 7 + f), leaf);
            // a side twig
            if (r.u() < 0.6f) {
                const DgV3 sd = dgNorm(d + DgV3{r.r(-0.8f, 0.8f), r.r(-0.8f, 0.8f), 0.2f});
                const DgV3 st = q + sd * r.r(2.0f, 4.0f);
                dgCapsule(g, q, st, 0.55f, 0.55f, stemCol);
                dgClump(g, st, r.r(1.2f, 2.0f), r.r(1.0f, 1.5f), 0.5f, seed ^ uint32_t(k * 13 + f), leaf);
            }
            d = dgNorm(d + DgV3{r.r(-0.25f, 0.25f), r.r(-0.25f, 0.25f), 0.15f});
            p = q;
        }
    }
    return dgFinish(g);
}

// A mound shrub: bursage, brittlebush, jojoba -- a stem frame inside a dense
// noisy dome. `wide` is width over height.
inline VoxModel dgMound(float hM, float wide, float density, const std::array<std::array<uint8_t, 3>, 3> &leafC,
                        const std::array<uint8_t, 3> &stemC, int flowers, uint32_t seed, bool jojobaNuts) {
    DgRng r(seed);
    const int H = std::max(3, dgVox(hM));
    const float Rw = float(H) * wide * 0.5f;
    DgGrid g(int(Rw) + 4, H + 5);
    const uint8_t s0 = g.pal.add(stemC[0], stemC[1], stemC[2], kDgWood),
                  s1 = g.pal.add(stemC[0] * 4 / 5, stemC[1] * 4 / 5, stemC[2] * 4 / 5, kDgWood);
    const uint8_t l0 = g.pal.add(leafC[0][0], leafC[0][1], leafC[0][2], kDgLeaf),
                  l1 = g.pal.add(leafC[1][0], leafC[1][1], leafC[1][2], kDgLeaf),
                  l2 = g.pal.add(leafC[2][0], leafC[2][1], leafC[2][2], kDgLeaf);
    const uint8_t fl = g.pal.add(242, 202, 44, kDgAccent), flC = g.pal.add(150, 104, 40, kDgAccent),
                  stalk = g.pal.add(168, 166, 124, kDgAccent), nut = g.pal.add(122, 90, 56, kDgAccent);
    const int stems = r.i(5, 9);
    for (int k = 0; k < stems; ++k) {
        const float a = r.r(0.0f, 6.28f);
        const DgV3 t{std::cos(a) * Rw * r.r(0.3f, 0.7f), std::sin(a) * Rw * r.r(0.3f, 0.7f), float(H) * r.r(0.4f, 0.8f)};
        dgCapsule(g, {0.0f, 0.0f, 0.0f}, t, 0.7f, 0.55f, [&](int x, int y, int z, float, float) {
            return dgHashF3(x, y, z, seed) < 0.6f ? s0 : s1;
        });
    }
    // the dome
    const float zc = float(H) * 0.42f;
    dgClump(g, {0.0f, 0.0f, zc}, Rw, float(H) - zc, density, seed ^ 0xD0u, [&](float t, float h) -> uint8_t {
        return t > 0.7f ? (h < 0.6f ? l2 : l1) : (h < 0.45f ? l0 : (h < 0.85f ? l1 : l2));
    });
    // the dome's own base, so it sits on the stems and not over air
    dgClump(g, {0.0f, 0.0f, 1.0f}, Rw * 0.6f, 1.5f, density * 0.6f, seed ^ 0xD1u,
            [&](float, float h) -> uint8_t { return h < 0.5f ? l0 : l1; });
    // FLOWERS ON BARE STALKS held above it (brittlebush)
    for (int f = 0; f < flowers; ++f) {
        const float a = r.r(0.0f, 6.28f), rr = r.r(0.0f, 0.75f);
        float x = std::cos(a) * Rw * rr, y = std::sin(a) * Rw * rr;
        const float domeTop = zc + (float(H) - zc) * std::sqrt(std::max(0.0f, 1.0f - rr * rr));
        const int up = r.i(2, 4);
        for (int s = 0; s < up; ++s) g.putM(x, y, domeTop + float(s), stalk);
        g.putM(x, y, domeTop + float(up), r.u() < 0.2f ? flC : fl);
        g.putM(x + 1.0f, y, domeTop + float(up), fl);
    }
    if (jojobaNuts)
        for (int f = 0; f < 6; ++f) {
            const float a = r.r(0.0f, 6.28f);
            g.putM(std::cos(a) * Rw * 0.8f, std::sin(a) * Rw * 0.8f, zc + r.r(-1.0f, 2.0f), nut);
        }
    return dgFinish(g);
}

inline VoxModel dgGalleta(float hM, uint32_t seed) {
    DgRng r(seed);
    const int H = std::max(3, dgVox(hM));
    DgGrid g(H + 3, H + 3);
    const uint8_t c0 = g.pal.add(190, 172, 122, kDgWood), c1 = g.pal.add(168, 150, 102, kDgWood),
                  c2 = g.pal.add(146, 130, 90, kDgWood), c3 = g.pal.add(206, 192, 146, kDgWood);
    const uint8_t green = g.pal.add(132, 146, 96, kDgLeaf);
    const int blades = r.i(24, 44);
    for (int k = 0; k < blades; ++k) {
        const float a = r.r(0.0f, 6.28f), b = r.r(0.0f, 2.2f);
        const DgV3 base{std::cos(a) * b, std::sin(a) * b, 0.0f};
        const float out = r.r(0.15f, 0.7f), len = float(H) * r.r(0.6f, 1.0f);
        const DgV3 tip = base + DgV3{std::cos(a) * out * len, std::sin(a) * out * len, len * (1.0f - 0.3f * out)};
        dgCapsule(g, base, tip, 0.5f, 0.5f, [&](int x, int y, int z, float t, float) -> uint8_t {
            const float h = dgHashF3(x, y, z, seed);
            if (t < 0.3f && h < 0.25f && z > 0) return green;
            return h < 0.3f ? c0 : (h < 0.6f ? c1 : (h < 0.85f ? c2 : c3));
        });
    }
    return dgFinish(g);
}

// ===========================================================================
// TREES -- a trunk, recursive limbs, clumps at the ends
// ===========================================================================
struct DgTreeSpec {
    int trunks = 1;           // stems from the ground
    float trunkLean = 0.1f;   // how far each trunk leans
    float trunkFrac = 0.3f;   // the trunk's share of the height before it forks
    float trunkR = 2.0f;
    int forks = 3;            // first fork's limbs
    int depth = 4;
    float spread = 0.9f;      // how wide the limbs fan (radians-ish)
    float upBias = 0.35f;
    float lenDecay = 0.72f;
    float clumpR = 2.4f, clumpRz = 1.6f, leafDensity = 0.55f;
    float droop = 0.0f;       // branchlets bend down (mesquite)
    bool blob = false;        // crowns in noise lumps -- see dgClump
};

template <class BarkFn, class LeafFn>
inline void dgLimb(DgGrid &g, DgRng &r, const DgTreeSpec &S, DgV3 p, DgV3 d, float len, float rad, int depth,
                   uint32_t seed, BarkFn bark, LeafFn leaf, std::vector<DgV3> *ends) {
    const DgV3 q = p + d * len;
    dgCapsule(g, p, q, rad, std::max(0.5f, rad * 0.72f), bark);
    if (depth <= 0 || len < 1.2f) {
        dgClump(g, q, S.clumpR * r.r(0.8f, 1.2f), S.clumpRz * r.r(0.8f, 1.2f), S.leafDensity, seed, leaf, S.blob);
        if (ends) ends->push_back(q);
        return;
    }
    if (depth <= 1) dgClump(g, p + d * (len * 0.5f), S.clumpR * 0.8f, S.clumpRz * 0.8f, S.leafDensity * 0.8f, seed ^ 9u, leaf, S.blob);
    const int kids = (depth == S.depth) ? S.forks : (r.u() < 0.65f ? 2 : 3);
    for (int k = 0; k < kids; ++k) {
        const float az = r.r(0.0f, 6.28f);
        DgV3 nd = d + DgV3{std::cos(az) * S.spread, std::sin(az) * S.spread, 0.0f} * r.r(0.6f, 1.2f);
        nd = dgNorm(nd + DgV3{0.0f, 0.0f, S.upBias - S.droop * float(S.depth - depth) * 0.3f});
        dgLimb(g, r, S, q, nd, len * S.lenDecay * r.r(0.85f, 1.15f), std::max(0.5f, rad * 0.68f), depth - 1,
               seed ^ uint32_t(k + 1) * 0x9E37u, bark, leaf, ends);
    }
}

inline VoxModel dgTree(int species, float hM, int variant, uint32_t seed) {
    DgRng r(seed);
    const int H = dgVox(hM);
    DgTreeSpec S;
    std::array<std::array<uint8_t, 3>, 3> barkC{}, leafC{};
    std::array<uint8_t, 3> accC{};
    float accRate = 0.0f;
    float wide = 1.2f;
    switch (species) {
        case kDgPaloVerde:
            // GREEN BARK EVERYWHERE -- kept on the wood side of the classifier
            // (r >= g + 5) so a felled one's collider is its limbs.
            barkC = {{{150, 144, 92}, {136, 130, 86}, {164, 158, 104}}};
            leafC = {{{118, 142, 66}, {134, 156, 76}, {104, 128, 60}}};
            accC = {236, 222, 116};
            accRate = variant ? 0.16f : 0.0f;
            S.trunks = r.i(1, 3);
            S.trunkFrac = r.r(0.12f, 0.22f);
            S.trunkR = std::max(1.4f, float(H) * 0.05f);
            S.forks = r.i(4, 6);
            S.depth = 4;
            S.spread = 0.95f;
            S.upBias = 0.5f;
            S.lenDecay = 0.7f;
            S.clumpR = 2.6f, S.clumpRz = 1.8f, S.leafDensity = 0.6f;
            wide = 1.4f;
            break;
        case kDgIronwood:
            barkC = {{{92, 86, 82}, {76, 72, 70}, {112, 106, 100}}};
            leafC = {{{102, 120, 102}, {116, 134, 114}, {90, 108, 92}}};
            accC = {168, 140, 190};
            accRate = variant ? 0.12f : 0.0f;
            S.trunks = r.i(1, 2);
            S.trunkFrac = r.r(0.22f, 0.32f);
            S.trunkR = std::max(1.8f, float(H) * 0.055f);
            S.forks = r.i(3, 4);
            S.depth = 4;
            S.spread = 0.8f;
            S.upBias = 0.45f;
            S.lenDecay = 0.7f;
            S.clumpR = 3.4f, S.clumpRz = 2.4f, S.leafDensity = 0.8f;
            wide = 1.2f;
            break;
        default:   // kDgMesquite
            barkC = {{{82, 66, 54}, {64, 52, 44}, {102, 84, 68}}};
            leafC = {{{104, 132, 58}, {122, 148, 70}, {88, 116, 50}}};
            accC = {204, 184, 112};
            accRate = variant ? 0.1f : 0.03f;
            S.trunks = r.i(2, 3);
            S.trunkLean = 0.35f;
            S.trunkFrac = r.r(0.2f, 0.3f);
            S.trunkR = std::max(1.5f, float(H) * 0.045f);
            S.forks = r.i(3, 4);
            S.depth = 4;
            S.spread = 0.95f;
            S.upBias = 0.35f;
            S.lenDecay = 0.7f;
            S.droop = 0.25f;
            S.clumpR = 3.0f, S.clumpRz = 1.8f, S.leafDensity = 0.55f;
            wide = 1.45f;
            break;
    }
    DgGrid g(int(float(H) * wide * 0.6f) + 6, H + 8);
    const uint8_t b0 = g.pal.add(barkC[0][0], barkC[0][1], barkC[0][2], kDgWood),
                  b1 = g.pal.add(barkC[1][0], barkC[1][1], barkC[1][2], kDgWood),
                  b2 = g.pal.add(barkC[2][0], barkC[2][1], barkC[2][2], kDgWood);
    const uint8_t l0 = g.pal.add(leafC[0][0], leafC[0][1], leafC[0][2], kDgLeaf),
                  l1 = g.pal.add(leafC[1][0], leafC[1][1], leafC[1][2], kDgLeaf),
                  l2 = g.pal.add(leafC[2][0], leafC[2][1], leafC[2][2], kDgLeaf);
    const uint8_t acc = g.pal.add(accC[0], accC[1], accC[2], kDgAccent);
    auto bark = [&](int x, int y, int z, float, float) {
        const float h = dgHashF3(x, y, z, seed);
        return h < 0.5f ? b0 : (h < 0.82f ? b1 : b2);
    };
    auto leaf = [&](float t, float h) -> uint8_t {
        if (h < accRate) return acc;
        return t > 0.65f ? (h < 0.6f ? l1 : l0) : (h < 0.5f ? l0 : (h < 0.8f ? l2 : l1));
    };
    // THE LIMB LENGTH IS SOLVED FOR THE HEIGHT: the crown's reach up from the
    // fork is roughly the geometric sum of the limbs times their rise.
    const float forkZ = float(H) * S.trunkFrac;
    const float rise = S.upBias / std::sqrt(S.upBias * S.upBias + S.spread * S.spread * 0.5f + 0.3f) + 0.35f;
    float sum = 0.0f, l = 1.0f;
    for (int d = 0; d <= S.depth; ++d) sum += l, l *= S.lenDecay;
    const float limb0 = std::max(2.0f, (float(H) - forkZ - S.clumpRz) / (sum * std::max(0.35f, rise)));
    for (int t = 0; t < S.trunks; ++t) {
        const float a = r.r(0.0f, 6.28f);
        const float ln = S.trunks > 1 ? S.trunkLean + r.r(0.0f, 0.2f) : r.r(0.0f, 0.12f);
        const DgV3 base{std::cos(a) * (S.trunks > 1 ? 1.2f : 0.0f), std::sin(a) * (S.trunks > 1 ? 1.2f : 0.0f), 0.0f};
        const DgV3 dir = dgNorm({std::cos(a) * ln, std::sin(a) * ln, 1.0f});
        const DgV3 fork = base + dir * forkZ;
        const float tr = S.trunkR * (S.trunks > 1 ? 0.8f : 1.0f);
        dgCapsule(g, base, fork, tr * 1.15f, tr, bark);
        for (int k = 0; k < S.forks; ++k) {
            const float az = a + 6.2831853f * float(k) / float(S.forks) + r.r(-0.5f, 0.5f);
            const DgV3 d = dgNorm(DgV3{std::cos(az) * S.spread, std::sin(az) * S.spread, S.upBias + 0.4f});
            dgLimb(g, r, S, fork, d, limb0 * r.r(0.85f, 1.1f), tr * 0.7f, S.depth - 1, seed ^ uint32_t(t * 31 + k) * 0x5bd1u,
                   bark, leaf, nullptr);
        }
    }
    // the root flare, so the base is wood and wide enough to stand
    dgCapsule(g, {0.0f, 0.0f, 0.0f}, {0.0f, 0.0f, 2.0f}, S.trunkR * 1.35f, S.trunkR, bark);
    return dgFinish(g);
}

// -- one slot ------------------------------------------------------------------
inline VoxModel dgGrow(const DgSlot &s, uint32_t seed) {
    switch (s.species) {
        case kDgSaguaro: return dgSaguaro(s.heightM, s.variant, seed);
        case kDgSaguaroRibs: return dgSaguaroRibs(s.heightM, seed);
        case kDgOrganPipe: return dgOrganPipe(s.heightM, s.variant, seed);
        case kDgTeddyCholla: return dgCholla(s.heightM, true, s.variant, seed);
        case kDgChainCholla: return dgCholla(s.heightM, false, s.variant, seed);
        case kDgPricklyPear: return dgPricklyPear(s.heightM, s.variant, seed);
        case kDgBarrel: return dgBarrel(s.heightM, s.variant, seed);
        case kDgOcotillo: return dgOcotillo(s.heightM, s.variant, seed);
        case kDgCreosote: return dgCreosote(s.heightM, s.variant, seed);
        case kDgBursage:
            return dgMound(s.heightM, 2.2f, 0.62f, {{{138, 150, 118}, {124, 136, 106}, {152, 162, 132}}}, {136, 118, 94}, 0,
                           seed, false);
        case kDgBrittlebush:
            return dgMound(s.heightM, 2.0f, 0.7f, {{{176, 186, 164}, {162, 174, 150}, {194, 202, 184}}}, {150, 138, 112},
                           s.variant ? 10 + int(s.heightM * 12.0f) : 0, seed, false);
        case kDgJojoba:
            return dgMound(s.heightM, 1.35f, 0.78f, {{{108, 128, 98}, {122, 140, 110}, {94, 112, 86}}}, {120, 110, 96}, 0,
                           seed, s.variant != 0);
        case kDgGalleta: return dgGalleta(s.heightM, seed);
        default: return dgTree(s.species, s.heightM, s.variant, seed);
    }
}

inline uint32_t dgSlotSeed(uint32_t seed, int set, int k) { return dgHash(seed ^ uint32_t(set) * 0x68E31DA4u ^ uint32_t(k) * 0x27d4eb2du); }

inline std::vector<VoxModel> generateDesertCacti(uint32_t seed) {
    std::vector<VoxModel> out;
    for (int k = 0; k < kCactusCount; ++k) out.push_back(dgGrow(kCactusSlots[k], dgSlotSeed(seed, 1, k)));
    return out;
}
inline std::vector<VoxModel> generateDesertShrubs(uint32_t seed) {
    std::vector<VoxModel> out;
    for (int k = 0; k < kShrubCount; ++k) out.push_back(dgGrow(kShrubSlots[k], dgSlotSeed(seed, 2, k)));
    return out;
}
inline std::vector<VoxModel> generateDesertTrees(uint32_t seed) {
    std::vector<VoxModel> out;
    for (int k = 0; k < kTreeCount; ++k) out.push_back(dgGrow(kTreeSlots[k], dgSlotSeed(seed, 3, k)));
    return out;
}

}  // namespace desertgen

}  // namespace v2
