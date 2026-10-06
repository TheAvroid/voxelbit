#pragma once
// ---------------------------------------------------------------------------
// islandfloorgen.h -- SANIBEL ISLAND'S GROUND: the beach, the dune and the
// floor under the palms, grown from a seed in oakfloorgen.h's manner.
//
// (user 2026-10-01: "I want the highest quality trees/shrubs/foilage possible".)
// What grows between the Gulf and the bay on a southwest Florida barrier
// island (the Sanibel-Captiva Conservation Foundation's native plant lists;
// Florida's coastal strand), and what each has to read as at ten centimetres:
//
//   THE UPPER BEACH
//   WRACK LINE      the tide's last reach: dark dried seaweed and sea grass in a
//                   ragged band, white and tan shells (Sanibel's are famous)
//   SEA PURSLANE    Sesuvium portulacastrum: a low succulent mat, green going red
//                   at the tips, small pink star flowers
//   DRIFT           a fallen coconut and a dead frond on the sand; driftwood
//   THE DUNE
//   SEA OATS        Uniola paniculata: the dune's grass -- arching blue-green
//                   blades in a clump, stalks to 1.5-2 m with drooping heads of
//                   flat GOLDEN spikelets
//   RAILROAD VINE   Ipomoea pes-caprae: runners metres long across the sand, two-
//                   lobed leaves, PINK-PURPLE trumpet flowers
//   SPANISH BAYONET Yucca aloifolia: stiff dagger leaves in a rosette on a short
//                   trunk, a spike of white bells
//   SEA OXEYE       Borrichia frutescens: a knee-high silvery shrublet, yellow daisies
//   SEA GRAPE       Coccoloba uvifera as a shrub: a low mound of big round leaves,
//                   red-veined, the odd one red
//   THE INTERIOR
//   SAW PALMETTO    Serenoa repens: THE floor of Florida's coast -- trunks creeping
//                   along the ground, stiff fans on toothed stalks, green or the
//                   blue-silver form, in thickets
//   COONTIE         Zamia integrifolia: a little cycad, stiff dark pinnate leaves
//   THE WET EDGES
//   LEATHER FERN    Acrostichum danaeifolium: a giant fern, 2-3 m, stiff leathery
//                   fronds -- the mangrove fringe's
//   CORDGRASS       Spartina: dense tussocks of tall fine blades at the bay
//
// Species ids 62.. continue oakfloorgen's (the kind-9 set's species are one
// numbering). Everything is walked through but the driftwood.
// ---------------------------------------------------------------------------
#include <algorithm>
#include <array>
#include <cmath>
#include <vector>

#include "world/oakfloorgen.h"

namespace v2 {
namespace islandfloorgen {
using namespace ::v2::pinegen;
using ::v2::oakfloorgen::OfPal;
using ::v2::oakfloorgen::ofMirrorBase;
using ::v2::oakfloorgen::ofStripGround;

enum IfSpecies : int {
    kIfWrack = 62,
    kIfPurslane = 63,
    kIfCoconutDrift = 64,
    kIfDriftwood = 65,
    kIfSeaOats = 66,
    kIfRailroadVine = 67,
    kIfYucca = 68,
    kIfOxeye = 69,
    kIfSeaGrape = 70,
    kIfSawPalmetto = 71,
    kIfCoontie = 72,
    kIfLeatherFern = 73,
    kIfCordgrass = 74,
    kIfBasalt = 75,   // the tropics' shore: lava rock (2026-10-01, Kualoa)
    kIfCoral = 76,    // the reef under the tropics' sea (2026-10-05) -- see ifCoral
    kIfSeaweed = 77,  // limu, sea grass, sea lettuce on the sea bed (2026-10-05) -- ifSeaweed
    kIfSeabed = 78,   // urchins, sea stars, sea cucumbers, shells and rubble -- ifSeabed
};
inline constexpr int kIfFirstSpecies = kIfWrack, kIfLastSpecies = kIfSeabed;
inline bool ifUnderwater(int species) { return species >= kIfCoral && species <= kIfSeabed; }
inline constexpr int kIfSpeciesCount = kIfLastSpecies - kIfFirstSpecies + 1;
inline const char *ifSpeciesName(int s) {
    static const char *const kN[kIfSpeciesCount] = {"wrack line", "sea purslane", "fallen coconut", "driftwood",
                                                    "sea oats", "railroad vine", "Spanish bayonet", "sea oxeye",
                                                    "sea grape", "saw palmetto", "coontie", "leather fern",
                                                    "cordgrass", "basalt", "coral", "seaweed", "sea floor"};
    return s >= kIfFirstSpecies && s <= kIfLastSpecies ? kN[s - kIfFirstSpecies] : "?";
}

struct IfSlot {
    int species;
    float size;   // height (driftwood, wrack, vine: length), metres
    float wide;   // footprint across, metres
    int variant;
};
inline constexpr std::array<IfSlot, 100> kIfSlots{{
    {kIfWrack, 0.1f, 2.5f, 0}, {kIfWrack, 0.12f, 3.5f, 1}, {kIfWrack, 0.1f, 4.5f, 0},
    {kIfPurslane, 0.15f, 1.4f, 0}, {kIfPurslane, 0.2f, 2.2f, 1}, {kIfPurslane, 0.2f, 3.0f, 0},
    {kIfCoconutDrift, 0.3f, 3.0f, 0}, {kIfCoconutDrift, 0.3f, 4.0f, 1},
    {kIfDriftwood, 3.0f, 0.35f, 0}, {kIfDriftwood, 5.0f, 0.5f, 1},
    {kIfSeaOats, 1.2f, 1.0f, 0}, {kIfSeaOats, 1.6f, 1.4f, 1}, {kIfSeaOats, 1.9f, 1.6f, 1}, {kIfSeaOats, 1.4f, 1.8f, 0},
    {kIfRailroadVine, 0.15f, 3.5f, 0}, {kIfRailroadVine, 0.18f, 5.0f, 1}, {kIfRailroadVine, 0.2f, 6.5f, 1},
    {kIfYucca, 1.2f, 1.2f, 0}, {kIfYucca, 2.2f, 1.6f, 1}, {kIfYucca, 3.0f, 1.8f, 1},
    {kIfOxeye, 0.6f, 1.0f, 0}, {kIfOxeye, 0.8f, 1.5f, 1},
    {kIfSeaGrape, 0.9f, 2.0f, 0}, {kIfSeaGrape, 1.4f, 2.8f, 1}, {kIfSeaGrape, 2.0f, 3.6f, 1},
    {kIfSawPalmetto, 0.9f, 2.0f, 0}, {kIfSawPalmetto, 1.3f, 2.8f, 1}, {kIfSawPalmetto, 1.7f, 3.6f, 0},
    {kIfSawPalmetto, 2.0f, 4.4f, 2}, {kIfSawPalmetto, 1.2f, 3.0f, 2},
    {kIfCoontie, 0.5f, 0.9f, 0}, {kIfCoontie, 0.7f, 1.2f, 1},
    {kIfLeatherFern, 1.8f, 2.4f, 0}, {kIfLeatherFern, 2.5f, 3.2f, 1}, {kIfLeatherFern, 3.0f, 3.8f, 1},
    {kIfCordgrass, 0.8f, 1.2f, 0}, {kIfCordgrass, 1.2f, 1.6f, 1}, {kIfCordgrass, 1.5f, 2.0f, 0},
    {kIfPurslane, 0.18f, 1.8f, 1}, {kIfSeaOats, 1.0f, 2.2f, 0},
    // -- BASALT: 40..57 -- cobbles, boulders, column-jointed blocks, tide-pool ledges
    // (size = height, wide = across; variant 0 rounded, 1 angular, 2 ledge)
    {kIfBasalt, 0.25f, 0.35f, 0}, {kIfBasalt, 0.3f, 0.5f, 0}, {kIfBasalt, 0.4f, 0.6f, 1}, {kIfBasalt, 0.5f, 0.8f, 0},
    {kIfBasalt, 0.6f, 0.9f, 1}, {kIfBasalt, 0.7f, 1.2f, 0}, {kIfBasalt, 0.9f, 1.3f, 1}, {kIfBasalt, 1.0f, 1.6f, 0},
    {kIfBasalt, 1.2f, 1.8f, 1}, {kIfBasalt, 1.5f, 2.2f, 0}, {kIfBasalt, 1.8f, 2.4f, 1}, {kIfBasalt, 2.2f, 3.0f, 0},
    {kIfBasalt, 0.5f, 2.8f, 2}, {kIfBasalt, 0.6f, 3.6f, 2}, {kIfBasalt, 0.8f, 4.4f, 2}, {kIfBasalt, 0.4f, 2.0f, 2},
    {kIfBasalt, 2.6f, 3.4f, 1}, {kIfBasalt, 0.35f, 0.45f, 1},
    // -- CORAL: 58..79 -- variant 0 lobe mound, 1 brain, 2 finger, 3 cauliflower,
    // 4 plate, 5 sea fan, 6 tube sponges. The mounds and the branching heads are
    // the reef's bulk, so they have the most slots.
    {kIfCoral, 0.35f, 0.7f, 0}, {kIfCoral, 0.5f, 1.0f, 0}, {kIfCoral, 0.8f, 1.6f, 0}, {kIfCoral, 1.2f, 2.4f, 0},
    {kIfCoral, 0.4f, 0.9f, 1}, {kIfCoral, 0.6f, 1.3f, 1}, {kIfCoral, 0.8f, 1.8f, 1},
    {kIfCoral, 0.5f, 1.0f, 2}, {kIfCoral, 0.7f, 1.6f, 2}, {kIfCoral, 0.9f, 2.2f, 2}, {kIfCoral, 0.6f, 1.2f, 2},
    {kIfCoral, 0.4f, 0.6f, 3}, {kIfCoral, 0.5f, 0.8f, 3}, {kIfCoral, 0.6f, 1.0f, 3}, {kIfCoral, 0.45f, 0.7f, 3},
    {kIfCoral, 0.5f, 1.2f, 4}, {kIfCoral, 0.7f, 1.8f, 4},
    {kIfCoral, 0.8f, 0.9f, 5}, {kIfCoral, 1.3f, 1.4f, 5},
    {kIfCoral, 0.6f, 0.6f, 6}, {kIfCoral, 0.9f, 0.9f, 6}, {kIfCoral, 1.2f, 1.0f, 6},
    // -- SEAWEED: 80..90 -- variant 0 limu (sargassum) strands, 1 sea grass bed,
    // 2 sea lettuce, 3 red limu bush
    {kIfSeaweed, 1.0f, 0.8f, 0}, {kIfSeaweed, 1.5f, 1.0f, 0}, {kIfSeaweed, 2.0f, 1.2f, 0},
    {kIfSeaweed, 0.35f, 1.8f, 1}, {kIfSeaweed, 0.45f, 2.6f, 1}, {kIfSeaweed, 0.3f, 3.4f, 1},
    {kIfSeaweed, 0.25f, 0.9f, 2}, {kIfSeaweed, 0.3f, 1.3f, 2},
    {kIfSeaweed, 0.4f, 0.6f, 3}, {kIfSeaweed, 0.6f, 0.9f, 3}, {kIfSeaweed, 0.5f, 0.7f, 3},
    // -- SEA FLOOR: 91..99 -- variant 0 sea urchins, 1 sea stars, 2 sea cucumber,
    // 3 shells and coral rubble
    {kIfSeabed, 0.25f, 0.8f, 0}, {kIfSeabed, 0.3f, 1.2f, 0},
    {kIfSeabed, 0.1f, 0.9f, 1}, {kIfSeabed, 0.1f, 1.4f, 1},
    {kIfSeabed, 0.2f, 0.7f, 2}, {kIfSeabed, 0.2f, 1.0f, 2},
    {kIfSeabed, 0.15f, 1.2f, 3}, {kIfSeabed, 0.2f, 2.0f, 3}, {kIfSeabed, 0.15f, 2.8f, 3},
}};
inline constexpr int kIfCount = int(kIfSlots.size());
inline int ifSpeciesOf(int slot) { return slot >= 0 && slot < kIfCount ? kIfSlots[size_t(slot)].species : kIfSeaOats; }
inline bool ifSolid(int species) { return species == kIfDriftwood || species == kIfBasalt; }

// -- colours ---------------------------------------------------------------------------
inline constexpr PgCol kIfSandWet{196, 178, 140}, kIfDryWeed{58, 46, 36}, kIfWeed2{86, 70, 48}, kIfShell0{236, 226, 210},
                       kIfShell1{212, 176, 140}, kIfShell2{178, 120, 96};
inline constexpr PgCol kIfPur0{64, 124, 50}, kIfPur1{86, 140, 56}, kIfPurTip{168, 70, 62}, kIfPurFlower{232, 140, 196};
inline constexpr PgCol kIfNutHusk{140, 104, 66}, kIfNutHusk2{112, 82, 54}, kIfFrondDead{176, 150, 104}, kIfFrondDead2{150, 124, 86};
inline constexpr PgCol kIfDrift0{186, 176, 162}, kIfDrift1{160, 150, 140}, kIfDrift2{130, 120, 114};
inline constexpr PgCol kIfOat0{108, 140, 104}, kIfOat1{126, 156, 116}, kIfOatStalk{176, 156, 108}, kIfOatHead{204, 168, 92},
                       kIfOatHead2{184, 146, 78};
inline constexpr PgCol kIfVine0{56, 116, 46}, kIfVine1{74, 134, 54}, kIfVineStem{110, 86, 74}, kIfVineFlower{188, 84, 168},
                       kIfVineThroat{120, 40, 110};
inline constexpr PgCol kIfYuc0{62, 102, 54}, kIfYuc1{80, 118, 64}, kIfYucTrunk{122, 104, 84}, kIfYucDead{164, 140, 100},
                       kIfYucBell{240, 230, 226};
inline constexpr PgCol kIfOx0{120, 146, 116}, kIfOx1{142, 164, 134}, kIfOxStem{118, 108, 92}, kIfOxDaisy{236, 196, 52};
inline constexpr PgCol kIfSg0{66, 116, 48}, kIfSg1{90, 138, 58}, kIfSgVein{170, 62, 52}, kIfSgStem{140, 130, 118},
                       kIfSgRed{176, 72, 52};
inline constexpr PgCol kIfSp0{68, 108, 58}, kIfSp1{86, 124, 70}, kIfSpBlue0{96, 130, 118}, kIfSpBlue1{120, 150, 140},
                       kIfSpTrunk{110, 90, 70}, kIfSpStalk{122, 134, 98};
inline constexpr PgCol kIfCoo0{40, 78, 38}, kIfCoo1{56, 94, 46}, kIfCooCone{150, 92, 60};
inline constexpr PgCol kIfLf0{58, 96, 46}, kIfLf1{76, 112, 52}, kIfLfStipe{112, 92, 70}, kIfLfFertile{150, 96, 56};
inline constexpr PgCol kIfCord0{100, 134, 66}, kIfCord1{124, 152, 78}, kIfCordBase{132, 116, 84};

// ============================================================================
// THE WRACK LINE: a ragged band of dried weed with shells through it
// ============================================================================
inline VoxModel ifWrack(uint32_t seed, const IfSlot &sl) {
    PgRng r(seed);
    const int half = int(sl.wide * 5.0f) + 2;
    PgGrid g(half, 6, 4);
    OfPal P(g);
    const uint8_t weed = P.wood(kIfDryWeed), weed2 = P.wood(kIfWeed2), sand = P.wood(kIfSandWet);
    const uint8_t s0 = P.wood(kIfShell0), s1 = P.wood(kIfShell1), s2 = P.wood(kIfShell2);
    P.leaves();
    for (int x = -half + 1; x <= half - 1; ++x) {
        const float e = 1.0f - std::fabs(float(x)) / float(half);
        const int w = std::max(1, int(4.0f * e * (0.6f + 0.4f * std::sin(float(x) * 0.7f + r.range(0, 6)))));
        const int y0 = int(2.0f * std::sin(float(x) * 0.18f + float(sl.variant)));
        for (int y = y0 - w / 2; y <= y0 + w / 2; ++y) {
            if (r.f() < 0.25f) continue;
            g.put(x, y, 0, r.f() < 0.55f ? weed : weed2);
            if (r.f() < 0.3f) g.put(x, y, 1, r.f() < 0.5f ? weed : weed2);
        }
        if (r.f() < 0.22f) g.put(x, y0 + r.irange(-3, 3), 0, r.f() < 0.5f ? s0 : (r.f() < 0.6f ? s1 : s2));
    }
    g.put(0, 0, 0, sand);
    ofMirrorBase(g, sand);
    return pgFinish(g, P.pal);
}

// ============================================================================
// SEA PURSLANE: a low succulent mat of radiating stems, red-tipped, pink stars
// ============================================================================
inline VoxModel ifPurslane(uint32_t seed, const IfSlot &sl) {
    PgRng r(seed);
    const int half = int(sl.wide * 5.0f) + 2;
    PgGrid g(half, half, 4);
    OfPal P(g);
    const uint8_t root = P.wood(kIfNutHusk2);
    P.leaves();
    const uint8_t l0 = P.leaf(kIfPur0), l1 = P.leaf(kIfPur1);
    const uint8_t tip = P.acc(kIfPurTip), fl = P.acc(kIfPurFlower);
    g.put(0, 0, 0, root);
    const int ns = r.irange(9, 14);
    for (int k = 0; k < ns; ++k) {
        float a = r.range(0.0f, 2.0f * kPgPi);
        PgV3 p{0, 0, 1};
        const float len = float(half - 1) * r.range(0.6f, 1.0f);
        for (float s = 0; s < len; s += 1.0f) {
            a += r.range(-0.25f, 0.25f);
            p = p + PgV3{std::cos(a), std::sin(a), 0.0f};
            const bool end = s > len - 2.5f;
            g.putf(p, end ? tip : (r.f() < 0.5f ? l0 : l1));
            if (r.f() < 0.45f) g.putf(p + PgV3{-std::sin(a), std::cos(a), 0.0f} * (r.f() < 0.5f ? 1.0f : -1.0f), r.f() < 0.5f ? l0 : l1);
            if (sl.variant == 1 && r.f() < 0.06f) g.putf(p + PgV3{0, 0, 1}, fl);
        }
    }
    ofStripGround(g);
    ofMirrorBase(g, root);
    return pgFinish(g, P.pal);
}

// ============================================================================
// A FALLEN COCONUT AND A DEAD FROND ON THE SAND; DRIFTWOOD
// ============================================================================
inline VoxModel ifDrift(uint32_t seed, const IfSlot &sl) {
    PgRng r(seed);
    const bool log = sl.species == kIfDriftwood;
    const int half = int((log ? sl.size : sl.wide) * 5.0f) + 3;
    PgGrid g(half, half, log ? int(sl.wide * 10.0f) + 4 : 6);
    OfPal P(g);
    if (log) {
        const uint8_t d0 = P.wood(kIfDrift0), d1 = P.wood(kIfDrift1), d2 = P.wood(kIfDrift2);
        P.leaves();
        const float rr = sl.wide * 5.0f, L = sl.size * 5.0f;
        const float a = r.range(0.0f, kPgPi);
        const PgV3 d{std::cos(a), std::sin(a), 0.0f};
        // silvered, the grain running along it, a root mass at one end
        for (float s = -L; s <= L; s += 0.5f) {
            const float rad = rr * (s > L * 0.7f ? 1.0f + (s - L * 0.7f) / (L * 0.3f) * 0.8f : 1.0f);
            for (float u = -rad; u <= rad; u += 1.0f)
                for (float v = 0; v <= rad * 1.8f; v += 1.0f) {
                    // resting on the sand, a little sunk into it, so its foot is the ground row
                    const float yy = u, zz = v;
                    if (yy * yy + (zz - rad + 0.6f) * (zz - rad + 0.6f) > rad * rad + 0.5f) continue;
                    const PgV3 p = d * s + PgV3{-d.y * yy, d.x * yy, zz};
                    const float n = pgHashF(pgHash(uint32_t(int(s * 2)) * 0x9E37u ^ uint32_t(int(u * 7 + 31))));
                    g.putf(p, n < 0.5f ? d0 : n < 0.8f ? d1 : d2);
                }
        }
        return pgFinish(g, P.pal);
    }
    const uint8_t h0 = P.wood(kIfNutHusk), h1 = P.wood(kIfNutHusk2), f0 = P.wood(kIfFrondDead), f1 = P.wood(kIfFrondDead2);
    P.leaves();
    // the frond: a curved rachis on the sand, leaflets in a comb either side, curled
    const float a = r.range(0.0f, 2.0f * kPgPi);
    PgV3 dir{std::cos(a), std::sin(a), 0.0f};
    PgV3 p = dir * (-float(half - 2));
    for (int s = 0; s < 2 * (half - 2); ++s) {
        g.putf(p, f1);
        if (s > 3 && (s & 1)) {
            const PgV3 side{-dir.y, dir.x, 0.0f};
            const int ll = int(std::min(5.0f, 1.0f + float(s) * 0.25f));
            for (int k = 1; k <= ll; ++k) {
                g.putf(p + side * float(k) + dir * (float(k) * 0.3f) + PgV3{0, 0, k > ll - 1 ? 1.0f : 0.0f}, f0);
                g.putf(p - side * float(k) + dir * (float(k) * 0.3f) + PgV3{0, 0, k > ll - 1 ? 1.0f : 0.0f}, f0);
            }
        }
        dir = pgNorm(dir + PgV3{-dir.y, dir.x, 0.0f} * 0.04f);
        p = p + dir;
    }
    // the nut (or two), husk on, beside it
    const int nn = sl.variant ? 2 : 1;
    for (int k = 0; k < nn; ++k) {
        const PgV3 c{r.range(-3.0f, 3.0f), r.range(-3.0f, 3.0f), 1.0f};
        for (int z = 0; z <= 2; ++z)
            for (int y = -1; y <= 1; ++y)
                for (int x = -1; x <= 1; ++x)
                    if (x * x + y * y + (z - 1) * (z - 1) <= 2) g.put(int(c.x) + x, int(c.y) + y, z, (x + y + z) & 1 ? h0 : h1);
    }
    ofMirrorBase(g, f1);
    return pgFinish(g, P.pal);
}

// ============================================================================
// BASALT: the windward shore's lava rock (2026-10-01, Kualoa: "I want to see
// procedurally generated rocks on the shore", with a photograph of a tide pool
// in dark pitted lava). Oahu's shore rock is old Ko'olau basalt: near-black
// to dark brown-grey, VESICULAR (pitted with gas holes), breaking along joints
// into blocky facets; worn round where the surf works it; a SALT crust white on
// the tops, and at the foot, where the tide reaches, a band of yellow-orange
// and green algae. Three shapes: 0 a rounded boulder or cobble, 1 an angular
// column-jointed block, 2 a low tide-pool LEDGE, wide and flat-topped, pocked
// with basins.
// ============================================================================
inline float ifNoise3(float x, float y, float z, uint32_t seed) {   // value noise, -1..1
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

inline VoxModel ifBasalt(uint32_t seed, const IfSlot &sl) {
    PgRng r(seed);
    const int v = sl.variant;
    const float Rx = sl.wide * 5.0f * r.range(0.85f, 1.1f), Ry = sl.wide * 5.0f * r.range(0.65f, 1.0f);
    const float Rz = sl.size * 10.0f;
    const int half = int(std::max(Rx, Ry)) + 3;
    PgGrid g(half, half, int(Rz) + 3);
    OfPal P(g);
    const uint8_t b0 = P.wood(PgCol{48, 42, 40}), b1 = P.wood(PgCol{62, 55, 52}), b2 = P.wood(PgCol{78, 70, 66});
    const uint8_t b3 = P.wood(PgCol{36, 31, 30}), wea = P.wood(PgCol{96, 84, 74}), salt = P.wood(PgCol{214, 204, 190});
    const uint8_t algaeO = P.wood(PgCol{182, 140, 64}), algaeO2 = P.wood(PgCol{150, 112, 52});
    P.leaves();
    const uint8_t algaeG = P.leaf(PgCol{64, 96, 52});
    const float ang = r.range(0.0f, kPgPi);
    const float ca = std::cos(ang), sa = std::sin(ang);
    // the joint planes of a blocky stone: a few cuts at random normals
    struct Cut { PgV3 n; float d; };
    std::vector<Cut> cuts;
    const int nc = v == 1 ? r.irange(5, 8) : v == 2 ? r.irange(2, 4) : r.irange(0, 2);
    for (int k = 0; k < nc; ++k) {
        const float th = r.range(0.0f, 2.0f * kPgPi), el = v == 1 ? r.range(-0.2f, 0.9f) : r.range(0.3f, 1.2f);
        cuts.push_back({PgV3{std::cos(th) * std::cos(el), std::sin(th) * std::cos(el), std::sin(el)}, r.range(0.62f, 0.9f)});
    }
    // how much of the stone's vertical extent is under the sand: the visible
    // height is Rz, so the vertical semi-axis A and centre cz put the top at Rz
    const float sink = v == 2 ? 0.45f : 0.25f;
    const float A = Rz / (2.0f - 2.0f * sink), cz = A * (1.0f - 2.0f * sink);
    const uint32_t ns = seed ^ 0xBA5A17u;
    const int Z = int(Rz) + 2;
    std::vector<uint8_t> solid(size_t(2 * half + 1) * size_t(2 * half + 1) * size_t(Z + 1), 0);
    auto at = [&](int x, int y, int z) -> uint8_t & { return solid[(size_t(z) * size_t(2 * half + 1) + size_t(y + half)) * size_t(2 * half + 1) + size_t(x + half)]; };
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
                d += 0.16f * ifNoise3(float(x) * sc, float(y) * sc, float(z) * sc, ns) +
                     0.06f * ifNoise3(float(x) * sc * 3.0f, float(y) * sc * 3.0f, float(z) * sc * 3.0f, ns ^ 77u);
                for (const Cut &c : cuts) d = std::max(d, (lx * c.n.x + ly * c.n.y + lz * c.n.z) / c.d);
                if (d <= 1.0f) at(x, y, z) = 1;
            }
    // the ledge's basins: shallow round pockets in its top
    if (v == 2) {
        const int nb = r.irange(2, 5);
        for (int k = 0; k < nb; ++k) {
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
                const bool open = z == Z || x == -half || x == half || y == -half || y == half || !at(x + 1, y, z) || !at(x - 1, y, z) ||
                                  !at(x, y + 1, z) || !at(x, y - 1, z) || (z < Z && !at(x, y, z + 1));
                const uint32_t hh = pgHash(uint32_t(x + 1000) * 0x9E3779B1u ^ uint32_t(y + 1000) * 0x85EBCA6Bu ^ uint32_t(z) * 0xC2B2AE35u ^ seed);
                const float u = pgHashF(hh);
                // VESICLES: a surface voxel left out here and there -- the pits
                if (open && z > 0 && u < 0.10f && z < Z - 1) continue;
                const float hz = float(z) / float(std::max(1, Z));
                uint8_t col;
                const float n = ifNoise3(float(x) * 0.25f, float(y) * 0.25f, float(z) * 0.25f, ns ^ 5u);
                if (open && !(z < Z && at(x, y, z + 1)) && u > 0.86f) col = salt;                 // salt on a top
                else if (hz < 0.28f && open && u < 0.30f) col = u < 0.12f ? algaeO : u < 0.22f ? algaeO2 : algaeG;   // the tide line
                else if (n > 0.35f) col = wea;                                                       // a weathered brown patch
                else col = u < 0.25f ? b3 : u < 0.55f ? b0 : u < 0.85f ? b1 : b2;
                g.put(x, y, z, col);
            }
    return pgFinish(g, P.pal);
}

// ============================================================================
// SEA OATS: a clump of arching blades; stalks with drooping golden heads
// ============================================================================
inline VoxModel ifSeaOats(uint32_t seed, const IfSlot &sl) {
    PgRng r(seed);
    const int H = std::max(6, int(sl.size * 10.0f));
    const int half = int(sl.wide * 5.0f) + 2;
    PgGrid g(half, half, H + 3);
    OfPal P(g);
    const uint8_t base = P.wood(kIfOatStalk), stalk = P.wood(kIfOatStalk);
    P.leaves();
    const uint8_t b0 = P.leaf(kIfOat0), b1 = P.leaf(kIfOat1);
    const uint8_t head = P.acc(kIfOatHead), head2 = P.acc(kIfOatHead2);
    g.put(0, 0, 0, base);
    const int clumps = 1 + int(sl.wide > 1.5f) + int(sl.wide > 2.0f);
    for (int c = 0; c < clumps; ++c) {
        const PgV3 o = c == 0 ? PgV3{} : PgV3{r.range(-sl.wide * 3, sl.wide * 3), r.range(-sl.wide * 3, sl.wide * 3), 0.0f};
        // the blades: long, narrow, arching out and over -- the fountain the
        // clump is, most of its volume
        const int nb = r.irange(18, 26);
        for (int k = 0; k < nb; ++k) {
            const float a = r.range(0.0f, 2.0f * kPgPi);
            const PgV3 d{std::cos(a), std::sin(a), 0.0f};
            const float h = float(H) * r.range(0.45f, 0.75f), reach = h * r.range(0.5f, 0.9f);
            const PgV3 A = o + PgV3{0, 0, 1}, C = o + d * (reach * 0.25f) + PgV3{0, 0, h}, B = o + d * reach + PgV3{0, 0, h * 0.35f};
            PgV3 prev = A;
            for (int i = 1; i <= 12; ++i) {
                const PgV3 p = pgBez(A, C, B, float(i) / 12.0f);
                pgLine(prev, p, [&](int x, int y, int z, float) { g.put(x, y, z, i < 7 ? b0 : b1); });
                prev = p;
            }
        }
        // the stalks: thin, rising well above the blades, each ending in a LOOSE
        // panicle -- short side branches, each with one flat spikelet, the whole
        // head nodding to one side
        const int ns = r.irange(2, 3) + sl.variant;
        for (int k = 0; k < ns; ++k) {
            const float a = r.range(0.0f, 2.0f * kPgPi);
            const PgV3 lean{std::cos(a), std::sin(a), 0.0f};
            const float h = float(H) * r.range(0.85f, 1.0f);
            const PgV3 top = o + lean * r.range(0.5f, 1.5f) + PgV3{0, 0, h};
            pgLine(o + PgV3{0, 0, 1}, top, [&](int x, int y, int z, float) { g.put(x, y, z, stalk); });
            // the nod: the head hangs off the top toward `lean`
            const PgV3 tip = top + lean * 2.0f + PgV3{0, 0, -1.0f};
            pgLine(top, tip, [&](int x, int y, int z, float) { g.put(x, y, z, stalk); });
            for (int s2 = 0; s2 < 5; ++s2) {
                const PgV3 at = top + (tip - top) * (float(s2) / 5.0f) - PgV3{0, 0, float(s2) * 0.6f};
                const float ba = a + (s2 & 1 ? 1.4f : -1.4f);
                const PgV3 sp = at + PgV3{std::cos(ba), std::sin(ba), -0.6f};
                g.putf(sp, (s2 & 1) ? head : head2);
                if (s2 > 1) g.putf(sp + PgV3{0, 0, -1}, head2);
            }
        }
    }
    ofStripGround(g);
    ofMirrorBase(g, base);
    return pgFinish(g, P.pal);
}

// ============================================================================
// RAILROAD VINE: runners across the sand, two-lobed leaves, pink trumpets
// ============================================================================
inline VoxModel ifRailroadVine(uint32_t seed, const IfSlot &sl) {
    PgRng r(seed);
    const int half = int(sl.wide * 5.0f) + 2;
    PgGrid g(half, half, 4);
    OfPal P(g);
    const uint8_t stem = P.wood(kIfVineStem);
    P.leaves();
    const uint8_t l0 = P.leaf(kIfVine0), l1 = P.leaf(kIfVine1);
    const uint8_t fl = P.acc(kIfVineFlower), th = P.acc(kIfVineThroat);
    g.put(0, 0, 0, stem);
    const int nr = r.irange(3, 6);
    for (int k = 0; k < nr; ++k) {
        float a = r.range(0.0f, 2.0f * kPgPi);
        PgV3 p{0, 0, 0};
        const float len = float(half - 2) * r.range(0.7f, 1.0f);
        for (float s = 0; s < len; s += 1.0f) {
            a += r.range(-0.18f, 0.18f);
            p = p + PgV3{std::cos(a), std::sin(a), 0.0f};
            g.putf(p, stem);
            // a leaf every few: two lobes, held up on a stalk
            if (int(s) % 3 == 1) {
                const PgV3 side{-std::sin(a), std::cos(a), 0.0f};
                const float sg = (int(s) / 3) & 1 ? 1.0f : -1.0f;
                const PgV3 lp = p + side * (sg * 1.5f) + PgV3{0, 0, 1};
                g.putf(lp, l0);
                g.putf(lp + side * sg, l1);
                g.putf(lp + PgV3{std::cos(a), std::sin(a), 0.0f}, l1);
                g.putf(lp - PgV3{std::cos(a), std::sin(a), 0.0f}, l0);
            }
            // the flowers: pink-purple trumpets, the throat dark
            if (r.f() < 0.07f) {
                const PgV3 fp = p + PgV3{0, 0, 1};
                g.putf(fp, th);
                g.putf(fp + PgV3{1, 0, 0}, fl), g.putf(fp + PgV3{-1, 0, 0}, fl);
                g.putf(fp + PgV3{0, 1, 0}, fl), g.putf(fp + PgV3{0, -1, 0}, fl);
                g.putf(fp + PgV3{0, 0, 1}, fl);
            }
        }
    }
    ofStripGround(g);
    ofMirrorBase(g, stem);
    return pgFinish(g, P.pal);
}

// ============================================================================
// SPANISH BAYONET: dagger leaves in a rosette on a short trunk, white bells
// ============================================================================
inline VoxModel ifYucca(uint32_t seed, const IfSlot &sl) {
    PgRng r(seed);
    const int H = std::max(8, int(sl.size * 10.0f));
    const int half = int(sl.wide * 5.0f) + 2;
    PgGrid g(half, half, H + 10);
    OfPal P(g);
    const uint8_t trunk = P.wood(kIfYucTrunk), dead = P.wood(kIfYucDead);
    P.leaves();
    const uint8_t l0 = P.leaf(kIfYuc0), l1 = P.leaf(kIfYuc1);
    const uint8_t bell = P.acc(kIfYucBell);
    const int stems = sl.variant ? 2 : 1;
    for (int st = 0; st < stems; ++st) {
        const float a0 = r.range(0.0f, 2.0f * kPgPi);
        const float th = float(H) * (st ? r.range(0.35f, 0.55f) : r.range(0.45f, 0.65f));
        const PgV3 top{std::cos(a0) * (st ? 3.0f : 1.0f), std::sin(a0) * (st ? 3.0f : 1.0f), th};
        pgLine(PgV3{0, 0, 0}, top, [&](int x, int y, int z, float) {
            g.put(x, y, z, trunk);
            g.put(x + 1, y, z, trunk);
        });
        // the old leaves hang dead down the trunk
        for (int k = 0; k < 10; ++k) {
            const float a = r.range(0.0f, 2.0f * kPgPi);
            const float z = th * r.range(0.4f, 0.95f);
            const PgV3 b = PgV3{top.x * z / th, top.y * z / th, z};
            pgLine(b, b + PgV3{std::cos(a) * 2.0f, std::sin(a) * 2.0f, -4.0f}, [&](int x, int y, int zz, float) { g.put(x, y, zz, dead); });
        }
        // the rosette: stiff straight daggers out in every direction from the top
        const int nl = r.irange(26, 36);
        for (int k = 0; k < nl; ++k) {
            const float a = r.range(0.0f, 2.0f * kPgPi), el = r.range(-0.4f, 1.3f);
            const PgV3 d{std::cos(a) * std::cos(el), std::sin(a) * std::cos(el), std::sin(el)};
            const float L = float(half - 2) * r.range(0.55f, 0.85f);
            pgLine(top, top + d * L, [&](int x, int y, int z, float t) { g.put(x, y, z, t < 0.6f ? l0 : l1); });
        }
        // the flower spike: white bells crowded up a stalk
        if (st == 0) {
            const PgV3 s0 = top + PgV3{0, 0, 1}, s1 = top + PgV3{0, 0, 9};
            pgLine(s0, s1, [&](int x, int y, int z, float) { g.put(x, y, z, trunk); });
            for (int k = 0; k < 18; ++k) {
                const float z = r.range(3.0f, 9.0f), a = r.range(0.0f, 2.0f * kPgPi);
                g.putf(top + PgV3{std::cos(a) * 1.2f, std::sin(a) * 1.2f, z}, bell);
            }
        }
    }
    ofStripGround(g);
    ofMirrorBase(g, trunk);
    return pgFinish(g, P.pal);
}

// ============================================================================
// SEA OXEYE: a silvery shrublet of upright stems, yellow daisies on top
// ============================================================================
inline VoxModel ifOxeye(uint32_t seed, const IfSlot &sl) {
    PgRng r(seed);
    const int H = std::max(5, int(sl.size * 10.0f));
    const int half = int(sl.wide * 5.0f) + 2;
    PgGrid g(half, half, H + 3);
    OfPal P(g);
    const uint8_t stem = P.wood(kIfOxStem);
    P.leaves();
    const uint8_t l0 = P.leaf(kIfOx0), l1 = P.leaf(kIfOx1);
    const uint8_t daisy = P.acc(kIfOxDaisy);
    const int ns = r.irange(14, 22);
    for (int k = 0; k < ns; ++k) {
        const PgV3 b{r.range(-float(half - 3), float(half - 3)), r.range(-float(half - 3), float(half - 3)), 0.0f};
        if (b.x * b.x + b.y * b.y > float((half - 3) * (half - 3))) continue;
        const float h = float(H) * r.range(0.6f, 1.0f);
        const PgV3 t = b + PgV3{r.range(-1, 1), r.range(-1, 1), h};
        pgLine(b, t, [&](int x, int y, int z, float) { g.put(x, y, z, stem); });
        // opposite fleshy leaves up the stem, silvery grey-green
        for (float z = 2; z < h; z += 1.5f) {
            const PgV3 p = b + (t - b) * (z / h);
            const float a = r.range(0.0f, kPgPi);
            g.putf(p + PgV3{std::cos(a), std::sin(a), 0}, z < h * 0.6f ? l0 : l1);
            g.putf(p - PgV3{std::cos(a), std::sin(a), 0}, z < h * 0.6f ? l0 : l1);
        }
        if (r.f() < 0.6f) {
            g.putf(t + PgV3{0, 0, 1}, daisy);
            g.putf(t + PgV3{1, 0, 1}, daisy), g.putf(t + PgV3{-1, 0, 1}, daisy);
            g.putf(t + PgV3{0, 1, 1}, daisy), g.putf(t + PgV3{0, -1, 1}, daisy);
        }
    }
    g.put(0, 0, 0, stem);
    ofStripGround(g);
    ofMirrorBase(g, stem);
    return pgFinish(g, P.pal);
}

// ============================================================================
// SEA GRAPE, THE SHRUB: a low mound of crooked stems carrying BIG ROUND leaves
// (20-25 cm -- a 2-3 voxel disc each), red-veined, the odd one turning red
// ============================================================================
inline VoxModel ifSeaGrape(uint32_t seed, const IfSlot &sl) {
    PgRng r(seed);
    const int H = std::max(6, int(sl.size * 10.0f));
    const int half = int(sl.wide * 5.0f) + 2;
    PgGrid g(half, half, H + 3);
    OfPal P(g);
    const uint8_t stem = P.wood(kIfSgStem);
    P.leaves();
    const uint8_t l0 = P.leaf(kIfSg0), l1 = P.leaf(kIfSg1);
    const uint8_t vein = P.acc(kIfSgVein), red = P.acc(kIfSgRed);
    const int ns = r.irange(5, 9);
    for (int k = 0; k < ns; ++k) {
        const float a = r.range(0.0f, 2.0f * kPgPi);
        const PgV3 d{std::cos(a), std::sin(a), 0.0f};
        const float reach = float(half - 3) * r.range(0.5f, 0.95f), h = float(H) * r.range(0.5f, 0.85f);
        const PgV3 A{0, 0, 0}, C = d * (reach * 0.3f) + PgV3{0, 0, h * 0.9f}, B = d * reach + PgV3{0, 0, h * 0.6f};
        PgV3 prev = A;
        for (int i = 1; i <= 12; ++i) {
            const float t = float(i) / 12.0f;
            const PgV3 p = pgBez(A, C, B, t) + PgV3{r.range(-0.4f, 0.4f), r.range(-0.4f, 0.4f), 0};
            pgLine(prev, p, [&](int x, int y, int z, float) { g.put(x, y, z, stem); });
            prev = p;
            if (t < 0.35f) continue;
            // a leaf: a round flat disc on a short stalk, tilted, its midrib red
            for (int q = 0; q < 2; ++q) {
                const float la = r.range(0.0f, 2.0f * kPgPi);
                const PgV3 lc = p + PgV3{std::cos(la) * 2.0f, std::sin(la) * 2.0f, r.range(0.0f, 1.5f)};
                const bool turned = r.f() < 0.05f;
                const float tilt = r.range(-0.5f, 0.5f);
                for (int dy = -1; dy <= 1; ++dy)
                    for (int dx = -1; dx <= 1; ++dx) {
                        if (dx * dx + dy * dy > 2) continue;
                        const PgV3 lp = lc + PgV3{float(dx), float(dy), float(dx) * tilt};
                        g.putf(lp, turned ? red : (dx == 0 && dy == 0 ? vein : ((dx + dy) & 1 ? l0 : l1)));
                    }
            }
        }
    }
    ofStripGround(g);
    ofMirrorBase(g, stem);
    return pgFinish(g, P.pal);
}

// ============================================================================
// SAW PALMETTO: trunks creeping along the ground, fans on toothed stalks
// ============================================================================
inline VoxModel ifSawPalmetto(uint32_t seed, const IfSlot &sl) {
    PgRng r(seed);
    const int H = std::max(6, int(sl.size * 10.0f));
    const int half = int(sl.wide * 5.0f) + 2;
    PgGrid g(half, half, H + 3);
    OfPal P(g);
    const uint8_t trunk = P.wood(kIfSpTrunk);
    P.leaves();
    const bool blue = sl.variant == 2;   // the blue-silver coastal form
    const uint8_t l0 = P.leaf(blue ? kIfSpBlue0 : kIfSp0), l1 = P.leaf(blue ? kIfSpBlue1 : kIfSp1);
    const uint8_t stalk = P.leaf(kIfSpStalk);
    // the creeping trunks: two to four, along the ground, turning up at the tip
    const int nt = r.irange(2, 4);
    for (int t = 0; t < nt; ++t) {
        const float a = r.range(0.0f, 2.0f * kPgPi);
        const PgV3 d{std::cos(a), std::sin(a), 0.0f};
        const float L = float(half) * r.range(0.25f, 0.5f);
        const PgV3 tip = d * L + PgV3{0, 0, 2.0f};
        pgLine(PgV3{0, 0, 0}, d * (L * 0.8f), [&](int x, int y, int z, float) { g.put(x, y, z, trunk); g.put(x, y, z + 1, trunk); });
        pgLine(d * (L * 0.8f), tip, [&](int x, int y, int z, float) { g.put(x, y, z, trunk); });
        // the fans: on stalks rising out of the crown in a fountain
        const int nf = r.irange(6, 10);
        for (int k = 0; k < nf; ++k) {
            const float fa = r.range(0.0f, 2.0f * kPgPi), el = r.range(0.5f, 1.35f);
            const PgV3 fd{std::cos(fa) * std::cos(el), std::sin(fa) * std::cos(el), std::sin(el)};
            const float sl2 = float(H) * r.range(0.4f, 0.65f);
            const PgV3 hast = tip + fd * sl2;
            pgLine(tip, hast, [&](int x, int y, int z, float) { g.put(x, y, z, stalk); });
            // the fan: 14-20 stiff segments over ~250 degrees around the stalk's line
            const float R = float(H) * r.range(0.32f, 0.45f);
            PgV3 side = pgNorm(PgV3{-fd.y, fd.x, 0.0f});
            const int segs = r.irange(14, 20);
            for (int s = 0; s <= segs; ++s) {
                const float ph = (float(s) / float(segs) - 0.5f) * 4.3f;
                PgV3 rd = pgNorm(fd * std::cos(ph) + side * std::sin(ph));
                const float len = R * r.range(0.85f, 1.0f);
                PgV3 p = hast;
                for (float q = 0; q < len; q += 1.0f) {
                    if (q > len * 0.6f) rd = pgNorm(rd + PgV3{0, 0, -0.1f});
                    p = p + rd;
                    g.putf(p, q < len * 0.5f ? l0 : l1);
                }
            }
        }
    }
    ofStripGround(g);
    ofMirrorBase(g, trunk);
    return pgFinish(g, P.pal);
}

// ============================================================================
// COONTIE: a little cycad, stiff dark pinnate leaves, a rusty cone in the middle
// ============================================================================
inline VoxModel ifCoontie(uint32_t seed, const IfSlot &sl) {
    PgRng r(seed);
    const int H = std::max(4, int(sl.size * 10.0f));
    const int half = int(sl.wide * 5.0f) + 2;
    PgGrid g(half, half, H + 3);
    OfPal P(g);
    const uint8_t base = P.wood(kIfSpTrunk);
    P.leaves();
    const uint8_t l0 = P.leaf(kIfCoo0), l1 = P.leaf(kIfCoo1);
    const uint8_t cone = P.acc(kIfCooCone);
    g.put(0, 0, 0, base);
    g.put(0, 0, 1, cone), g.put(0, 0, 2, cone);
    const int nl = r.irange(6, 10);
    for (int k = 0; k < nl; ++k) {
        const float a = 2.0f * kPgPi * float(k) / float(nl) + r.range(-0.2f, 0.2f);
        const PgV3 d{std::cos(a), std::sin(a), 0.0f};
        const float reach = float(half - 2) * r.range(0.7f, 1.0f);
        const PgV3 A{0, 0, 1}, C = d * (reach * 0.3f) + PgV3{0, 0, float(H) * 0.95f}, B = d * reach + PgV3{0, 0, float(H) * 0.5f};
        for (int i = 1; i <= 10; ++i) {
            const float t = float(i) / 10.0f;
            const PgV3 p = pgBez(A, C, B, t), tg = pgBezTan(A, C, B, t);
            g.putf(p, l0);
            if (t > 0.25f) {
                const PgV3 side = pgNorm(PgV3{-tg.y, tg.x, 0.0f});
                g.putf(p + side, l1);
                g.putf(p - side, l1);
                if (t > 0.4f && t < 0.85f) g.putf(p + side * 2.0f, l0), g.putf(p - side * 2.0f, l0);
            }
        }
    }
    ofStripGround(g);
    ofMirrorBase(g, base);
    return pgFinish(g, P.pal);
}

// ============================================================================
// LEATHER FERN: the giant -- stiff leathery fronds, broad pinnae, the fertile
// ones rusty at the top
// ============================================================================
inline VoxModel ifLeatherFern(uint32_t seed, const IfSlot &sl) {
    PgRng r(seed);
    const int H = std::max(8, int(sl.size * 10.0f));
    const int half = int(sl.wide * 5.0f) + 2;
    PgGrid g(half, half, H + 3);
    OfPal P(g);
    const uint8_t crown = P.wood(kIfLfStipe), stipe = P.wood(kIfLfStipe);
    P.leaves();
    const uint8_t f0 = P.leaf(kIfLf0), f1 = P.leaf(kIfLf1);
    const uint8_t fert = P.acc(kIfLfFertile);
    for (int y = -1; y <= 1; ++y)
        for (int x = -1; x <= 1; ++x) g.put(x, y, 0, crown), g.put(x, y, 1, crown);
    const int nf = r.irange(10, 16);
    for (int k = 0; k < nf; ++k) {
        const float az = 2.0f * kPgPi * float(k) / float(nf) + r.range(-0.3f, 0.3f);
        const PgV3 d{std::cos(az), std::sin(az), 0.0f};
        const bool inner = (k % 3) == 0;
        const float h = float(H) * (inner ? r.range(0.9f, 1.0f) : r.range(0.6f, 0.85f));
        const float reach = std::min(float(half - 2), h * (inner ? 0.35f : 0.65f));
        const PgV3 A{d.x, d.y, 2.0f}, C = A + d * (reach * 0.2f) + PgV3{0, 0, h * 0.95f}, B = A + d * reach + PgV3{0, 0, h * 0.7f};
        PgV3 prev = A;
        const int ns = std::max(8, int(h * 1.2f));
        for (int i = 0; i <= ns; ++i) {
            const float t = float(i) / float(ns);
            const PgV3 p = pgBez(A, C, B, t), tg = pgBezTan(A, C, B, t);
            pgLine(prev, p, [&](int x, int y, int z, float) { g.put(x, y, z, t < 0.25f ? stipe : f0); });
            prev = p;
            if (t < 0.25f || (i & 1)) continue;
            PgV3 side{-tg.y, tg.x, 0.0f};
            side = pgLen(side) > 0.3f ? pgNorm(side) : PgV3{-d.y, d.x, 0.0f};
            // broad leathery pinnae, held stiffly out, shorter to the tip
            const float w = 3.5f * (1.0f - 0.6f * t);
            const bool fz = inner && t > 0.75f;
            for (float s = 1.0f; s <= w; s += 1.0f) {
                g.putf(p + side * s + PgV3{0, 0, -s * 0.15f}, fz ? fert : (s > w * 0.6f ? f1 : f0));
                g.putf(p - side * s + PgV3{0, 0, -s * 0.15f}, fz ? fert : (s > w * 0.6f ? f1 : f0));
            }
        }
    }
    ofStripGround(g);
    ofMirrorBase(g, crown);
    return pgFinish(g, P.pal);
}

// ============================================================================
// CORDGRASS: a dense tussock of tall fine blades, straw at the base
// ============================================================================
inline VoxModel ifCordgrass(uint32_t seed, const IfSlot &sl) {
    PgRng r(seed);
    const int H = std::max(6, int(sl.size * 10.0f));
    const int half = int(sl.wide * 5.0f) + 2;
    PgGrid g(half, half, H + 2);
    OfPal P(g);
    const uint8_t base = P.wood(kIfCordBase);
    P.leaves();
    const uint8_t b0 = P.leaf(kIfCord0), b1 = P.leaf(kIfCord1);
    const int nb = r.irange(30, 50);
    for (int k = 0; k < nb; ++k) {
        const PgV3 o{r.range(-float(half) * 0.4f, float(half) * 0.4f), r.range(-float(half) * 0.4f, float(half) * 0.4f), 0.0f};
        const float a = r.range(0.0f, 2.0f * kPgPi), h = float(H) * r.range(0.6f, 1.0f);
        const PgV3 tip = o + PgV3{std::cos(a) * h * 0.3f, std::sin(a) * h * 0.3f, h};
        const PgV3 mid = o + PgV3{std::cos(a) * h * 0.05f, std::sin(a) * h * 0.05f, h * 0.7f};
        PgV3 prev = o;
        for (int i = 1; i <= 8; ++i) {
            const PgV3 p = pgBez(o, mid, tip, float(i) / 8.0f);
            pgLine(prev, p, [&](int x, int y, int z, float) { g.put(x, y, z, z < 2 ? base : (i > 5 ? b1 : b0)); });
            prev = p;
        }
    }
    ofStripGround(g);
    ofMirrorBase(g, base);
    return pgFinish(g, P.pal);
}

// ============================================================================
// CORAL: the reef under the tropics' sea (user 2026-10-05: "can you also
// procedurally generate coral reefs in the tropical ocean"). Windward Oahu's
// reef as a diver sees it at ten centimetres:
//   0 LOBE CORAL    Porites lobata: lumpy domes, yellow-green to tan, the odd
//                   one blue-purple -- the reef's bulk
//   1 BRAIN CORAL   a dome grooved in meanders, ridge light, valley dark
//   2 FINGER CORAL  Porites compressa: a thicket of upright forking fingers
//   3 CAULIFLOWER   Pocillopora meandrina: a round bush of knobbed branches, pink-brown
//   4 PLATE CORAL   Montipora: a short stalk and tiers of flat plates, pale rim
//   5 SEA FAN       a flat lattice standing across the current
//   6 TUBE SPONGES  a cluster of hollow tubes, orange or yellow or violet
// All of it is walked (swum) through, like the plants above.
// ============================================================================
inline VoxModel ifCoral(uint32_t seed, const IfSlot &sl) {
    PgRng r(seed);
    const int v = sl.variant;
    const float R = sl.wide * 5.0f, Hm = sl.size * 10.0f;
    const int half = int(R) + 3, H = int(Hm) + 3;
    PgGrid g(half, half, H + 1);
    OfPal P(g);
    // a scheme per head, so one reef holds many colours
    const int scheme = r.irange(0, 3);
    auto pick = [&](const PgCol *cs) { return P.wood(cs[scheme]); };
    const uint32_t ns = seed ^ 0xC0EA1u;
    // the dome shapes: solid ellipsoid with lumps, surface coloured by pattern
    if (v == 0 || v == 1) {
        static const PgCol kA[4] = {{176, 168, 92}, {150, 132, 84}, {112, 108, 168}, {188, 156, 96}};
        static const PgCol kB[4] = {{146, 140, 74}, {124, 106, 66}, {88, 84, 140}, {160, 126, 76}};
        static const PgCol kLo[4] = {{96, 92, 56}, {84, 70, 48}, {60, 56, 98}, {108, 84, 54}};
        static const PgCol kHi[4] = {{204, 196, 124}, {182, 164, 110}, {150, 146, 206}, {214, 186, 124}};
        const uint8_t a = pick(kA), b = pick(kB), lo = pick(kLo), hi = pick(kHi);
        const float sc = 1.0f / std::max(2.0f, R * 0.45f);
        for (int z = 0; z <= H; ++z)
            for (int y = -half; y <= half; ++y)
                for (int x = -half; x <= half; ++x) {
                    const float lx = float(x) / std::max(1.0f, R), ly = float(y) / std::max(1.0f, R);
                    const float lz = (float(z) + 1.0f) / std::max(1.0f, Hm + 1.0f);
                    float d = std::sqrt(lx * lx + ly * ly + lz * lz);
                    if (v == 0) d += 0.20f * ifNoise3(float(x) * sc, float(y) * sc, float(z) * sc, ns);
                    else d += 0.06f * ifNoise3(float(x) * sc, float(y) * sc, float(z) * sc, ns);
                    if (d > 1.0f) continue;
                    const bool skin = d > 0.86f;
                    uint8_t c = r.f() < 0.5f ? a : b;
                    if (v == 1 && skin) {
                        // the meanders: a warped stripe field, valleys cut one voxel in
                        const float w = 2.2f * ifNoise3(float(x) * 0.18f, float(y) * 0.18f, float(z) * 0.18f, ns ^ 9u);
                        const float s = std::sin((float(x) * 0.9f + float(y) * 0.55f + w * 3.0f));
                        if (s < -0.35f && d > 0.93f) continue;
                        c = s > 0.45f ? hi : s < -0.1f ? lo : a;
                    } else if (skin) {
                        const float u = r.f();
                        c = u < 0.12f ? hi : u < 0.22f ? lo : c;   // polyps catching the light, crevices
                    }
                    g.put(x, y, z, c);
                }
        ofMirrorBase(g, lo);
        return pgFinish(g, P.pal);
    }
    if (v == 2 || v == 3) {
        // the branching heads: v2 tall fingers from a low crust; v3 a round bush
        static const PgCol kF[4] = {{196, 178, 196}, {200, 180, 120}, {188, 150, 168}, {170, 176, 110}};
        static const PgCol kT[4] = {{226, 210, 230}, {228, 212, 150}, {232, 190, 210}, {206, 210, 150}};
        static const PgCol kC[4] = {{196, 134, 128}, {176, 120, 96}, {206, 150, 160}, {180, 150, 100}};
        static const PgCol kCt[4] = {{236, 176, 176}, {222, 160, 130}, {246, 196, 210}, {220, 196, 140}};
        const uint8_t body = v == 2 ? pick(kF) : pick(kC), tip = v == 2 ? pick(kT) : pick(kCt);
        const int nb = v == 2 ? int(R * R * 0.35f) + 4 : int(R * 1.6f) + 6;
        for (int k = 0; k < nb; ++k) {
            float a = r.range(0.0f, 2.0f * kPgPi);
            const float rr = R * std::sqrt(r.f()) * (v == 2 ? 0.85f : 0.3f);
            PgV3 p{std::cos(a) * rr, std::sin(a) * rr, 0.0f};
            // finger: nearly straight up; cauliflower: out from the centre and up
            PgV3 d = v == 2 ? pgNorm(PgV3{r.range(-0.2f, 0.2f), r.range(-0.2f, 0.2f), 1.0f})
                            : pgNorm(PgV3{std::cos(a) * r.range(0.4f, 1.0f), std::sin(a) * r.range(0.4f, 1.0f), r.range(0.6f, 1.1f)});
            const float edge = std::sqrt(p.x * p.x + p.y * p.y) / std::max(1.0f, R);
            const float len = (v == 2 ? Hm * r.range(0.55f, 1.0f) * (1.0f - 0.45f * edge) : Hm * r.range(0.7f, 1.0f));
            for (float s = 0.0f; s < len; s += 0.5f) {
                p = p + d * 0.5f;
                if (v == 3) d = pgNorm(d + PgV3{0, 0, 0.03f});
                const bool end = s > len - 1.5f;
                g.putf(p, end ? tip : body);
                if (v == 2 && r.f() < 0.5f) g.putf(p + PgV3{r.range(-1.0f, 1.0f), r.range(-1.0f, 1.0f), 0.0f}, body);
                // a fork now and then: a short side branch
                if (r.f() < (v == 2 ? 0.025f : 0.06f)) {
                    PgV3 q = p, e = pgNorm(d + PgV3{r.range(-0.7f, 0.7f), r.range(-0.7f, 0.7f), 0.2f});
                    const float fl = (len - s) * 0.6f;
                    for (float t = 0.0f; t < fl; t += 0.5f) {
                        q = q + e * 0.5f;
                        g.putf(q, t > fl - 1.5f ? tip : body);
                    }
                }
            }
            // a knob at the end
            if (v == 3)
                for (int dz = 0; dz <= 1; ++dz)
                    for (int dy = -1; dy <= 1; ++dy)
                        for (int dx = -1; dx <= 1; ++dx)
                            if (std::abs(dx) + std::abs(dy) + dz <= 1) g.putf(p + PgV3{float(dx), float(dy), float(dz)}, tip);
        }
        // the crust they rise from
        for (int y = -half; y <= half; ++y)
            for (int x = -half; x <= half; ++x)
                if (float(x * x + y * y) <= R * R * (v == 2 ? 0.8f : 0.25f) && r.f() < 0.85f) g.put(x, y, 0, body);
        ofMirrorBase(g, body);
        return pgFinish(g, P.pal);
    }
    if (v == 4) {
        static const PgCol kP[4] = {{120, 100, 150}, {150, 112, 80}, {96, 120, 110}, {146, 96, 120}};
        static const PgCol kR[4] = {{180, 160, 226}, {214, 176, 130}, {160, 200, 180}, {214, 160, 190}};
        const uint8_t plate = pick(kP), rim = pick(kR);
        // the stalk
        const int st = std::max(2, int(Hm * 0.35f));
        for (int z = 0; z <= st; ++z)
            for (int y = -1; y <= 1; ++y)
                for (int x = -1; x <= 1; ++x)
                    if (std::abs(x) + std::abs(y) <= 1 + (z == 0)) g.put(x, y, z, plate);
        // tiers of plates, the widest lowest, each a little tilted and lobed
        const int tiers = r.irange(2, 3);
        for (int t = 0; t < tiers; ++t) {
            const float z0 = float(st) + float(t) * std::max(2.0f, (Hm - float(st)) / float(tiers));
            const float pr = R * (1.0f - 0.28f * float(t)) * r.range(0.85f, 1.0f);
            const float ox = r.range(-0.15f, 0.15f) * R, oy = r.range(-0.15f, 0.15f) * R;
            const float tx = r.range(-0.12f, 0.12f), ty = r.range(-0.12f, 0.12f);
            for (int y = -half; y <= half; ++y)
                for (int x = -half; x <= half; ++x) {
                    const float dx = float(x) - ox * float(t), dy = float(y) - oy * float(t);
                    const float ang = std::atan2(dy, dx);
                    const float lim = pr * (0.85f + 0.15f * std::sin(ang * 5.0f + float(t)));
                    const float dd = std::sqrt(dx * dx + dy * dy);
                    if (dd > lim) continue;
                    const int z = int(std::lround(z0 + dx * tx + dy * ty));
                    g.put(x, y, z, dd > lim - 1.2f ? rim : plate);
                }
        }
        ofMirrorBase(g, plate);
        return pgFinish(g, P.pal);
    }
    if (v == 5) {
        static const PgCol kS[4] = {{150, 60, 150}, {186, 64, 72}, {200, 120, 60}, {120, 70, 170}};
        static const PgCol kS2[4] = {{186, 96, 186}, {214, 104, 104}, {228, 160, 90}, {156, 110, 206}};
        const uint8_t f0 = pick(kS), f1 = pick(kS2);
        // a flat fan across the current: a half-disc in the plane of `along`
        const float a = r.range(0.0f, kPgPi);
        const float ax = std::cos(a), ay = std::sin(a);
        const float W = R, Hf = Hm;
        for (int z = 0; z <= H; ++z)
            for (int s = -half; s <= half; ++s) {
                const float u = float(s) / std::max(1.0f, W), w = float(z) / std::max(1.0f, Hf);
                if (u * u + (w - 0.05f) * (w - 0.05f) > 1.0f) continue;
                // the lattice: two families of lines, and the stem
                const bool stem = std::abs(s) <= 0 && z <= int(Hf * 0.3f);
                const int p1 = ((s + z) % 3 + 3) % 3, p2 = ((s - z) % 3 + 3) % 3;
                if (!stem && p1 != 0 && p2 != 0) continue;
                const int x = int(std::lround(float(s) * ax)), y = int(std::lround(float(s) * ay));
                g.put(x, y, z, (stem || w < 0.2f) ? f0 : (r.f() < 0.5f ? f0 : f1));
            }
        ofMirrorBase(g, f0);
        return pgFinish(g, P.pal);
    }
    // v == 6: tube sponges
    static const PgCol kTu[4] = {{226, 120, 48}, {226, 190, 64}, {150, 84, 170}, {214, 96, 70}};
    static const PgCol kTi[4] = {{196, 96, 36}, {196, 160, 46}, {116, 62, 138}, {178, 72, 52}};
    const uint8_t t0 = pick(kTu), t1 = pick(kTi);
    const int nt = r.irange(3, 6);
    for (int k = 0; k < nt; ++k) {
        const float a = r.range(0.0f, 2.0f * kPgPi), rr = r.range(0.0f, R * 0.6f);
        const float cx = std::cos(a) * rr, cy = std::sin(a) * rr;
        const int th = std::max(3, int(Hm * r.range(0.5f, 1.0f)));
        const float tr = r.range(1.4f, 2.2f);
        const float lean = r.range(-0.12f, 0.12f), leanY = r.range(-0.12f, 0.12f);
        for (int z = 0; z <= th; ++z)
            for (int y = -3; y <= 3; ++y)
                for (int x = -3; x <= 3; ++x) {
                    const float dd = std::sqrt(float(x * x + y * y));
                    // hollow: the wall only, and the floor of the tube near its foot
                    if (dd > tr || (dd < tr - 1.1f && z > 1)) continue;
                    g.put(int(std::lround(cx + float(x) + lean * float(z))), int(std::lround(cy + float(y) + leanY * float(z))), z,
                          z >= th - 1 ? t1 : t0);
                }
    }
    ofMirrorBase(g, t1);
    return pgFinish(g, P.pal);
}

// ============================================================================
// SEAWEED (user 2026-10-05: "spice up the water in the tropics ... add things
// that would naturally be on the ocean sand surface. add sea weed"). Hawaii's
// limu:
//   0 LIMU KALA     Sargassum: wavy olive-gold strands to two metres, studded
//                   with little round air bladders, from a dark holdfast
//   1 SEA GRASS     Halophila: a low bed of short paired blades over the sand
//   2 SEA LETTUCE   Ulva: bright green ruffled sheets lying low
//   3 LIMU KOHU     Asparagopsis: a soft red-maroon bush of fine branches
// ============================================================================
inline VoxModel ifSeaweed(uint32_t seed, const IfSlot &sl) {
    PgRng r(seed);
    const int v = sl.variant;
    const float R = sl.wide * 5.0f, Hm = sl.size * 10.0f;
    const int half = int(R) + 3, H = int(Hm) + 3;
    PgGrid g(half, half, H + 1);
    OfPal P(g);
    if (v == 0) {
        const uint8_t hold = P.wood(PgCol{58, 48, 34});
        P.leaves();
        const uint8_t s0 = P.leaf(PgCol{122, 104, 46}), s1 = P.leaf(PgCol{142, 122, 52}), s2 = P.leaf(PgCol{98, 86, 40});
        const uint8_t blad = P.leaf(PgCol{170, 146, 64});
        const int ns = r.irange(5, 9);
        for (int k = 0; k < ns; ++k) {
            const float a = r.range(0.0f, 2.0f * kPgPi), rr = r.range(0.0f, R * 0.4f);
            PgV3 p{std::cos(a) * rr, std::sin(a) * rr, 0.0f};
            g.putf(p, hold);
            const float len = Hm * r.range(0.55f, 1.0f), ph = r.range(0.0f, 6.0f), sway = r.range(0.6f, 1.6f);
            const float dx = r.range(-0.15f, 0.15f), dy = r.range(-0.15f, 0.15f);
            for (float s = 0.0f; s < len; s += 0.5f) {
                p = PgV3{p.x + dx * 0.5f + 0.35f * std::sin(s * 0.45f + ph) * sway * 0.5f, p.y + dy * 0.5f, s};
                g.putf(p, r.f() < 0.4f ? s0 : (r.f() < 0.6f ? s1 : s2));
                // leaflets and bladders off the strand
                if (r.f() < 0.35f) g.putf(p + PgV3{r.range(-1.2f, 1.2f), r.range(-1.2f, 1.2f), 0.0f}, r.f() < 0.3f ? blad : s1);
            }
        }
        ofStripGround(g);
        ofMirrorBase(g, hold);
        return pgFinish(g, P.pal);
    }
    if (v == 1) {
        const uint8_t root = P.wood(PgCol{150, 138, 108});
        P.leaves();
        const uint8_t b0 = P.leaf(PgCol{70, 120, 60}), b1 = P.leaf(PgCol{92, 140, 70}), b2 = P.leaf(PgCol{60, 100, 56});
        g.put(0, 0, 0, root);
        for (int y = -half; y <= half; ++y)
            for (int x = -half; x <= half; ++x) {
                const float e = std::sqrt(float(x * x + y * y)) / std::max(1.0f, R);
                // a patchy bed, thinning at its edge
                if (e > 1.0f || r.f() > 0.55f * (1.0f - e * e) + 0.05f) continue;
                const int h = std::max(1, int(Hm * r.range(0.4f, 1.0f) * (1.0f - 0.5f * e)));
                const uint8_t c = r.f() < 0.4f ? b0 : (r.f() < 0.6f ? b1 : b2);
                for (int z = 1; z <= h; ++z) g.put(x, y, z, c);
            }
        ofMirrorBase(g, root);
        return pgFinish(g, P.pal);
    }
    if (v == 2) {
        const uint8_t root = P.wood(PgCol{60, 96, 46});
        P.leaves();
        const uint8_t u0 = P.leaf(PgCol{96, 176, 72}), u1 = P.leaf(PgCol{126, 198, 88}), u2 = P.leaf(PgCol{78, 150, 60});
        g.put(0, 0, 0, root);
        const uint32_t ns = seed ^ 0x51A7u;
        for (int y = -half; y <= half; ++y)
            for (int x = -half; x <= half; ++x) {
                const float e = std::sqrt(float(x * x + y * y)) / std::max(1.0f, R);
                if (e > 1.0f) continue;
                // ruffled: a sheet whose height follows a noise, with holes
                const float n = ifNoise3(float(x) * 0.35f, float(y) * 0.35f, 0.0f, ns);
                if (n < -0.25f) continue;
                const int z = 1 + int((n + 0.25f) * Hm * 0.9f * (1.0f - e));
                g.put(x, y, z, n > 0.4f ? u1 : (n > 0.0f ? u0 : u2));
                if (r.f() < 0.3f) g.put(x, y, std::max(1, z - 1), u2);
            }
        ofMirrorBase(g, root);
        return pgFinish(g, P.pal);
    }
    // v == 3: limu kohu, a soft red bush
    const uint8_t root = P.wood(PgCol{96, 40, 44});
    P.leaves();
    const uint8_t k0 = P.leaf(PgCol{150, 48, 62}), k1 = P.leaf(PgCol{180, 70, 84}), k2 = P.leaf(PgCol{120, 36, 54});
    g.put(0, 0, 0, root);
    const int nb = r.irange(8, 14);
    for (int k = 0; k < nb; ++k) {
        const float a = r.range(0.0f, 2.0f * kPgPi);
        PgV3 p{0, 0, 0}, d = pgNorm(PgV3{std::cos(a) * 0.7f, std::sin(a) * 0.7f, 1.0f});
        const float len = Hm * r.range(0.6f, 1.1f);
        for (float s = 0.0f; s < len; s += 0.5f) {
            p = p + d * 0.5f;
            d = pgNorm(d + PgV3{r.range(-0.2f, 0.2f), r.range(-0.2f, 0.2f), 0.02f});
            g.putf(p, r.f() < 0.4f ? k0 : (r.f() < 0.6f ? k1 : k2));
            if (r.f() < 0.4f) g.putf(p + PgV3{r.range(-1.0f, 1.0f), r.range(-1.0f, 1.0f), r.range(0.0f, 1.0f)}, k1);
        }
    }
    ofStripGround(g);
    ofMirrorBase(g, root);
    return pgFinish(g, P.pal);
}

// ============================================================================
// THE SEA FLOOR'S SMALL THINGS: what lies on the sand between the reef heads
//   0 SEA URCHINS   a few: the black long-spined (wana) or the collector, purple-
//                   black with white-tipped spines
//   1 SEA STARS     one to three five-armed stars, flat on the sand
//   2 SEA CUCUMBER  a long warty lump, dark brown or black, lying along the bed
//   3 RUBBLE        broken coral, white and pink, with shells (cowries) in it
// ============================================================================
inline VoxModel ifSeabed(uint32_t seed, const IfSlot &sl) {
    PgRng r(seed);
    const int v = sl.variant;
    const float R = sl.wide * 5.0f;
    const int half = int(R) + 3;
    PgGrid g(half, half, 6);
    OfPal P(g);
    auto spot = [&](float rad) {
        const float a = r.range(0.0f, 2.0f * kPgPi), rr = r.range(0.0f, rad);
        return PgV3{std::cos(a) * rr, std::sin(a) * rr, 0.0f};
    };
    if (v == 0) {
        const bool wana = r.f() < 0.6f;
        const uint8_t body = P.wood(wana ? PgCol{28, 22, 30} : PgCol{70, 40, 80});
        const uint8_t spine = P.wood(wana ? PgCol{40, 34, 46} : PgCol{226, 220, 214});
        const int n = r.irange(2, 4);
        for (int k = 0; k < n; ++k) {
            const PgV3 c = spot(R * 0.7f);
            const int cx = int(std::lround(c.x)), cy = int(std::lround(c.y));
            // a round test, one voxel, ringed by spines out two (wana: three, and up)
            g.put(cx, cy, 0, body), g.put(cx, cy, 1, body);
            const int L = wana ? 3 : 2;
            for (int s = 1; s <= L; ++s) {
                g.put(cx + s, cy, 1, spine), g.put(cx - s, cy, 1, spine);
                g.put(cx, cy + s, 1, spine), g.put(cx, cy - s, 1, spine);
                if (s < L) {
                    g.put(cx + s, cy + s, 1 + s / 2, spine), g.put(cx - s, cy - s, 1 + s / 2, spine);
                    g.put(cx + s, cy - s, 1 + s / 2, spine), g.put(cx - s, cy + s, 1 + s / 2, spine);
                }
                g.put(cx, cy, 1 + s, spine);
            }
        }
        ofMirrorBase(g, body);
        return pgFinish(g, P.pal);
    }
    if (v == 1) {
        static const PgCol kStar[4] = {{214, 96, 44}, {190, 50, 48}, {70, 100, 176}, {226, 160, 60}};
        const int n = r.irange(1, 3);
        uint8_t first = 0;
        for (int k = 0; k < n; ++k) {
            const PgCol c0 = kStar[r.irange(0, 3)];
            const uint8_t c = P.wood(c0), dot = P.wood(PgCol{uint8_t(std::min(255, c0.r + 30)), uint8_t(std::min(255, c0.g + 30)), uint8_t(std::min(255, c0.b + 30))});
            if (!first) first = c;
            const PgV3 o = spot(R * 0.6f);
            const float a0 = r.range(0.0f, 2.0f * kPgPi), L = r.range(2.0f, 3.2f);
            g.putf(o, c);
            for (int arm = 0; arm < 5; ++arm) {
                const float a = a0 + float(arm) * 2.0f * kPgPi / 5.0f;
                for (float s = 0.5f; s <= L; s += 0.5f) g.putf(o + PgV3{std::cos(a) * s, std::sin(a) * s, 0.0f}, s > L - 0.6f ? dot : c);
            }
        }
        ofMirrorBase(g, first);
        return pgFinish(g, P.pal);
    }
    if (v == 2) {
        const bool black = r.f() < 0.5f;
        const uint8_t b0 = P.wood(black ? PgCol{30, 28, 26} : PgCol{86, 62, 42}), b1 = P.wood(black ? PgCol{48, 44, 40} : PgCol{112, 84, 56});
        const int n = r.irange(1, 2);
        for (int k = 0; k < n; ++k) {
            const PgV3 o = spot(R * 0.4f);
            const float a = r.range(0.0f, kPgPi), L = r.range(2.5f, 4.0f);
            for (float s = -L; s <= L; s += 0.5f) {
                const PgV3 p = o + PgV3{std::cos(a) * s, std::sin(a) * s, 0.0f};
                g.putf(p, b0);
                g.putf(p + PgV3{-std::sin(a), std::cos(a), 0.0f}, b0);
                if (std::fabs(s) < L - 1.0f) g.putf(p + PgV3{0, 0, 1}, r.f() < 0.3f ? b1 : b0);
            }
        }
        ofMirrorBase(g, b0);
        return pgFinish(g, P.pal);
    }
    // v == 3: rubble and shells
    const uint8_t w0 = P.wood(PgCol{232, 226, 214}), w1 = P.wood(PgCol{210, 200, 186}), pk = P.wood(PgCol{222, 170, 168});
    const uint8_t cow = P.wood(PgCol{170, 120, 70}), cow2 = P.wood(PgCol{236, 214, 180});
    const int n = int(R * R * 0.5f) + 4;
    for (int k = 0; k < n; ++k) {
        const PgV3 p = spot(R);
        const float u = r.f();
        const uint8_t c = u < 0.45f ? w0 : u < 0.75f ? w1 : u < 0.9f ? pk : (u < 0.95f ? cow : cow2);
        g.putf(p, c);
        // a branch fragment lies along the sand, two or three voxels
        if (u < 0.5f && r.f() < 0.5f) {
            const float a = r.range(0.0f, 2.0f * kPgPi);
            g.putf(p + PgV3{std::cos(a), std::sin(a), 0.0f}, c);
            if (r.f() < 0.5f) g.putf(p + PgV3{std::cos(a) * 2.0f, std::sin(a) * 2.0f, 0.0f}, c);
        }
    }
    ofMirrorBase(g, w1);
    return pgFinish(g, P.pal);
}

inline VoxModel ifGrow(uint32_t seed, int slot) {
    const IfSlot &sl = kIfSlots[size_t(slot)];
    const uint32_t s = pgHash(seed * 31u + 0x15F1u + uint32_t(slot));
    switch (sl.species) {
        case kIfWrack: return ifWrack(s, sl);
        case kIfPurslane: return ifPurslane(s, sl);
        case kIfCoconutDrift:
        case kIfDriftwood: return ifDrift(s, sl);
        case kIfSeaOats: return ifSeaOats(s, sl);
        case kIfRailroadVine: return ifRailroadVine(s, sl);
        case kIfYucca: return ifYucca(s, sl);
        case kIfOxeye: return ifOxeye(s, sl);
        case kIfSeaGrape: return ifSeaGrape(s, sl);
        case kIfSawPalmetto: return ifSawPalmetto(s, sl);
        case kIfCoontie: return ifCoontie(s, sl);
        case kIfLeatherFern: return ifLeatherFern(s, sl);
        case kIfBasalt: return ifBasalt(s, sl);
        case kIfCoral: return ifCoral(s, sl);
        case kIfSeaweed: return ifSeaweed(s, sl);
        case kIfSeabed: return ifSeabed(s, sl);
        default: return ifCordgrass(s, sl);
    }
}

}  // namespace islandfloorgen

inline std::vector<VoxModel> generateIslandFloor(uint32_t seed) {
    std::vector<VoxModel> out;
    out.reserve(size_t(islandfloorgen::kIfCount));
    for (int i = 0; i < islandfloorgen::kIfCount; ++i) out.push_back(islandfloorgen::ifGrow(seed, i));
    return out;
}

}  // namespace v2
