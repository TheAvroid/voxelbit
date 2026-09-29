// ---------------------------------------------------------------------------
// erraticgen.h -- THE KETTLE MORAINE'S GLACIAL ERRATICS, GROWN AT LOAD.
//
// (user 2026-09-27: "I want you to add in the rocks to the oak forest.")
//
// The Southern Unit of the Kettle Moraine is the interlobate moraine the Green
// Bay and Lake Michigan lobes dumped between them 18,000-15,000 years ago. Its
// stones are not the country rock -- there is none at the surface -- but what
// the ice carried down from the Canadian Shield and the Niagara escarpment:
//
//   * PINK GRANITE        salmon-pink feldspar, grey quartz, black biotite.
//   * GREY GRANITE        salt-and-pepper grey (granodiorite).
//   * GABBRO / BASALT     dark grey-black, a brown weathering rind.
//   * BANDED GNEISS       light and dark bands, folded, with quartz stripes.
//   * DOLOMITE            buff-grey Silurian dolostone from the Lake Michigan
//                         lobe's till: flat, subangular slabs and cobbles.
//
// Ice ROUNDS what it carries: the shapes are rounded superellipsoids (exponent
// 2.0-2.6, never the granite outcrops' joint loaves), glacially PLANED facets
// on some, FROST-SPLIT halves on others, a ridge-backed long one like the
// Southern Unit's "Stone Elephant", a boulder with smaller ones nested against
// it, and one FIELDSTONE PILE -- the heaps settlers cleared off the fields,
// still standing along old fence lines in the woods -- each stone its own rock.
// Half-buried, as erratics sit in till. In the oak woods: moss on the tops,
// oak leaf litter lying in it, foliose lichen grey-green on the flanks, a damp
// soil line.
//
// THE SAME CONTRACT AS stonegen.h's 26, so the rock scatter can swap sets by
// region: the same slot count and order, the same size classes (big 0-4, mid
// 5-10, tiny 11-17, small 18-25) and footprints (stonegen::kSgTarget), the
// same burial (stonegen::sgSink: the ground line is at model z = 40/20/5), and
// stoneGenSelfCheck passes on every one. stonegen.h is included, not changed:
// its generator and its 26 stones are byte-for-byte what they were.
//
// PALETTE: entries 1-18 ARE stonegen's eighteen (same RGB, same index -- moss,
// lichen, litter, soil line, grey granite, the warm buff that doubles as
// dolomite), so in the shared table they cost nothing once the granite stones
// are loaded; entries 19-24 are six new colours (pink granite x3, gabbro light,
// weathering rind, quartz). None of the six is green-dominant, so none can be
// read as foliage by the loader.
//
//     std::vector<VoxModel> generateErratics(uint32_t seed);   // exactly 26, slot order
//     const char *erraticgen::egKindName(int slot);
//     int erraticgen::egLithologyOf(int slot, uint32_t seed);  // the main rock of a slot
// ---------------------------------------------------------------------------
#pragma once

#include "world/stonegen.h"

namespace v2 {
namespace erraticgen {

using stonegen::SgBlock;
using stonegen::SgGrid;
using stonegen::SgRng;

// -- lithologies ---------------------------------------------------------------
enum EgLith : int { EG_PINK = 0, EG_GREY, EG_GABBRO, EG_GNEISS, EG_DOLOMITE, EG_LITH_COUNT };
inline const char *egLithName(int l) {
    static const char *const kN[EG_LITH_COUNT] = {"pink granite", "grey granite", "gabbro/basalt", "banded gneiss",
                                                 "dolomite"};
    return l >= 0 && l < EG_LITH_COUNT ? kN[l] : "?";
}

// -- the palette: stonegen's 18, then six of our own -----------------------------
constexpr uint8_t EG_PINK_L = 19;   // pink feldspar, light
constexpr uint8_t EG_PINK_M = 20;   // pink granite, mid
constexpr uint8_t EG_PINK_D = 21;   // pink granite, dark
constexpr uint8_t EG_GAB_L = 22;    // gabbro, the lightest of it
constexpr uint8_t EG_RIND = 23;     // brown weathering rind on the dark rocks
constexpr uint8_t EG_QUARTZ = 24;   // quartz: veins, gneiss stripes, granite's glassy grains
constexpr int EG_COUNT = 24;
constexpr uint8_t kEgNew[EG_COUNT - stonegen::SG_COUNT][3] = {
    {204, 158, 144}, {178, 132, 120}, {144, 102, 94}, {100, 98, 104}, {122, 104, 92}, {226, 222, 218}};
inline std::array<uint8_t, 3> egColour(int e) {
    if (e <= stonegen::SG_COUNT)
        return {stonegen::kSgPal[e - 1][0], stonegen::kSgPal[e - 1][1], stonegen::kSgPal[e - 1][2]};
    const uint8_t *c = kEgNew[e - 1 - stonegen::SG_COUNT];
    return {c[0], c[1], c[2]};
}

// -- the kinds -------------------------------------------------------------------
enum EgKind : int {
    EG_ROUND = 0,   // a rounded, half-buried boulder: THE erratic
    EG_RIDGE,       // long and ridge-backed with a lower "head" (the Stone Elephant)
    EG_FACET,       // rounded, with a glacially planed flat face
    EG_SPLIT,       // frost-split: two halves of one boulder, a crack between
    EG_NEST,        // a boulder with smaller ones (other rocks) nested against it
    EG_PILE,        // a fieldstone pile: a heap of rounded cobbles, each its own rock
    EG_COBBLE,      // a small rounded stone
    EG_SLAB         // a flat subangular slab (dolomite, mostly)
};
constexpr int kEgKind[stonegen::kSgSlots] = {
    EG_RIDGE, EG_ROUND, EG_SPLIT, EG_NEST, EG_FACET,                                    // big
    EG_ROUND, EG_FACET, EG_PILE, EG_SPLIT, EG_ROUND, EG_NEST,                          // mid
    EG_COBBLE, EG_SLAB, EG_COBBLE, EG_COBBLE, EG_SLAB, EG_COBBLE, EG_FACET,            // tiny
    EG_COBBLE, EG_ROUND, EG_SLAB, EG_COBBLE, EG_FACET, EG_SLAB, EG_COBBLE, EG_ROUND};  // small
inline const char *egKindName(int slot) {
    static const char *const kN[] = {"round", "ridge-back", "faceted", "frost-split", "nest", "fieldstone pile",
                                     "cobble", "slab"};
    return slot >= 0 && slot < stonegen::kSgSlots ? kN[kEgKind[slot]] : "?";
}

// One body: a superellipsoid, optionally cut by a plane (a glacial facet, or
// the face of a frost crack), and the rock it is made of.
struct EgBody {
    SgBlock b;
    int lith = EG_GREY;
    bool cut = false;
    float nx = 0, ny = 0, nz = 1, off = 0;   // plane: dot(p - centre, n) <= off is inside
    float round = 1.5f;                      // how much the cut's edge is rounded (voxels)
};

struct EgPlan {
    std::vector<EgBody> bodies;
    int W = 0, D = 0, H = 0, ground = 0;
    float seamWidth = 0.0f;
    float moss = 0.5f;
    int lith = EG_GREY;
    uint32_t seed = 0;
};

inline int egPickLith(SgRng &r, int kind) {
    const float u = r.u();
    if (kind == EG_SLAB) return u < 0.6f ? EG_DOLOMITE : (u < 0.8f ? EG_GNEISS : EG_GABBRO);
    // weights: pink 30, grey 25, gabbro 17, gneiss 20, dolomite 8
    return u < 0.30f ? EG_PINK : u < 0.55f ? EG_GREY : u < 0.72f ? EG_GABBRO : u < 0.92f ? EG_GNEISS : EG_DOLOMITE;
}

// Smooth maximum: the intersection of a body and its cut, with a rounded edge.
inline float egSmax(float a, float b, float k) {
    const float h = std::clamp(0.5f - 0.5f * (b - a) / k, 0.0f, 1.0f);
    return b + (a - b) * h + k * h * (1.0f - h);
}

inline float egBodyDist(const EgBody &B, float x, float y, float z) {
    float d = stonegen::sgBlockDist(B.b, x, y, z);
    if (B.cut) {
        const float dp = (x - B.b.cx) * B.nx + (y - B.b.cy) * B.ny + (z - B.b.cz) * B.nz - B.off;
        d = egSmax(d, dp, B.round);
    }
    return d;
}

inline EgPlan egPlan(int k, uint32_t seed) {
    using namespace stonegen;
    SgRng r(seed * 2654435761u ^ uint32_t(k) * 0x3C6EF372u ^ 0xE77A71C5u);
    EgPlan P;
    P.seed = sgHash32(seed ^ uint32_t(k) * 0x165667B1u ^ 0xE77Au);
    const int cls = sgClass(k);
    const float tx = float(kSgTarget[k][0]), ty = float(kSgTarget[k][1]);
    const bool tallSmall = cls == 2 && kSgTarget[k][2] > 2 * std::max(kSgTarget[k][0], kSgTarget[k][1]);
    const float fx = tallSmall ? std::max(tx, ty) * 1.35f : tx;
    const float fy = tallSmall ? std::min(tx, ty) * 0.9f : ty;
    const float bodyShare = cls == 2 ? 0.46f : 0.40f;
    const float hx = fx * bodyShare, hy = fy * bodyShare;
    const float R = std::min(hx, hy);
    P.ground = sgSink(k);
    const float g = float(P.ground);
    const int kind = kEgKind[k];
    P.lith = egPickLith(r, kind);
    P.moss = cls == 2 ? r.r(0.15f, 0.55f) : r.r(0.35f, 0.85f);
    const float yaw0 = r.r(0.0f, 6.2831853f);
    int bi = 0;
    auto body = [&](float cx, float cy, float bottom, float a, float b, float c, float n, float yaw, float tX, float tY,
                    float swell, int lith) -> EgBody & {
        EgBody E;
        E.b.cx = cx, E.b.cy = cy, E.b.cz = bottom + c;
        E.b.a = std::max(1.0f, a), E.b.b = std::max(1.0f, b), E.b.c = std::max(1.0f, c);
        E.b.n = n;
        sgRot(yaw, tX, tY, E.b.m);
        E.b.swell = swell;
        E.b.seed = sgHash32(P.seed + uint32_t(bi++) * 0x9E3779B9u);
        E.lith = lith;
        P.bodies.push_back(E);
        return P.bodies.back();
    };
    // glacial rounding: smooth, broad lumps rather than fine grain
    const float sw = cls == 2 ? 0.05f : 0.08f;
    switch (kind) {
        case EG_ROUND: {
            const float c = R * r.r(0.55f, 0.75f);
            body(0, 0, g - c * r.r(0.35f, 0.55f), hx, hy * 0.92f, c, r.r(2.0f, 2.4f), yaw0, r.r(-0.1f, 0.1f),
                 r.r(-0.1f, 0.1f), std::min(hx, c) * sw * 1.3f, P.lith);
            break;
        }
        case EG_RIDGE: {
            // long, a high rounded back, the "head" lower at one end
            const float c = R * r.r(0.75f, 0.9f);
            const float L = std::max(hx, hy), Wd = std::min(hx, hy);
            const float yaw = hx >= hy ? 0.0f : 1.5707963f;
            const float ex = hx >= hy ? 1.0f : 0.0f, ey = 1.0f - ex;
            body(-ex * L * 0.12f, -ey * L * 0.12f, g - c * 0.4f, L * 0.82f, Wd * 0.72f, c, r.r(2.1f, 2.4f), yaw + r.r(-0.1f, 0.1f),
                 0.0f, r.r(-0.08f, 0.08f), std::min(Wd, c) * sw * 1.2f, P.lith);
            body(ex * L * 0.62f, ey * L * 0.62f, g - c * 0.35f, L * 0.36f, Wd * 0.6f, c * 0.72f, 2.2f, yaw + r.r(-0.3f, 0.3f),
                 0.0f, 0.12f, std::min(Wd, c) * sw, P.lith);
            break;
        }
        case EG_FACET: {
            const float c = R * r.r(0.5f, 0.7f);
            EgBody &E = body(0, 0, g - c * r.r(0.3f, 0.5f), hx, hy * 0.9f, c, r.r(2.3f, 2.8f), yaw0, r.r(-0.08f, 0.08f),
                             r.r(-0.08f, 0.08f), std::min(hx, c) * sw, P.lith);
            // the planed face: near-level, a little tilted, shaving the top
            const float tA = r.r(0.0f, 6.2831853f), tl = r.r(0.05f, 0.3f);
            E.cut = true;
            E.nx = std::cos(tA) * tl, E.ny = std::sin(tA) * tl, E.nz = 1.0f;
            const float nl = std::sqrt(E.nx * E.nx + E.ny * E.ny + 1.0f);
            E.nx /= nl, E.ny /= nl, E.nz /= nl;
            E.off = c * r.r(0.45f, 0.65f);
            E.round = std::max(1.0f, c * 0.18f);
            break;
        }
        case EG_SPLIT: {
            // one rounded boulder, cracked through by frost; the halves lean apart
            const float c = R * r.r(0.6f, 0.78f), n = r.r(2.1f, 2.5f);
            const float ca = std::cos(yaw0), sa = std::sin(yaw0);
            const float gap = std::max(1.2f, R * 0.05f);
            for (int h = 0; h < 2; ++h) {
                const float sg = h ? 1.0f : -1.0f;
                EgBody &E = body(ca * sg * gap * 0.6f, sa * sg * gap * 0.6f, g - c * 0.4f, hx, hy * 0.9f, c, n, yaw0,
                                 0.0f, sg * r.r(0.02f, 0.07f), std::min(hx, c) * sw, P.lith);
                E.b.seed = P.bodies.front().b.seed;   // ONE boulder: both halves share its lumps
                E.cut = true;
                E.nx = -ca * sg, E.ny = -sa * sg, E.nz = 0.0f;
                E.off = 0.0f;
                E.round = std::max(0.8f, R * 0.03f);
            }
            break;
        }
        case EG_NEST: {
            const float c = R * r.r(0.6f, 0.75f);
            body(r.r(-0.1f, 0.1f) * hx, r.r(-0.1f, 0.1f) * hy, g - c * 0.45f, hx * 0.8f, hy * 0.78f, c, r.r(2.1f, 2.5f), yaw0,
                 r.r(-0.08f, 0.08f), r.r(-0.08f, 0.08f), std::min(hx, c) * sw * 1.2f, P.lith);
            const int ns = 2 + int(r.u() * 2.0f);
            for (int i = 0; i < ns; ++i) {
                const float ang = yaw0 + 6.2831853f * (float(i) + r.r(0.1f, 0.6f)) / float(ns);
                const float s = r.r(0.22f, 0.36f);
                body(std::cos(ang) * hx * 0.82f, std::sin(ang) * hy * 0.82f, g - R * s * 0.5f, R * s * r.r(1.0f, 1.3f),
                     R * s, R * s * r.r(0.6f, 0.85f), r.r(2.0f, 2.4f), r.r(0.0f, 6.28f), r.r(-0.15f, 0.15f),
                     r.r(-0.15f, 0.15f), R * s * sw, egPickLith(r, EG_COBBLE));
            }
            break;
        }
        case EG_PILE: {
            // a settlers' fieldstone heap: rounded field cobbles of every rock
            // the ice brought, piled in a low mound
            const int layers = 3;
            for (int L = 0; L < layers; ++L) {
                const float ring = (1.0f - 0.33f * float(L));
                const int n = L == layers - 1 ? 2 : 5 + int(r.u() * 3.0f) - L;
                for (int i = 0; i < n; ++i) {
                    const float ang = r.r(0.0f, 6.2831853f), dd = std::sqrt(r.u()) * ring * 0.75f;
                    const float s = R * r.r(0.22f, 0.32f);
                    body(std::cos(ang) * hx * dd, std::sin(ang) * hy * dd, g - s * 0.35f + float(L) * R * 0.3f,
                         s * r.r(1.0f, 1.35f), s * r.r(0.85f, 1.1f), s * r.r(0.6f, 0.8f), r.r(2.0f, 2.5f),
                         r.r(0.0f, 6.28f), r.r(-0.3f, 0.3f), r.r(-0.3f, 0.3f), s * sw, egPickLith(r, EG_COBBLE));
                }
            }
            P.seamWidth = 1.0f;
            break;
        }
        case EG_SLAB: {
            const float c = std::max(1.2f, R * r.r(0.28f, 0.38f));
            body(0, 0, g - c * 0.35f, hx * 0.95f, hy * 0.85f, c, r.r(2.8f, 3.4f), yaw0, r.r(-0.1f, 0.1f), 0.0f,
                 std::min(hx, c) * sw, P.lith);
            break;
        }
        default: {   // EG_COBBLE
            const float c = std::max(1.2f, R * r.r(0.55f, 0.75f));
            body(0, 0, g - c * 0.45f, hx * 0.92f, hy * 0.9f, c, r.r(2.0f, 2.3f), yaw0, r.r(-0.15f, 0.15f),
                 r.r(-0.15f, 0.15f), std::min(hx, c) * sw, P.lith);
            break;
        }
    }
    // a few small cobbles at the feet of the big and mid ones -- till is full of them
    if (cls != 2 && kind != EG_PILE) {
        const int nc = 2 + int(r.u() * 3.0f);
        for (int i = 0; i < nc; ++i) {
            const float ang = r.r(0.0f, 6.2831853f);
            const float s = R * r.r(0.07f, 0.14f);
            const float rx = fx * r.r(0.4f, 0.46f), ry = fy * r.r(0.4f, 0.46f);
            body(std::cos(ang) * rx, std::sin(ang) * ry, g - s * 0.5f, s * r.r(1.0f, 1.4f), s * r.r(0.8f, 1.1f),
                 s * r.r(0.55f, 0.8f), r.r(2.0f, 2.4f), r.r(0.0f, 6.28f), r.r(-0.2f, 0.2f), r.r(-0.2f, 0.2f), s * 0.1f,
                 egPickLith(r, EG_COBBLE));
        }
    }
    float top = g + 2.0f;
    for (const EgBody &E : P.bodies)
        top = std::max(top, E.b.cz + std::max(E.b.a, std::max(E.b.b, E.b.c)) + E.b.swell * 1.4f);
    const int margin = int(std::ceil(R * 0.12f)) + 3;
    P.W = std::min(255, int(std::ceil(fx)) + 2 * margin);
    P.D = std::min(255, int(std::ceil(fy)) + 2 * margin);
    P.H = std::min(255, int(std::ceil(top)) + 2);
    for (EgBody &E : P.bodies) E.b.cx += float(P.W) * 0.5f, E.b.cy += float(P.D) * 0.5f;
    return P;
}

// The fresh rock of one lithology at a voxel -- before weather, moss or lichen.
inline uint8_t egFresh(int lith, int x, int y, int z, uint32_t cs, int cls, const float *band) {
    using namespace stonegen;
    const uint32_t h = sgHash3(x, y, z, cs ^ 0xF5E5u);
    const float u = sgUnit(h);
    const float tone = sgFbm(float(x) * 0.06f, float(y) * 0.06f, float(z) * 0.06f, cs ^ 0x21u, 2);
    switch (lith) {
        case EG_PINK:
            if (cls != 2 && u < 0.03f) return SG_FLECK;          // biotite
            if (u > 0.95f) return EG_QUARTZ;                     // glassy quartz
            return tone > 0.12f ? EG_PINK_L : (tone > -0.2f ? EG_PINK_M : EG_PINK_D);
        case EG_GREY:
            if (cls != 2 && u < 0.035f) return SG_FLECK;
            return tone > 0.18f ? SG_PALE : (tone > -0.15f ? SG_GREY : SG_SLATE);
        case EG_GABBRO:
            if (u > 0.97f) return SG_GREY;                       // a pale plagioclase lath
            return tone > 0.2f ? EG_GAB_L : (tone > -0.2f ? SG_FLECK : SG_CREVICE);
        case EG_GNEISS: {
            // folded bands: position across the foliation, bent by a slow wave
            const float t = float(x) * band[0] + float(y) * band[1] + float(z) * band[2] +
                            band[3] * std::sin((float(x) * band[1] - float(y) * band[0]) * band[4] + band[5]);
            const int bi = int(std::floor(t / band[6]));
            const uint32_t bh = sgHash32(uint32_t(bi) * 0x9E3779B1u ^ cs);
            static const uint8_t kSeq[7] = {SG_PALE, SG_SLATE, EG_PINK_M, SG_PALE, SG_FLECK, EG_QUARTZ, SG_GREY};
            uint8_t c = kSeq[bh % 7u];
            if (u < 0.06f) c = c == SG_FLECK || c == SG_SLATE ? SG_GREY : SG_SLATE;   // grain
            return c;
        }
        default:   // dolomite: buff-grey, weathered warm
            if (u < 0.02f) return SG_DUSK;                       // a small solution pit
            return tone > 0.1f ? SG_BUFF : (tone > -0.2f ? SG_WARM : SG_TAWNY);
    }
}

inline VoxModel egGenerateOne(int k, uint32_t seed) {
    using namespace stonegen;
    const EgPlan P = egPlan(k, seed);
    const int cls = sgClass(k);
    SgGrid g;
    g.X = P.W, g.Y = P.D, g.Z = P.H;
    const size_t N = size_t(g.X) * size_t(g.Y) * size_t(g.Z);
    g.v.assign(N, 0);
    std::vector<uint8_t> seam(N, 0), owner(N, 0);
    const int G = std::min(P.ground, g.Z - 1);
    const int nB = int(P.bodies.size());
    // -- 1. the bodies as a hard union; a pile's cobbles keep their seams
    sgParallelFor(g.Z, [&](int z) {
        if (z < G) return;
        for (int y = 0; y < g.Y; ++y)
            for (int x = 0; x < g.X; ++x) {
                float d1 = 1e9f, d2 = 1e9f;
                int b1 = 0;
                for (int b = 0; b < nB; ++b) {
                    const float d = egBodyDist(P.bodies[size_t(b)], float(x) + 0.5f, float(y) + 0.5f, float(z) + 0.5f);
                    if (d < d1) d2 = d1, d1 = d, b1 = b;
                    else if (d < d2) d2 = d;
                }
                if (d1 >= 0.0f) continue;
                const size_t i = g.id(x, y, z);
                if (P.seamWidth > 0.0f && d2 < P.seamWidth && d2 - d1 < P.seamWidth * 1.6f) {
                    if (d1 > -P.seamWidth * 1.5f) continue;
                    seam[i] = 1;
                }
                g.v[i] = 1;
                owner[i] = uint8_t(std::min(b1, 255));
            }
    });
    // -- 2. below the ground line: the footprint, straight down (see stonegen)
    {
        std::vector<uint8_t> foot(size_t(g.X) * size_t(g.Y), 0), fown(size_t(g.X) * size_t(g.Y), 0);
        for (int z = g.Z - 1; z >= G; --z)
            for (int y = 0; y < g.Y; ++y)
                for (int x = 0; x < g.X; ++x)
                    if (g.v[g.id(x, y, z)]) {
                        foot[size_t(x) + size_t(y) * size_t(g.X)] = 1;
                        fown[size_t(x) + size_t(y) * size_t(g.X)] = owner[g.id(x, y, z)];
                    }
        for (int z = 0; z < G; ++z)
            for (int y = 0; y < g.Y; ++y)
                for (int x = 0; x < g.X; ++x)
                    if (foot[size_t(x) + size_t(y) * size_t(g.X)]) {
                        g.v[g.id(x, y, z)] = 1;
                        owner[g.id(x, y, z)] = fown[size_t(x) + size_t(y) * size_t(g.X)];
                    }
    }
    // -- 3. a few shallow pits: ice-polished stone is not pocked like granite
    //    weathered in place, but frost and lichen take small bites
    {
        SgRng r(P.seed ^ 0x9175u);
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
        const int pits = cls == 0 ? 6 : (cls == 1 ? 3 : 0);
        const float pitR = std::max(1.0f, float(std::min(P.W, P.D)) * 0.015f);
        for (int p = 0; p < pits && !skin.empty(); ++p) {
            const size_t c = skin[size_t(r.u() * float(skin.size())) % skin.size()];
            const int cx = int(c % size_t(g.X)), cy = int((c / size_t(g.X)) % size_t(g.Y)), cz = int(c / sxy);
            const float pr = pitR * r.r(0.7f, 1.4f);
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
    sgFillHollows(g);   // a filled hollow keeps owner 0: the main body's rock

    // -- 4. crop, keeping z = 0
    int x0 = g.X, x1 = -1, y0 = g.Y, y1 = -1, z1 = 0;
    for (int z = 0; z < g.Z; ++z)
        for (int y = 0; y < g.Y; ++y)
            for (int x = 0; x < g.X; ++x)
                if (g.v[g.id(x, y, z)]) {
                    x0 = std::min(x0, x), x1 = std::max(x1, x);
                    y0 = std::min(y0, y), y1 = std::max(y1, y);
                    z1 = std::max(z1, z);
                }
    VoxModel m;
    if (x1 < 0) return m;
    m.sx = x1 - x0 + 1, m.sy = y1 - y0 + 1, m.sz = z1 + 1;
    m.m.assign(size_t(m.sx) * size_t(m.sy) * size_t(m.sz), 0);
    for (int e = 1; e <= EG_COUNT; ++e) {
        const std::array<uint8_t, 3> c = egColour(e);
        m.pal[size_t(e - 1)] = {c[0], c[1], c[2], 255};
    }

    // -- 5. colour: the rock, then the weather, by exposure
    auto solid = [&](int x, int y, int z) {
        return x >= 0 && y >= 0 && z >= 0 && x < g.X && y < g.Y && z < g.Z && g.v[g.id(x, y, z)];
    };
    const uint32_t cs = P.seed ^ 0xE0C0u;
    const float Rm = float(std::min(m.sx, m.sy));
    const float patchF = 1.0f / std::max(2.5f, std::min(12.0f, Rm * 0.08f));
    const float tallest = float(std::max(1, z1 - G));
    // gneiss foliation: a steep plane, its normal, the fold's amplitude and wavelength, band width
    float band[7];
    {
        SgRng r(P.seed ^ 0x6E155u);
        const float a = r.r(0.0f, 6.2831853f), dip = r.r(0.2f, 1.1f);
        band[0] = std::cos(a) * std::sin(dip), band[1] = std::sin(a) * std::sin(dip), band[2] = std::cos(dip);
        band[3] = r.r(1.0f, 3.5f) * (cls == 2 ? 0.5f : 1.0f);
        band[4] = r.r(0.05f, 0.12f) * (cls == 2 ? 2.0f : 1.0f);
        band[5] = r.r(0.0f, 6.28f);
        band[6] = cls == 0 ? r.r(3.0f, 5.0f) : (cls == 1 ? r.r(2.0f, 3.0f) : 1.5f);
    }
    sgParallelFor(m.sz, [&](int zz) {
        for (int yy = 0; yy < m.sy; ++yy)
            for (int xx = 0; xx < m.sx; ++xx) {
                const int x = xx + x0, y = yy + y0, z = zz;
                const size_t gi = g.id(x, y, z);
                if (!g.v[gi]) continue;
                const int lith = P.bodies[std::min(size_t(owner[gi]), P.bodies.size() - 1)].lith;
                const uint32_t h = sgHash3(x, y, z, cs);
                const float u = sgUnit(h), u2 = sgUnit(sgHash32(h ^ 0x5bd1e995u));
                uint8_t c = egFresh(lith, x, y, z, cs, cls, band);
                const bool dark = lith == EG_GABBRO;
                const bool skin = !solid(x + 1, y, z) || !solid(x - 1, y, z) || !solid(x, y + 1, z) ||
                                  !solid(x, y - 1, z) || !solid(x, y, z + 1) || (z > 0 && !solid(x, y, z - 1));
                if (z < G) {
                    c = u2 < 0.5f ? SG_DUSK : c;
                } else if (seam[gi] == 1) {
                    c = u2 < 0.7f ? SG_CREVICE : SG_DUSK;   // between two stones of the pile
                } else if (skin) {
                    float nx = float(!solid(x + 1, y, z)) - float(!solid(x - 1, y, z));
                    float ny = float(!solid(x, y + 1, z)) - float(!solid(x, y - 1, z));
                    float nz = float(!solid(x, y, z + 1)) - float(z > 0 && !solid(x, y, z - 1));
                    const float nl = std::sqrt(nx * nx + ny * ny + nz * nz);
                    if (nl > 0.0f) nx /= nl, ny /= nl, nz /= nl;
                    const float above = float(z - G);
                    const float blot = sgFbm(float(x) * patchF, float(y) * patchF, float(z) * patchF, cs ^ 0x22u, 3);
                    const float mossF =
                        sgFbm(float(x) * patchF * 0.7f, float(y) * patchF * 0.7f, float(z) * patchF * 0.7f, cs ^ 0x66u, 3);
                    const float mossBar = 0.5f - P.moss * 0.6f - std::max(0.0f, nz) * 0.4f;
                    if (seam[gi] == 2) {
                        c = u2 < 0.25f ? SG_CREVICE : c;
                    } else if (above < std::max(1.0f, tallest * 0.05f)) {
                        c = u2 < 0.5f ? SG_DUSK : (u2 < 0.8f ? SG_MOSS2 : c);   // the damp soil line
                    } else if (nz < -0.35f) {
                        c = u2 < 0.5f ? SG_DUSK : c;                           // the shaded underside
                    } else if (nz > 0.2f && mossF > mossBar) {
                        // MOSS on the tops; OAK LEAVES lying in it on the flattest
                        if (nz > 0.7f && u2 < 0.14f) c = u < 0.5f ? SG_LITTER : SG_DUSK;
                        else c = (nz > 0.6f && u2 < 0.5f) ? SG_MOSSLIT : (u2 < 0.75f ? SG_MOSS : SG_MOSS2);
                    } else if (ny > 0.3f && above < tallest * 0.35f && mossF > mossBar - 0.2f) {
                        c = u2 < 0.6f ? SG_MOSS : SG_MOSS2;                    // the shaded foot
                    } else if (blot > 0.25f && nz > -0.2f && u < 0.7f) {
                        // FOLIOSE LICHEN in rosettes on the flanks: grey-green, pale rims
                        c = u2 < 0.6f ? SG_LGREEN : (u2 < 0.85f ? SG_LWHITE : SG_LDARK);
                    } else if (blot < -0.45f && u < 0.4f) {
                        c = u2 < 0.7f ? SG_LDARK : SG_LYELLOW;                 // crustose, dark and map-yellow
                    } else if (dark && u2 < 0.45f) {
                        c = EG_RIND;                                           // the brown rind on gabbro
                    } else if (u < 0.08f && !dark) {
                        c = SG_LWHITE;                                         // a pale speckle of lichen
                    }
                }
                m.m[size_t(xx) + size_t(yy) * size_t(m.sx) + size_t(zz) * size_t(m.sx) * size_t(m.sy)] = c;
            }
    });
    return m;
}

inline int egLithologyOf(int slot, uint32_t seed) { return egPlan(slot, seed).lith; }

}  // namespace erraticgen

// The twenty-six erratics, in stonegen's slot order and size classes.
inline std::vector<VoxModel> generateErratics(uint32_t seed) {
    std::vector<VoxModel> out(static_cast<size_t>(stonegen::kSgSlots));
    for (int k = 0; k < stonegen::kSgSlots; ++k) out[size_t(k)] = erraticgen::egGenerateOne(k, seed);
    return out;
}

}  // namespace v2
