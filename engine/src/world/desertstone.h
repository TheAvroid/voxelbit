// ---------------------------------------------------------------------------
// desertstone.h -- THE SONORAN DESERT'S ROCKS, GROWN AT LOAD.
//
// (user 2026-09-28: "the boulders do not look that good in the desert, can you
//  redesign them based on real boulders and rocks in the desert".)
//
// WHAT THE ROCK THERE IS. The Ajo Range, over the measured block in Organ Pipe
// Cactus National Monument, is mid-Tertiary VOLCANIC rock -- rhyolite and
// andesite flows and rhyolitic tuff -- broken by Basin and Range faulting.
// So its stones are not granite loaves (stonegen.h, the Sierra) but:
//
//   * JOINTED BLOCKS. Lava cools into joints, often COLUMNAR -- 4-7 sided
//     prisms -- and breaks along them into angular blocks with flat faces and
//     sharp edges. Outcrops are stacks of tilted prisms; the slopes under them
//     are TALUS, heaps of angular blocks of every size.
//   * TUFF LEDGES, layered, the soft bands weathered back between hard ones,
//     their faces pitted with TAFONI -- rounded cavities with overhanging rims.
//   * DESERT PAVEMENT on the fans: tight angular cobbles and flat plates.
//   * DESERT VARNISH on every stable face: a manganese skin, brown to black,
//     orange where it is iron-rich, in STREAKS running down where water runs.
//     A FRESH break is the rock's own colour -- pink-buff rhyolite, grey-purple
//     andesite, cream tuff -- so a block reads as dark varnished facets and
//     light broken ones. The underside that sat in the soil is RUBIFIED,
//     orange-red; a white CALICHE rind rims the ground line. Orange and
//     yellow-green crustose lichen on the shaded (north) faces.
//
// HOW. A block is a convex POLYHEDRON (an intersection of half-spaces), so
// every face is a real plane: the facet a voxel belongs to is known exactly,
// with its normal, and each facet rolls its own varnish -- the one thing that
// makes a volcanic block read as one. Blocks meet in HARD unions whose seams
// are carved as joints (stonegen's rule).
//
// THE ENGINE'S CONTRACT IS stonegen's, slot for slot: 26 slots in the same size
// classes (big 0-4, mid 5-10, tiny 11-17, small 18-25) and the same burial
// (stonegen::sgSink) -- the scatter, decorSink and the rock keep-out all index
// by slot. Below the ground line the model is the stone's footprint straight
// down, so an undercut keeps its gap and the base rule holds.
//
// Header-only, stdlib only, deterministic in the seed.
//     VoxModel dsGenerateOne(int k, uint32_t seed);
// ---------------------------------------------------------------------------
#pragma once

#include "world/stonegen.h"

namespace v2 {

namespace desertstone {

using stonegen::SgGrid;
using stonegen::SgRng;
using stonegen::sgFbm;
using stonegen::sgHash3;
using stonegen::sgHash32;
using stonegen::sgUnit;

// -- the palette ---------------------------------------------------------------
constexpr uint8_t DS_RHY_L = 1, DS_RHY_M = 2, DS_RHY_D = 3;         // rhyolite, pink-buff
constexpr uint8_t DS_AND_L = 4, DS_AND_M = 5, DS_AND_D = 6;         // andesite, grey-purple
constexpr uint8_t DS_TUF_L = 7, DS_TUF_M = 8, DS_TUF_D = 9;         // tuff, cream
constexpr uint8_t DS_VAR_BLACK = 10, DS_VAR_DARK = 11, DS_VAR_BROWN = 12, DS_VAR_ORANGE = 13;   // varnish
constexpr uint8_t DS_RUBIFIED = 14;                                 // the orange-red underside
constexpr uint8_t DS_CALICHE = 15;                                  // the white rind at the ground line
constexpr uint8_t DS_LICHEN_OR = 16, DS_LICHEN_YG = 17;             // crustose lichen
constexpr uint8_t DS_CREVICE = 18;                                  // a joint, a tafone's depth
constexpr uint8_t DS_DUST = 19;                                     // dust on a ledge
constexpr uint8_t DS_FLECK = 20;                                    // a feldspar phenocryst
constexpr int DS_COUNT = 20;
constexpr uint8_t kDsPal[DS_COUNT][3] = {
    {206, 170, 142}, {182, 144, 116}, {150, 114, 92},    // rhyolite
    {152, 138, 142}, {124, 110, 116}, {96, 84, 90},      // andesite
    {216, 198, 170}, {192, 172, 142}, {162, 142, 116},   // tuff
    {42, 33, 29},    {68, 49, 38},    {102, 69, 47},  {152, 94, 55},   // varnish
    {178, 100, 60},                                       // rubified
    {224, 216, 198},                                      // caliche
    {214, 122, 42},  {168, 170, 82},                      // lichen
    {34, 27, 24},                                         // crevice
    {198, 174, 142},                                      // dust
    {232, 222, 206}};                                     // fleck

// -- a block: a convex polyhedron ---------------------------------------------
struct DsPlane {
    float nx, ny, nz, d;   // inside where n . (p - c) <= d
};
struct DsBlock {
    float cx, cy, cz;
    std::vector<DsPlane> planes;
    int rock = 0;              // 0 rhyolite, 1 andesite, 2 tuff
    std::vector<uint8_t> varnish;   // per plane: 0 fresh, 1 medium, 2 heavy
    uint32_t seed = 0;
    // WEATHERED, NOT FRESH (user 2026-09-28: "the rocks in the desert are to
    // rectange with sharp edges. make it look more organic"). A block that has
    // sat in the sun for ten thousand years is rounded at every edge and lumpy
    // across every face -- spheroidal weathering. `round` is the edge radius
    // (voxels; a SOFT maximum over the planes), `lumps` the face's bulge.
    float round = 0.0f, lumps = 0.0f;
};

// Signed distance (approximate, voxels; negative inside) and the facet it is on.
inline float dsDist(const DsBlock &B, float x, float y, float z, int *facet) {
    const float px = x - B.cx, py = y - B.cy, pz = z - B.cz;
    float best = -1e9f;
    int bi = 0;
    float sd[32];
    const size_t n = std::min<size_t>(B.planes.size(), 32);
    for (size_t i = 0; i < n; ++i) {
        const DsPlane &P = B.planes[i];
        const float s = P.nx * px + P.ny * py + P.nz * pz - P.d;
        sd[i] = s;
        if (s > best) best = s, bi = int(i);
    }
    if (facet) *facet = bi;   // the facet is still the nearest plane -- its varnish is its own
    // THE EDGES ROUNDED: a soft maximum, equal to the hard one mid-face and
    // pulled in wherever two faces are close to meeting.
    if (B.round > 0.5f) {
        float sum = 0.0f;
        for (size_t i = 0; i < n; ++i) sum += std::exp((sd[i] - best) / B.round);
        best += B.round * std::log(sum);
    }
    // ...AND THE FACES LUMPY: low-frequency bulges and hollows
    if (B.lumps > 0.0f) best += (sgFbm(x * 0.11f, y * 0.11f, z * 0.11f, B.seed, 3) - 0.5f) * 2.0f * B.lumps;
    return best;
}

inline void dsNorm(float &x, float &y, float &z) {
    const float l = std::sqrt(x * x + y * y + z * z);
    if (l > 1e-6f) x /= l, y /= l, z /= l;
}

// An angular block of half-sizes (a, b, c) about (cx, cy, bottom + c), yawed
// and tilted. `sides` > 0 makes it a PRISM with that many vertical faces (a
// column); otherwise six jittered box faces. `chamfers` extra planes cut its
// corners at random -- the broken edges of a real block.
inline DsBlock dsMakeBlock(SgRng &r, float cx, float cy, float bottom, float a, float b, float c, float yaw,
                           float tiltX, float tiltY, int sides, int chamfers, int rock) {
    DsBlock B;
    B.cx = cx, B.cy = cy, B.cz = bottom + c;
    B.rock = rock;
    B.seed = sgHash32(uint32_t(r.u() * 16777216.0f) ^ 0xB10Cu);
    // the block's frame
    float m[9];
    stonegen::sgRot(yaw, tiltX, tiltY, m);   // world -> local (rows)
    auto toWorld = [&](float lx, float ly, float lz, float &wx, float &wy, float &wz) {
        // m is world->local, so local->world is its transpose
        wx = m[0] * lx + m[3] * ly + m[6] * lz;
        wy = m[1] * lx + m[4] * ly + m[7] * lz;
        wz = m[2] * lx + m[5] * ly + m[8] * lz;
    };
    auto add = [&](float lx, float ly, float lz, float d) {
        DsPlane P;
        dsNorm(lx, ly, lz);
        toWorld(lx, ly, lz, P.nx, P.ny, P.nz);
        P.d = d;
        B.planes.push_back(P);
    };
    if (sides >= 3) {
        const float a0 = r.r(0.0f, 6.2831853f);
        for (int s = 0; s < sides; ++s) {
            const float ang = a0 + 6.2831853f * float(s) / float(sides) + r.r(-0.18f, 0.18f);
            const float rad = std::min(a, b) * r.r(0.82f, 1.0f);
            add(std::cos(ang), std::sin(ang), 0.0f, rad);
        }
        add(r.r(-0.12f, 0.12f), r.r(-0.12f, 0.12f), 1.0f, c);      // top, tilted a little
        add(r.r(-0.1f, 0.1f), r.r(-0.1f, 0.1f), -1.0f, c);
    } else {
        add(1.0f, r.r(-0.15f, 0.15f), r.r(-0.15f, 0.15f), a);
        add(-1.0f, r.r(-0.15f, 0.15f), r.r(-0.15f, 0.15f), a * r.r(0.85f, 1.0f));
        add(r.r(-0.15f, 0.15f), 1.0f, r.r(-0.15f, 0.15f), b);
        add(r.r(-0.15f, 0.15f), -1.0f, r.r(-0.15f, 0.15f), b * r.r(0.85f, 1.0f));
        add(r.r(-0.2f, 0.2f), r.r(-0.2f, 0.2f), 1.0f, c);
        add(r.r(-0.1f, 0.1f), r.r(-0.1f, 0.1f), -1.0f, c);
    }
    for (int i = 0; i < chamfers; ++i) {
        // a random direction biased to the corners, cut 70-92% of the way out
        float lx = r.r(-1.0f, 1.0f), ly = r.r(-1.0f, 1.0f), lz = r.r(-0.6f, 1.0f);
        const float l = std::sqrt(lx * lx + ly * ly + lz * lz);
        if (l < 0.3f) continue;
        lx /= l, ly /= l, lz /= l;
        // the support of the box in that direction
        const float sup = std::fabs(lx) * a + std::fabs(ly) * b + std::fabs(lz) * c;
        add(lx, ly, lz, sup * r.r(0.66f, 0.9f));
    }
    // WEATHERED -- see DsBlock::round
    {
        const float mn = std::min(a, std::min(b, c));
        B.round = mn * r.r(0.28f, 0.42f);
        B.lumps = mn * 0.16f;
    }
    // each facet's varnish: tops and sides are old, a few faces are fresh breaks
    for (size_t i = 0; i < B.planes.size(); ++i) {
        const float up = B.planes[i].nz;
        const float u = r.u();
        uint8_t v = u < 0.22f ? 0 : (u < 0.5f ? 1 : 2);
        if (up > 0.6f && v == 0 && r.u() < 0.6f) v = 2;   // a top has had the sky longest
        B.varnish.push_back(v);
    }
    return B;
}

// -- the plan ------------------------------------------------------------------
enum DsKind : int {
    DS_OUTCROP = 0,   // a stack of jointed columns and blocks, talus at its foot
    DS_LEDGE,         // a layered tuff ledge with tafoni
    DS_TALUS,         // a heap of angular blocks
    DS_SPLIT,         // one block split along a joint
    DS_PERCHED,       // an angular block propped on a smaller one
    DS_SLAB,          // a tilted slab
    DS_TAFONI,        // a tuff boulder honeycombed on its flanks
    DS_COLUMN,        // a fallen prism
    DS_COBBLE,        // an angular cobble
    DS_PLATE          // a flat pavement plate
};
constexpr int kDsKind[stonegen::kSgSlots] = {
    DS_OUTCROP, DS_LEDGE, DS_TALUS, DS_OUTCROP, DS_SPLIT,                  // big
    DS_PERCHED, DS_SLAB, DS_TAFONI, DS_TALUS, DS_SPLIT, DS_COLUMN,         // mid
    DS_COBBLE, DS_PLATE, DS_COBBLE, DS_COBBLE, DS_PLATE, DS_COBBLE, DS_PLATE,   // tiny
    DS_COBBLE, DS_COBBLE, DS_PLATE, DS_COBBLE, DS_TAFONI, DS_PLATE, DS_COBBLE, DS_COLUMN};   // small

struct DsPlan {
    std::vector<DsBlock> blocks;
    int W = 0, D = 0, H = 0, ground = 0;
    int tafoni = 0;
    float tafoniR = 3.0f;
    bool banded = false;       // a tuff ledge's layers
    uint32_t seed = 0;
};

inline DsPlan dsPlan(int k, uint32_t seed) {
    SgRng r(seed * 2654435761u ^ uint32_t(k) * 0x7F4A7C15u);
    DsPlan P;
    P.seed = sgHash32(seed ^ uint32_t(k) * 0x3C6EF372u);
    const int cls = stonegen::sgClass(k);
    // THE BIG ONES ARE SMALLER THAN THE SIERRA'S: an outcrop, not a 25 m tor.
    const float scale = cls == 0 ? 0.55f : (cls == 1 ? 0.9f : 1.0f);
    float fx = float(stonegen::kSgTarget[k][0]) * scale, fy = float(stonegen::kSgTarget[k][1]) * scale;
    if (cls == 2 && stonegen::kSgTarget[k][2] > 2 * std::max(stonegen::kSgTarget[k][0], stonegen::kSgTarget[k][1])) {
        const float t = std::max(fx, fy) * 1.35f;
        fy = std::min(fx, fy) * 0.9f;
        fx = t;
    }
    const float hx = fx * 0.42f, hy = fy * 0.42f, R = std::min(hx, hy);
    P.ground = stonegen::sgSink(k);
    const float g = float(P.ground);
    const float yaw0 = r.r(0.0f, 6.2831853f);
    const int rockMain = r.u() < 0.58f ? 0 : 1;   // rhyolite, else andesite
    auto rockRoll = [&]() { return r.u() < 0.8f ? rockMain : 1 - rockMain; };
    auto push = [&](DsBlock b) { P.blocks.push_back(std::move(b)); };
    switch (kDsKind[k]) {
        case DS_OUTCROP: {
            // columns: 4-7 sided prisms, standing and leaning, of mixed height
            const int n = 4 + int(r.u() * 4.0f);
            for (int i = 0; i < n; ++i) {
                const float ang = yaw0 + 6.2831853f * float(i) / float(n) + r.r(-0.3f, 0.3f);
                const float off = r.r(0.0f, 0.55f);
                const float cr = R * r.r(0.28f, 0.42f);
                const float ch = R * r.r(0.45f, 1.05f);
                push(dsMakeBlock(r, std::cos(ang) * hx * off, std::sin(ang) * hy * off, g - cr * 0.3f, cr, cr, ch,
                                 r.r(0.0f, 6.28f), r.r(-0.18f, 0.18f), r.r(-0.18f, 0.18f), 4 + int(r.u() * 4.0f), 2,
                                 rockRoll()));
            }
            // talus at the foot
            const int t = 5 + int(r.u() * 5.0f);
            for (int i = 0; i < t; ++i) {
                const float ang = r.r(0.0f, 6.2831853f);
                const float s = R * r.r(0.08f, 0.2f);
                push(dsMakeBlock(r, std::cos(ang) * hx * r.r(0.7f, 0.95f), std::sin(ang) * hy * r.r(0.7f, 0.95f), g - s * 0.5f,
                                 s * r.r(0.9f, 1.4f), s * r.r(0.7f, 1.1f), s * r.r(0.5f, 0.8f), r.r(0.0f, 6.28f),
                                 r.r(-0.4f, 0.4f), r.r(-0.4f, 0.4f), 0, 3, rockRoll()));
            }
            P.tafoni = 0;
            break;
        }
        case DS_LEDGE: {
            // one long layered block, flat-topped, with a couple of fallen pieces
            push(dsMakeBlock(r, 0, 0, g - R * 0.2f, hx, hy * 0.8f, R * r.r(0.42f, 0.55f), yaw0, r.r(-0.05f, 0.05f),
                             r.r(-0.05f, 0.05f), 0, 4, 2));
            for (int i = 0; i < 3; ++i) {
                const float ang = r.r(0.0f, 6.28f), s = R * r.r(0.12f, 0.22f);
                push(dsMakeBlock(r, std::cos(ang) * hx * 0.95f, std::sin(ang) * hy * 0.95f, g - s * 0.4f, s * 1.3f, s,
                                 s * 0.7f, r.r(0.0f, 6.28f), r.r(-0.3f, 0.3f), r.r(-0.3f, 0.3f), 0, 3, 2));
            }
            P.banded = true;
            P.tafoni = 26;
            P.tafoniR = std::max(2.0f, R * 0.07f);
            break;
        }
        case DS_TALUS: {
            const int n = cls == 0 ? 14 + int(r.u() * 8.0f) : 6 + int(r.u() * 5.0f);
            for (int i = 0; i < n; ++i) {
                const float ang = r.r(0.0f, 6.2831853f), off = std::sqrt(r.u()) * 0.8f;
                const float s = R * r.r(0.2f, 0.42f) * (1.0f - 0.35f * off);
                const float lift = (1.0f - off) * R * 0.5f;
                push(dsMakeBlock(r, std::cos(ang) * hx * off, std::sin(ang) * hy * off, g - s * 0.3f + lift,
                                 s * r.r(0.9f, 1.4f), s * r.r(0.7f, 1.1f), s * r.r(0.55f, 0.9f), r.r(0.0f, 6.28f),
                                 r.r(-0.5f, 0.5f), r.r(-0.5f, 0.5f), 0, 3, rockRoll()));
            }
            break;
        }
        case DS_SPLIT: {
            const float c = R * r.r(0.5f, 0.7f);
            const float ca = std::cos(yaw0), sa = std::sin(yaw0);
            for (int s = -1; s <= 1; s += 2) {
                push(dsMakeBlock(r, ca * hx * 0.46f * float(s), sa * hx * 0.46f * float(s), g - c * 0.2f, hx * 0.48f,
                                 hy * 0.9f, c * r.r(0.85f, 1.0f), yaw0, r.r(-0.06f, 0.06f), 0.1f * float(s), 0, 3,
                                 rockMain));
            }
            break;
        }
        case DS_PERCHED: {
            const float c = R * r.r(0.5f, 0.62f), lift = c * r.r(0.3f, 0.45f);
            push(dsMakeBlock(r, 0, 0, g + lift, hx, hy * 0.9f, c, yaw0, r.r(-0.15f, 0.15f), r.r(-0.2f, 0.2f), 0, 4,
                             rockMain));
            push(dsMakeBlock(r, r.r(-0.2f, 0.2f) * hx, r.r(-0.2f, 0.2f) * hy, g - R * 0.1f, hx * 0.32f, hy * 0.3f,
                             lift * 0.6f + c * 0.3f, yaw0 + 0.7f, 0, 0, 0, 2, rockMain));
            break;
        }
        case DS_SLAB: {
            const float c = R * r.r(0.22f, 0.32f);
            push(dsMakeBlock(r, 0, 0, g - c * 0.3f, hx, hy * 0.9f, c, yaw0, r.r(0.15f, 0.35f), r.r(-0.1f, 0.1f), 0, 3,
                             rockMain));
            break;
        }
        case DS_TAFONI: {
            push(dsMakeBlock(r, 0, 0, g - R * 0.15f, hx * 0.95f, hy * 0.9f, R * r.r(0.55f, 0.72f), yaw0, 0, 0, 0,
                             cls == 2 ? 3 : 8, 2));
            P.tafoni = cls == 2 ? 3 : 16;
            P.tafoniR = std::max(1.3f, R * 0.12f);
            break;
        }
        case DS_COLUMN: {
            // a column lying on its side: a prism whose axis is horizontal
            const float cr = std::max(2.0f, std::min(hy, R) * 0.6f);
            push(dsMakeBlock(r, 0, 0, g + cr * 0.8f - hx * 0.95f, cr, cr, hx * 0.95f, yaw0, 1.5707963f, r.r(-0.1f, 0.1f),
                             5 + int(r.u() * 2.0f), 1, rockMain));
            break;
        }
        case DS_PLATE: {
            const float c = std::max(1.5f, R * r.r(0.22f, 0.32f));
            push(dsMakeBlock(r, 0, 0, g - c * 0.2f, hx * 0.95f, hy * 0.9f, c, yaw0, r.r(-0.08f, 0.08f), 0, 0, 2,
                             rockMain));
            break;
        }
        default: {   // DS_COBBLE
            const float c = std::max(2.0f, R * r.r(0.7f, 0.95f));
            push(dsMakeBlock(r, 0, 0, g - c * 0.25f, hx * 0.92f, hy * 0.9f, c, yaw0, r.r(-0.2f, 0.2f),
                             r.r(-0.2f, 0.2f), 0, 4, rockMain));
            break;
        }
    }
    // the grid: footprint + margin, whatever height the blocks reach
    float top = g + 2.0f, ext = 0.0f;
    for (const DsBlock &B : P.blocks) {
        float bh = 0.0f;
        for (const DsPlane &Q : B.planes) bh = std::max(bh, Q.d);
        top = std::max(top, B.cz + bh * 1.2f);
        ext = std::max(ext, std::max(std::fabs(B.cx), std::fabs(B.cy)) + bh * 1.2f);
    }
    const int margin = 3;
    P.W = std::min(255, int(std::ceil(std::max(fx, 2.0f * ext))) + 2 * margin);
    P.D = std::min(255, int(std::ceil(std::max(fy, 2.0f * ext))) + 2 * margin);
    P.H = std::min(255, int(std::ceil(top)) + 2);
    for (DsBlock &B : P.blocks) {
        B.cx += float(P.W) * 0.5f;
        B.cy += float(P.D) * 0.5f;
    }
    return P;
}

inline VoxModel dsGenerateOne(int k, uint32_t seed) {
    const DsPlan P = dsPlan(k, seed);
    const int cls = stonegen::sgClass(k);
    SgGrid g;
    g.X = P.W, g.Y = P.D, g.Z = P.H;
    const size_t N = size_t(g.X) * size_t(g.Y) * size_t(g.Z);
    g.v.assign(N, 0);
    // which block and facet each solid voxel belongs to; 0xFF air / seam
    std::vector<uint8_t> blk(N, 0xFF), fac(N, 0);
    std::vector<uint8_t> seam(N, 0);   // 1 a joint, 2 a tafone's wall
    const int G = std::min(P.ground, g.Z - 1);
    const int nB = int(P.blocks.size());
    const float seamW = cls == 0 ? 1.6f : (cls == 1 ? 1.1f : 0.0f);
    // -- 1. the blocks, a hard union, joints carved where two meet
    stonegen::sgParallelFor(g.Z, [&](int z) {
        if (z < G) return;
        for (int y = 0; y < g.Y; ++y)
            for (int x = 0; x < g.X; ++x) {
                float d1 = 1e9f, d2 = 1e9f;
                int b1 = -1, f1 = 0;
                for (int b = 0; b < nB; ++b) {
                    int f = 0;
                    const float d = dsDist(P.blocks[size_t(b)], float(x) + 0.5f, float(y) + 0.5f, float(z) + 0.5f, &f);
                    if (d < d1) { d2 = d1; d1 = d; b1 = b; f1 = f; } else if (d < d2) d2 = d;
                }
                if (d1 >= 0.0f) continue;
                const size_t i = g.id(x, y, z);
                if (seamW > 0.0f && d2 > -seamW && d2 < seamW && d2 - d1 < seamW * 1.5f) {
                    if (d1 > -seamW * 1.6f) continue;   // the open joint
                    seam[i] = 1;
                }
                g.v[i] = 1;
                blk[i] = uint8_t(b1);
                fac[i] = uint8_t(f1);
            }
    });
    // -- 2. below the ground line: the footprint, straight down
    {
        std::vector<uint8_t> foot(size_t(g.X) * size_t(g.Y), 0xFF);
        for (int z = G; z < g.Z; ++z)
            for (int y = 0; y < g.Y; ++y)
                for (int x = 0; x < g.X; ++x)
                    if (g.v[g.id(x, y, z)] && foot[size_t(x) + size_t(y) * size_t(g.X)] == 0xFF)
                        foot[size_t(x) + size_t(y) * size_t(g.X)] = blk[g.id(x, y, z)];
        for (int z = 0; z < G; ++z)
            for (int y = 0; y < g.Y; ++y)
                for (int x = 0; x < g.X; ++x) {
                    const uint8_t b = foot[size_t(x) + size_t(y) * size_t(g.X)];
                    if (b == 0xFF) continue;
                    g.v[g.id(x, y, z)] = 1;
                    blk[g.id(x, y, z)] = b;
                    fac[g.id(x, y, z)] = 0;
                }
    }
    // -- 3. tafoni: rounded cavities in the steep faces, wider than tall
    if (P.tafoni > 0) {
        SgRng r(P.seed ^ 0x7AF0u);
        std::vector<size_t> wall;
        for (int z = G + 2; z < g.Z - 2; ++z)
            for (int y = 1; y < g.Y - 1; ++y)
                for (int x = 1; x < g.X - 1; ++x) {
                    const size_t i = g.id(x, y, z);
                    if (!g.v[i] || blk[i] == 0xFF) continue;
                    const DsPlane &Q = P.blocks[blk[i]].planes[fac[i]];
                    if (std::fabs(Q.nz) > 0.45f) continue;   // steep faces only
                    if (!g.v[g.id(x + 1, y, z)] || !g.v[g.id(x - 1, y, z)] || !g.v[g.id(x, y + 1, z)] ||
                        !g.v[g.id(x, y - 1, z)])
                        wall.push_back(i);
                }
        const size_t sxy = size_t(g.X) * size_t(g.Y);
        for (int t = 0; t < P.tafoni && !wall.empty(); ++t) {
            const size_t c = wall[size_t(r.u() * float(wall.size())) % wall.size()];
            const DsPlane &Q = P.blocks[blk[c]].planes[fac[c]];
            const float rr = P.tafoniR * r.r(0.6f, 1.5f);
            // centred a little INSIDE the face, so the rim overhangs
            const float cx = float(c % size_t(g.X)) + 0.5f - Q.nx * rr * 0.35f;
            const float cy = float((c / size_t(g.X)) % size_t(g.Y)) + 0.5f - Q.ny * rr * 0.35f;
            const float cz = float(c / sxy) + 0.5f;
            const int ir = int(std::ceil(rr + 1.5f));
            for (int dz = -ir; dz <= ir; ++dz)
                for (int dy = -ir; dy <= ir; ++dy)
                    for (int dx = -ir; dx <= ir; ++dx) {
                        const int x = int(cx) + dx, y = int(cy) + dy, z = int(cz) + dz;
                        if (x < 0 || y < 0 || z <= G || x >= g.X || y >= g.Y || z >= g.Z) continue;
                        const float fx = float(x) + 0.5f - cx, fy = float(y) + 0.5f - cy, fz = float(z) + 0.5f - cz;
                        const float dd = fx * fx + fy * fy + fz * fz * 2.2f;   // wider than tall
                        const size_t i = g.id(x, y, z);
                        if (dd <= rr * rr) g.v[i] = 0;
                        else if (dd <= (rr + 1.3f) * (rr + 1.3f) && g.v[i]) seam[i] = 2;
                    }
        }
    }
    stonegen::sgKeepGrounded(g);
    stonegen::sgFillHollows(g);
    // -- 4. crop to what is occupied (keeping z = 0, the base)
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
    m.sx = x1 - x0 + 1, m.sy = y1 - y0 + 1, m.sz = z1 + 1;
    m.m.assign(size_t(m.sx) * size_t(m.sy) * size_t(m.sz), 0);
    for (int i = 0; i < DS_COUNT; ++i) m.pal[size_t(i)] = {kDsPal[i][0], kDsPal[i][1], kDsPal[i][2], 255};
    // -- 5. colour, per facet and per voxel
    auto solid = [&](int x, int y, int z) {
        return x >= 0 && y >= 0 && z >= 0 && x < g.X && y < g.Y && z < g.Z && g.v[g.id(x, y, z)];
    };
    const float tallest = float(std::max(1, z1 - G));
    const uint32_t cs = P.seed ^ 0xC0105u;
    stonegen::sgParallelFor(m.sz, [&](int zz) {
        for (int yy = 0; yy < m.sy; ++yy)
            for (int xx = 0; xx < m.sx; ++xx) {
                const int x = xx + x0, y = yy + y0, z = zz;
                const size_t gi = g.id(x, y, z);
                if (!g.v[gi]) continue;
                const uint32_t h = sgHash3(x, y, z, cs);
                const float u = sgUnit(h), u2 = sgUnit(sgHash32(h ^ 0x5bd1e995u));
                const DsBlock *B = blk[gi] != 0xFF ? &P.blocks[blk[gi]] : &P.blocks[0];
                const int rock = B->rock;
                const uint8_t L = rock == 0 ? DS_RHY_L : (rock == 1 ? DS_AND_L : DS_TUF_L);
                const uint8_t M = uint8_t(L + 1), Dk = uint8_t(L + 2);
                // THE ROCK ITSELF: a fine mottle, and a tuff ledge's layers
                uint8_t c = u < 0.3f ? L : (u < 0.8f ? M : Dk);
                if (P.banded || rock == 2) {
                    const float band = std::sin((float(z) + 3.0f * sgFbm(float(x) * 0.05f, float(y) * 0.05f, 0.0f, cs, 2)) * 0.55f);
                    c = band > 0.45f ? L : (band < -0.5f ? Dk : M);
                }
                if (u2 < 0.012f) c = DS_FLECK;
                const bool skin = !solid(x + 1, y, z) || !solid(x - 1, y, z) || !solid(x, y + 1, z) ||
                                  !solid(x, y - 1, z) || !solid(x, y, z + 1) || (z > 0 && !solid(x, y, z - 1));
                if (z < G) {
                    c = u2 < 0.7f ? DS_DUST : (u2 < 0.85f ? DS_CALICHE : Dk);   // under the soil: shows on a slope, so earth-coloured
                } else if (seam[gi] == 1) {
                    c = u2 < 0.75f ? DS_CREVICE : DS_VAR_BLACK;   // a joint
                } else if (seam[gi] == 2) {
                    c = u2 < 0.35f ? DS_CREVICE : (u2 < 0.7f ? Dk : DS_VAR_BROWN);   // inside a tafone: shade, no varnish
                } else if (skin) {
                    // the facet's own plane: an exact normal
                    const DsPlane &Q = B->planes[fac[gi] < B->planes.size() ? fac[gi] : 0];
                    const float nz = Q.nz, ny = Q.ny;
                    const float above = float(z - G);
                    const uint8_t lvl = B->varnish.empty() ? 1 : B->varnish[fac[gi] % B->varnish.size()];
                    // STREAKS running down the face: noise stretched vertically
                    const float streak = sgFbm(float(x) * 0.22f, float(y) * 0.22f, float(z) * 0.035f, cs ^ 0x51u, 3);
                    const float sun = std::max(0.0f, nz) * 0.5f + std::max(0.0f, -ny) * 0.35f;
                    const float amount = (lvl == 2 ? 0.75f : (lvl == 1 ? 0.35f : -0.2f)) + 0.35f * streak + 0.2f * sun;
                    if (above < std::max(1.0f, tallest * 0.05f)) {
                        c = u2 < 0.55f ? DS_CALICHE : (u2 < 0.8f ? DS_DUST : DS_RUBIFIED);   // the ground line
                    } else if (nz < -0.3f) {
                        c = u2 < 0.65f ? DS_RUBIFIED : Dk;   // the underside that sat in the soil
                    } else if (nz > 0.85f && u < 0.05f) {
                        c = DS_DUST;
                    } else if (ny > 0.35f && u < 0.06f) {
                        c = u2 < 0.6f ? DS_LICHEN_OR : DS_LICHEN_YG;   // north faces
                    } else if (amount > 0.85f) {
                        c = u2 < 0.6f ? DS_VAR_BLACK : DS_VAR_DARK;
                    } else if (amount > 0.55f) {
                        c = u2 < 0.55f ? DS_VAR_DARK : DS_VAR_BROWN;
                    } else if (amount > 0.3f) {
                        c = u2 < 0.5f ? DS_VAR_BROWN : (u2 < 0.75f ? DS_VAR_ORANGE : c);
                    }
                    // else: a fresh break -- the rock's own colour, chosen above
                }
                m.m[size_t(xx) + size_t(yy) * size_t(m.sx) + size_t(zz) * size_t(m.sx) * size_t(m.sy)] = c;
            }
    });
    return m;
}

}  // namespace desertstone

}  // namespace v2
