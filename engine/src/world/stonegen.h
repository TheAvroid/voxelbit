// ---------------------------------------------------------------------------
// stonegen.h -- THE PINE FOREST'S STONES, GROWN AT LOAD.
//
// (user 2026-09-26, third round: "I want you to redesign the boulders in the
//  pine forest. they are just round. heres some concept photos ... generate
//  rocks/boulders as they would naturally appear in the pine forest.")
//
// THE FOUR PHOTOGRAPHS, AND WHAT EACH ASKS OF THE SHAPE:
//
//   1. A SIERRA GRANITE OUTCROP. Granite breaks along JOINTS, so an outcrop
//      is a heap of LOAF-SHAPED BLOCKS -- flattish faces, well-rounded edges --
//      stacked and leaning on one another, with deep dark cracks where two
//      blocks meet. Warm salmon-buff stone, big dark lichen blotches.
//   2. BOULDERS ON A FOREST FLOOR. Lumpy, often UNDERCUT: the body rests on a
//      smaller support and its sides curve up off the ground, leaving a
//      shadowed gap. Pitted, orange where a flake has spalled off underneath.
//   3. SLAB BOULDERS IN A WOOD. Big angular blocks with tilted flat tops and
//      worn edges, bright moss over the upward faces with litter lying on
//      them, and SMALL MOSSY COBBLES heaped round their feet.
//   4. A LICHENED BOULDER. Grey granite densely speckled grey-green and white
//      with lichen, a spalled FLAKE standing proud on one flank, moss low.
//
// So a stone here is built from:
//   * LOAVES -- superellipsoids (exponent ~2.2-4): rounded boxes, never plain
//     ellipsoids -- each yawed and tilted, displaced by low noise.
//   * HARD UNIONS between blocks, not blends, so the seams stay seams; the
//     seams are CARVED a couple of voxels deep and darkened into crevices.
//   * THE GROUND LINE is the engine's burial depth (sgSink: 40 / 20 / 5 voxels
//     go under the soil). Bodies are placed ON it, so undercuts show; beneath
//     it the model is filled with the stone's own footprint -- invisible, and
//     what makes the base-footprint rule (stoneGenSelfCheck) hold.
//   * FOOT COBBLES around the big and mid stones, a FLAKE on some flanks, and
//     PITS bitten out of the exposed skin.
//
// Colour is by exposure, per voxel, in one of two CHARACTERS chosen per
// stone: warm salmon granite with dark lichen blotches (photo 1), or grey
// granite speckled grey-green with lichen (photo 4). Both take moss on the
// upward faces and the shaded foot (photo 3), orange spall under overhangs,
// dark seams and pits, and a damp soil line.
//
// Header-only, stdlib only, GPU-free, deterministic in the seed. Names live in
// v2::stonegen with an Sg prefix (v2 already has an Rng).
//
//     std::vector<VoxModel> generateStones(uint32_t seed);   // exactly 26, slot order
//     bool stoneGenSelfCheck(const VoxModel &, std::string *why);
//     size_t stoneGenStripMoss(VoxModel *);                   // the desert / arctic bare set
//     std::vector<std::array<uint8_t,4>> stoneGenBandColours();  // Palette::setStoneBand
// ---------------------------------------------------------------------------
#pragma once

#include "voxel/vox.h"

#include <algorithm>
#include <array>
#include <atomic>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <string>
#include <thread>
#include <vector>

namespace v2 {

namespace stonegen {

constexpr int kSgSlots = 26;
// x, y, z voxels of the hand-made rock each slot replaces: the size class the
// engine's scatter and burial are tuned to (big 0-4, mid 5-10, tiny 11-17,
// small 18-25). The FOOTPRINT is followed; the height comes from the kind.
constexpr int kSgTarget[kSgSlots][3] = {
    {199, 200, 228}, {254, 183, 139}, {171, 195, 213}, {134, 114, 207}, {191, 254, 122},
    {87, 81, 77},    {77, 86, 60},    {84, 73, 63},    {72, 70, 57},    {74, 60, 59},
    {78, 63, 69},
    {7, 8, 7},       {9, 6, 11},      {7, 6, 10},      {8, 7, 8},       {8, 8, 15},
    {7, 8, 16},      {8, 8, 15},
    {19, 15, 12},    {18, 12, 13},    {20, 15, 13},    {20, 14, 13},    {19, 13, 12},
    {9, 10, 23},     {9, 10, 18},     {9, 9, 17}};
inline int sgClass(int k) { return k < 5 ? 0 : (k < 11 ? 1 : 2); }
// -- A STONE GROWN TO A SIZE (2026-10-11, user: "overhaul the rocks. they need to resemble rocks
//    as their own bodies" -- the lidar's boulders, each matched to the nearest of a library grown
//    here): what a slot reads out of the tables above, as one thing a caller can fill instead.
//    A slot's own (sgSlotSize) gives back exactly what v1.6 grew.
struct SgSize {
    int kind = 0;        // SgKind
    int cls = 2;         // 0 big, 1 mid, 2 small: the class the shaping and colour rules key on
    float tx = 8, ty = 8;   // the footprint, voxels
    int tz = 8;          // the slot's authored height (only "tall small slots lie down" reads it)
    int sink = 5;        // voxels under the ground line
    float hScale = 1.0f; // TALLER (a boulder library's): every block stretched up from the ground line
    float mossScale = 1.0f;   // DRIER (Tahoe's granite is lichen, little moss): the moss's share scaled
};
// decorSink's burial for the slot: how many voxels of the model go under the
// ground. Model z = sgSink is the ground line.
inline int sgSink(int k) { return k < 5 ? 40 : (k < 11 ? 20 : 5); }

// -- WHAT IS BURIED: THE GROUND-LINE OUTLINE, NARROWING WITH DEPTH --------------
//
// (user 2026-09-30: "you seem to be putting a slab undneath desert rocks, remove
// the slabs under all large rocks".) Below the ground line every generator used
// to fill the stone's WIDEST outline -- every column with stone anywhere above
// the line, overhangs included -- straight down, 4 m deep for a big one. Buried
// on flat ground that is invisible; on a slope the downhill side exposes it, and
// it reads as exactly what was reported: a flat-walled slab under the rock.
//
// Now the buried part is the stone's outline AT the ground line (or within
// kSgBuryRoot voxels above it -- a shallow undercut still roots), carried down
// and eroded one voxel every kSgBuryTaper of depth, never to nothing. Exposed on
// a slope it is the boulder's own flank turning under into the soil. `carry`
// copies whatever per-voxel data the generator keeps (a block id, an owner) from
// the ground-line voxel a buried column descends from.
inline constexpr int kSgBuryTaper = 3;
inline constexpr int kSgBuryRoot = 2;
template <typename Grid, typename CarryF>
inline void sgBuryTapered(Grid &g, int G, CarryF carry) {
    const size_t plane = size_t(g.X) * size_t(g.Y);
    std::vector<long long> src(plane, -1);
    bool any = false;
    for (int y = 0; y < g.Y; ++y)
        for (int x = 0; x < g.X; ++x)
            for (int z = G; z < std::min(g.Z, G + kSgBuryRoot); ++z)
                if (g.v[g.id(x, y, z)]) {
                    src[size_t(x) + size_t(y) * size_t(g.X)] = (long long)g.id(x, y, z);
                    any = true;
                    break;
                }
    if (!any)   // nothing near the line at all: the old outline, so the stone still stands
        for (int y = 0; y < g.Y; ++y)
            for (int x = 0; x < g.X; ++x)
                for (int z = G; z < g.Z; ++z)
                    if (g.v[g.id(x, y, z)]) { src[size_t(x) + size_t(y) * size_t(g.X)] = (long long)g.id(x, y, z); break; }
    std::vector<long long> cur = src, nxt(plane, -1);
    for (int z = G - 1, d = 1; z >= 0; --z, ++d) {
        if (d % kSgBuryTaper == 0) {
            size_t left = 0;
            for (int y = 0; y < g.Y; ++y)
                for (int x = 0; x < g.X; ++x) {
                    const size_t c = size_t(x) + size_t(y) * size_t(g.X);
                    nxt[c] = -1;
                    if (cur[c] < 0) continue;
                    const bool edge = x == 0 || y == 0 || x == g.X - 1 || y == g.Y - 1 ||
                                      cur[c - 1] < 0 || cur[c + 1] < 0 || cur[c - size_t(g.X)] < 0 ||
                                      cur[c + size_t(g.X)] < 0;
                    if (!edge) nxt[c] = cur[c], ++left;
                }
            if (left > 0) cur.swap(nxt);   // never eroded away to nothing
        }
        for (int y = 0; y < g.Y; ++y)
            for (int x = 0; x < g.X; ++x) {
                const long long s = cur[size_t(x) + size_t(y) * size_t(g.X)];
                if (s < 0) continue;
                const size_t i = g.id(x, y, z);
                g.v[i] = 1;
                carry(size_t(s), i);
            }
    }
}

// -- the palette ---------------------------------------------------------------
constexpr uint8_t SG_BUFF = 1;       // warm salmon-buff granite, light
constexpr uint8_t SG_WARM = 2;       // warm granite, mid
constexpr uint8_t SG_TAWNY = 3;      // warm granite, dark
constexpr uint8_t SG_PALE = 4;       // grey granite / weathering film, light
constexpr uint8_t SG_GREY = 5;       // grey granite, mid
constexpr uint8_t SG_SLATE = 6;      // grey granite, dark
constexpr uint8_t SG_FLECK = 7;      // biotite / hornblende fleck
constexpr uint8_t SG_LDARK = 8;      // dark crustose lichen blotch
constexpr uint8_t SG_LGREEN = 9;     // grey-green foliose lichen
constexpr uint8_t SG_LWHITE = 10;    // pale lichen speckle
constexpr uint8_t SG_LYELLOW = 11;   // yellow-green map lichen
constexpr uint8_t SG_RUST = 12;      // fresh spall, orange
constexpr uint8_t SG_CREVICE = 13;   // the dark of a joint or a pit
constexpr uint8_t SG_MOSSLIT = 14;   // moss in the light, bright
constexpr uint8_t SG_MOSS = 15;      // moss, green
constexpr uint8_t SG_MOSS2 = 16;     // moss, dark
constexpr uint8_t SG_DUSK = 17;      // damp soil line
constexpr uint8_t SG_LITTER = 18;    // needle and leaf litter lying on a top
// ...GLACIER-POLISHED GRANITE (user 2026-10-29, the Sierra's pale smooth slabs and erratics: "our current rocks do not
// look like that"): the lidar boulders' own stones (sgFromLidar) -- near white, and its sheen a shade warmer
constexpr uint8_t SG_POLISH = 19;    // polished granite, pale
constexpr uint8_t SG_POLISH2 = 20;   // polished granite, its warm sheen
constexpr int SG_COUNT = 20;
constexpr uint8_t kSgPal[SG_COUNT][3] = {
    {206, 188, 168}, {184, 164, 146}, {156, 138, 122}, {184, 184, 176}, {150, 150, 143}, {116, 116, 110},
    {68, 64, 62},    {82, 84, 76},    {146, 156, 126}, {204, 208, 188}, {176, 172, 92},  {186, 122, 80},
    {48, 44, 40},    {122, 150, 62},  {92, 112, 56},   {62, 78, 44},    {104, 90, 74},   {140, 92, 52},
    {200, 198, 190}, {190, 186, 176}};

// -- hashing and noise ---------------------------------------------------------
inline uint32_t sgHash32(uint32_t x) {
    x ^= x >> 16; x *= 0x7feb352du;
    x ^= x >> 15; x *= 0x846ca68bu;
    x ^= x >> 16;
    return x;
}
inline uint32_t sgHash3(int x, int y, int z, uint32_t s) {
    return sgHash32(uint32_t(x) * 0x8da6b343u ^ uint32_t(y) * 0xd8163841u ^ uint32_t(z) * 0xcb1ab31fu ^ s);
}
inline float sgUnit(uint32_t h) { return float(h >> 8) * (1.0f / 16777216.0f); }

struct SgRng {
    uint32_t s;
    explicit SgRng(uint32_t seed) : s(sgHash32(seed ^ 0x9e3779b9u) | 1u) {}
    uint32_t next() { s ^= s << 13; s ^= s >> 17; s ^= s << 5; return s; }
    float u() { return sgUnit(next()); }
    float r(float a, float b) { return a + (b - a) * u(); }
};

inline float sgNoise(float x, float y, float z, uint32_t s) {
    const float fx = std::floor(x), fy = std::floor(y), fz = std::floor(z);
    const int ix = int(fx), iy = int(fy), iz = int(fz);
    float tx = x - fx, ty = y - fy, tz = z - fz;
    tx = tx * tx * (3.0f - 2.0f * tx);
    ty = ty * ty * (3.0f - 2.0f * ty);
    tz = tz * tz * (3.0f - 2.0f * tz);
    auto c = [&](int a, int b, int d) { return sgUnit(sgHash3(ix + a, iy + b, iz + d, s)) * 2.0f - 1.0f; };
    const float x00 = c(0, 0, 0) + (c(1, 0, 0) - c(0, 0, 0)) * tx;
    const float x10 = c(0, 1, 0) + (c(1, 1, 0) - c(0, 1, 0)) * tx;
    const float x01 = c(0, 0, 1) + (c(1, 0, 1) - c(0, 0, 1)) * tx;
    const float x11 = c(0, 1, 1) + (c(1, 1, 1) - c(0, 1, 1)) * tx;
    const float y0 = x00 + (x10 - x00) * ty, y1 = x01 + (x11 - x01) * ty;
    return y0 + (y1 - y0) * tz;
}
inline float sgFbm(float x, float y, float z, uint32_t s, int oct) {
    float a = 0.5f, f = 1.0f, sum = 0.0f, norm = 0.0f;
    for (int o = 0; o < oct; ++o) {
        sum += a * sgNoise(x * f, y * f, z * f, s + uint32_t(o) * 0x9E37u);
        norm += a;
        a *= 0.5f;
        f *= 2.03f;
    }
    return sum / norm;
}

template <class Fn>
inline void sgParallelFor(int n, Fn fn) {
    const unsigned hw = std::max(1u, std::min(16u, std::thread::hardware_concurrency()));
    if (n < 4 || hw < 2) {
        for (int i = 0; i < n; ++i) fn(i);
        return;
    }
    std::atomic<int> next{0};
    std::vector<std::thread> pool;
    for (unsigned t = 0; t < hw; ++t)
        pool.emplace_back([&]() {
            for (int i = next.fetch_add(1); i < n; i = next.fetch_add(1)) fn(i);
        });
    for (auto &t : pool) t.join();
}

// -- the blocks ----------------------------------------------------------------
// One LOAF: a superellipsoid, yawed then tilted, displaced by low noise.
struct SgBlock {
    float cx, cy, cz;      // centre
    float a, b, c;         // semi-axes
    float n;               // exponent: 2 an ellipsoid, 3-4 a loaf, higher a box
    float m[9];            // world -> local rotation (rows)
    float swell;           // noise displacement amplitude (voxels)
    uint32_t seed;
};

inline void sgRot(float yaw, float tiltX, float tiltY, float *m) {
    const float cy = std::cos(yaw), sy = std::sin(yaw);
    const float cx = std::cos(tiltX), sx = std::sin(tiltX);
    const float cb = std::cos(tiltY), sb = std::sin(tiltY);
    // R = Ry(tiltY) * Rx(tiltX) * Rz(yaw); stored as world->local = R^T.
    const float Rz[9] = {cy, -sy, 0, sy, cy, 0, 0, 0, 1};
    const float Rx[9] = {1, 0, 0, 0, cx, -sx, 0, sx, cx};
    const float Ry[9] = {cb, 0, sb, 0, 1, 0, -sb, 0, cb};
    float t[9], r[9];
    for (int i = 0; i < 3; ++i)
        for (int j = 0; j < 3; ++j) {
            t[i * 3 + j] = 0;
            for (int q = 0; q < 3; ++q) t[i * 3 + j] += Rx[i * 3 + q] * Rz[q * 3 + j];
        }
    for (int i = 0; i < 3; ++i)
        for (int j = 0; j < 3; ++j) {
            r[i * 3 + j] = 0;
            for (int q = 0; q < 3; ++q) r[i * 3 + j] += Ry[i * 3 + q] * t[q * 3 + j];
        }
    for (int i = 0; i < 3; ++i)
        for (int j = 0; j < 3; ++j) m[i * 3 + j] = r[j * 3 + i];
}

// Approximate signed distance in voxels (negative inside).
inline float sgBlockDist(const SgBlock &B, float x, float y, float z) {
    const float px = x - B.cx, py = y - B.cy, pz = z - B.cz;
    const float lx = B.m[0] * px + B.m[1] * py + B.m[2] * pz;
    const float ly = B.m[3] * px + B.m[4] * py + B.m[5] * pz;
    const float lz = B.m[6] * px + B.m[7] * py + B.m[8] * pz;
    const float qx = std::fabs(lx) / B.a, qy = std::fabs(ly) / B.b, qz = std::fabs(lz) / B.c;
    const float s = std::pow(std::pow(qx, B.n) + std::pow(qy, B.n) + std::pow(qz, B.n), 1.0f / B.n);
    const float mn = std::min(B.a, std::min(B.b, B.c));
    float d = (s - 1.0f) * mn;
    if (B.swell > 0.0f && d < B.swell * 2.0f + 2.0f) {
        const float f = 1.0f / std::max(3.0f, mn * 0.9f);
        d += B.swell * sgFbm(x * f, y * f, z * f, B.seed, 3);
        d += B.swell * 0.35f * sgFbm(x * f * 3.1f, y * f * 3.1f, z * f * 3.1f, B.seed ^ 0x77u, 2);
    }
    return d;
}

// The kinds of stone.
enum SgKind : int {
    SG_OUTCROP = 0,   // a heap of joint loaves, stacked and leaning (photo 1)
    SG_PERCHED,       // an undercut boulder on a smaller support (photo 2)
    SG_SPLIT,         // two loaves of one block, parted by a joint
    SG_STACK,         // a taller outcrop: loaves on loaves
    SG_SLAB,          // an angular slab boulder, tilted flat top (photo 3)
    SG_LOAF,          // a single joint block, rounded edges, flattish faces
    SG_LUMPY,         // a rounded, lumpy boulder with a flake on one flank (photo 4)
    SG_PAIR,          // two stones leaning together
    SG_COBBLE,        // a small rounded block
    SG_FLAT           // a small flat slab
};
constexpr int kKind[kSgSlots] = {
    SG_OUTCROP, SG_LOAF, SG_LUMPY, SG_STACK, SG_SLAB,                  // big   (no SG_PERCHED -- see the library)
    SG_LOAF, SG_SLAB, SG_LUMPY, SG_PAIR, SG_SPLIT, SG_LOAF,            // mid
    SG_COBBLE, SG_FLAT, SG_COBBLE, SG_COBBLE, SG_FLAT, SG_COBBLE, SG_FLAT,   // tiny
    SG_COBBLE, SG_LOAF, SG_FLAT, SG_COBBLE, SG_LUMPY, SG_FLAT, SG_COBBLE, SG_LOAF};  // small

inline SgSize sgSlotSize(int k) {
    SgSize S;
    S.kind = kKind[k], S.cls = sgClass(k);
    S.tx = float(kSgTarget[k][0]), S.ty = float(kSgTarget[k][1]), S.tz = kSgTarget[k][2];
    S.sink = sgSink(k);
    return S;
}

struct SgPlan {
    std::vector<SgBlock> blocks;
    int W = 0, D = 0, H = 0;      // grid size
    int ground = 0;               // model z of the ground line
    float seamWidth = 1.0f;       // how far apart two blocks' surfaces count as a seam
    int pits = 0;                 // pockets to bite out
    float pitR = 2.0f;
    bool warm = true;             // salmon granite (photo 1) or grey lichened (photo 4)
    float moss = 0.0f;            // 0..1: how much of the upward skin is moss
    uint32_t seed = 0;
};

// Lay out the slot. Coordinates: x, y across the grid, z up; the ground line
// is at z = P.ground and bodies are placed ON it.
inline SgPlan sgPlan(const SgSize &S, int k, uint32_t seed) {
    SgRng r(seed * 2654435761u ^ uint32_t(k) * 0x68E31DA4u);
    SgPlan P;
    P.seed = sgHash32(seed ^ uint32_t(k) * 0x27d4eb2du);
    const int cls = S.cls;
    const float tx = S.tx, ty = S.ty;
    // The tall small slots lie down: laid on the side, the same volume.
    const bool tallSmall = cls == 2 && float(S.tz) > 2.0f * std::max(tx, ty);
    const float fx = tallSmall ? std::max(tx, ty) * 1.35f : tx;
    const float fy = tallSmall ? std::min(tx, ty) * 0.9f : ty;
    // The body takes ~80% of the footprint; foot cobbles use the rest.
    const float bodyShare = cls == 2 ? 0.46f : 0.38f;
    const float hx = fx * bodyShare, hy = fy * bodyShare;
    const float R = std::min(hx, hy);
    P.ground = S.sink;
    const float g = float(P.ground);
    const uint32_t bs = P.seed;
    int bi = 0;
    auto block = [&](float cx, float cy, float bottom, float a, float b, float c, float n, float yaw, float tx2,
                     float ty2, float swell) {
        SgBlock B;
        B.cx = cx; B.cy = cy; B.cz = bottom + c;
        B.a = std::max(1.0f, a); B.b = std::max(1.0f, b); B.c = std::max(1.0f, c);
        B.n = n;
        sgRot(yaw, tx2, ty2, B.m);
        B.swell = swell;
        B.seed = sgHash32(bs + uint32_t(bi++) * 0x9E3779B9u);
        P.blocks.push_back(B);
    };
    const float yaw0 = r.r(0.0f, 6.2831853f);
    const int kind = S.kind;
    const float sw = cls == 2 ? 0.06f : 0.09f;   // swell as a share of a block's smallest axis
    P.warm = r.u() < 0.45f;
    P.moss = (cls == 2 ? r.r(0.1f, 0.5f) : r.r(0.25f, 0.8f)) * S.mossScale;
    switch (kind) {
        case SG_OUTCROP: {
            const int nb = 2 + int(r.u() * 2.0f);
            for (int i = 0; i < nb; ++i) {
                const float a = hx * r.r(0.5f, 0.68f), b = hy * r.r(0.48f, 0.62f), c = R * r.r(0.36f, 0.52f);
                const float ang = yaw0 + 6.2831853f * float(i) / float(nb) + r.r(-0.4f, 0.4f);
                const float off = r.r(0.3f, 0.5f);
                block(std::cos(ang) * hx * off, std::sin(ang) * hy * off, g - c * 0.15f, a, b, c, r.r(2.8f, 3.8f),
                      ang + r.r(-0.3f, 0.3f), r.r(-0.12f, 0.12f), r.r(-0.12f, 0.12f), std::min(a, c) * sw);
            }
            const int nt = 2 + int(r.u() * 3.0f);
            for (int i = 0; i < nt; ++i) {
                const float a = hx * r.r(0.3f, 0.48f), b = hy * r.r(0.26f, 0.42f), c = R * r.r(0.22f, 0.36f);
                const float ang = r.r(0.0f, 6.2831853f), off = r.r(0.0f, 0.35f);
                block(std::cos(ang) * hx * off, std::sin(ang) * hy * off, g + R * r.r(0.5f, 0.85f), a, b, c,
                      r.r(2.6f, 3.6f), r.r(0.0f, 6.28f), r.r(-0.45f, 0.45f), r.r(-0.35f, 0.35f), std::min(a, c) * sw);
            }
            P.pits = 18;
            break;
        }
        case SG_PERCHED: {
            // The body sits on a small support near one side, raised a little,
            // tilted: its underside curves up off the ground all round.
            const float a = hx, b = hy, c = R * r.r(0.55f, 0.7f);
            const float lift = c * r.r(0.28f, 0.38f);
            block(0, 0, g + lift, a, b, c, r.r(2.3f, 3.0f), yaw0, r.r(-0.12f, 0.12f), r.r(-0.2f, 0.2f),
                  std::min(a, c) * sw * 1.2f);
            const float ang = r.r(0.0f, 6.2831853f);
            block(std::cos(ang) * hx * 0.22f, std::sin(ang) * hy * 0.22f, g - R * 0.1f, a * 0.34f, b * 0.3f,
                  lift + c * 0.32f, 2.6f, yaw0 + 0.5f, 0, 0, R * 0.03f);
            P.pits = 24;
            break;
        }
        case SG_SPLIT: {
            const float a = hx * 0.5f, b = hy * 0.95f, c = R * r.r(0.6f, 0.78f), n = r.r(2.6f, 3.4f);
            const float ca = std::cos(yaw0), sa = std::sin(yaw0);
            block(-ca * a * 0.98f, -sa * a * 0.98f, g - c * 0.1f, a, b, c, n, yaw0, 0, r.r(-0.05f, 0.05f), std::min(a, c) * sw);
            block(ca * a * 1.02f, sa * a * 1.02f, g - c * 0.1f, a * r.r(0.85f, 1.0f), b * r.r(0.85f, 1.0f),
                  c * r.r(0.8f, 0.95f), n, yaw0, r.r(-0.08f, 0.08f), 0.12f, std::min(a, c) * sw);
            P.pits = 14;
            break;
        }
        case SG_STACK: {
            float z = g - R * 0.1f;
            const int n = 3 + int(r.u() * 2.0f);
            for (int i = 0; i < n; ++i) {
                const float s = 1.0f - 0.16f * float(i);
                const float a = hx * 0.9f * s, b = hy * 0.85f * s, c = R * 0.36f * s;
                block(r.r(-0.15f, 0.15f) * hx, r.r(-0.15f, 0.15f) * hy, z, a, b, c, r.r(2.8f, 3.8f), r.r(0.0f, 6.28f),
                      r.r(-0.15f, 0.15f), r.r(-0.15f, 0.15f), std::min(a, c) * sw);
                z += c * 1.85f;
            }
            P.pits = 16;
            break;
        }
        case SG_SLAB: {
            // An angular block with a TILTED flat top, sunk more deeply on the
            // low side -- the moss grows on that tilted top.
            const float c = R * r.r(0.42f, 0.58f);
            block(0, 0, g - c * 0.3f, hx, hy * 0.95f, c, r.r(3.4f, 4.6f), yaw0, r.r(0.12f, 0.28f),
                  r.r(-0.12f, 0.12f), std::min(hx, c) * sw * 0.8f);
            // ...and often a second, smaller slab propped against it.
            if (r.u() < 0.6f) {
                const float ang = yaw0 + r.r(1.2f, 2.0f);
                block(std::cos(ang) * hx * 0.7f, std::sin(ang) * hy * 0.7f, g - c * 0.2f, hx * 0.45f, hy * 0.4f,
                      c * 0.7f, r.r(3.0f, 4.0f), ang, r.r(-0.35f, -0.15f), 0.1f, std::min(hx, c) * sw * 0.8f);
            }
            P.pits = 10;
            break;
        }
        case SG_LOAF: {
            const float c = R * r.r(0.48f, 0.66f);
            block(0, 0, g - c * 0.25f, hx, hy * 0.95f, c, r.r(3.0f, 4.2f), yaw0, r.r(-0.1f, 0.1f),
                  r.r(-0.1f, 0.1f), std::min(hx, c) * sw);
            P.pits = 8;
            break;
        }
        case SG_LUMPY: {
            const float c = R * r.r(0.62f, 0.8f);
            block(0, 0, g - c * 0.25f, hx * 0.95f, hy * 0.95f, c, r.r(2.2f, 2.7f), yaw0, 0, 0, std::min(hx, c) * sw * 1.6f);
            const float ang = r.r(0.0f, 6.28f);
            block(std::cos(ang) * hx * 0.35f, std::sin(ang) * hy * 0.35f, g - c * 0.2f, hx * 0.6f, hy * 0.6f, c * 0.75f,
                  2.5f, ang, 0.1f, 0, std::min(hx, c) * sw * 1.4f);
            // THE FLAKE (photo 4): a thin plate standing just off one flank,
            // high up, parted from the body by a seam -- a spalled sheet.
            if (cls != 2) {
                const float fa = ang + r.r(2.4f, 3.8f);
                const float th = std::max(1.5f, R * 0.08f);
                block(std::cos(fa) * hx * 0.78f, std::sin(fa) * hy * 0.78f, g + c * 0.55f, th, hy * 0.42f, c * 0.45f,
                      3.2f, fa, 0.0f, r.r(-0.35f, -0.15f), th * 0.3f);
            }
            P.pits = 16;
            break;
        }
        case SG_PAIR: {
            const float c = R * r.r(0.55f, 0.7f);
            const float ca = std::cos(yaw0), sa = std::sin(yaw0);
            block(-ca * hx * 0.4f, -sa * hy * 0.4f, g - c * 0.15f, hx * 0.62f, hy * 0.7f, c, r.r(2.4f, 3.2f), yaw0,
                  0, 0.1f, std::min(hx, c) * sw * 1.2f);
            block(ca * hx * 0.45f, sa * hy * 0.45f, g - c * 0.1f, hx * 0.55f, hy * 0.6f, c * 0.8f, r.r(2.4f, 3.2f),
                  yaw0 + 0.9f, 0.15f, -0.25f, std::min(hx, c) * sw * 1.2f);
            P.pits = 12;
            break;
        }
        case SG_FLAT: {
            const float c = std::max(1.2f, R * r.r(0.3f, 0.42f));
            block(0, 0, g - c * 0.3f, hx * 0.95f, hy * 0.9f, c, r.r(2.6f, 3.4f), yaw0, r.r(-0.12f, 0.12f), 0,
                  std::min(hx, c) * sw);
            P.pits = cls == 2 ? 1 : 4;
            break;
        }
        default: {  // SG_COBBLE
            const float c = std::max(1.2f, R * r.r(0.55f, 0.75f));
            block(0, 0, g - c * 0.35f, hx * 0.92f, hy * 0.92f, c, r.r(2.3f, 3.2f), yaw0, r.r(-0.15f, 0.15f),
                  r.r(-0.15f, 0.15f), std::min(hx, c) * sw);
            P.pits = cls == 2 ? 1 : 3;
            break;
        }
    }
    // FOOT COBBLES (photo 3): a few small rounded stones round the base of
    // every big and mid stone, half sunk, in the band outside the body.
    if (cls != 2) {
        const int nc = 3 + int(r.u() * 4.0f);
        for (int i = 0; i < nc; ++i) {
            const float ang = r.r(0.0f, 6.2831853f);
            const float s = R * r.r(0.08f, 0.17f);
            const float rx = fx * r.r(0.39f, 0.46f), ry = fy * r.r(0.39f, 0.46f);
            block(std::cos(ang) * rx, std::sin(ang) * ry, g - s * 0.45f, s * r.r(1.0f, 1.5f), s * r.r(0.8f, 1.2f),
                  s * r.r(0.6f, 0.85f), r.r(2.2f, 2.9f), r.r(0.0f, 6.28f), r.r(-0.2f, 0.2f), r.r(-0.2f, 0.2f), s * 0.12f);
        }
    }
    // STRETCHED UP for a tall boulder (SgSize::hScale): each block's height and its middle's rise
    // over the ground line, so a stone stands taller and stays a rounded block, never a squashed one
    if (S.hScale != 1.0f)
        for (SgBlock &B : P.blocks) B.cz = g + (B.cz - g) * S.hScale, B.c *= S.hScale;
    // The grid: the footprint plus a margin, and whatever height the blocks reach.
    float top = g + 2.0f;
    for (const SgBlock &B : P.blocks) top = std::max(top, B.cz + std::max(B.a, std::max(B.b, B.c)) + B.swell * 1.4f);
    const int margin = int(std::ceil(R * 0.12f)) + 3;
    P.W = std::min(255, int(std::ceil(fx)) + 2 * margin);
    P.D = std::min(255, int(std::ceil(fy)) + 2 * margin);
    P.H = std::min(255, int(std::ceil(top)) + 2);
    for (SgBlock &B : P.blocks) { B.cx += float(P.W) * 0.5f; B.cy += float(P.D) * 0.5f; }
    P.seamWidth = cls == 0 ? 2.2f : (cls == 1 ? 1.4f : 0.0f);
    P.pitR = std::max(1.2f, R * (cls == 0 ? 0.04f : 0.07f));
    return P;
}

// -- voxel grid helpers --------------------------------------------------------
struct SgGrid {
    int X = 0, Y = 0, Z = 0;
    std::vector<uint8_t> v;   // 1 solid
    size_t id(int x, int y, int z) const { return size_t(x) + size_t(y) * size_t(X) + size_t(z) * size_t(X) * size_t(Y); }
};

inline void sgKeepGrounded(SgGrid &g) {
    std::vector<uint8_t> seen(g.v.size(), 0);
    std::vector<size_t> st;
    for (int y = 0; y < g.Y; ++y)
        for (int x = 0; x < g.X; ++x)
            if (g.v[g.id(x, y, 0)]) { seen[g.id(x, y, 0)] = 1; st.push_back(g.id(x, y, 0)); }
    const size_t sxy = size_t(g.X) * size_t(g.Y);
    while (!st.empty()) {
        const size_t i = st.back();
        st.pop_back();
        const int x = int(i % size_t(g.X)), y = int((i / size_t(g.X)) % size_t(g.Y)), z = int(i / sxy);
        const int nb[6][3] = {{x - 1, y, z}, {x + 1, y, z}, {x, y - 1, z}, {x, y + 1, z}, {x, y, z - 1}, {x, y, z + 1}};
        for (auto &q : nb) {
            if (q[0] < 0 || q[1] < 0 || q[2] < 0 || q[0] >= g.X || q[1] >= g.Y || q[2] >= g.Z) continue;
            const size_t j = g.id(q[0], q[1], q[2]);
            if (g.v[j] && !seen[j]) { seen[j] = 1; st.push_back(j); }
        }
    }
    for (size_t i = 0; i < g.v.size(); ++i)
        if (!seen[i]) g.v[i] = 0;
}

inline void sgFillHollows(SgGrid &g) {
    std::vector<uint8_t> seen(g.v.size(), 0);
    std::vector<size_t> st;
    for (int z = 0; z < g.Z; ++z)
        for (int y = 0; y < g.Y; ++y)
            for (int x = 0; x < g.X; ++x) {
                if (!(x == 0 || y == 0 || x == g.X - 1 || y == g.Y - 1 || z == g.Z - 1)) continue;
                const size_t i = g.id(x, y, z);
                if (!g.v[i] && !seen[i]) { seen[i] = 1; st.push_back(i); }
            }
    const size_t sxy = size_t(g.X) * size_t(g.Y);
    while (!st.empty()) {
        const size_t i = st.back();
        st.pop_back();
        const int x = int(i % size_t(g.X)), y = int((i / size_t(g.X)) % size_t(g.Y)), z = int(i / sxy);
        const int nb[6][3] = {{x - 1, y, z}, {x + 1, y, z}, {x, y - 1, z}, {x, y + 1, z}, {x, y, z - 1}, {x, y, z + 1}};
        for (auto &q : nb) {
            if (q[0] < 0 || q[1] < 0 || q[2] < 0 || q[0] >= g.X || q[1] >= g.Y || q[2] >= g.Z) continue;
            const size_t j = g.id(q[0], q[1], q[2]);
            if (!g.v[j] && !seen[j]) { seen[j] = 1; st.push_back(j); }
        }
    }
    for (size_t i = 0; i < g.v.size(); ++i)
        if (!g.v[i] && !seen[i]) g.v[i] = 1;
}

// -- one stone ---------------------------------------------------------------------
inline VoxModel sgGenerate(const SgSize &S, int k, uint32_t seed) {
    const SgPlan P = sgPlan(S, k, seed);
    const int cls = S.cls;
    SgGrid g;
    g.X = P.W; g.Y = P.D; g.Z = P.H;
    const size_t N = size_t(g.X) * size_t(g.Y) * size_t(g.Z);
    g.v.assign(N, 0);
    std::vector<uint8_t> seam(N, 0);   // 1 on a joint between two blocks, 2 a pit's wall
    const int G = std::min(P.ground, g.Z - 1);
    // -- 1. The blocks as a HARD union. Each voxel knows the nearest and the
    // second-nearest block surface; where the two are within a seam's width
    // of each other near the skin, it is a joint.
    const int nB = int(P.blocks.size());
    sgParallelFor(g.Z, [&](int z) {
        if (z < G) return;   // below the ground line: filled from the footprint in step 2
        for (int y = 0; y < g.Y; ++y)
            for (int x = 0; x < g.X; ++x) {
                float d1 = 1e9f, d2 = 1e9f;
                for (int b = 0; b < nB; ++b) {
                    const float d = sgBlockDist(P.blocks[size_t(b)], float(x) + 0.5f, float(y) + 0.5f, float(z) + 0.5f);
                    if (d < d1) { d2 = d1; d1 = d; } else if (d < d2) d2 = d;
                }
                if (d1 >= 0.0f) continue;
                const size_t i = g.id(x, y, z);
                if (P.seamWidth > 0.0f && d2 < P.seamWidth && d2 - d1 < P.seamWidth * 1.6f) {
                    if (d1 > -P.seamWidth * 2.0f) continue;   // the open crack
                    seam[i] = 1;                               // its dark floor and walls
                }
                g.v[i] = 1;
            }
    });
    // -- 2. Below the ground line: the stone's own footprint, straight down.
    // Invisible under the soil; it is what the base-footprint rule measures,
    // and it joins each body only through the columns that touch the line --
    // so an undercut keeps its gap.
    // ...NARROWING WITH DEPTH, from the ground-line outline -- see sgBuryTapered.
    sgBuryTapered(g, G, [](size_t, size_t) {});
    // -- 3. Pits: pockets bitten out of the exposed skin (above the line).
    {
        SgRng r(P.seed ^ 0x5157u);
        std::vector<size_t> skin;
        for (int z = G + 1; z < g.Z - 1; ++z)
            for (int y = 1; y < g.Y - 1; ++y)
                for (int x = 1; x < g.X - 1; ++x) {
                    const size_t i = g.id(x, y, z);
                    if (g.v[i] && (!g.v[g.id(x + 1, y, z)] || !g.v[g.id(x - 1, y, z)] || !g.v[g.id(x, y + 1, z)] ||
                                   !g.v[g.id(x, y - 1, z)] || !g.v[g.id(x, y, z + 1)]))
                        skin.push_back(i);
                }
        const size_t sxy = size_t(g.X) * size_t(g.Y);
        for (int p = 0; p < P.pits / 2 && !skin.empty(); ++p) {
            const size_t c = skin[size_t(r.u() * float(skin.size())) % skin.size()];
            const int cx = int(c % size_t(g.X)), cy = int((c / size_t(g.X)) % size_t(g.Y)), cz = int(c / sxy);
            const float pr = P.pitR * r.r(0.7f, 1.6f);
            const int ir = int(std::ceil(pr + 1.2f));
            for (int dz = -ir; dz <= ir; ++dz)
                for (int dy = -ir; dy <= ir; ++dy)
                    for (int dx = -ir; dx <= ir; ++dx) {
                        const int x = cx + dx, y = cy + dy, z = cz + dz;
                        if (x < 0 || y < 0 || z <= G || x >= g.X || y >= g.Y || z >= g.Z) continue;
                        const float dd = float(dx * dx + dy * dy) + float(dz * dz) * 1.4f;
                        if (dd <= pr * pr) g.v[g.id(x, y, z)] = 0;
                        else if (dd <= (pr + 1.2f) * (pr + 1.2f) && g.v[g.id(x, y, z)]) seam[g.id(x, y, z)] = 2;
                    }
        }
    }
    sgKeepGrounded(g);
    sgFillHollows(g);

    // -- 4. Crop to what is occupied (keeping z = 0, the base).
    int x0 = g.X, x1 = -1, y0 = g.Y, y1 = -1, z1 = 0;
    for (int z = 0; z < g.Z; ++z)
        for (int y = 0; y < g.Y; ++y)
            for (int x = 0; x < g.X; ++x)
                if (g.v[g.id(x, y, z)]) {
                    x0 = std::min(x0, x); x1 = std::max(x1, x);
                    y0 = std::min(y0, y); y1 = std::max(y1, y);
                    z1 = std::max(z1, z);
                }
    VoxModel m;
    if (x1 < 0) return m;
    m.sx = x1 - x0 + 1; m.sy = y1 - y0 + 1; m.sz = z1 + 1;
    m.m.assign(size_t(m.sx) * size_t(m.sy) * size_t(m.sz), 0);
    for (int i = 0; i < SG_COUNT; ++i) m.pal[size_t(i)] = {kSgPal[i][0], kSgPal[i][1], kSgPal[i][2], 255};

    // -- 5. COLOUR, by exposure ---------------------------------------------
    auto solid = [&](int x, int y, int z) {
        return x >= 0 && y >= 0 && z >= 0 && x < g.X && y < g.Y && z < g.Z && g.v[g.id(x, y, z)];
    };
    const float Rm = float(std::min(m.sx, m.sy));
    const uint32_t cs = P.seed ^ 0xC010u;
    const float patchF = 1.0f / std::max(2.5f, std::min(14.0f, Rm * 0.09f));   // blotch size
    const float tallest = float(std::max(1, z1 - G));
    const uint8_t base0 = P.warm ? SG_BUFF : SG_PALE, base1 = P.warm ? SG_WARM : SG_GREY,
                  base2 = P.warm ? SG_TAWNY : SG_SLATE;
    sgParallelFor(m.sz, [&](int zz) {
        for (int yy = 0; yy < m.sy; ++yy)
            for (int xx = 0; xx < m.sx; ++xx) {
                const int x = xx + x0, y = yy + y0, z = zz;
                const size_t gi = g.id(x, y, z);
                if (!g.v[gi]) continue;
                const uint32_t h = sgHash3(x, y, z, cs);
                const float u = sgUnit(h), u2 = sgUnit(sgHash32(h ^ 0x5bd1e995u));
                // The fresh stone: a mottle in large patches.
                const float tone = sgFbm(float(x) * 0.05f, float(y) * 0.05f, float(z) * 0.05f, cs ^ 0x11u, 2);
                uint8_t c = tone > 0.2f ? base0 : (tone > -0.15f ? base1 : base2);
                if (cls != 2 && u < 0.012f) c = SG_FLECK;
                const bool skin = !solid(x + 1, y, z) || !solid(x - 1, y, z) || !solid(x, y + 1, z) ||
                                  !solid(x, y - 1, z) || !solid(x, y, z + 1) || (z > 0 && !solid(x, y, z - 1));
                if (z < G) {
                    c = u2 < 0.5f ? SG_DUSK : c;   // under the soil
                } else if (seam[gi] == 1) {
                    c = u2 < 0.8f ? SG_CREVICE : base2;   // inside a joint
                } else if (skin) {
                    float nx = float(!solid(x + 1, y, z)) - float(!solid(x - 1, y, z));
                    float ny = float(!solid(x, y + 1, z)) - float(!solid(x, y - 1, z));
                    float nz = float(!solid(x, y, z + 1)) - float(z > 0 && !solid(x, y, z - 1));
                    const float nl = std::sqrt(nx * nx + ny * ny + nz * nz);
                    if (nl > 0.0f) { nx /= nl; ny /= nl; nz /= nl; }
                    const float above = float(z - G);
                    const float blot = sgFbm(float(x) * patchF, float(y) * patchF, float(z) * patchF, cs ^ 0x22u, 3);
                    const float mossF = sgFbm(float(x) * patchF * 0.7f, float(y) * patchF * 0.7f, float(z) * patchF * 0.7f,
                                              cs ^ 0x66u, 3);
                    // Moss wants the TOP (and a shaded foot): the more upward
                    // the face, the lower the bar the moss field has to clear.
                    const float mossBar = 0.55f - P.moss * 0.6f - std::max(0.0f, nz) * 0.35f;
                    if (seam[gi] == 2) {
                        c = u2 < 0.2f ? SG_CREVICE : base2;                              // a pit: shadowed, not black
                    } else if (above < std::max(1.0f, tallest * 0.04f)) {
                        c = u2 < 0.55f ? SG_DUSK : (u2 < 0.8f ? SG_MOSS2 : c);           // the soil line
                    } else if (nz < -0.35f) {
                        c = u2 < 0.3f ? SG_RUST : (u2 < 0.7f ? base2 : SG_DUSK);        // overhang: shade, some spall
                    } else if (nz > 0.2f && mossF > mossBar) {
                        // MOSS on the tops, brightest where most upward; a
                        // little litter lying in it on the flattest parts.
                        if (nz > 0.8f && u2 < 0.06f) c = SG_LITTER;
                        else c = (nz > 0.6f && u2 < 0.55f) ? SG_MOSSLIT : (u2 < 0.75f ? SG_MOSS : SG_MOSS2);
                    } else if (ny > 0.3f && above < tallest * 0.3f && mossF > mossBar - 0.25f) {
                        c = u2 < 0.6f ? SG_MOSS : SG_MOSS2;                              // shaded foot: moss
                    } else if (!P.warm && u < 0.55f) {
                        // THE LICHENED GREY (photo 4): a dense grey-green and
                        // white speckle over most of the skin.
                        c = u < 0.26f ? SG_LGREEN : (u < 0.4f ? SG_LWHITE : (u < 0.47f ? SG_LDARK : SG_PALE));
                    } else if (P.warm && blot > 0.3f && nz > -0.1f) {
                        c = u2 < 0.75f ? SG_LDARK : SG_GREY;                             // dark lichen blotch
                    } else if (blot < -0.4f && nz > 0.2f) {
                        c = u2 < 0.6f ? SG_LGREEN : (u2 < 0.85f ? SG_LWHITE : SG_LYELLOW);
                    } else if (P.warm && u < 0.04f && nz < 0.3f) {
                        c = SG_RUST;                                                     // a flake gone
                    }
                }
                m.m[size_t(xx) + size_t(yy) * size_t(m.sx) + size_t(zz) * size_t(m.sx) * size_t(m.sy)] = c;
            }
    });
    return m;
}

}  // namespace stonegen

// -- the checks --------------------------------------------------------------------
inline bool stoneGenSelfCheck(const VoxModel &m, std::string *why) {
    auto fail = [&](const std::string &s) { if (why) *why = s; return false; };
    if (m.sx <= 0 || m.sy <= 0 || m.sz <= 0 || m.m.size() != size_t(m.sx) * m.sy * m.sz)
        return fail("empty or malformed");
    if (m.sx > 255 || m.sy > 255 || m.sz > 255) return fail("an axis exceeds 255");
    std::vector<bool> used(256, false);
    int distinct = 0;
    size_t total = 0;
    for (uint8_t v : m.m)
        if (v) {
            ++total;
            if (!used[v]) {
                used[v] = true;
                ++distinct;
                if (m.pal[size_t(v - 1)][3] == 0) return fail("a used index has a transparent colour");
            }
        }
    if (!total) return fail("no voxels");
    if (distinct > 249) return fail("uses more than 249 palette indices");
    long long maxLayer = 0, base = 0;
    for (int z = 0; z < m.sz; ++z) {
        long long c = 0;
        for (int y = 0; y < m.sy; ++y)
            for (int x = 0; x < m.sx; ++x)
                if (m.at(x, y, z)) ++c;
        if (z == 0) base = c;
        maxLayer = std::max(maxLayer, c);
    }
    if (!base) return fail("nothing at z = 0");
    // (THE 0.45 BASE-FOOTPRINT RULE IS RETIRED, 2026-09-30: it demanded a buried
    //  base as wide as the stone -- the slab the user asked to be rid of. The
    //  buried part now narrows with depth; see sgBuryTapered. It only has to
    //  exist, and be joined to the stone, which the flood below checks.)
    (void)maxLayer;
    const size_t N = m.m.size(), sxy = size_t(m.sx) * m.sy;
    auto flood = [&](std::vector<uint8_t> &seen, std::vector<size_t> &stack, bool isSolid) {
        size_t n = 0;
        while (!stack.empty()) {
            const size_t i = stack.back();
            stack.pop_back();
            ++n;
            const int x = int(i % size_t(m.sx)), y = int((i / size_t(m.sx)) % size_t(m.sy)), z = int(i / sxy);
            const int nb[6][3] = {{x - 1, y, z}, {x + 1, y, z}, {x, y - 1, z}, {x, y + 1, z}, {x, y, z - 1}, {x, y, z + 1}};
            for (auto &q : nb) {
                if (q[0] < 0 || q[1] < 0 || q[2] < 0 || q[0] >= m.sx || q[1] >= m.sy || q[2] >= m.sz) continue;
                const size_t j = size_t(q[0]) + size_t(q[1]) * m.sx + size_t(q[2]) * sxy;
                if ((m.m[j] != 0) == isSolid && !seen[j]) { seen[j] = 1; stack.push_back(j); }
            }
        }
        return n;
    };
    {
        std::vector<uint8_t> seen(N, 0);
        std::vector<size_t> stack;
        for (size_t i = 0; i < sxy; ++i)
            if (m.m[i]) { seen[i] = 1; stack.push_back(i); }
        const size_t reached = flood(seen, stack, true);
        if (reached != total) {
            char b[96];
            std::snprintf(b, sizeof b, "%zu of %zu voxels not connected to the base", total - reached, total);
            return fail(b);
        }
    }
    {
        std::vector<uint8_t> seen(N, 0);
        std::vector<size_t> stack;
        for (int z = 0; z < m.sz; ++z)
            for (int y = 0; y < m.sy; ++y)
                for (int x = 0; x < m.sx; ++x) {
                    if (!(x == 0 || y == 0 || x == m.sx - 1 || y == m.sy - 1 || z == m.sz - 1)) continue;
                    const size_t i = size_t(x) + size_t(y) * m.sx + size_t(z) * sxy;
                    if (!m.m[i] && !seen[i]) { seen[i] = 1; stack.push_back(i); }
                }
        const size_t air = flood(seen, stack, false);
        if (air + total != N) {
            char b[96];
            std::snprintf(b, sizeof b, "%zu enclosed air voxels", N - total - air);
            return fail(b);
        }
    }
    return true;
}

// THE BARE SET. The desert and arctic copies load with mossSeed 0 so the
// engine grows no moss; a generated stone carries its own, which this
// repaints as the damp soil-line tone. Returns how many voxels changed.
inline size_t stoneGenStripMoss(VoxModel *m) {
    size_t n = 0;
    for (uint8_t &v : m->m)
        if (v == stonegen::SG_MOSS || v == stonegen::SG_MOSS2 || v == stonegen::SG_MOSSLIT ||
            v == stonegen::SG_LITTER) {
            v = stonegen::SG_DUSK;
            ++n;
        }
    return n;
}

// THE GROUND'S STONE RAMP: fresh granite, warm and grey, weighted the way the
// interiors are mixed, for Palette::setStoneBand (a dug hole is not lichen).
inline std::vector<std::array<uint8_t, 4>> stoneGenBandColours() {
    using namespace stonegen;
    const uint8_t pick[12] = {SG_FLECK, SG_SLATE, SG_TAWNY, SG_GREY, SG_WARM, SG_WARM,
                              SG_GREY, SG_BUFF, SG_PALE, SG_BUFF, SG_PALE, SG_BUFF};
    std::vector<std::array<uint8_t, 4>> out;
    for (uint8_t e : pick) out.push_back({kSgPal[e - 1][0], kSgPal[e - 1][1], kSgPal[e - 1][2], 255});
    return out;
}

namespace stonegen {
inline VoxModel sgGenerateOne(int k, uint32_t seed) { return sgGenerate(sgSlotSize(k), k, seed); }

// -- THE BOULDER LIBRARY (2026-10-11): stones grown to the lidar's own spread of sizes
//    (tools/rock2boulders over Tahoe: long axis p10 1.0 / p50 2.0 / p90 4.7 m, standing p10 0.34 /
//    p50 0.67 / p90 2.45 m). Footprints from 0.8 to 8 m, two widths, and three builds by how tall a
//    stone stands for its length -- a slab or a flat, a loaf or a lumpy boulder, a perched one or a
//    stack -- two seeds each. Each entry knows the size it actually came out (the matcher reads that).
struct Boulder {
    VoxModel model;
    float len = 0, wid = 0, high = 0;   // metres: the footprint's long and short side, what stands over the ground
    int ground = 0;                     // model z of the ground line
    bool alongY = false;                // its long side runs along the .vox's y (the world's z)
};
// -- THE LIDAR'S OWN STONES (user 2026-10-29: "implement all 3 bullet points for the rocks" -- each boulder from its own
//    lidar shape, the rocks at 0.25 m, glacier-polished granite): tools/rock2boulders --shapes picks a few hundred of the
//    map's real boulders across its spread of sizes and writes each one's top over the ground (<name>.vbbshapes, its
//    cells along its long axis). A stone is grown from one: the top a Gaussian-weighted mean of the rock cells round each
//    10 cm column (sigma ~0.85 cell), the outline where the rock holds 45% of the weight, the rim rounded down to 15% of
//    its height (a dome from the outline in), buried `sink` voxels as the grown library's are. Aerial lidar never
//    sees a boulder's underside, so a stone stands on its own footprint -- no stalks. Coloured as the Sierra's
//    glacier-polished granite: pale and smooth, a little biotite fleck, sparse map lichen, dark water streaks down its
//    sides, moss only in a shaded foot. The matcher (TreeStream) takes these instead of the grown library by size.
struct LidarShape {
    float len = 0, wid = 0, high = 0, cell = 0.25f;   // metres: its footprint's long and short side, its tallest; a cell
    int gw = 0, gh = 0;                               // cells along its long axis, across it
    std::vector<uint16_t> cm;                         // gw * gh, cm over the ground (0: not rock)
};
inline VoxModel sgFromLidar(const LidarShape &S, uint32_t seed, int *groundOut) {
    VoxModel m;
    constexpr float kVox = 0.1f;
    constexpr int kPad = 2;
    if (S.gw <= 0 || S.gh <= 0 || S.cm.size() < size_t(S.gw) * size_t(S.gh)) return m;
    const int X = int(std::ceil(float(S.gw) * S.cell / kVox)) + 2 * kPad, Y = int(std::ceil(float(S.gh) * S.cell / kVox)) + 2 * kPad;
    const int sink = std::clamp(int(std::lround(S.len / kVox * 0.25f)), 3, 40);
    auto cmAt = [&](int i, int j) { return (i < 0 || j < 0 || i >= S.gw || j >= S.gh) ? 0.0f : float(S.cm[size_t(j) * S.gw + i]) * 0.01f; };
    // ...WAY ROUNDER, SOFTER (user 2026-10-29: "make the rocks way more rounder. more softer"): the lidar's heights a
    // wide soft mean (sigma 1.3 cells), the outline where the rock holds 45% of the weight; then every column's height
    // a DOME from that outline in -- h = H sqrt(1 - (1 - d/R)^2), d the distance in to the outline, R as far in as the
    // rock is tall (no vertical side over the ground at all) -- and the top blurred twice more (5 x 5): no ledges, no pits
    std::vector<float> H(size_t(X) * size_t(Y), -1.0f);
    // (the mean's width by the stone's size: a few cells' stone under a wide one never holds 45% of the weight)
    int nCells = 0;
    for (uint16_t v : S.cm) nCells += v > 0;
    const float kSig = nCells < 12 ? 0.75f : (nCells < 40 ? 1.0f : 1.3f);
    for (int y = 0; y < Y; ++y)
        for (int x = 0; x < X; ++x) {
            const float px = (float(x - kPad) + 0.5f) * kVox / S.cell - 0.5f, py = (float(y - kPad) + 0.5f) * kVox / S.cell - 0.5f;
            float ws = 0.0f, wr = 0.0f, hs = 0.0f;
            for (int j = int(std::floor(py)) - 3; j <= int(std::floor(py)) + 4; ++j)
                for (int i = int(std::floor(px)) - 3; i <= int(std::floor(px)) + 4; ++i) {
                    const float d2 = (float(i) - px) * (float(i) - px) + (float(j) - py) * (float(j) - py);
                    const float w = std::exp(-d2 / (2.0f * kSig * kSig));
                    const float h = cmAt(i, j);
                    ws += w;
                    if (h > 0.0f) wr += w, hs += w * h;
                }
            if (ws > 0.0f && wr / ws >= 0.45f && wr > 0.0f) H[size_t(y) * X + x] = hs / wr;
        }
    // (each column's distance in to the outline, voxels: a two-pass chamfer)
    std::vector<float> D(size_t(X) * size_t(Y), 0.0f);
    for (size_t k = 0; k < D.size(); ++k) D[k] = H[k] < 0.0f ? 0.0f : 1e9f;
    auto at = [&](int x, int y) -> float & { return D[size_t(y) * X + x]; };
    for (int y = 0; y < Y; ++y)
        for (int x = 0; x < X; ++x) {
            float &d = at(x, y);
            if (d == 0.0f) continue;
            if (x == 0 || y == 0) { d = 1.0f; continue; }
            d = std::min({d, at(x - 1, y) + 1.0f, at(x, y - 1) + 1.0f, at(x - 1, y - 1) + 1.414f, (x + 1 < X ? at(x + 1, y - 1) : 0.0f) + 1.414f});
        }
    for (int y = Y - 1; y >= 0; --y)
        for (int x = X - 1; x >= 0; --x) {
            float &d = at(x, y);
            if (d == 0.0f) continue;
            if (x == X - 1 || y == Y - 1) { d = std::min(d, 1.0f); continue; }
            d = std::min({d, at(x + 1, y) + 1.0f, at(x, y + 1) + 1.0f, at(x + 1, y + 1) + 1.414f, (x > 0 ? at(x - 1, y + 1) : 0.0f) + 1.414f});
        }
    std::vector<float> T(size_t(X) * size_t(Y), 0.0f);
    for (int y = 0; y < Y; ++y)
        for (int x = 0; x < X; ++x) {
            const size_t k = size_t(y) * X + x;
            if (H[k] < 0.0f) continue;
            const float hv = H[k] / kVox, R = std::max(2.0f, 1.1f * hv);
            const float t = std::min(1.0f, D[k] / R);
            T[k] = hv * std::sqrt(std::max(0.0f, 1.0f - (1.0f - t) * (1.0f - t)));
        }
    float peak0 = 0.0f;
    for (float t : T) peak0 = std::max(peak0, t);
    for (int pass = 0; pass < 2; ++pass) {   // (the soft top: a 5 x 5 mean over the rock's own columns)
        std::vector<float> U = T;
        for (int y = 0; y < Y; ++y)
            for (int x = 0; x < X; ++x) {
                const size_t k = size_t(y) * X + x;
                if (H[k] < 0.0f) continue;
                float sum = 0.0f;
                int n = 0;
                for (int b = -2; b <= 2; ++b)
                    for (int a = -2; a <= 2; ++a) {
                        const int xx = x + a, yy = y + b;
                        if (xx < 0 || yy < 0 || xx >= X || yy >= Y) { ++n; continue; }   // (outside: the ground, 0)
                        sum += H[size_t(yy) * X + xx] < 0.0f ? 0.0f : T[size_t(yy) * X + xx];
                        ++n;
                    }
                U[k] = std::min(T[k], sum / float(n)) * 0.5f + 0.5f * sum / float(n);
            }
        T.swap(U);
    }
    // (...as tall as before it: the blur's edge pulled a small stone down to nothing -- its peak is put back)
    float peak1 = 0.0f;
    for (float t : T) peak1 = std::max(peak1, t);
    if (peak1 > 0.0f) for (float &t : T) t *= peak0 / peak1;
    std::vector<int> topV(size_t(X) * size_t(Y), -1);
    int maxV = 0;
    for (size_t k = 0; k < T.size(); ++k) {
        if (H[k] < 0.0f) continue;
        const int v = std::max(1, int(std::lround(T[k])));
        topV[k] = v;
        maxV = std::max(maxV, v);
    }
    if (maxV <= 0) return m;
    m.sx = X, m.sy = Y, m.sz = sink + maxV + 1;
    m.m.assign(size_t(m.sx) * m.sy * m.sz, 0);
    for (int i = 0; i < SG_COUNT; ++i) m.pal[size_t(i)] = {kSgPal[i][0], kSgPal[i][1], kSgPal[i][2], 255};
    auto colTop = [&](int x, int y) { return (x < 0 || y < 0 || x >= X || y >= Y) ? -1 : topV[size_t(y) * X + x]; };
    for (int y = 0; y < Y; ++y)
        for (int x = 0; x < X; ++x) {
            const int tv = colTop(x, y);
            if (tv < 0) continue;
            const int zTop = sink + tv;
            // (a column's side faces: how much lower its four neighbours stand -- a side is in the open there)
            const int nb = std::min({colTop(x + 1, y), colTop(x - 1, y), colTop(x, y + 1), colTop(x, y - 1)});
            const bool streak = sgUnit(sgHash3(x, y, 7, seed ^ 0x5717u)) < 0.07f;   // (a water streak down this side)
            for (int z = 0; z < zTop; ++z) {
                const float u = sgUnit(sgHash3(x, y, z, seed));
                const float patch = sgFbm(float(x) * 0.07f, float(y) * 0.07f, float(z) * 0.07f, seed ^ 0x22u, 3);
                const float lich = sgFbm(float(x) * 0.13f, float(y) * 0.13f, float(z) * 0.13f, seed ^ 0x66u, 3);
                const bool top = z == zTop - 1, side = !top && z >= sink + nb;
                uint8_t c = patch > 0.3f ? SG_PALE : (u < 0.55f ? SG_POLISH : SG_POLISH2);   // (inside too: fresh granite)
                if (z < sink) c = u < 0.5f ? SG_GREY : SG_PALE;                               // buried
                else if (z < sink + 1 && (side || top)) c = u < 0.55f ? SG_DUSK : SG_PALE;   // the soil line
                else if (top || side) {
                    // (softer, 2026-10-29: a fleck in a hundred, lichen only in its thickest patches, no dark streaks)
                    if (u < 0.01f) c = SG_FLECK;
                    else if (u < 0.03f) c = SG_LWHITE;
                    else if (lich > 0.62f && top) c = u < 0.5f ? SG_LYELLOW : SG_LGREEN;        // map lichen, sparse
                    else if (side && streak && z < zTop - 2) c = u < 0.5f ? SG_PALE : SG_GREY;
                    else if (side && z < sink + 3 && y > Y / 2 && lich > 0.2f) c = u < 0.6f ? SG_MOSS2 : SG_MOSS;   // shaded foot
                    else if (patch > 0.3f) c = u < 0.6f ? SG_PALE : SG_GREY;
                }
                m.m[size_t(x) + size_t(y) * m.sx + size_t(z) * m.sx * m.sy] = c;
            }
        }
    if (groundOut) *groundOut = sink;
    return m;
}
inline std::vector<Boulder> boulderLibraryFromLidar(const std::vector<LidarShape> &shapes, uint32_t seed) {
    std::vector<Boulder> out(shapes.size());
    sgParallelFor(int(shapes.size()), [&](int i) {
        Boulder &B = out[size_t(i)];
        B.model = sgFromLidar(shapes[size_t(i)], seed + uint32_t(i) * 7919u, &B.ground);
        const VoxModel &mo = B.model;
        if (mo.sx <= 0) return;
        int x0 = mo.sx, x1 = -1, y0 = mo.sy, y1 = -1, z1 = -1;
        for (int z = B.ground; z < mo.sz; ++z)
            for (int y = 0; y < mo.sy; ++y)
                for (int x = 0; x < mo.sx; ++x)
                    if (mo.at(x, y, z)) {
                        x0 = std::min(x0, x), x1 = std::max(x1, x), y0 = std::min(y0, y), y1 = std::max(y1, y);
                        z1 = std::max(z1, z);
                    }
        const float ex = float(std::max(0, x1 - x0 + 1)) * 0.1f, ey = float(std::max(0, y1 - y0 + 1)) * 0.1f;
        B.alongY = ey > ex;
        B.len = std::max(ex, ey), B.wid = std::min(ex, ey);
        B.high = float(std::max(0, z1 - B.ground + 1)) * 0.1f;
    });
    return out;
}
// <name>.vbbshapes: "VBBSHP1", int32 n, then each: float len, wid, high, cell; int32 gw, gh; uint16 cm[gw * gh]
inline bool loadLidarShapes(const std::string &path, std::vector<LidarShape> *out) {
    FILE *f = std::fopen(path.c_str(), "rb");
    if (!f) return false;
    char mg[8] = {};
    int32_t n = 0;
    bool ok = std::fread(mg, 8, 1, f) == 1 && std::memcmp(mg, "VBBSHP1", 7) == 0 && std::fread(&n, 4, 1, f) == 1 && n >= 0 && n < 100000;
    for (int32_t i = 0; ok && i < n; ++i) {
        LidarShape S;
        float h4[4];
        int32_t g2[2];
        ok = std::fread(h4, 4, 4, f) == 4 && std::fread(g2, 4, 2, f) == 2 && g2[0] > 0 && g2[1] > 0 && g2[0] <= 256 && g2[1] <= 256;
        if (!ok) break;
        S.len = h4[0], S.wid = h4[1], S.high = h4[2], S.cell = h4[3], S.gw = g2[0], S.gh = g2[1];
        S.cm.resize(size_t(S.gw) * S.gh);
        ok = std::fread(S.cm.data(), 2, S.cm.size(), f) == S.cm.size();
        out->push_back(std::move(S));
    }
    std::fclose(f);
    return ok;
}
inline std::vector<Boulder> generateBoulderLibrary(uint32_t seed) {
    static const float kLen[] = {8, 11, 15, 20, 27, 36, 48, 64, 80};   // voxels
    static const float kWid[] = {0.55f, 0.85f};
    // NO PERCHED STONE (user 2026-10-13: "there are still rocks that are balancing on tiny rocks"): SG_PERCHED's body on
    // a small support, stretched hScale 2.2 up from the ground line, stood a big round stone on a stalk -- the tall
    // builds are a lumpy boulder or a stack now, both widest at the ground
    static const int kBuild[3][2] = {{SG_FLAT, SG_SLAB}, {SG_LOAF, SG_LUMPY}, {SG_LUMPY, SG_STACK}};
    struct Job { SgSize S; int k; uint32_t seed; };
    std::vector<Job> jobs;
    int k = 100;
    for (float L : kLen)
        for (float w : kWid)
            for (int b = 0; b < 3; ++b)
                for (int v = 0; v < 2; ++v) {
                    SgSize S;
                    S.cls = L >= 60 ? 0 : (L >= 20 ? 1 : 2);
                    // a big stone's tall builds only: a stack under 2 m long is a pile of pebbles
                    S.kind = (L < 15 && b == 2) ? SG_LUMPY : (L < 20 && kBuild[b][v] == SG_STACK ? SG_LOAF : kBuild[b][v]);
                    if (L < 11 && b == 0) S.kind = (v ? SG_FLAT : SG_COBBLE);
                    S.tx = L, S.ty = L * w, S.tz = int(L);
                    S.sink = std::clamp(int(std::lround(L * 0.25f)), 3, 40);
                    // ...and as tall as the lidar's (standing ~0.2 / 0.45 / 0.75 of the long side by build)
                    S.hScale = b == 0 ? 1.0f : (b == 1 ? 1.5f : 2.2f);
                    S.mossScale = 0.3f;   // the Sierra's dry granite: grey-white and lichened, moss only in the shade
                    jobs.push_back({S, k++, seed + uint32_t(k) * 7919u});
                }
    std::vector<Boulder> out(jobs.size());
    sgParallelFor(int(jobs.size()), [&](int i) {
        const Job &J = jobs[size_t(i)];
        Boulder &B = out[size_t(i)];
        B.model = sgGenerate(J.S, J.k, J.seed);
        B.ground = std::min(J.S.sink, B.model.sz - 1);
        // ...SET DOWN INTO THE GROUND TO ITS SHOULDERS (user 2026-10-13: "there are still rocks that are balancing on tiny
        // rocks"): a rounded stone is widest half way up, and on its sink alone it met the ground on a third of that --
        // a big stone on a small one. The ground line goes up to the first row 60% as wide as the widest, no higher
        // than 40% of what stood over it; the rows under it are buried stone, as the sink's are.
        {
            const VoxModel &m = B.model;
            std::vector<int> row(size_t(m.sz), 0);
            int widest = 1, top = B.ground;
            for (int z = B.ground; z < m.sz; ++z) {
                for (int y = 0; y < m.sy; ++y)
                    for (int x = 0; x < m.sx; ++x) row[size_t(z)] += m.at(x, y, z) ? 1 : 0;
                widest = std::max(widest, row[size_t(z)]);
                if (row[size_t(z)] > 0) top = z;
            }
            const int cap = B.ground + int(0.4f * float(top - B.ground));
            int g = B.ground;
            while (g < cap && float(row[size_t(g)]) < 0.6f * float(widest)) ++g;
            B.ground = g;
        }
        // the size it came out: the voxels over the ground line
        int x0 = B.model.sx, x1 = -1, y0 = B.model.sy, y1 = -1, z1 = -1;
        for (int z = B.ground; z < B.model.sz; ++z)
            for (int y = 0; y < B.model.sy; ++y)
                for (int x = 0; x < B.model.sx; ++x)
                    if (B.model.at(x, y, z)) {
                        x0 = std::min(x0, x), x1 = std::max(x1, x), y0 = std::min(y0, y), y1 = std::max(y1, y);
                        z1 = std::max(z1, z);
                    }
        const float ex = float(std::max(0, x1 - x0 + 1)) * 0.1f, ey = float(std::max(0, y1 - y0 + 1)) * 0.1f;
        B.alongY = ey > ex;
        B.len = std::max(ex, ey), B.wid = std::min(ex, ey);
        B.high = float(std::max(0, z1 - B.ground + 1)) * 0.1f;
    });
    return out;
}
}  // namespace stonegen

inline std::vector<VoxModel> generateStones(uint32_t seed) {
    std::vector<VoxModel> out(static_cast<size_t>(stonegen::kSgSlots));
    for (int k = 0; k < stonegen::kSgSlots; ++k) out[size_t(k)] = stonegen::sgGenerateOne(k, seed);
    return out;
}

}  // namespace v2
