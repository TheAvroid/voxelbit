#pragma once
// ---------------------------------------------------------------------------
// borealgen.h -- THE BOUNDARY WATERS' UNDERSTORY AND FOREST FLOOR, GROWN FROM
// A SEED.
//
// (user 2026-09-27: "what about bushes and ground foilage like the pine
//  forest?" -> "go and implement bullet points 1-4": a boreal understory,
//  fallen logs and stumps, lichen and moss on the granite, peeling bark.)
//
// The pine side has the Sierra's montane chaparral (shrubgen.h). The birch
// side is the Boundary Waters -- Laurentian mixed forest on Canadian Shield --
// and under its paper birch and aspen grows a different world, the species
// every canoe portage there walks through:
//
//   SHRUBS
//     BEAKED HAZEL        Corylus cornuta. THE shrub of the birch-aspen
//                         understory: a clump of many slender stems 1.5-3 m,
//                         arching out from the base, broad leaves in layers.
//     MOUNTAIN MAPLE      Acer spicatum. A few crooked stems 2.5-5 m, leaves
//                         held in flat sprays; shade-tolerant, under canopy.
//     SPECKLED ALDER      Alnus incana. Many leaning, sprawling grey stems
//                         with pale lenticels, 2-4 m, dark leaves, catkins --
//                         the shoreline thicket of every lake and bog edge.
//     JUNEBERRY           Amelanchier. Few upright smooth grey stems 2-4 m,
//                         grey-green leaves, dark purple berries.
//     LOWBUSH BLUEBERRY   Vaccinium angustifolium. A mat 0.2-0.5 m on thin
//                         soil and rock openings, blue berries through it.
//   GROUND LAYER
//     BRACKEN FERN        Pteridium aquilinum. Colonies of fronds 0.5-1.2 m,
//                         each a stalk that turns flat into a three-part blade.
//     BUNCHBERRY          Cornus canadensis. A carpet a hand high, each shoot
//                         a whorl of leaves round a white flower or red berries.
//     WILD SARSAPARILLA   Aralia nudicaulis. A bare stalk that opens into an
//                         umbrella of three leaflet groups, 0.3-0.5 m.
//     BLUEBEAD LILY       Clintonia borealis. Two or three glossy strap leaves
//                         and a stalk of yellow bells or blue berries.
//   FOREST FLOOR
//     FALLEN LOGS         The 1999 blowdown and a century of wind put trunks on
//                         the ground everywhere: birch logs keep their white
//                         bark round a rotting core; conifer logs are dark;
//                         moss on top of the old ones.
//     SNAPPED STUMPS      Trunks broken off 0.4-1.5 m up, jagged tops.
//     REINDEER LICHEN     Cladonia. Pale grey-green cushions on the granite.
//     MOSS MATS           Deep green mounds on rock and in the shade.
//
// Same conventions as shrubgen.h (and its contract, shrubGenSelfCheck): Z-up,
// 10 cm voxels, wood colours first then leaf then accents, nothing but wood
// on the ground layer, symmetric crop about the base. Built from pinegen's
// primitives. Loaded with shrubgen's set as decor kind 9, PRIVATE colours,
// placed only in the birch wood -- see ChunkMesher::chaparralSlot.
// ---------------------------------------------------------------------------
#include <algorithm>
#include <array>
#include <cmath>
#include <vector>

#include "world/pinegen.h"

namespace v2 {
namespace borealgen {
using namespace ::v2::pinegen;

// Species ids continue shrubgen's six, so one table serves both sets.
enum BgSpecies : int {
    kBgHazel = 6,
    kBgMaple = 7,
    kBgAlder = 8,
    kBgJuneberry = 9,
    kBgBlueberry = 10,
    kBgBracken = 11,
    kBgBunchberry = 12,
    kBgSarsaparilla = 13,
    kBgBluebead = 14,
    kBgLog = 15,
    kBgStump = 16,
    kBgLichen = 17,
    kBgMoss = 18,
    // THE SIERRA'S DEAD WOOD (user 2026-09-27: "dead wood on the pine side").
    // Their own ids -- 19 is the lily pads' (ChunkMesher::kPadSpecies) -- so
    // borealSlot, which walks 6..18, never lays a red conifer log in the birch
    // wood; ChunkMesher::chaparralSlot picks them on the pine side.
    kBgSierraLog = 20,
    kBgSierraStump = 21,
};
inline constexpr int kBgFirstSpecies = kBgHazel, kBgLastSpecies = kBgMoss;

struct BgSlot {
    int species;
    float size;    // height (logs: length), metres
    float wide;    // footprint across, metres
    int variant;   // species-specific: 0/1 birch vs conifer log, flower vs berry...
};
inline constexpr std::array<BgSlot, 41> kBgSlots{{
    {kBgHazel, 1.6f, 1.6f, 0}, {kBgHazel, 2.2f, 2.2f, 0}, {kBgHazel, 2.8f, 2.6f, 1}, {kBgHazel, 2.0f, 2.4f, 1},
    {kBgMaple, 2.8f, 2.2f, 0}, {kBgMaple, 3.8f, 2.8f, 0}, {kBgMaple, 4.6f, 3.2f, 1},
    {kBgAlder, 2.4f, 2.8f, 0}, {kBgAlder, 3.2f, 3.4f, 0}, {kBgAlder, 3.8f, 3.8f, 1},
    {kBgJuneberry, 2.6f, 1.8f, 0}, {kBgJuneberry, 3.6f, 2.4f, 1},
    {kBgBlueberry, 0.25f, 1.2f, 0}, {kBgBlueberry, 0.35f, 1.8f, 1}, {kBgBlueberry, 0.45f, 1.4f, 1},
    {kBgBracken, 0.6f, 1.4f, 0}, {kBgBracken, 0.9f, 2.0f, 0}, {kBgBracken, 1.1f, 2.4f, 1}, {kBgBracken, 0.8f, 2.8f, 1},
    {kBgBunchberry, 0.15f, 1.0f, 0}, {kBgBunchberry, 0.18f, 1.4f, 1},
    {kBgSarsaparilla, 0.35f, 0.8f, 0}, {kBgSarsaparilla, 0.45f, 1.2f, 1},
    {kBgBluebead, 0.3f, 0.6f, 0}, {kBgBluebead, 0.35f, 0.8f, 1},
    {kBgLog, 3.5f, 0.35f, 0}, {kBgLog, 5.5f, 0.45f, 0}, {kBgLog, 4.5f, 0.55f, 1}, {kBgLog, 7.0f, 0.6f, 1},
    {kBgStump, 0.6f, 0.4f, 0}, {kBgStump, 1.2f, 0.45f, 0}, {kBgStump, 0.9f, 0.6f, 1},
    {kBgLichen, 0.12f, 0.8f, 0}, {kBgLichen, 0.15f, 1.4f, 1},
    {kBgMoss, 0.12f, 1.0f, 0}, {kBgMoss, 0.15f, 1.6f, 1},
    // the Sierra's: variant 0 bark still on, 1 silvered and barkless
    {kBgSierraLog, 5.0f, 0.5f, 0}, {kBgSierraLog, 8.0f, 0.7f, 0}, {kBgSierraLog, 11.0f, 0.85f, 1},
    {kBgSierraStump, 0.9f, 0.6f, 0}, {kBgSierraStump, 1.6f, 0.8f, 1},
}};
inline constexpr int kBgCount = int(kBgSlots.size());
inline int bgSpeciesOf(int slot) { return slot >= 0 && slot < kBgCount ? kBgSlots[size_t(slot)].species : kBgHazel; }
// Logs and stumps are SOLID -- a trunk on the ground is something to step
// over, not through. Everything else in kind 9 is walked through.
inline bool bgSolid(int species) {
    return species == kBgLog || species == kBgStump || species == kBgSierraLog || species == kBgSierraStump;
}

// -- colours: every one clearly wood (g + 5 <= max(r, b)) or clearly leaf
//    (g >= max(r, b) + 8), in shrubgen's bands -----------------------------------
inline constexpr PgCol kDuff{86, 66, 48}, kHazelStem{122, 96, 72}, kMapleStem{134, 96, 82},
    kAlderBark{102, 92, 86}, kAlderLent{172, 162, 152}, kJuneBark{128, 118, 122}, kBlueStem{112, 70, 60},
    kFernStalk{124, 98, 62}, kCatkin{96, 72, 58};
inline constexpr PgCol kAspenLogW{220, 214, 200}, kAspenLogC{205, 196, 186};   // greenish-cream aspen bark
inline constexpr PgCol kBirchLogW{240, 232, 226}, kBirchLogC{214, 206, 198}, kLogBlack{50, 42, 46},
    kRotGrey{122, 106, 92}, kHeart{168, 132, 96}, kConBark{82, 66, 56}, kConBark2{104, 84, 70};
inline constexpr PgCol kLeafHazel0{84, 120, 52}, kLeafHazel1{106, 142, 60}, kLeafMaple0{98, 138, 58},
    kLeafMaple1{122, 156, 70}, kLeafAlder0{58, 92, 44}, kLeafAlder1{76, 112, 52}, kLeafJune0{104, 132, 88},
    kLeafJune1{122, 146, 100}, kLeafBlue0{76, 110, 54}, kLeafBlue1{98, 128, 62}, kFern0{108, 146, 58},
    kFern1{138, 168, 78}, kBunch0{66, 114, 52}, kBunch1{86, 134, 60}, kSars0{92, 132, 58},
    kBead0{64, 116, 58}, kBead1{84, 138, 66}, kLichen0{168, 186, 158}, kLichen1{188, 204, 176},
    kMoss0{58, 98, 40}, kMoss1{82, 124, 50};
inline constexpr PgCol kBerryBlue{64, 76, 150}, kBerryPurple{92, 48, 96}, kBerryRed{204, 40, 40},
    kFlowerWhite{238, 232, 226}, kFlowerYellow{230, 208, 90};

// A porous blob of leaves -- the leaf spray every broadleaf here is made of.
inline void bgSpray(PgGrid &g, PgRng &r, PgV3 c, float rad, float squash, const uint8_t *leaf, int nLeaf,
                    float fill = 0.72f) {
    const int R = int(std::ceil(rad)) + 1;
    for (int dz = -R; dz <= R; ++dz)
        for (int dy = -R; dy <= R; ++dy)
            for (int dx = -R; dx <= R; ++dx) {
                const float fx = float(dx) / rad, fy = float(dy) / rad, fz = float(dz) / (rad * squash);
                const float d = std::sqrt(fx * fx + fy * fy + fz * fz);
                if (d > 1.05f || r.f() > fill * (1.1f - 0.5f * d)) continue;
                const PgV3 q = c + PgV3{float(dx), float(dy), float(dz)};
                if (q.z < 1.0f) continue;
                g.putf(q, leaf[std::clamp(int((0.5f + 0.5f * fz + r.range(-0.4f, 0.4f)) * float(nLeaf)), 0, nLeaf - 1)]);
            }
}

// -- A CLUMP OF STEMS WITH LEAFY SHOOTS: hazel, maple, alder, juneberry ----------
inline VoxModel bgShrub(uint32_t seed, const BgSlot &sl) {
    PgRng r(seed);
    const int H = std::max(8, int(sl.size * 10.0f));
    const int half = int(sl.wide * 5.0f) + 4;
    PgGrid g(half, half, H + 2);
    PgPal pal;
    uint8_t stem = 0, stem2 = 0, leaf[2] = {0, 0}, accent = 0;
    int nStem = 8;
    float spreadF = 0.35f, leanF = 0.2f, sprayR = 2.2f, squash = 0.8f;
    switch (sl.species) {
        case kBgHazel:
            stem = pal.add(kHazelStem), stem2 = stem;
            g.firstLeaf = uint8_t(pal.c.size() + 1);
            leaf[0] = pal.add(kLeafHazel0), leaf[1] = pal.add(kLeafHazel1);
            nStem = r.irange(8, 14), spreadF = 0.45f, leanF = 0.25f, sprayR = 2.4f, squash = 0.7f;
            break;
        case kBgMaple:
            stem = pal.add(kMapleStem), stem2 = stem;
            g.firstLeaf = uint8_t(pal.c.size() + 1);
            leaf[0] = pal.add(kLeafMaple0), leaf[1] = pal.add(kLeafMaple1);
            nStem = r.irange(3, 5), spreadF = 0.3f, leanF = 0.18f, sprayR = 2.8f, squash = 0.45f;   // flat sprays
            break;
        case kBgAlder:
            stem = pal.add(kAlderBark), stem2 = pal.add(kAlderLent);
            accent = pal.add(kCatkin);
            g.firstLeaf = uint8_t(pal.c.size() + 1);
            leaf[0] = pal.add(kLeafAlder0), leaf[1] = pal.add(kLeafAlder1);
            nStem = r.irange(6, 10), spreadF = 0.55f, leanF = 0.45f, sprayR = 2.3f, squash = 0.75f;
            break;
        default:   // juneberry
            stem = pal.add(kJuneBark), stem2 = stem;
            g.firstLeaf = uint8_t(pal.c.size() + 1);
            leaf[0] = pal.add(kLeafJune0), leaf[1] = pal.add(kLeafJune1);
            accent = pal.add(kBerryPurple);
            nStem = r.irange(3, 6), spreadF = 0.22f, leanF = 0.12f, sprayR = 2.0f, squash = 0.8f;
            break;
    }
    const float W = float(half - 3);
    for (int k = 0; k < nStem; ++k) {
        const float az = r.range(0.0f, 2.0f * kPgPi);
        const PgV3 dir{std::cos(az), std::sin(az), 0.0f};
        const float top = float(H) * r.range(0.6f, 1.0f);
        // A CLUMP, NOT A TRUNK: the stems come up from a crown of roots a
        // hand or two across, each its own slender stem.
        const PgV3 A = dir * r.range(0.8f, 2.6f);
        const float out = W * r.range(spreadF * 0.5f, spreadF) + top * leanF * r.range(0.3f, 1.0f);
        const PgV3 B = A + dir * std::min(W - sprayR, out) + PgV3{0, 0, top};
        const PgV3 C = A + dir * (out * 0.25f) + PgV3{0, 0, top * 0.6f};
        const float rs = std::clamp(float(H) / 90.0f, 0.12f, 0.45f) * r.range(0.8f, 1.2f);
        const int ns = std::max(4, int(top / 2.5f));
        PgV3 prev = A;
        for (int i = 1; i <= ns; ++i) {
            const float t = float(i) / float(ns);
            const PgV3 p = pgBez(A, C, B, t);
            const uint8_t c = (stem2 != stem && (pgHash(seed + uint32_t(k * 97 + i)) & 3u) == 0u) ? stem2 : stem;
            pgLimb(g, prev, p, rs * (1.0f - 0.6f * float(i - 1) / float(ns)), rs * (1.0f - 0.6f * t), c);
            // LEAFY SHOOTS off the upper part: short side twigs, a spray on each
            if (t > 0.35f && r.f() < 0.75f) {
                const float saz = az + r.range(-1.6f, 1.6f);
                const PgV3 e = p + PgV3{std::cos(saz), std::sin(saz), r.range(-0.1f, 0.6f)} * r.range(2.0f, 4.5f);
                pgLine(p, e, [&](int x, int y, int z, float) { g.put(x, y, z, stem); });
                bgSpray(g, r, e, sprayR * r.range(0.75f, 1.15f), squash, leaf, 2);
                if (accent && r.f() < 0.15f) g.putf(e + PgV3{0, 0, -sprayR * 0.6f}, accent);
            }
            prev = p;
        }
        bgSpray(g, r, B, sprayR * 1.2f, squash, leaf, 2);
    }
    // nothing but wood on the ground layer
    for (int y = 0; y < g.ny; ++y)
        for (int x = 0; x < g.nx; ++x) {
            uint8_t &v = g.v[g.idx(x, y, 0)];
            if (v >= g.firstLeaf) v = 0;
        }
    return pgFinish(g, pal);
}

// -- A LOW MAT: lowbush blueberry, bunchberry ---------------------------------------
inline VoxModel bgMat(uint32_t seed, const BgSlot &sl) {
    PgRng r(seed);
    const int H = std::max(2, int(sl.size * 10.0f + 0.5f));
    const int half = int(sl.wide * 5.0f) + 1;
    PgGrid g(half, half, H + 2);
    PgPal pal;
    const bool blue = sl.species == kBgBlueberry;
    const uint8_t stem = pal.add(blue ? kBlueStem : kDuff);
    g.firstLeaf = uint8_t(pal.c.size() + 1);
    const uint8_t l0 = pal.add(blue ? kLeafBlue0 : kBunch0), l1 = pal.add(blue ? kLeafBlue1 : kBunch1);
    const uint8_t acc = pal.add(blue ? kBerryBlue : (sl.variant ? kBerryRed : kFlowerWhite));
    const float R = float(half - 1);
    const int n = int(R * R * (blue ? 0.9f : 0.6f));
    for (int k = 0; k < n; ++k) {
        const float a = r.range(0.0f, 2.0f * kPgPi), d = R * std::sqrt(r.f());
        const int x = int(std::lround(std::cos(a) * d)), y = int(std::lround(std::sin(a) * d));
        const int h = std::max(1, int(float(H) * r.range(0.5f, 1.0f) * (1.0f - 0.4f * d / std::max(1.0f, R))));
        for (int z = 0; z < h; ++z) g.put(x, y, z, stem);
        if (blue) {
            for (int q = 0; q < 5; ++q)
                g.put(x + r.irange(-1, 1), y + r.irange(-1, 1), std::max(1, h - r.irange(0, 1)), r.f() < 0.55f ? l0 : l1);
            if (r.f() < 0.25f) g.put(x + r.irange(-1, 1), y + r.irange(-1, 1), std::max(1, h - 1), acc);
        } else {
            // the whorl: four leaves round the top, a flower or berries at its heart
            g.put(x + 1, y, h, l0), g.put(x - 1, y, h, l1), g.put(x, y + 1, h, l1), g.put(x, y - 1, h, l0);
            g.put(x, y, h, r.f() < 0.4f ? acc : l0);
        }
    }
    g.put(0, 0, 0, stem);
    return pgFinish(g, pal);
}

// -- BRACKEN: fronds on stalks that turn flat into a three-part blade -------------
inline VoxModel bgBracken(uint32_t seed, const BgSlot &sl) {
    PgRng r(seed);
    const int H = std::max(5, int(sl.size * 10.0f));
    const int half = int(sl.wide * 5.0f) + 2;
    PgGrid g(half, half, H + 3);
    PgPal pal;
    const uint8_t stalk = pal.add(kFernStalk);
    g.firstLeaf = uint8_t(pal.c.size() + 1);
    const uint8_t f0 = pal.add(kFern0), f1 = pal.add(kFern1);
    const int fronds = r.irange(3, 6) + sl.variant * 2;
    const float R = float(half - 2);
    for (int k = 0; k < fronds; ++k) {
        const float a = r.range(0.0f, 2.0f * kPgPi), d = R * 0.45f * std::sqrt(r.f());
        const PgV3 A{std::cos(a) * d, std::sin(a) * d, 0.0f};
        const float h = float(H) * r.range(0.65f, 1.0f);
        // the stalk leans out a little and the blade comes off it at about
        // two-thirds height, ARCHING: up off the stalk, then over and down
        const float baz = r.range(0.0f, 2.0f * kPgPi);
        const PgV3 lean{std::cos(baz) * h * 0.12f, std::sin(baz) * h * 0.12f, 0.0f};
        const PgV3 top = A + lean + PgV3{0, 0, h * 0.62f};
        pgLine(A, top, [&](int x, int y, int z, float) { g.put(x, y, z, z < 1 ? stalk : f0); });
        // the blade: three pinnate arms
        for (int arm = 0; arm < 3; ++arm) {
            const float aaz = baz + (float(arm) - 1.0f) * 1.0f;
            const PgV3 ad{std::cos(aaz), std::sin(aaz), 0.0f};
            const float L = std::min(R - 1.0f, h * r.range(0.55f, 0.8f)) * (arm == 1 ? 1.0f : 0.7f);
            for (float t = 0.0f; t <= L; t += 1.0f) {
                const float u = t / std::max(1.0f, L);
                const PgV3 p = top + ad * t + PgV3{0, 0, h * 0.35f * (0.9f * u - 1.4f * u * u) + h * 0.3f * (1.0f - u) * 0.6f};
                g.putf(p, f0);
                const float pin = (L - t) * 0.35f + 0.8f;   // pinnae shorten toward the tip
                const PgV3 pd = pgNorm(PgV3{-ad.y, ad.x, 0.0f});
                for (float s = 1.0f; s <= pin; s += 1.0f) {
                    if (r.f() < 0.15f) continue;
                    g.putf(p + pd * s + PgV3{0, 0, -s * 0.15f}, s > pin * 0.6f ? f1 : f0);
                    g.putf(p - pd * s + PgV3{0, 0, -s * 0.15f}, s > pin * 0.6f ? f1 : f0);
                }
            }
        }
    }
    g.put(0, 0, 0, stalk);
    return pgFinish(g, pal);
}

// -- WILD SARSAPARILLA and BLUEBEAD LILY: small forbs, a few to a patch ------------
inline VoxModel bgForb(uint32_t seed, const BgSlot &sl) {
    PgRng r(seed);
    const int H = std::max(3, int(sl.size * 10.0f + 0.5f));
    const int half = int(sl.wide * 5.0f) + 2;
    PgGrid g(half, half, H + 3);
    PgPal pal;
    const bool sars = sl.species == kBgSarsaparilla;
    const uint8_t stalk = pal.add(kFernStalk);
    g.firstLeaf = uint8_t(pal.c.size() + 1);
    const uint8_t l0 = pal.add(sars ? kSars0 : kBead0), l1 = pal.add(sars ? kLeafHazel1 : kBead1);
    const uint8_t acc = sars ? 0 : pal.add(sl.variant ? kBerryBlue : kFlowerYellow);
    const int n = r.irange(2, 4) + sl.variant;
    const float R = float(half - 2);
    for (int k = 0; k < n; ++k) {
        const float a = r.range(0.0f, 2.0f * kPgPi), d = R * 0.6f * std::sqrt(r.f());
        const PgV3 A{std::cos(a) * d, std::sin(a) * d, 0.0f};
        const float h = float(H) * r.range(0.7f, 1.0f);
        if (sars) {
            // a bare stalk, then an umbrella of three leaflet groups
            const PgV3 top = A + PgV3{0, 0, h};
            pgLine(A, top, [&](int x, int y, int z, float) { g.put(x, y, z, stalk); });
            const float baz = r.range(0.0f, 2.0f * kPgPi);
            for (int arm = 0; arm < 3; ++arm) {
                const float aaz = baz + 2.094f * float(arm);
                const PgV3 e = top + PgV3{std::cos(aaz) * 2.5f, std::sin(aaz) * 2.5f, -0.5f};
                pgLine(top, e, [&](int x, int y, int z, float) { g.put(x, y, z, l0); });
                g.putf(e + PgV3{1, 0, 0}, l1), g.putf(e + PgV3{-1, 0, 0}, l0), g.putf(e + PgV3{0, 1, 0}, l1),
                    g.putf(e + PgV3{0, -1, 0}, l0);
            }
        } else {
            // two or three glossy strap leaves arching off the base...
            for (int lf = 0; lf < 3; ++lf) {
                const float laz = r.range(0.0f, 2.0f * kPgPi);
                const PgV3 ld{std::cos(laz), std::sin(laz), 0.0f};
                for (int s = 1; s <= 4; ++s) g.putf(A + ld * float(s) + PgV3{0, 0, s <= 2 ? 1.0f : 1.0f + 0.3f * float(s - 2)}, s & 1 ? l0 : l1);
            }
            // ...and a stalk of yellow bells or blue berries
            const PgV3 top = A + PgV3{0, 0, h};
            pgLine(A, top, [&](int x, int y, int z, float) { g.put(x, y, z, stalk); });
            g.putf(top + PgV3{0, 0, 1}, acc), g.putf(top + PgV3{1, 0, 0}, acc), g.putf(top + PgV3{-1, 0, 0}, acc);
        }
    }
    for (int y = 0; y < g.ny; ++y)
        for (int x = 0; x < g.nx; ++x) {
            uint8_t &v = g.v[g.idx(x, y, 0)];
            if (v >= g.firstLeaf) v = 0;
        }
    g.put(0, 0, 0, stalk);
    return pgFinish(g, pal);
}

// -- A FALLEN LOG: a trunk lying along x, bark round a rotting core -----------------
inline VoxModel bgLog(uint32_t seed, const BgSlot &sl) {
    PgRng r(seed);
    const int L = int(sl.size * 10.0f);
    const float rad = sl.wide * 5.0f;
    // BIRCH OR ASPEN, NEVER A DARK CONIFER LOG (user 2026-09-27: "theres a log
    // in the birch forest, but its brown when it should be birch colored"):
    // this is the birch wood's floor, so its deadwood is its own trees.
    const bool birch = true, aspen = sl.variant == 1;
    const int half = L / 2 + 2, hy = int(rad) + 4;
    PgGrid g(half, hy, int(rad * 2.0f) + 4);
    PgPal pal;
    const uint8_t b0 = pal.add(aspen ? kAspenLogW : kBirchLogW), b1 = pal.add(aspen ? kAspenLogC : kBirchLogC);
    const uint8_t blk = pal.add(kLogBlack), rot = pal.add(kRotGrey), heart = pal.add(kHeart);
    g.firstLeaf = uint8_t(pal.c.size() + 1);
    const uint8_t m0 = pal.add(kMoss0), m1 = pal.add(kMoss1);
    const float bow = r.range(-1.5f, 1.5f), sink = rad * 0.25f;   // lies bedded a little into the duff
    const float cz = rad - sink;
    const float old = r.range(0.4f, 1.0f);   // how far gone: bark missing, moss on top (every log on this floor has some)
    const uint32_t hs = pgHash(seed ^ 0x106u);
    for (int x = -L / 2; x <= L / 2; ++x) {
        const float t = float(x + L / 2) / float(L);
        const float rr = rad * (1.0f - 0.25f * t);   // butt to top
        const float yc = bow * std::sin(kPgPi * t);
        // a snapped, jagged top end
        const bool jag = t > 0.97f;
        for (int z = 0; z <= int(cz + rr) + 1; ++z)
            for (int y = int(yc - rr) - 1; y <= int(yc + rr) + 1; ++y) {
                const float dy = float(y) - yc, dz = float(z) - cz;
                const float d = std::sqrt(dy * dy + dz * dz);
                if (d > rr + 0.3f) continue;
                if (jag && pgHashF(pgHash3(x, y, z, hs)) < 0.5f) continue;
                const float n = pgNoise3(x * 0.2f, y * 0.3f, z * 0.3f, hs);
                uint8_t c;
                if (d < rr - 1.2f) c = (x == -L / 2 || x == L / 2) ? (d < rr * 0.5f ? rot : heart) : rot;
                // birch bark outlasts the wood inside it: only small worn patches
                else if (old > 0.75f && n < 0.16f) c = rot;
                else if (birch) c = (pgHash3(x, y, z, hs ^ 7u) % 7u == 0u) ? blk : (n > 0.6f ? b1 : b0);
                else c = n > 0.55f ? b1 : b0;
                g.put(x, y, z, c);
                // moss on the top of an old log
                if (old > 0.35f && dz > rr * 0.55f && d > rr - 0.8f && n > 0.45f)
                    g.put(x, y, z + 1, n > 0.62f ? m1 : m0);
            }
        // a broken branch stub now and then
        if (x > -L / 2 + 4 && x < L / 2 - 4 && r.f() < 0.04f) {
            const float az = r.range(0.2f, 2.9f);
            const PgV3 p{float(x), yc + std::cos(az) * rr, cz + std::sin(az) * rr};
            pgLine(p, p + PgV3{r.range(-1.0f, 1.0f), std::cos(az) * 3.0f, std::sin(az) * 3.0f},
                   [&](int X, int Y, int Z, float) { g.put(X, Y, Z, birch ? rot : b0); });
        }
    }
    return pgFinish(g, pal);
}

// -- A SNAPPED STUMP: a trunk broken off, jagged top, a little root flare ----------
inline VoxModel bgStump(uint32_t seed, const BgSlot &sl) {
    PgRng r(seed);
    const int H = int(sl.size * 10.0f);
    const float rad = sl.wide * 5.0f;
    const bool birch = true, aspen = sl.variant == 1;   // the birch wood's own stumps -- see bgLog
    const int half = int(rad) + 4;
    PgGrid g(half, half, H + 3);
    PgPal pal;
    const uint8_t b0 = pal.add(aspen ? kAspenLogW : kBirchLogW), b1 = pal.add(aspen ? kAspenLogC : kBirchLogC);
    const uint8_t blk = pal.add(kLogBlack), rot = pal.add(kRotGrey), heart = pal.add(kHeart);
    g.firstLeaf = uint8_t(pal.c.size() + 1);
    const uint8_t m0 = pal.add(kMoss0);
    const uint32_t hs = pgHash(seed ^ 0x57u);
    for (int y = -half; y <= half; ++y)
        for (int x = -half; x <= half; ++x) {
            const float d = std::sqrt(float(x * x + y * y));
            // the break: jagged, higher on one side (it snapped, it was not sawn)
            const float lip = float(H) * (0.75f + 0.25f * (float(x) / std::max(1.0f, rad))) +
                              (pgHashF(pgHash3(x, y, 0, hs)) - 0.5f) * 4.0f;
            for (int z = 0; z < H + 2; ++z) {
                const float flare = rad + 1.5f * std::exp(-float(z) / 3.0f);
                if (d > flare) continue;
                if (float(z) > lip) continue;
                uint8_t c;
                if (float(z) > lip - 1.5f && d < flare - 1.0f) c = d < rad * 0.5f ? rot : heart;
                else if (d < flare - 1.1f) continue;   // hollow inside: bark and a rim of wood
                else if (birch) c = (pgHash3(x, y, z, hs) % 6u == 0u) ? blk : (z < 3 ? b1 : b0);
                else c = pgNoise3(x * 0.4f, y * 0.4f, z * 0.2f, hs) > 0.55f ? b1 : b0;
                g.put(x, y, z, c);
            }
        }
    // moss creeping up the foot
    for (int k = 0; k < int(rad * 6.0f); ++k) {
        const float a = r.range(0.0f, 2.0f * kPgPi);
        const float fl = rad + 1.5f * std::exp(-1.0f / 3.0f);
        g.putf(PgV3{std::cos(a) * (fl + 0.5f), std::sin(a) * (fl + 0.5f), float(r.irange(1, 3))}, m0);
    }
    return pgFinish(g, pal);
}

// -- THE SIERRA'S DEAD WOOD: Jeffrey, fir and lodgepole down on the granite -------
// Red-brown plated bark on a fresh one (variant 0); on an old one the bark has
// slid off in sheets and the wood under it has weathered silver, checked along
// the grain (variant 1). Dry country: no moss mat -- a few wolf-lichen patches on
// the top (the foliage colour every kind-9 model needs) and a charred scar where
// a ground fire ran along it. Every colour is pinegen's, already in the table.
inline VoxModel bgSierraLog(uint32_t seed, const BgSlot &sl) {
    PgRng r(seed);
    const int L = int(sl.size * 10.0f);
    const float rad = sl.wide * 5.0f;
    const bool silver = sl.variant == 1;
    const int half = L / 2 + 2, hy = int(rad) + 4;
    PgGrid g(half, hy, int(rad * 2.0f) + 4);
    PgPal pal;
    const uint8_t b0 = pal.add(silver ? kPgPaleBark : kPgRedBrown), b1 = pal.add(silver ? kPgChalk : kPgOrange);
    const uint8_t fis = pal.add(kPgFissure), grey = pal.add(kPgGrey), rot = pal.add(kRotGrey), heart = pal.add(kHeart);
    const uint8_t chr = pal.add(kPgChar);
    g.firstLeaf = uint8_t(pal.c.size() + 1);
    const uint8_t lic = pal.add(kPgWolfLichen);
    // bedded deep enough that the thin end still touches: the 30% taper needs it
    const float bow = r.range(-1.0f, 1.0f), sink = rad * 0.34f;
    const float cz = rad - sink;
    const float burnX = r.f() < 0.4f ? r.range(-0.3f, 0.3f) * float(L) : 1e9f;   // a fire scar along one side
    const uint32_t hs = pgHash(seed ^ 0x51E6u);
    for (int x = -L / 2; x <= L / 2; ++x) {
        const float t = float(x + L / 2) / float(L);
        const float rr = rad * (1.0f - 0.3f * t);
        const float yc = bow * std::sin(kPgPi * t);
        const bool jag = t > 0.96f;
        for (int z = 0; z <= int(cz + rr) + 1; ++z)
            for (int y = int(yc - rr) - 1; y <= int(yc + rr) + 1; ++y) {
                const float dy = float(y) - yc, dz = float(z) - cz;
                const float d = std::sqrt(dy * dy + dz * dz);
                if (d > rr + 0.3f) continue;
                if (jag && pgHashF(pgHash3(x, y, z, hs)) < 0.5f) continue;
                const float n = pgNoise3(x * 0.15f, y * 0.35f, z * 0.35f, hs);
                uint8_t c;
                if (d < rr - 1.2f) c = (x == -L / 2 || x == L / 2) ? (d < rr * 0.45f ? rot : heart) : rot;
                else if (std::fabs(float(x) - burnX) < rad * 1.5f && dy < 0.0f && n > 0.35f) c = chr;
                else if (silver)   // checked along the grain: dark lines running with x
                    c = (pgHash3(0, y, z, hs ^ 3u) % 5u == 0u) ? grey : (n > 0.55f ? b1 : b0);
                else   // plates: red-brown with the cinnamon on them, dark fissures between
                    c = pgNoise3(x * 0.35f, y * 0.6f, z * 0.6f, hs ^ 9u) < 0.3f ? fis : (n > 0.6f ? b1 : b0);
                g.put(x, y, z, c);
                if (dz > rr * 0.6f && d > rr - 0.8f && n > 0.72f) g.put(x, y, z + 1, lic);
            }
        if (x > -L / 2 + 4 && x < L / 2 - 4 && r.f() < 0.05f) {   // a limb stub
            const float az = r.range(0.2f, 2.9f);
            const PgV3 p{float(x), yc + std::cos(az) * rr, cz + std::sin(az) * rr};
            pgLine(p, p + PgV3{r.range(-1.0f, 1.0f), std::cos(az) * 4.0f, std::sin(az) * 4.0f},
                   [&](int X, int Y, int Z, float) { g.put(X, Y, Z, grey); });
        }
    }
    g.putf(PgV3{0.0f, 0.0f, cz + rad * (1.0f - 0.15f) + 1.0f}, lic);   // at least the one patch
    return pgFinish(g, pal);
}

// ...and a Sierra stump: a snag's foot, snapped or long since burned down.
inline VoxModel bgSierraStump(uint32_t seed, const BgSlot &sl) {
    PgRng r(seed);
    const int H = int(sl.size * 10.0f);
    const float rad = sl.wide * 5.0f;
    const bool silver = sl.variant == 1;
    const int half = int(rad) + 4;
    PgGrid g(half, half, H + 3);
    PgPal pal;
    const uint8_t b0 = pal.add(silver ? kPgPaleBark : kPgRedBrown), b1 = pal.add(silver ? kPgChalk : kPgOrange);
    const uint8_t fis = pal.add(kPgFissure), rot = pal.add(kRotGrey), heart = pal.add(kHeart), chr = pal.add(kPgChar);
    g.firstLeaf = uint8_t(pal.c.size() + 1);
    const uint8_t lic = pal.add(kPgWolfLichen);
    const uint32_t hs = pgHash(seed ^ 0x5157u);
    const float burnAz = r.range(0.0f, 2.0f * kPgPi);
    for (int y = -half; y <= half; ++y)
        for (int x = -half; x <= half; ++x) {
            const float d = std::sqrt(float(x * x + y * y));
            const float lip = float(H) * (0.7f + 0.3f * (float(x) / std::max(1.0f, rad))) +
                              (pgHashF(pgHash3(x, y, 0, hs)) - 0.5f) * 5.0f;
            const float az = std::atan2(float(y), float(x));
            const bool burnt = std::fabs(std::remainder(az - burnAz, 2.0f * kPgPi)) < 0.8f;
            for (int z = 0; z < H + 2; ++z) {
                const float flare = rad + 2.0f * std::exp(-float(z) / 3.0f);
                if (d > flare) continue;
                if (float(z) > lip) continue;
                uint8_t c;
                if (float(z) > lip - 1.5f && d < flare - 1.0f) c = d < rad * 0.5f ? rot : heart;
                else if (d < flare - 1.1f) continue;
                else if (burnt && float(z) < float(H) * 0.6f) c = chr;
                else c = pgNoise3(x * 0.4f, y * 0.4f, z * 0.2f, hs) < 0.3f ? fis
                       : pgNoise3(x * 0.3f, y * 0.3f, z * 0.3f, hs ^ 5u) > 0.55f ? b1 : b0;
                g.put(x, y, z, c);
            }
        }
    for (int k = 0; k < 4; ++k) {   // lichen on the foot, where it holds on
        const float a = r.range(0.0f, 2.0f * kPgPi);
        const float fl = rad + 2.0f * std::exp(-1.0f / 3.0f);
        g.putf(PgV3{std::cos(a) * (fl + 0.5f), std::sin(a) * (fl + 0.5f), float(r.irange(1, 3))}, lic);
    }
    return pgFinish(g, pal);
}

// -- REINDEER LICHEN and MOSS: low cushions on a thin skin of duff -----------------
inline VoxModel bgCushion(uint32_t seed, const BgSlot &sl) {
    PgRng r(seed);
    const int H = std::max(1, int(sl.size * 10.0f + 0.5f));
    const int half = int(sl.wide * 5.0f) + 1;
    PgGrid g(half, half, H + 2);
    PgPal pal;
    const bool lichen = sl.species == kBgLichen;
    const uint8_t duff = pal.add(kDuff);
    g.firstLeaf = uint8_t(pal.c.size() + 1);
    const uint8_t l0 = pal.add(lichen ? kLichen0 : kMoss0), l1 = pal.add(lichen ? kLichen1 : kMoss1);
    const float R = float(half - 1);
    const uint32_t hs = pgHash(seed ^ 0x11Cu);
    for (int y = -half; y <= half; ++y)
        for (int x = -half; x <= half; ++x) {
            const float d = std::sqrt(float(x * x + y * y)) / std::max(1.0f, R);
            const float n = pgNoise3(x * 0.3f, y * 0.3f, 0.0f, hs);
            if (d > 0.7f + 0.4f * n) continue;
            g.put(x, y, 0, duff);
            // cushions: lumpy mounds, several to a patch
            const int h = int(std::lround(float(H) * (1.0f - d) * (0.5f + n)));
            for (int z = 1; z <= h; ++z) g.put(x, y, z, (pgHash3(x, y, z, hs) & 3u) ? l1 : l0);
        }
    g.put(0, 0, 0, duff);
    return pgFinish(g, pal);
}

inline VoxModel bgGrow(uint32_t seed, int slot) {
    const BgSlot &sl = kBgSlots[size_t(slot)];
    const uint32_t s = pgHash(seed * 31u + 0xB0E0u + uint32_t(slot));
    switch (sl.species) {
        case kBgHazel:
        case kBgMaple:
        case kBgAlder:
        case kBgJuneberry: return bgShrub(s, sl);
        case kBgBlueberry:
        case kBgBunchberry: return bgMat(s, sl);
        case kBgBracken: return bgBracken(s, sl);
        case kBgSarsaparilla:
        case kBgBluebead: return bgForb(s, sl);
        case kBgLog: return bgLog(s, sl);
        case kBgStump: return bgStump(s, sl);
        case kBgSierraLog: return bgSierraLog(s, sl);
        case kBgSierraStump: return bgSierraStump(s, sl);
        default: return bgCushion(s, sl);
    }
}

}  // namespace borealgen

// The forty-one, in slot order (see borealgen::kBgSlots): the Boundary Waters'
// thirty-six, then the Sierra's five logs and stumps.
inline std::vector<VoxModel> generateBorealUnderstory(uint32_t seed) {
    std::vector<VoxModel> out;
    out.reserve(borealgen::kBgCount);
    for (int i = 0; i < borealgen::kBgCount; ++i) out.push_back(borealgen::bgGrow(seed, i));
    return out;
}

}  // namespace v2
