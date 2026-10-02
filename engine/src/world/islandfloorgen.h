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
};
inline constexpr int kIfFirstSpecies = kIfWrack, kIfLastSpecies = kIfBasalt;
inline constexpr int kIfSpeciesCount = kIfLastSpecies - kIfFirstSpecies + 1;
inline const char *ifSpeciesName(int s) {
    static const char *const kN[kIfSpeciesCount] = {"wrack line", "sea purslane", "fallen coconut", "driftwood",
                                                    "sea oats", "railroad vine", "Spanish bayonet", "sea oxeye",
                                                    "sea grape", "saw palmetto", "coontie", "leather fern",
                                                    "cordgrass", "basalt"};
    return s >= kIfFirstSpecies && s <= kIfLastSpecies ? kN[s - kIfFirstSpecies] : "?";
}

struct IfSlot {
    int species;
    float size;   // height (driftwood, wrack, vine: length), metres
    float wide;   // footprint across, metres
    int variant;
};
inline constexpr std::array<IfSlot, 58> kIfSlots{{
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
