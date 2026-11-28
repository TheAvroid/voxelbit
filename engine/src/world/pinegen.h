// ---------------------------------------------------------------------------
// pinegen.h -- A SIERRA NEVADA CONIFER FOREST, GROWN INSTEAD OF LOADED.
//
// The pine band is the forest round Lake Tahoe and the Desolation Wilderness:
// Jeffrey pine on the dry granite, sugar pine on the low west shore, lodgepole
// in the flats and meadow edges, red fir and western white pine in the mixed
// belt, mountain hemlock on the cold slopes and whitebark pine at treeline.
// This grows those seven species as ordinary VoxModels -- the same Z-up, 10 cm,
// palette-indexed grids the .vox loader returns -- in FIFTY slots (kPgSlots):
// FORTY-FIVE ADULTS, EVERY ONE AN INDIVIDUAL, and five young trees. pine_1..9 keep
// the paths the hand-made set filled; the .vox files stay on disk, unused.
//
// GPU-free, header-only, stdlib only, deterministic in `seed`.
//
//     std::vector<VoxModel> generatePines(uint32_t seed);   // exactly kPgPineCount (65: 57 live + 8 snags), slot order
//     VoxModel generatePinecone(uint32_t seed);              // one 3x3x5 cone
//     std::vector<VoxModel> generateBirches(uint32_t seed); // exactly 16, slot order
//     bool pineGenSelfCheck(const VoxModel &, std::string *why);
//
// The birches (paper birch and quaking aspen, for the birch wood in the wet
// basins) follow the same rules; see BIRCHES below, and
// tests/birchgen_probe.cpp.
//
// WHY ARCHETYPES (user 2026-09-27: "when you made 50 pine trees. you seem to
// have just made existing pine trees smaller. I want you to create 40
// procedurally generated and unique pine trees that are adults"). A species
// recipe reseeded or rescaled is the same tree again. So every slot is a
// hand-assigned ARCHETYPE -- a crown FORM (PgForm: spire, column, open,
// umbrella, sparse veteran, sugar-pine arms, doghair, dome, full) plus
// the TRAITS that happened to this tree (fork, basal twin, multi-stem clump,
// candelabra after top loss, pistol-grip butt, lean, contorted stem, wind
// flag, one-sided crown, dead spike top over a replacement leader, broken top,
// fire-scar catface, lightning spiral, mistletoe brooms, wolf lichen, snags
// and broken limbs, missing whorls, dense crown, nodding leader, pendulous
// limbs, conspicuous cones, a dead silver stem, a stunted old tree's thick
// gnarled wood) -- and its own seed and trait
// draws. No two adults share a species+form+trait set (the probe checks it),
// and tests/pinegen_probe.cpp draws each species' adults side by side, along
// both axes, so any two that read alike are seen.
//
// THE SLOTS: slot, species, archetype, height, box (x * y * z voxels, 10 cm).
// 0-4 are the young (age < 1), 5-49 the adults (age >= 1). FIVE YOUNG, NOT TEN
// (user 2026-09-27: "only have 5 growing pine trees instead of 10. so 45
// adult pine trees"): the five added adults, 5-9, are SHORT MATURE trees,
// 8-13 m -- the stunted veterans of rock, wind and snow that most of the
// small trees the lidar measures (median ~9 m) are. 10-49 are unchanged.
//    0 Jeffrey      open-grown sapling cone                      5.0 m   29 x  27 x  50
//    1 lodgepole    suppressed sapling under canopy              7.0 m   15 x  15 x  70
//    2 red fir      fir seedling, dense little spire             3.5 m   17 x  15 x  35
//    3 white pine   whorled pole                                11.0 m   39 x  37 x 110
//    4 hemlock      nodding sapling                              6.0 m   25 x  23 x  60
//    5 Jeffrey      stunted veteran in a granite crack          10.0 m   91 x  75 x 100
//    6 white pine   wind-bent old ridge pine                    12.0 m   87 x  55 x 120
//    7 red fir      snow-bent J-butt at the snowline            13.0 m   45 x  39 x 130
//    8 lodgepole    stunted open-grown on a granite bench        9.0 m   55 x  49 x  90
//    9 hemlock      layered krummholz clump                      8.0 m   65 x  45 x  80
//   10 Jeffrey      textbook open crown                         28.0 m  113 x 107 x 280
//   11 Jeffrey      old growth, broad dome of clumps            44.0 m  177 x 167 x 440
//   12 Jeffrey      candelabra top                              38.0 m  159 x 143 x 380
//   13 Jeffrey      fire-scarred veteran, few massive limbs     48.0 m  173 x 155 x 480
//   14 Jeffrey      wind-sculpted dome Jeffrey                  18.0 m  145 x  95 x 180
//   15 Jeffrey      forked trunk                                34.0 m  149 x 119 x 340
//   16 Jeffrey      pistol-grip slope tree                      31.0 m  125 x 111 x 310
//   17 Jeffrey      lightning-struck, dead spike top            41.0 m  147 x 133 x 410
//   18 Jeffrey      mistletoe witches' brooms                   22.0 m   97 x  91 x 220
//   19 lodgepole    doghair pole                                24.0 m   37 x  35 x 240
//   20 lodgepole    meadow-edge open-grown                      16.0 m   67 x  63 x 160
//   21 lodgepole    witches'-broomed                            21.0 m   63 x  57 x 210
//   22 lodgepole    subalpine krummholz lean                    15.0 m   75 x  53 x 150
//   23 lodgepole    basal twin stem                             27.0 m   81 x  65 x 270
//   24 lodgepole    one-sided, shaded                           22.0 m   67 x  53 x 220
//   25 lodgepole    snag-laden stand pole, wolf lichen          32.0 m   71 x  63 x 320
//   26 lodgepole    broken top, bushy crown of new tips         19.0 m   65 x  61 x 190
//   27 white pine   symmetric whorled spire                     36.0 m  115 x 109 x 360
//   28 white pine   old silver pine, few heavy limbs            45.0 m  171 x 153 x 450
//   29 white pine   ridge-flagged                               25.0 m  115 x  79 x 250
//   30 white pine   double top from the upper third             30.0 m  121 x 103 x 300
//   31 white pine   gappy, missing whorls, pistol butt          40.0 m  121 x 109 x 400
//   32 sugar pine   classic long-armed sugar pine               52.0 m  197 x 187 x 520
//   33 sugar pine   ancient, limbs turned up as leaders         55.0 m  221 x 199 x 550
//   34 sugar pine   young-mature, first arms                    38.0 m  121 x 115 x 380
//   35 sugar pine   lopsided arms, leaning                      46.0 m  185 x 133 x 460
//   36 sugar pine   dead top above live arms                    42.0 m  159 x 143 x 420
//   37 whitebark    five-stemmed clump                           9.0 m   77 x  69 x  90
//   38 whitebark    wind-flagged treeline mat                    6.0 m   61 x  37 x  60
//   39 whitebark    single stem, several upswept leaders        14.0 m   79 x  71 x 140
//   40 whitebark    clump with silver dead stems                11.0 m   79 x  67 x 110
//   41 red fir      symmetric spire                             40.0 m  121 x 115 x 400
//   42 red fir      narrow snow-shedding column                 46.0 m   87 x  83 x 460
//   43 red fir      spike top over a new leader, wolf lichen    50.0 m  131 x 117 x 500
//   44 red fir      open crown, wolf lichen                     36.0 m  117 x 107 x 360
//   45 red fir      dense full crown, upright cones             22.0 m   89 x  83 x 220
//   46 red fir      one-sided, broken limbs                     33.0 m   99 x  79 x 330
//   47 hemlock      classic nodding leader                      26.0 m   93 x  89 x 260
//   48 hemlock      old columnar hemlock                        30.0 m   73 x  65 x 300
//   49 hemlock      treeline twin, skirted                      16.0 m   89 x  65 x 160
//   -- SNAGS (kPgDead, 2026-09-27): never picked by height; ChunkMesher::snagFor
//   turns 3-9% of measured stems (by elevation) into the nearest of these --
//   50 Jeffrey      grey snag, bark sloughing                   30.0 m   61 x  55 x 300
//   51 Jeffrey      fire-killed stub, charred foot              17.0 m   41 x  37 x 170
//   52 lodgepole    beetle-killed pole                          21.0 m   29 x  27 x 210
//   53 lodgepole    leaning snag                                12.0 m   25 x  21 x 120
//   54 red fir      snag, wolf lichen                           38.0 m   61 x  57 x 380
//   55 red fir      snapped, broken limbs                       24.0 m   49 x  43 x 240
//   56 sugar pine   drought-killed, bare arms                   44.0 m  115 x 103 x 440
//   57 white pine   silver snag                                 27.0 m   49 x  43 x 270
// The lidar scatter takes the slot nearest a measured tree's height within the
// species its elevation rolls (ChunkMesher::lidarSpecies), so the heights are
// spread: 3.5-11 m young, 6-14 m whitebark, 9-32 m lodgepole, 8-30 m
// hemlock, 10-48 m Jeffrey, 13-50 m red fir, 12-45 m white pine, 38-55 m
// sugar pine (the tallest pine there is); twelve adults are 16 m or less.
//
// THE SPECIES, AND WHAT EACH HAS TO READ AS
//   JEFFREY     a straight thick bole of cinnamon-orange JIGSAW PLATES with
//               dark recessed fissures (a young "blackjack" is dark grey-brown);
//               an open, irregular crown of long limbs that sag and sweep up,
//               ending in CLUMPS of long blue-green needle tufts; old trees go
//               broad-domed or keep a few massive upcurved limbs with sky
//               between them.
//   SUGAR PINE  the tallest pine: a long clean purple-brown bole of long
//               ridges, and LONG, near-level, kinked ARMS high on it, the upper
//               as long as the lower, foliage in clumps along them and the
//               25-50 cm cones hanging in twos and threes from their ends.
//   LODGEPOLE   (Sierra "tamarack pine") slender, thin orange-grey scaly bark,
//               a short narrow crown of short yellow-green needles and the dead
//               grey stubs a stand leaves below it; mistletoe brooms.
//   WHITE PINE  small squarish checkered plates below, smooth grey above;
//               regular whorls of level limbs that curve up at the ends,
//               slender cones hanging from the upper tips; old trees a few
//               heavy limbs and a dead spike.
//   WHITEBARK   treeline: smooth chalky pale-grey bark, several stems from one
//               root (a nutcracker's cache), upswept limbs with yellow-green
//               brushes at their ends, purple cones; wind-flagged over a
//               krummholz skirt where it is exposed.
//   RED FIR     a dense symmetric spire of layered flat sprays, deep red-brown
//               furrowed bark below, silver-grey above, barrel cones upright on
//               the top whorls; snow-broken tops and spike tops when old; WOLF
//               LICHEN from the winter snow line up.
//   HEMLOCK     the NODDING LEADER, pendulous limbs with drooping sprays of
//               needles all round the twig, dark purplish red-brown furrowed
//               bark; at treeline a skirt of low limbs.
//
// HOW A TREE IS GROWN (pgTree). STEMS first (PgAxis: a centre and radius per
// voxel layer) -- the bole, and any fork, twin, clump, candelabra or
// replacement leader, each z-monotone and never flatter than 45 degrees so a
// z-slice is one ellipse; bark is drawn on them as plates on an unrolled
// cylinder, with the scars cut in. Then WHORLS up each stem's crown band, the
// branch lengths from the form's envelope (normalised so the widest whorl
// meets the box), an azimuth mask (flag, one-sided, away from a partner stem)
// and a per-branch jitter, so lengths vary within a whorl and whorls go
// missing. A BRANCH is a centreline (bezier, or a kinked polyline for a sugar
// pine arm) drawn as a tapered limb with alternating twigs, tertiary side
// shoots, and foliage by species: bottle-brush tufts (pines), flat sprays
// (fir), drooping all-round sprays (hemlock). Old growth and long mature limbs
// end in PADS grown by space colonisation (as shrubgen.h): the clumped cloud
// of an old pine's crown. Then cones, brooms, lichen, snags; a branch to the
// wall if the crown is short of 94% of the box on an axis; the ground strip;
// and the flood.
//
// WHAT THE ENGINE RELIES ON, AND HOW EACH IS GUARANTEED
//   * NO FLAT TOPS (user 2026-09-27: "some of the trees have flat tops: fix
//     this"). A crown that grows into the box ceiling is clipped by the grid
//     into a plate. Every stem's top is an apex, and nothing live rises above
//     the CROWN CAP falling away from it (see pgTree): limbs high in the crown
//     are shortened under it, tips, twig ends and pads are held a foliage
//     length below it, the leader's tuft ends at the tip, so the top layer is
//     the leader alone and a multi-leader tree has one point per leader. There
//     is no flat form; the old "flat-topped" Jeffrey is a broad dome of clumps
//     and the shade-flattened fir seedling is a small spire. The probe fails a
//     top layer over max(9, 0.4% of the widest layer) voxels, or any in-plane
//     cluster in the top 3% wider than 1.1 m and 35% of the crown's extent.
//   * NOTHING FLOATS: after growing, a 26-connected flood from the z=0 layer
//     keeps what it reaches and deletes the rest (pgFinish).
//   * NOTHING BUT THE BOLE BELOW 0.5 m: the fell seeds its flood from the
//     model's bottom rows, so a limb there anchors a felled crown. Limbs are
//     clamped to END above z=6, and below z=5 only wood within a ground stem's
//     radius + 1.5 survives -- a twin's two stems and a clump's five are all
//     bole. The probe checks every voxel at z=1..4 is wood near the footprint.
//   * z=0 is bark only, its centroid on the x/y centre, and the crop is
//     SYMMETRIC about it, so every width is ODD; a leaning or flagged tree's
//     box just holds the lean.
//   * Needles are green-dominant (g >= max(r,b)+8), bark never is
//     (g+5 <= max(r,b)) -- voxelworld.h's classifier is c[1]>c[0]&&c[1]>c[2],
//     and a colour near that line would flip class under the palette match.
//     Wolf lichen is chartreuse FOLIAGE by that rule (212 >= 178+8).
//   * Wood wins over needles: a needle write never overwrites anything, a wood
//     write always does, so limbs run unbroken through the tufts.
//   * Every model fills 90-100% of its slot box on every axis.
//   * A SMALL PALETTE, MOSTLY COLOURS THE TABLE ALREADY HOLDS. The world colour
//     table is 255 entries and nearly full, and pines register first. <= 12
//     colours a model; the pine9 bark ramp and needles, the birch/oak greens
//     and the birch lenticel black are reused EXACTLY. kPgNewColours lists the
//     pines' own: the five from the first set (Jeffrey cinnamon and red-brown,
//     fissure dark, two blue-greens) and SIX added for this set --
//         kPgSugarBark  (118, 88, 96)   sugar pine bark; fir and whitebark cones
//         kPgPaleBark   (146,140,150)   whitebark, silver fir bole, bleached wood  = chaparral kSgWtStem2
//         kPgChalk      (178,175,184)   whitebark chalk, a dead silver stem        = chaparral kSgWtStem1
//         kPgHemBark    (100, 58, 66)   mountain hemlock bark
//         kPgWolfLichen (178,212, 44)   wolf lichen (foliage class)
//         kPgGlaucous   (100,132,116)   silvery blue-green needles                 = chaparral kSgWtLeaf0
//     Each is more than kModelMatch (16) from every other pine colour; the
//     three marked are exactly chaparral entries, so with the chaparral loaded
//     they cost nothing extra.
//
// MEASURED (tests/pinegen_probe.cpp, g++ -O2): all fifty in ~110 ms on every
// hardware thread; 1k-135k voxels a tree, 2.0 M in all (the first set: 1.4 M);
// dense grids 195 MB for all fifty (the first set: 110 MB); deterministic; the
// contract holds over 25 seeds; the birches and the cone are bit-identical to
// the first set's. MSVC /W4 /WX clean.
//
// Every helper lives in v2::pinegen and every type is Pg-prefixed: v2 already
// has an Rng and a dozen other common names.
// ---------------------------------------------------------------------------
#pragma once

#include "voxel/vox.h"
#include "core/gensplit.h"   // V2_GEN_DECL_ONLY / V2_GEN_INLINE -- the generators' own translation unit
#include "world/uservox.h"   // (the user's pinecone.vox, hung in the pines -- pgHangCones, 2026-11-20)

#include <algorithm>
#include <array>
#include <atomic>
#include <cmath>
#include <cstdint>
#include <cstdlib>
#include <string>
#include <thread>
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
// NEW for the forty-adult set (2026-09-27) -- six more, the whole budget the
// three new species and the lichen needed (the brief allowed eight). Each is
// more than kModelMatch (16) from every pine colour above, so they mint. Three
// of them are EXACTLY chaparral colours (shrubgen.h's whitethorn stems and
// leaf), so once the chaparral loads they are one entry each, not two.
inline constexpr PgCol kPgSugarBark{118, 88, 96};  // sugar pine bark, purple-brown; fir/whitebark cones
inline constexpr PgCol kPgPaleBark{146, 140, 150}; // whitebark bark, silver fir bole, bleached spike (= kSgWtStem2)
inline constexpr PgCol kPgChalk{178, 175, 184};    // whitebark's chalky bark, a silver dead stem (= kSgWtStem1)
inline constexpr PgCol kPgHemBark{100, 58, 66};    // mountain hemlock, dark purplish red-brown
inline constexpr PgCol kPgWolfLichen{178, 212, 44};    // wolf lichen, chartreuse -- FOLIAGE class: 212 >= 178+8
inline constexpr PgCol kPgGlaucous{100, 132, 116}; // silvery blue-green needle: white pine, fir, hemlock (= kSgWtLeaf0)
// ...and one reused EXACTLY from the birches below (their lenticel black):
inline constexpr PgCol kPgChar{44, 42, 47};        // the charred hollow of a catface
inline constexpr std::array<PgCol, 11> kPgNewColours{kPgOrange,   kPgRedBrown, kPgFissure, kPgBG0,     kPgBG1,     kPgSugarBark,
                                                     kPgPaleBark, kPgChalk,    kPgHemBark, kPgWolfLichen, kPgGlaucous};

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
// SPECIES, FORMS AND TRAITS
// ============================================================================
enum PgKind : int {
    kPgJeffrey = 0,
    kPgLodgepole = 1,
    kPgWhitePine = 2,
    kPgRedFir = 3,
    kPgSugarPine = 4,
    kPgWhitebark = 5,
    kPgHemlock = 6,
    // THE BROADLEAVES of the birch wood (user 2026-09-27: "generate the birch
    // trees using the same data the pine trees are using"). Their PgSp rows
    // below drive birchgen.h's grower, which is pgTree's plumbing -- stems,
    // bark stamping, space colonisation -- with a broadleaf crown. pgTree
    // itself is never called with these.
    kPgBirch = 7,     // paper birch
    kPgQAspen = 8,    // quaking aspen (kPgAspen is taken by the old PgBirchKind below)
    // THE OAK WOOD (user 2026-09-27: an oak forest from real data -- the
    // Kettle Moraine State Forest, Southern Unit, Wisconsin: oak-hickory on
    // glacial moraine). oakgen.h's slot table is grown by pgTree like the
    // birches; every oak difference is an `oak` branch in it.
    kPgWhiteOak = 9,   // Quercus alba
    // THE APPALACHIAN OAK WOOD (user 2026-09-27: "completely redo the oak biome
    // ... recreate the Appalachian Oak Forests"): Hazel Creek, Great Smoky
    // Mountains. Bur oak is not native there, so its kind is CHESTNUT OAK now,
    // the ridge oak of the Southern Appalachians; tulip poplar is new (15).
    kPgBurOak = 10,    // Quercus montana, chestnut oak (was bur oak, the Wisconsin wood's)
    kPgRedOak = 11,    // Quercus rubra
    kPgBlackOak = 12,  // Quercus velutina
    kPgHickory = 13,   // Carya ovata, shagbark hickory
    kPgHardwood = 14,  // the mesic associates: red maple, blackgum, sourwood
    kPgTulip = 15,     // Liriodendron tulipifera, tulip poplar: the cove giant
    // THE TROPICS (user 2026-10-01, at Kualoa, windward Oahu: "I want the highest
    // quality procedurally generated assets in hawaii"). The palms and hala are
    // palmgen.h's; these are the valleys' and the shore's broadleaves, grown on
    // the oak crown (pgIsOak) -- islandgen.h's slot table -- each difference a
    // branch on the kind. (The same five slots were Sanibel's mangroves, sea grape,
    // gumbo limbo and buttonwood until the island became Hawaii the same day.)
    kPgKukui = 16,       // Aleurites moluccanus, candlenut: the PALE silver-green crowns down every Ko'olau gulch
    kPgHau = 17,         // Hibiscus tiliaceus: low, sprawling, tangled, big glossy heart leaves
    kPgMonkeypod = 18,   // Samanea saman: the great umbrella, far wider than tall
    kPgIronwood = 19,    // Casuarina equisetifolia: the shore's weeping grey-green "needles"
    kPgOhia = 20,        // Metrosideros polymorpha, 'ohi'a lehua: gnarled, small grey-green leaves
    // THE GREAT BASIN'S EDGE (user 2026-10-23, the 60 km Tahoe: the desert east of the Carson Range -- "make them"):
    // the pinyon-juniper woodland's two trees, grown as conifers (pgTree's whorls, whitebark's upswept limbs), every
    // colour one the world's table already holds (the palette is full)
    kPgPinyon = 21,      // Pinus monophylla, singleleaf pinyon: a low rounded crown of grey-green, often many-stemmed
    kPgJuniper = 22,     // Juniperus osteosperma, Utah juniper: a twisted many-stemmed bush-tree, shredding bark, berries
    // THE ROCKIES (user 2026-10-24, the Elk Mountains: "make sure to get new data on the trees in colorado"): the
    // subalpine forest LANDFIRE maps over a third of the block (7055/7056 spruce-fir), its limber pine ridges (7057),
    // the montane mixed conifer (7051) and the streamside spruce (9022). Sizes and forms from the USDA Fire Effects
    // Information System (FEIS: Picea engelmannii, Abies lasiocarpa, Pinus flexilis -- read 2026-10-24); every colour one
    // the world's table already holds (the palette is full).
    kPgEngSpruce = 23,   // Picea engelmannii: dominants 14-40 m, 38-76 cm; a NARROW PYRAMID, crown 50-70% of the height
                         // (to the ground in the open); thin purplish-brown to russet bark in loose scales; deep
                         // blue-green needles; light brown cones hanging in the upper crown; krummholz above treeline
    kPgSubFir = 24,      // Abies lasiocarpa: 18-30 m, 46-61 cm; an EXTREMELY narrow, dense crown of short branches, the
                         // lower ones drooping to the ground in openings; smooth grey bark with resin blisters; dark
                         // cones ERECT on the top; flag trees, krummholz mats and layered clumps at timberline
    kPgDougFir = 25,     // Pseudotsuga menziesii var. glauca: the montane mixed conifer's -- a broader pyramid, thick
                         // corky red-brown bark in deep furrows, blue-green needles, hanging cones
    kPgLimber = 26,      // Pinus flexilis: rarely over 15 m; irregular, often many-stemmed (nutcracker caches), long
                         // upswept flexible limbs; on steep rocky windswept ridges; can live past 1,000 years
    kPgBlueSpruce = 27,  // Picea pungens: the streamside spruce, a full symmetric silver-blue cone
    // THE SIERRA'S OWN, NO STAND-INS (user 2026-10-25: "I want you to use real trees for the right places" -- "make sure
    // that there are no stand ins for the trees"): what LANDFIRE maps west of the Carson crest -- the mesic and dry-mesic
    // mixed conifer (7028, 7027: the most of the 70 km's new ring), the lower montane conifer and the black oak-conifer
    // (7030, 7261), the oak woodland (7029), the montane chaparral's trees (7098), the riparian woodland (9129) and the
    // subalpine granite (7033) -- drew red fir for white fir and Douglas-fir, sugar pine for incense cedar, Jeffrey for
    // ponderosa and lodgepole for the alders and cottonwoods. Sizes and forms from the USFS Fire Effects Information
    // System (FEIS: Abies concolor, Calocedrus decurrens, Quercus kelloggii, Quercus chrysolepis -- read 2026-10-25), the
    // Gymnosperm Database (Juniperus grandis) and Trees of Yosemite (Alnus rhombifolia).
    kPgWhiteFir = 28,       // Abies concolor var. lowiana: 43-55 m, 1-2 m DBH; a NARROW, near-cylindrical spire, sharp-
                            // pointed young, round-topped old; short stout limbs in whorls of 4-5, flat sprays, the lower
                            // ones DROOPING and kept; smooth grey resin-blistered bark young, thick deeply furrowed
                            // ash-grey ridges old; silvery blue-green needles curving up; cones ERECT on the top
    kPgIncenseCedar = 29,   // Calocedrus decurrens: 20-57 m, to 1.2 m DBH; a dense symmetric PYRAMID young with limbs to
                            // the ground, open and irregular old, often a dead top; thick fibrous CINNAMON-RED bark
                            // shredding in long ridges; bright yellow-green scale leaves in flat drooping sprays
    kPgDouglasFirW = 30,    // Pseudotsuga menziesii var. menziesii, the west slope's: to 60 m; a broad pyramid of long
                            // irregular drooping limbs, a long clear bole in the stand; very thick corky dark brown bark
                            // in deep furrows; dark yellow-green needles; cones hanging
    kPgPonderosa = 31,      // Pinus ponderosa: 30-55 m; Jeffrey's twin -- an open crown of long-needled tufts, a straight
                            // bole of large YELLOW-ORANGE plates in black fissures; YELLOW-green needles (Jeffrey's are
                            // blue-green), smaller prickly cones
    kPgSierraJuniper = 32,  // Juniperus grandis: 10-15 (to 26) m, a STOUT trunk 0.3-1 (to 3) m; pyramidal young, rounded
                            // and irregular old, on the granite with red fir, whitebark, lodgepole and Jeffrey; reddish-
                            // brown bark peeling in thin strips; grey-green scale leaves, blue berries
    kPgCalBlackOak = 33,    // Quercus kelloggii, California black oak: 9-25 (36) m, 0.3-1.4 m DBH; a broad rounded crown
                            // on a clean bole in the open, narrow in the stand and irregularly broad old; often forked
                            // and multi-stemmed from root-crown sprouts; dark grey bark, smooth young, platy old; deeply
                            // lobed bright yellow-green leaves (winter-deciduous)
    kPgCanyonOak = 34,      // Quercus chrysolepis, canyon live oak: 5-30 m; a dense, WIDE-SPREADING crown nearly to the
                            // ground in the open; a shrub on the rocky ridges, a tree in the canyons; thin light grey
                            // scaly bark; thick leathery dark green leaves, golden-grey beneath
    kPgCottonwood = 35,     // Populus trichocarpa, black cottonwood: 25-45 m along the rivers; a straight bole and a narrow
                            // to rounded crown of ascending limbs; deeply furrowed grey bark old; dark green leaves,
                            // silvery-white beneath
    kPgWhiteAlder = 36,     // Alnus rhombifolia: 9-25 m on the streams; a rounded open crown, often several stems, the low
                            // limbs over the water; pale ash-grey smooth bark, scaly at the foot, white lichens; dark green
    // THE KLAMATH'S MIXED EVERGREEN FOREST (user 2026-10-28: Trinity Lake -- LANDFIRE 7043, "Mediterranean California
    // Mixed Evergreen Forest", 18% of the block: Douglas-fir over tanoak and Pacific madrone, with canyon live oak; FEIS)
    kPgMadrone = 37,        // Arbutus menziesii, Pacific madrone: 6-30 (40) m; a broad, IRREGULAR rounded crown, the trunk
                            // often leaning or forked toward the light, crooked limbs; smooth RED-ORANGE bark peeling in
                            // thin curls to green-tan beneath; thick glossy dark green leaves (evergreen)
    kPgTanoak = 38,         // Notholithocarpus densiflorus, tanoak: 15-40 (60) m; a dense, narrow-to-broad OVOID crown,
                            // conical young; under the Douglas-fir a slender bole; smooth grey-brown bark, fissured old;
                            // stiff leathery leaves, dark green above, rusty-woolly beneath
    // THE GIANT SEQUOIA (user 2026-10-29, Sequoia National Park: "start the new sequoia build"; FEIS Sequoiadendron
    // giganteum, NPS SEKI): in its groves only (tools/burn_groves.py, EVT 9990)
    kPgSequoia = 39,        // Sequoiadendron giganteum: 50-95 m, the bole 3-8 (11) m through at the foot, the largest trees
                            // by volume on Earth (General Sherman 84 m); a dense narrow SPIRE young, its limbs to the
                            // ground; old, the bole bare for 30-40 m under a ROUNDED, irregular crown of a few massive
                            // upturned limbs; thick soft fibrous CINNAMON-RED bark in deep ridges, black fire scars at
                            // the foot; blue-green scale-leaved sprays in dense clumps
    // THE COAST REDWOOD (user 2026-11-04, Big Sur: "make sure to get new data for the trees"; FEIS Sequoia sempervirens,
    // the Jepson eFlora, NPS Redwood): LANDFIRE 7015, California Coastal Redwood Forest -- the Santa Lucia's fog canyons
    // (the Little Sur, Bixby Creek, Pfeiffer), the species' southern end
    kPgCoastRedwood = 40,   // Sequoia sempervirens: the tallest trees on Earth (to 116 m in Humboldt; Big Sur's canyon trees
                            // 45-70 m), the bole 2-4 m through over a flared, buttressed foot, often in FAIRY RINGS of
                            // sprouts round an old stump; a NARROW conical-to-columnar crown, the bole clean for a third
                            // to half its height in the stand; short limbs level or drooping with upturned tips; thick
                            // soft fibrous RED-BROWN bark (duller and browner than the sequoia's), weathering grey;
                            // flat dark yellow-green sprays of two-ranked needles, a paler grey-green on the tops
    // ...AND THE COAST'S BROADLEAVES (the same day, "no stand ins": LANDFIRE 7014 Central and Southern California Mixed
    // Evergreen Woodland and the redwood canyons' understorey -- FEIS Quercus agrifolia, Umbellularia californica)
    kPgCoastLiveOak = 41,   // Quercus agrifolia, coast live oak: 10-25 m; a BROAD dense rounded crown, often wider than tall,
                            // massive twisting limbs sweeping out and down to the ground in the open; smooth grey bark,
                            // furrowed old; small convex spiny-edged glossy dark green leaves (evergreen)
    kPgBayLaurel = 42,      // Umbellularia californica, California bay: 10-25 (45) m in the canyons; a dense rounded crown,
                            // usually SEVERAL STEMS from a burl, leaning out over the creeks; thin grey-brown bark, scaly
                            // old; narrow glossy deep yellow-green aromatic leaves (evergreen)
    // NEW YORK CITY'S (user 2026-11-04: "give me a 10kmx10km lidar scanned map of new york city"): the four commonest of
    // its street and park trees (the NYC Parks 2015 street tree census: London planetree 13%, honeylocust 10%, pin oak 8%;
    // Central Park's and the Mall's American elms) -- FEIS, the USDA Silvics of North America
    kPgLondonPlane = 43,    // Platanus x acerifolia, London planetree: 20-35 m; a BROAD rounded crown on massive spreading
                            // limbs; the bark peeling in plates to a MOTTLED camouflage of cream, olive and grey-brown;
                            // big maple-like medium green leaves
    kPgHoneyLocust = 44,    // Gleditsia triacanthos (the thornless street form): 15-25 m; an OPEN, airy spreading crown of
                            // ascending limbs, light dappled shade; fine pinnate yellow-green leaflets; dark grey-brown
                            // bark in long scaly ridges
    kPgPinOak = 45,         // Quercus palustris, pin oak: 18-25 m; a PYRAMIDAL crown on a straight central leader -- the low
                            // limbs drooping, the middle level, the top ascending; smooth grey bark, shallow-fissured old;
                            // deeply lobed glossy dark green leaves
    kPgAmElm = 46,          // Ulmus americana, American elm: 20-30 m; the VASE -- the trunk forking low into several limbs
                            // that rise and arch out, the twigs drooping at the rim; dark grey bark in deep interlacing
                            // ridges; dark green oval leaves
    // THE GREAT SMOKY MOUNTAINS' (user 2026-11-13: "I want you to build the new tree models for the smokies"): the cove and
    // northern hardwood trees the Appalachian oak wood (9..15) did not have, and the coves' conifer. USDA Silvics of North
    // America / FEIS; the Smokies' own: Whittaker 1956 (Vegetation of the Great Smoky Mountains), the park's old-growth notes
    kPgBeech = 47,          // Fagus grandifolia, American beech: 20-30 m; a DENSE rounded crown low on a short bole, limbs
                            // spreading near level; SMOOTH light blue-grey "elephant skin" bark at any age; dark blue-green
                            // toothed leaves -- the northern hardwoods' and the high gaps' (beech gaps above 1,400 m)
    kPgBuckeye = 48,        // Aesculus flava, yellow buckeye: 20-30 (to 40) m in the coves; a tall straight bole and an OVAL
                            // crown of stout ascending limbs; grey-brown bark broken into thin scaly plates; big palmate
                            // leaves, a bright yellow-green
    kPgYellowBirch = 49,    // Betula alleghaniensis, yellow birch: 18-24 (30) m; an IRREGULAR rounded crown of long spreading
                            // limbs; BRONZE to silvery-yellow bark peeling in thin papery curls, old trunks darker plates;
                            // often perched on a boulder or an old log; the northern hardwoods' with beech and buckeye
    kPgEHemlock = 50,       // Tsuga canadensis, eastern hemlock: 25-35 (50) m along the creeks and in the coves; a BROAD dense
                            // pyramid of long flat sprays to near the ground, the leader NODDING; dark red-brown furrowed
                            // bark; dark green short needles (the undersides' white lines silver it from below)
    // YOSEMITE'S FOOTHILLS AND THE VALLEY'S UNDERSTOREY (user 2026-11-17, the 50 km bake: "make sure to generate new tree
    // models for the yosemite national park if needed"): the 50 km square runs down the Merced canyon to El Portal (~600 m)
    // -- LANDFIRE's oak woodland (7029), chaparral (7105 / 7097) and blue oak-foothill pine (7114), ~6% of it -- and the
    // Valley's mixed conifer has its dogwood and maple storey; none of them had a model (gray pine drew as ponderosa).
    // FEIS, the Jepson eFlora, Silvics of North America, NPS Yosemite's trees
    kPgGrayPine = 51,       // Pinus sabiniana, gray (foothill) pine: 12-25 (32) m; the trunk FORKS or bends into several long
                            // ascending stems, a SPARSE open crown you can see through; long (20-30 cm) drooping GREY-GREEN
                            // needles in threes; dark grey-brown rough furrowed bark; heavy 15-25 cm cones
    kPgBlueOak = 52,        // Quercus douglasii, blue oak: 6-18 (25) m; a short stout trunk under a compact ROUNDED crown;
                            // light grey bark in small checkered scales; small shallow-lobed BLUE-GREEN leaves
                            // (winter-deciduous) -- the foothill woodland's below ~1,200 m with the gray pine
    kPgInteriorLiveOak = 53,// Quercus wislizeni, interior live oak: 9-22 m, a shrub on the dry rock; a DENSE rounded crown,
                            // often several stems from the base; smooth grey bark, dark and furrowed old; flat glossy dark
                            // green leaves (evergreen) -- the Merced canyon's foothill and lower montane slopes
    kPgCalBuckeye = 54,     // Aesculus californica, California buckeye: 4-12 m; a BROAD rounded crown often wider than tall,
                            // a short trunk often several; SMOOTH SILVER-GREY bark; palmate bright green leaves of five
                            // leaflets (summer-deciduous -- bare silver limbs and hanging pear-shaped fruit by August)
    kPgBigleafMaple = 55,   // Acer macrophyllum, bigleaf maple: 15-30 (35) m; a broad rounded crown on several trunks or
                            // stout spreading limbs, moss-hung; grey-brown bark, ridged old; the biggest leaves of any
                            // maple (15-30 cm), bright green -- the Valley's talus, streams and shaded canyons
    kPgPacDogwood = 56,     // Cornus nuttallii, Pacific dogwood: 6-15 (20) m under the conifers; a slender trunk and LAYERED
                            // near-level limbs, a rounded crown; thin smooth grey-brown bark, small plates old; oval
                            // medium green leaves (the white bracts of April and May) -- the Valley's and Wawona's
    // -- THE NORTH CASCADES' OWN (user 2026-11-27: "id the 100kmx100km diablo correct in terms of vegetation" -> "do
    //    everything in one go"): the trees dia100's LANDFIRE and TreeMap name that pinegen drew with California and Rockies
    //    stand-ins. From Silvics of North America (Agriculture Handbook 654) and FEIS:
    kPgWRedcedar = 57,      // Thuja plicata, western redcedar: 45-60 (70) m, 1.5-3 m DBH old; a FLARED, BUTTRESSED, fluted
                            // foot; thin fibrous bark in long vertical strips, cinnamon-red weathering silver-grey; a
                            // conical crown of limbs that DROOP and turn up at the tips (a J), flat lacy sprays hanging;
                            // glossy yellow-green; old trees spike-topped -- the valley floors and wet slopes
    kPgSilverFir = 58,      // Abies amabilis, Pacific silver fir: 40-55 m, 0.6-1.2 m; a SYMMETRIC NARROW SPIRE of short
                            // near-level limbs, to the ground in the shade; SMOOTH light silver-grey bark, resin blisters,
                            // chalky patches; dark glossy green, silver-white beneath -- the mesic middle slopes
    kPgWHemlock = 59,       // Tsuga heterophylla, western hemlock: 50-60 m, 1-2 m; a narrow cone with the DROOPING LEADER,
                            // slender drooping limbs, feathery sprays; dark yellowish-green; red-brown furrowed scaly
                            // bark -- the commonest tree of the west slope
    kPgWLarch = 60,         // Larix occidentalis, western larch: 30-55 m, 0.9-1.5 m; a tall CLEAN straight bole under a
                            // SHORT, OPEN, narrow crown of short level limbs; thick cinnamon-red plated bark; soft light
                            // green needles in tufts (gold in October, bare in winter -- pinegen grows summer's) -- the
                            // east slope's dry mixed conifer
    kPgSubLarch = 61,       // Larix lyallii, subalpine larch: 10-25 m; a sparse, IRREGULAR, gnarled crown at treeline
                            // (1,800-2,400 m), stout for its height; thin grey-brown furrowed bark; soft blue-green tufts
                            // -- the east side's high basins (Washington Pass, Maple Pass)
    kPgRedAlder = 62        // Alnus rubra, red alder: 20-30 m, 0.3-0.6 m; a narrow rounded crown on a straight stem;
                            // SMOOTH grey bark BLOTCHED WHITE with crustose lichens; dark green leaves -- the river bars,
                            // landslides and roadsides of the west slope
};
inline bool pgIsPnw(int k) { return k >= kPgWRedcedar && k <= kPgRedAlder; }   // (the North Cascades' own -- generatePines pnw)
// (THE PACIFIC NORTHWEST'S OTHER TREES pinegen already grows for other maps -- built on a pnw map as well: the west
//  slope's Douglas-fir, ponderosa, black cottonwood, bigleaf maple, Pacific dogwood)
inline bool pgIsPnwBorrowed(int k) {
    return k == kPgDouglasFirW || k == kPgPonderosa || k == kPgCottonwood || k == kPgBigleafMaple || k == kPgPacDogwood;
}
inline bool pgIsYosFoothill(int k) { return k >= kPgGrayPine && k <= kPgPacDogwood; }   // (Yosemite's foothill + Valley kinds, 2026-11-17)
inline bool pgIsWestSierra(int k) { return (k >= kPgWhiteFir && k <= kPgBayLaurel) || pgIsYosFoothill(k); }   // (and Big Sur's coast trees: the Pacific slope's, never on a Rockies map)
inline bool pgIsCoast(int k) { return k >= kPgCoastRedwood && k <= kPgBayLaurel; }   // (Big Sur's own -- generatePines coast)
inline bool pgIsCity(int k) { return k >= kPgLondonPlane && k <= kPgAmElm; }   // (New York's own -- generatePines city)
inline bool pgIsBasin(int k) { return k == kPgPinyon || k == kPgJuniper; }
inline bool pgIsRockies(int k) { return k >= kPgEngSpruce && k <= kPgBlueSpruce; }
// (the Smokies' own -- generatePines east: the Appalachian oak wood's seven kinds, grown as streamed slots only there, and
//  the four new ones)
inline bool pgIsSmokies(int k) { return (k >= kPgWhiteOak && k <= kPgTulip) || (k >= kPgBeech && k <= kPgEHemlock); }
inline bool pgIsOak(int k) { return (k >= kPgWhiteOak && k <= kPgOhia) || (k >= kPgCalBlackOak && k <= kPgTanoak) || k == kPgCoastLiveOak || k == kPgBayLaurel || pgIsCity(k) || (k >= kPgBeech && k <= kPgYellowBirch) || (k >= kPgBlueOak && k <= kPgPacDogwood) || k == kPgRedAlder; }
inline bool pgIsTropics(int k) { return k >= kPgKukui && k <= kPgOhia; }

inline const char *pgKindName(int k) {
    switch (k) {
        case kPgJeffrey: return "Jeffrey pine";
        case kPgLodgepole: return "lodgepole pine";
        case kPgWhitePine: return "western white pine";
        case kPgRedFir: return "red fir";
        case kPgSugarPine: return "sugar pine";
        case kPgWhitebark: return "whitebark pine";
        case kPgHemlock: return "mountain hemlock";
        case kPgBirch: return "paper birch";
        case kPgQAspen: return "quaking aspen";
        case kPgWhiteOak: return "white oak";
        case kPgBurOak: return "chestnut oak";
        case kPgRedOak: return "northern red oak";
        case kPgBlackOak: return "black oak";
        case kPgHickory: return "shagbark hickory";
        case kPgHardwood: return "red maple / blackgum / sourwood";
        case kPgTulip: return "tulip poplar";
        case kPgKukui: return "kukui";
        case kPgHau: return "hau";
        case kPgMonkeypod: return "monkeypod";
        case kPgIronwood: return "ironwood";
        case kPgOhia: return "'ohi'a lehua";
        case kPgPinyon: return "singleleaf pinyon";
        case kPgJuniper: return "Utah juniper";
        case kPgEngSpruce: return "Engelmann spruce";
        case kPgSubFir: return "subalpine fir";
        case kPgDougFir: return "Douglas-fir";
        case kPgLimber: return "limber pine";
        case kPgBlueSpruce: return "blue spruce";
        case kPgWhiteFir: return "white fir";
        case kPgIncenseCedar: return "incense cedar";
        case kPgDouglasFirW: return "Douglas-fir";
        case kPgPonderosa: return "ponderosa pine";
        case kPgSierraJuniper: return "Sierra juniper";
        case kPgCalBlackOak: return "California black oak";
        case kPgCanyonOak: return "canyon live oak";
        case kPgCottonwood: return "black cottonwood";
        case kPgWhiteAlder: return "white alder";
        case kPgMadrone: return "Pacific madrone";
        case kPgTanoak: return "tanoak";
        case kPgSequoia: return "giant sequoia";
        case kPgCoastRedwood: return "coast redwood";
        case kPgCoastLiveOak: return "coast live oak";
        case kPgBayLaurel: return "California bay laurel";
        case kPgLondonPlane: return "London plane";
        case kPgHoneyLocust: return "honey locust";
        case kPgPinOak: return "pin oak";
        case kPgAmElm: return "American elm";
        case kPgBeech: return "American beech";
        case kPgBuckeye: return "yellow buckeye";
        case kPgYellowBirch: return "yellow birch";
        case kPgEHemlock: return "eastern hemlock";
        case kPgGrayPine: return "gray pine";
        case kPgBlueOak: return "blue oak";
        case kPgInteriorLiveOak: return "interior live oak";
        case kPgCalBuckeye: return "California buckeye";
        case kPgBigleafMaple: return "bigleaf maple";
        case kPgPacDogwood: return "Pacific dogwood";
        case kPgWRedcedar: return "western redcedar";
        case kPgSilverFir: return "Pacific silver fir";
        case kPgWHemlock: return "western hemlock";
        case kPgWLarch: return "western larch";
        case kPgSubLarch: return "subalpine larch";
        case kPgRedAlder: return "red alder";
        default: return "?";
    }
}

// THE SILHOUETTE a crown is grown to. A form is the envelope the whorls fill
// (pgProfile) and, for the three old-growth forms, a different way of building
// the crown altogether: massive limbs ending in foliage PADS grown by space
// colonisation, or a sugar pine's long arms.
enum PgForm : int {
    kPgSpire = 0,     // a cone, longest limbs lowest: fir, hemlock, a young pine
    kPgColumn = 1,    // a narrow cylinder under a short cone: the snow-shedding fir
    kPgOpen = 2,      // the open ovate pine crown, widest a third up, round-topped
    kPgUmbrella = 3,  // old growth: massive upcurved limbs ending in a broad rounded dome of clumps
    kPgSparse = 4,    // a veteran's few massive limbs and the sky between them
    kPgArms = 5,      // sugar pine: long horizontal arms high on a clean bole
    kPgHigh = 6,      // doghair: a short narrow crown on the top of a bare pole
    kPgDome = 7,      // a rounded bush: whitebark, a broken-topped lodgepole
    kPgFull = 8,      // open-grown: a broad cone, green nearly to the ground
};

// TRAITS: the events and circumstances that make one tree an individual. A
// slot takes a form and any number of these; the generator reads each one.
enum : uint32_t {
    kPgFork = 1u << 0,        // the trunk forks into two leaders from mid-height
    kPgTwin = 1u << 1,        // two stems from one root (both are bole)
    kPgMulti = 1u << 2,       // three to five stems from one root (whitebark)
    kPgCandelabra = 1u << 3,  // top lost; limbs below it turned up as new leaders
    kPgPistol = 1u << 4,      // the butt sweeps downhill, then the stem stands up
    kPgLean = 1u << 5,        // the whole stem leans
    kPgTwist = 1u << 6,       // a contorted, sinuous stem (wind, snow creep)
    kPgFlag = 1u << 7,        // wind-flagged: limbs only on the leeward side
    kPgOneSide = 1u << 8,     // a neighbour shaded one side
    kPgSpike = 1u << 9,       // dead spike top, a live replacement leader below it
    kPgBroken = 1u << 10,     // top snapped off; a bushy crown of new tops round the stub
    kPgCatface = 1u << 11,    // a fire scar hollowed into the foot of the bole
    kPgLightning = 1u << 12,  // a spiral strip of bark blown off by lightning
    kPgBrooms = 1u << 13,     // dwarf-mistletoe witches' brooms
    kPgLichen = 1u << 14,     // wolf lichen above the snow line and on dead wood
    kPgSnags = 1u << 15,      // broken limbs, dead stubs, dead lower crown
    kPgGappy = 1u << 16,      // missing whorls, big gaps
    kPgDense = 1u << 17,      // a full, dense crown
    kPgNod = 1u << 18,        // hemlock's nodding leader
    kPgDroop = 1u << 19,      // pendulous branches
    kPgCones = 1u << 20,      // conspicuous cones (hanging, or upright on a fir)
    kPgDeadStem = 1u << 21,   // one stem of a clump is a silver snag
    kPgStunted = 1u << 22,    // old but short: a thick, gnarled bole and limbs for its height
    // ...and four the broadleaves bring (birchgen.h's archetypes):
    kPgConk = 1u << 23,       // a black chaga canker bulging from an old birch's stem
    kPgScar = 1u << 24,       // aspen: the black scarred lower bole (elk, sunscald, canker)
    kPgOldFoot = 1u << 25,    // a dark, furrowed foot -- the bark of an old birch's base
    kPgThin = 1u << 26,       // a thin crown, sky through it
    // A STANDING SNAG (user 2026-09-27: "dead wood on the pine side"): every
    // stem dead -- grey stubs, no needles, wolf lichen for the one foliage
    // colour -- the bark sloughing from the top down, most tops snapped blunt.
    kPgDead = 1u << 27,
    // ...and two the oaks bring (oakgen.h's archetypes):
    kPgDeadLimb = 1u << 28,   // a whole scaffold limb dead, grey and broken off short
    kPgLowLimb = 1u << 29,    // the savanna oak's huge low limb, sweeping out near level to the crown's rim
    // ...and the mangroves' (the island, 2026-10-01): drawn after the ground rule
    kPgPropRoots = 1u << 30,  // a red mangrove's arching prop roots, trunk down into the mud
    kPgPencilRoots = 1u << 31,// a black mangrove's field of pencil roots round its foot
};

struct PgSp {
    float rPerM;             // trunk radius at the foot per metre of height, voxels
    int style;               // branch style (PgBr)
    float baseA, baseB;      // lowest live whorl of an adult, fraction of H
    float gapA, gapB;        // whorl spacing at 26.5 m, voxels
    int nbA, nbB;            // branches per whorl
    float skip;              // chance a whorl branch is missing
    float jitA, jitB;        // per-branch length factor: lengths vary within a whorl
    float pitchLo, pitchHi;  // initial slope (dz per horizontal), bottom..top of crown
    float dip, rise;         // sag mid-branch, upturn at the tip (fractions of L)
    float twigUp, twigLen, twigGap;
    float tuftLen;
    int tuftN;
    float twigFrom;          // foliage only beyond this fraction of a long branch
    float rMaxPerM;          // thickest ordinary limb, voxels per metre of height
    float deadFrac, deadChance;
    int snagA, snagB;        // dead stubs on the bare bole
};

enum PgBr : int { kPgBrPine = 0, kPgBrFir = 1, kPgBrHem = 2, kPgBrArm = 3, kPgBrUp = 4, kPgBrLimb = 5,
                  kPgBrBirch = 6,    // sympodial ascending limbs, arching out, pendulous twigs
                  kPgBrAspen = 7,    // short stiff upswept limbs, twigs held out
                  kPgBrOak = 8 };    // the oaks' secondary limbs: zig-zag, spreading, twigs in clusters

inline PgSp pgSp(int kind) {
    switch (kind) {
        case kPgJeffrey:
            return {0.125f, kPgBrPine, 0.36f, 0.46f, 7.5f, 11.5f, 3, 5, 0.33f, 0.55f, 1.12f, -0.25f, 0.65f,
                    0.16f, 0.34f, 0.75f, 3.4f, 3.6f, 5.0f, 16, 0.5f, 0.057f, 0.10f, 0.35f, 3, 6};
        case kPgLodgepole:
            return {0.09f, kPgBrPine, 0.50f, 0.60f, 5.0f, 7.5f, 4, 5, 0.12f, 0.72f, 1.08f, -0.2f, 0.45f,
                    0.20f, 0.20f, 0.45f, 2.6f, 2.6f, 3.5f, 11, 0.3f, 0.034f, 0.25f, 0.6f, 10, 18};
        case kPgWhitePine:
            return {0.115f, kPgBrPine, 0.30f, 0.38f, 8.5f, 12.0f, 4, 5, 0.2f, 0.8f, 1.08f, -0.08f, 0.3f,
                    0.10f, 0.35f, 0.35f, 2.8f, 3.0f, 4.0f, 13, 0.4f, 0.042f, 0.10f, 0.4f, 3, 6};
        case kPgRedFir:
            return {0.125f, kPgBrFir, 0.10f, 0.16f, 5.0f, 7.0f, 5, 6, 0.05f, 0.78f, 1.08f, -0.32f, 0.12f,
                    0.12f, 0.12f, 0.10f, 5.0f, 2.4f, 2.0f, 0, 0.1f, 0.042f, 0.12f, 0.5f, 2, 4};
        case kPgSugarPine:
            return {0.15f, kPgBrPine, 0.42f, 0.55f, 9.0f, 14.0f, 3, 5, 0.4f, 0.5f, 1.1f, -0.12f, 0.2f,
                    0.10f, 0.18f, 0.45f, 3.0f, 3.4f, 4.2f, 14, 0.45f, 0.06f, 0.10f, 0.4f, 3, 6};
        case kPgWhitebark:
            return {0.20f, kPgBrUp, 0.08f, 0.20f, 3.5f, 5.0f, 3, 5, 0.15f, 0.7f, 1.1f, 0.15f, 0.55f,
                    0.05f, 0.3f, 0.8f, 2.2f, 2.0f, 3.2f, 14, 0.45f, 0.08f, 0.2f, 0.4f, 1, 3};
        // THE BROADLEAVES. The fields mean what they mean for a conifer, read
        // for a birch: the "whorl" gap is the spacing of the alternate scaffold
        // limbs up the stem, nb the limbs per node (1-2, spiralled at the
        // golden angle), pitch how steeply a limb climbs (a paper birch's
        // ascend at 30-60 deg and arch out, an aspen's are held stiffly up),
        // dip/rise the arch of a limb (a paper birch's outer limb sags; an
        // aspen's turns up), twigUp the hang of the twigs (paper birch
        // pendulous, aspen held out), tuft the size of a LEAF SPRAY -- the
        // few leaves on a short shoot -- and twigFrom where along a twig they
        // start. THE CROWN BASE IS MEASURED (Russell & Weiskittel 2011, stand-
        // grown live crown ratio): paper birch 0.44 +- 0.15, aspen 0.39 +-
        // 0.15 -- so a stand birch's crown starts at 45-64% of its height, an
        // aspen's at 52-70%. Open-grown forms move it down (birchgen.h). The
        // trunk (rPerM) and crown width are NOT read from here for these two:
        // birchgen.h takes them from the Minnesota FIA height-diameter fit and
        // Bechtold's crown-width equations.
        case kPgBirch:
            return {0.10f, kPgBrBirch, 0.45f, 0.64f, 5.0f, 8.0f, 1, 2, 0.15f, 0.6f, 1.1f, 0.55f, 1.6f,
                    0.18f, -0.10f, -0.55f, 5.0f, 2.5f, 2.6f, 12, 0.35f, 0.05f, 0.12f, 0.3f, 1, 3};
        case kPgQAspen:
            return {0.09f, kPgBrAspen, 0.52f, 0.70f, 4.0f, 6.5f, 1, 2, 0.2f, 0.5f, 1.0f, 1.0f, 2.4f,
                    0.05f, 0.08f, 0.25f, 2.6f, 2.0f, 2.3f, 10, 0.25f, 0.04f, 0.15f, 0.35f, 1, 4};
        // THE OAK WOOD. A "whorl" here is a secondary limb on the central
        // stem above the scaffold limbs (pgTree's oak crown grows those);
        // pitch the climb of a secondary limb, near level low in an oak's
        // crown and ascending high in it (red oak: "stout branches at right
        // angles to the stem, a narrow round-topped head"; hickory and maple
        // ascending), tuft a CLUSTER of leaves at a twig end. THE CROWN BASE
        // is 1 - crown ratio for a stand-grown tree (the oaks 0.40-0.52,
        // hickory 0.38, the shade-tolerant maple 0.55); open-grown forms move
        // it down in pgTree. The trunk and the crown width are NOT read from
        // here: pgDbhM / pgOakCrownWidthM take them from FVS Lake States.
        // CROWN BASES from stand-grown live crown ratios (Lake States / New
        // England oak-hickory, ~40-55% of the height is crown): the first cut
        // started the crown at 45-65% and the forest trees read as lollipops.
        case kPgWhiteOak:
            return {0.12f, kPgBrOak, 0.30f, 0.42f, 6.0f, 9.0f, 1, 3, 0.2f, 0.45f, 0.8f, 0.12f, 0.85f,
                    0.2f, 0.25f, 0.25f, 3.6f, 2.4f, 2.4f, 12, 0.3f, 0.07f, 0.2f, 0.3f, 0, 2};
        case kPgBurOak:
            return {0.12f, kPgBrOak, 0.28f, 0.40f, 6.0f, 9.0f, 1, 3, 0.2f, 0.45f, 0.8f, 0.05f, 0.8f,
                    0.25f, 0.3f, 0.3f, 3.2f, 2.2f, 2.5f, 12, 0.3f, 0.08f, 0.25f, 0.35f, 0, 2};
        case kPgRedOak:
            return {0.12f, kPgBrOak, 0.32f, 0.44f, 6.5f, 9.5f, 1, 3, 0.2f, 0.45f, 0.8f, 0.2f, 0.9f,
                    0.15f, 0.2f, 0.3f, 3.6f, 2.4f, 2.4f, 12, 0.3f, 0.07f, 0.2f, 0.3f, 0, 2};
        case kPgBlackOak:
            return {0.12f, kPgBrOak, 0.30f, 0.42f, 6.0f, 10.0f, 1, 3, 0.3f, 0.35f, 0.95f, 0.15f, 1.0f,
                    0.2f, 0.25f, 0.25f, 3.4f, 2.5f, 2.3f, 12, 0.3f, 0.07f, 0.25f, 0.35f, 0, 2};
        case kPgHickory:
            return {0.11f, kPgBrOak, 0.36f, 0.46f, 6.5f, 9.5f, 1, 2, 0.2f, 0.4f, 0.75f, 0.6f, 1.4f,
                    0.1f, 0.3f, 0.45f, 3.4f, 2.6f, 2.6f, 12, 0.3f, 0.06f, 0.2f, 0.3f, 0, 2};
        case kPgHardwood:
            return {0.11f, kPgBrOak, 0.28f, 0.38f, 5.5f, 8.0f, 1, 3, 0.15f, 0.45f, 0.8f, 0.5f, 1.3f,
                    0.1f, 0.25f, 0.35f, 3.2f, 2.2f, 2.5f, 12, 0.3f, 0.06f, 0.15f, 0.3f, 0, 2};
        // TULIP POPLAR: the tallest hardwood in the East, a clear straight bole
        // to half its height or more and a narrow high crown of ascending limbs
        // (forest-grown live crown ratio ~0.35-0.45).
        case kPgTulip:
            return {0.10f, kPgBrOak, 0.40f, 0.50f, 5.5f, 8.5f, 1, 2, 0.15f, 0.4f, 0.75f, 0.7f, 1.5f,
                    0.1f, 0.3f, 0.45f, 3.4f, 2.3f, 2.6f, 12, 0.3f, 0.05f, 0.15f, 0.3f, 0, 2};
        // THE TROPICS' BROADLEAVES. Monkeypod: a dense flat-topped dome on a short
        // bole (its slots' form spreads it); ironwood: fine and open; hau:
        // sprawling; kukui: thick smooth limbs, an open crown; 'ohi'a: gnarled.
        case kPgMonkeypod:
            return {0.12f, kPgBrOak, 0.25f, 0.38f, 4.0f, 6.0f, 1, 3, 0.15f, 0.5f, 0.9f, 0.2f, 0.9f,
                    0.2f, 0.25f, 0.2f, 3.0f, 2.0f, 2.2f, 12, 0.3f, 0.07f, 0.1f, 0.2f, 0, 1};
        case kPgIronwood:
            return {0.12f, kPgBrOak, 0.28f, 0.42f, 4.5f, 7.0f, 1, 3, 0.2f, 0.5f, 0.9f, 0.4f, 1.1f,
                    0.15f, 0.25f, 0.25f, 3.0f, 2.2f, 2.4f, 12, 0.3f, 0.06f, 0.15f, 0.3f, 0, 2};
        case kPgHau:        // sprawling, the leaves big and round: big sprays
            return {0.12f, kPgBrOak, 0.10f, 0.22f, 3.5f, 5.5f, 1, 3, 0.2f, 0.5f, 0.9f, 0.1f, 0.7f,
                    0.25f, 0.2f, 0.3f, 3.0f, 2.4f, 3.4f, 14, 0.3f, 0.09f, 0.1f, 0.2f, 0, 1};
        case kPgKukui:      // thick smooth limbs, an open crown
            return {0.12f, kPgBrOak, 0.30f, 0.42f, 5.5f, 8.0f, 1, 2, 0.25f, 0.5f, 0.9f, 0.3f, 1.1f,
                    0.1f, 0.25f, 0.3f, 3.2f, 2.4f, 2.6f, 12, 0.3f, 0.09f, 0.1f, 0.2f, 0, 1};
        case kPgOhia:       // gnarled, twisting, the crown irregular
            return {0.12f, kPgBrOak, 0.22f, 0.36f, 4.0f, 6.5f, 1, 3, 0.25f, 0.4f, 0.9f, 0.2f, 1.0f,
                    0.25f, 0.2f, 0.25f, 2.8f, 2.2f, 2.2f, 12, 0.3f, 0.07f, 0.25f, 0.45f, 1, 3};
        // THE GREAT BASIN'S EDGE: whitebark's upswept limbs on a stout, low-branched stem. Pinyon: a dense rounded
        // crown nearly to the ground, 5-12 m; juniper: shorter (3-8 m), stouter, the foliage in thick scale-leaf
        // clumps (big tufts) and more dead wood. (Lanner 1981, The Pinon Pine; USFS FEIS Pinus monophylla /
        // Juniperus osteosperma.)
        // (pinyon's limbs are the PINE whorl's, held near level and upturned at the tips -- whitebark's upswept
        //  ones swept its low limbs up into the crown and left a lollipop on a bare pole, 2026-10-23 deck render)
        case kPgPinyon:
            return {0.26f, kPgBrPine, 0.02f, 0.08f, 3.5f, 5.0f, 4, 6, 0.12f, 0.75f, 1.1f, 0.0f, 0.35f,
                    0.12f, 0.35f, 0.6f, 2.4f, 1.8f, 3.4f, 16, 0.35f, 0.09f, 0.18f, 0.35f, 1, 3};
        case kPgJuniper:
            return {0.32f, kPgBrUp, 0.02f, 0.10f, 2.6f, 4.0f, 3, 5, 0.2f, 0.6f, 1.15f, 0.1f, 0.6f,
                    0.08f, 0.2f, 0.4f, 2.0f, 1.6f, 3.6f, 18, 0.35f, 0.09f, 0.25f, 0.45f, 2, 4};
        // THE ROCKIES. The spruces and the firs grow on the fir's branch (short, compact, the needles in sprays); the
        // limber pine on the whitebark's upswept limbs. Crown bases: spruce 50-70% crown (FEIS) -> 0.30-0.50 a stand
        // tree, lower for the open-grown forms -- but drawn from 0.10-0.22 (2026-10-24 deck render: 0.30-0.48 and the
        // dead lower limbs left a 34 m spruce a palm, its crown from 60% up; FEIS: the dead lower limbs PERSIST, so the
        // crown reads from low on the stem); subalpine fir's lower limbs reach the ground in the open, an overstory
        // one is clear 20-30% up; the trunks from the measured DBH at the dominant height (spruce ~60 cm at 30 m, fir
        // ~50 cm at 24 m, a 12 m limber pine stout and old).
        case kPgEngSpruce:   // short compact limbs, the branchlets hanging, the tips turned up
            return {0.10f, kPgBrFir, 0.10f, 0.22f, 4.5f, 6.5f, 5, 6, 0.06f, 0.75f, 1.05f, -0.25f, 0.18f,
                    0.10f, 0.16f, 0.18f, 4.2f, 2.2f, 2.0f, 0, 0.1f, 0.036f, 0.12f, 0.5f, 3, 6};
        case kPgSubFir:      // the shortest limbs of all, dense, the lowest drooping
            return {0.10f, kPgBrFir, 0.06f, 0.24f, 3.8f, 5.5f, 5, 6, 0.04f, 0.82f, 1.05f, -0.34f, 0.10f,
                    0.12f, 0.10f, 0.08f, 3.8f, 2.0f, 2.0f, 0, 0.1f, 0.03f, 0.15f, 0.5f, 2, 4};
        case kPgDougFir:     // longer, irregular limbs, the sprays drooping (2026-11-27 night: raggeder, as the coast tree's;
                             //  its limbs "more ascending" -- NRCan -- so pitchHi stays higher, the low ones sag less)
            //  (...RESTORED the same night: the tuned set was skip 0.2, jit 0.55-1.18, pitch -0.3..0.4, dip 0.14, rise 0.24,
            //   twigUp 0.08)
            return {0.13f, kPgBrFir, 0.15f, 0.28f, 6.0f, 8.5f, 4, 6, 0.12f, 0.7f, 1.12f, -0.28f, 0.25f,
                    0.10f, 0.14f, 0.2f, 4.6f, 2.4f, 2.2f, 0, 0.15f, 0.05f, 0.15f, 0.45f, 2, 5};
        case kPgLimber:      // whitebark's upswept limbs on a taller, single or few-stemmed tree
            return {0.18f, kPgBrUp, 0.10f, 0.26f, 4.0f, 5.5f, 3, 5, 0.18f, 0.65f, 1.1f, 0.12f, 0.5f,
                    0.06f, 0.3f, 0.75f, 2.4f, 2.0f, 3.4f, 14, 0.45f, 0.08f, 0.22f, 0.45f, 1, 3};
        case kPgBlueSpruce:  // full to the ground, stiff level limbs
            return {0.11f, kPgBrFir, 0.04f, 0.14f, 4.5f, 6.5f, 5, 6, 0.05f, 0.7f, 1.08f, -0.15f, 0.2f,
                    0.10f, 0.16f, 0.2f, 4.2f, 2.2f, 2.0f, 0, 0.1f, 0.04f, 0.12f, 0.4f, 1, 3};
        // THE SIERRA'S OWN (2026-10-25). White fir: the red fir's sprays, the lower limbs drooping and kept low on the
        // stem; incense cedar: long flat sprays drooping with upturned tips, the crown to the ground young; the west
        // slope's Douglas-fir: longer, more irregular limbs than the Rockies' and a higher crown in the stand; ponderosa:
        // the Jeffrey's whorls, the crown a little higher, the tufts longer (needles 13-25 cm); Sierra juniper: the Utah
        // juniper's upswept limbs on a far stouter, taller stem
        case kPgWhiteFir:
            return {0.12f, kPgBrFir, 0.08f, 0.18f, 4.8f, 6.8f, 4, 5, 0.06f, 0.78f, 1.08f, -0.38f, 0.10f,
                    0.14f, 0.10f, 0.06f, 4.8f, 2.4f, 2.0f, 0, 0.1f, 0.04f, 0.14f, 0.5f, 2, 4};
        case kPgIncenseCedar:
            return {0.14f, kPgBrFir, 0.06f, 0.20f, 5.5f, 8.0f, 4, 6, 0.1f, 0.7f, 1.12f, -0.30f, 0.25f,
                    0.10f, 0.20f, 0.25f, 5.2f, 2.6f, 2.4f, 0, 0.12f, 0.05f, 0.15f, 0.5f, 2, 5};
        case kPgDouglasFirW:   // (2026-11-27 night, against a coast Douglas-fir plate and the user's photo: was skip 0.12,
                               //  jit 0.7-1.14, pitch -0.32..0.22, dip 0.12, rise 0.16, twigUp 0.12 -- an even Christmas
                               //  tree of upswept planks; now ragged, gappy, the low limbs sagging and turning up at the tip)
            //  ...RESTORED the same night (user: "I dont like these new branches") -- the tuned set was
            //  skip 0.22, jit 0.62-1.25, pitch -0.45..0.35, dip 0.2, rise 0.3, twigUp 0
            return {0.13f, kPgBrFir, 0.18f, 0.32f, 6.5f, 9.0f, 4, 6, 0.12f, 0.7f, 1.14f, -0.32f, 0.22f,
                    0.12f, 0.16f, 0.12f, 5.0f, 2.6f, 2.4f, 0, 0.15f, 0.05f, 0.15f, 0.45f, 2, 5};
        case kPgPonderosa:
            return {0.125f, kPgBrPine, 0.40f, 0.52f, 7.5f, 11.0f, 3, 5, 0.33f, 0.55f, 1.12f, -0.2f, 0.6f,
                    0.15f, 0.32f, 0.7f, 3.4f, 3.4f, 5.2f, 16, 0.5f, 0.057f, 0.10f, 0.35f, 3, 6};
        case kPgSierraJuniper:
            return {0.40f, kPgBrUp, 0.04f, 0.14f, 3.0f, 4.5f, 3, 5, 0.2f, 0.6f, 1.15f, 0.05f, 0.55f,
                    0.08f, 0.2f, 0.4f, 2.2f, 1.6f, 3.6f, 18, 0.35f, 0.10f, 0.25f, 0.45f, 2, 4};
        // ...and its broadleaves on the oak crown: the black oak's crown in the top half in a stand; the canyon live oak
        // low and spreading; the cottonwood's ascending limbs high on a tall bole; the alder rounded and open
        case kPgCalBlackOak:
            return {0.12f, kPgBrOak, 0.35f, 0.50f, 6.0f, 9.5f, 1, 3, 0.25f, 0.4f, 0.9f, 0.2f, 1.0f,
                    0.2f, 0.25f, 0.25f, 3.4f, 2.5f, 2.4f, 12, 0.3f, 0.08f, 0.25f, 0.35f, 0, 2};
        case kPgCanyonOak:
            return {0.13f, kPgBrOak, 0.12f, 0.25f, 4.5f, 7.0f, 1, 3, 0.2f, 0.5f, 0.95f, 0.05f, 0.7f,
                    0.25f, 0.25f, 0.2f, 3.0f, 2.2f, 2.2f, 12, 0.3f, 0.09f, 0.2f, 0.35f, 0, 2};
        case kPgCottonwood:
            return {0.10f, kPgBrOak, 0.45f, 0.58f, 6.0f, 9.0f, 1, 2, 0.2f, 0.45f, 0.85f, 0.6f, 1.4f,
                    0.1f, 0.3f, 0.4f, 3.6f, 2.5f, 2.6f, 12, 0.3f, 0.07f, 0.2f, 0.35f, 0, 2};
        case kPgWhiteAlder:
            return {0.10f, kPgBrOak, 0.30f, 0.45f, 5.0f, 7.5f, 1, 2, 0.2f, 0.45f, 0.85f, 0.45f, 1.2f,
                    0.12f, 0.25f, 0.3f, 3.0f, 2.2f, 2.3f, 12, 0.3f, 0.05f, 0.15f, 0.3f, 0, 2};
        // ...the Klamath's: the madrone broad and irregular on crooked limbs (the canyon oak's spread, higher on its
        // bole); the tanoak a dense ovoid, narrower, its crown deep on the stem (the black oak's, closed up)
        case kPgMadrone:
            return {0.12f, kPgBrOak, 0.22f, 0.38f, 5.0f, 8.0f, 1, 3, 0.25f, 0.5f, 0.95f, 0.15f, 0.9f,
                    0.25f, 0.3f, 0.25f, 3.2f, 2.3f, 2.3f, 12, 0.3f, 0.09f, 0.25f, 0.35f, 0, 2};
        case kPgTanoak:
            return {0.12f, kPgBrOak, 0.25f, 0.40f, 4.5f, 7.0f, 1, 3, 0.2f, 0.4f, 0.85f, 0.3f, 1.1f,
                    0.15f, 0.22f, 0.25f, 2.8f, 2.0f, 2.2f, 12, 0.3f, 0.06f, 0.2f, 0.3f, 0, 2};
        // ...the giant sequoia: the juniper's upswept limbs and clumped scale-leaf sprays on a bole ~0.4 m through per
        // 10 m of height (an 80 m tree ~7 m at the foot), its lowest live limbs 40-55% up, a few massive limbs a whorl
        case kPgSequoia:
            return {0.42f, kPgBrUp, 0.40f, 0.55f, 6.0f, 9.0f, 3, 5, 0.25f, 0.6f, 1.15f, 0.10f, 0.55f,
                    0.08f, 0.2f, 0.4f, 2.4f, 1.8f, 3.6f, 18, 0.35f, 0.10f, 0.25f, 0.45f, 2, 4};
        // ...the coast redwood: the Douglas-fir's flat sprays (drooping, the tips turned up) on a bole ~0.5 m through per
        // 10 m (a 60 m tree ~3 m at its flared foot), the limbs SHORT for the height (a narrow crown), its lowest live
        // ones a third to half up in the stand, irregular whorls (a limb often missing), dead stubs on the clean bole
        case kPgCoastRedwood:
            return {0.26f, kPgBrFir, 0.30f, 0.45f, 6.0f, 8.5f, 4, 6, 0.18f, 0.55f, 1.0f, -0.38f, 0.12f,
                    0.14f, 0.14f, 0.10f, 4.6f, 2.4f, 2.2f, 0, 0.15f, 0.07f, 0.15f, 0.5f, 3, 7};
        // ...the coast live oak: the canyon oak's spread, wider and lower, the limbs sweeping down to the ground; the
        // bay laurel: the tanoak's dense rounded crown on several stems
        case kPgCoastLiveOak:
            return {0.14f, kPgBrOak, 0.08f, 0.20f, 4.5f, 7.0f, 1, 3, 0.2f, 0.55f, 1.0f, -0.02f, 0.6f,
                    0.3f, 0.25f, 0.2f, 3.0f, 2.2f, 2.2f, 12, 0.3f, 0.10f, 0.2f, 0.35f, 0, 2};
        case kPgBayLaurel:
            return {0.12f, kPgBrOak, 0.15f, 0.30f, 4.5f, 7.0f, 1, 3, 0.2f, 0.45f, 0.9f, 0.25f, 1.0f,
                    0.15f, 0.22f, 0.25f, 2.8f, 2.0f, 2.2f, 12, 0.3f, 0.07f, 0.2f, 0.3f, 0, 2};
        // ...New York's: the plane broad on massive limbs; the honey locust open and airy, few limbs a whorl; the pin oak
        // a pyramid, its low limbs drooping (pitch below level) and its top rising; the elm's vase -- the crown high,
        // the limbs steep and arching over (the dip)
        case kPgLondonPlane:
            return {0.12f, kPgBrOak, 0.25f, 0.40f, 6.0f, 9.0f, 1, 3, 0.2f, 0.45f, 0.9f, 0.15f, 0.9f,
                    0.2f, 0.25f, 0.25f, 3.4f, 2.5f, 2.4f, 12, 0.3f, 0.08f, 0.2f, 0.35f, 0, 2};
        case kPgHoneyLocust:
            return {0.10f, kPgBrOak, 0.30f, 0.45f, 6.5f, 9.5f, 1, 2, 0.3f, 0.45f, 0.95f, 0.25f, 1.0f,
                    0.15f, 0.25f, 0.3f, 3.2f, 2.6f, 2.0f, 10, 0.35f, 0.06f, 0.2f, 0.35f, 0, 2};
        case kPgPinOak:
            return {0.11f, kPgBrOak, 0.10f, 0.25f, 5.0f, 7.5f, 2, 3, 0.15f, 0.55f, 1.0f, -0.25f, 0.6f,
                    0.15f, 0.2f, 0.2f, 3.0f, 2.2f, 2.2f, 12, 0.3f, 0.06f, 0.2f, 0.35f, 0, 2};
        case kPgAmElm:
            return {0.13f, kPgBrOak, 0.35f, 0.50f, 6.0f, 9.0f, 1, 3, 0.2f, 0.5f, 1.0f, 0.45f, 1.2f,
                    0.25f, 0.1f, 0.3f, 3.4f, 2.6f, 2.6f, 12, 0.3f, 0.08f, 0.15f, 0.35f, 0, 2};
        // ...the Smokies': the beech's crown LOW and dense (shade-tolerant: a live crown ratio ~0.6-0.75), its limbs near
        // level; the buckeye's high on a tall bole, stout ascending limbs, big leaf sprays; the yellow birch's irregular,
        // long spreading limbs; the eastern hemlock the mountain hemlock's nodding sprays, longer and lower -- a BROAD
        // pyramid, not the subalpine spire
        case kPgBeech:
            // (low limbs climbing 0.25, not 0.05: the first deck render's long low limb sagged out to the side)
            return {0.12f, kPgBrOak, 0.20f, 0.32f, 5.0f, 7.5f, 1, 3, 0.12f, 0.45f, 0.8f, 0.25f, 0.9f,
                    0.12f, 0.2f, 0.2f, 3.0f, 2.2f, 2.3f, 12, 0.3f, 0.07f, 0.12f, 0.3f, 0, 2};
        case kPgBuckeye:
            return {0.11f, kPgBrOak, 0.36f, 0.46f, 6.0f, 9.0f, 1, 2, 0.2f, 0.45f, 0.85f, 0.45f, 1.2f,
                    0.15f, 0.28f, 0.35f, 3.6f, 2.6f, 2.8f, 14, 0.3f, 0.07f, 0.15f, 0.3f, 0, 2};
        case kPgYellowBirch:
            return {0.10f, kPgBrOak, 0.30f, 0.45f, 5.0f, 7.5f, 1, 3, 0.25f, 0.4f, 0.95f, 0.25f, 1.0f,
                    0.2f, 0.2f, 0.2f, 3.0f, 2.2f, 2.3f, 12, 0.3f, 0.05f, 0.2f, 0.35f, 0, 2};
        case kPgEHemlock:
            return {0.14f, kPgBrHem, 0.04f, 0.12f, 4.5f, 6.5f, 4, 6, 0.1f, 0.75f, 1.15f, -0.35f, 0.08f,
                    0.08f, -0.02f, -0.5f, 4.6f, 2.4f, 2.0f, 0, 0.15f, 0.045f, 0.15f, 0.4f, 2, 4};
        // ...YOSEMITE'S FOOTHILLS (2026-11-17): the gray pine the ponderosa's long tufts on few, widely spaced, ASCENDING
        // limbs (pitch up the whole crown; a whorl often missing -- the see-through crown), the crown low on an open-grown
        // bole, the twigs held low so the long needles hang; the blue oak compact and rounded on a short bole; the interior
        // live oak dense and rounded, lower; the buckeye a broad low dome on short stems; the bigleaf maple's crown high on
        // stout ascending limbs (the cottonwood's habit, broader); the dogwood's LAYERS -- level limbs, two or three a tier
        case kPgGrayPine:
            return {0.11f, kPgBrPine, 0.20f, 0.34f, 8.5f, 12.5f, 2, 4, 0.45f, 0.5f, 1.15f, 0.15f, 0.85f,
                    0.08f, 0.35f, 0.4f, 3.6f, 4.0f, 6.0f, 10, 0.5f, 0.065f, 0.18f, 0.45f, 2, 4};
        case kPgBlueOak:
            // (user 2026-11-17, deck 197/198: "fix" -- a long low limb hung out to one side: the low limbs climb 0.35, not
            //  0.15, sag 0.1, not 0.2, and no limb past 0.8 of the whorl's length -- the beech's fix, compact and round)
            return {0.12f, kPgBrOak, 0.20f, 0.35f, 4.5f, 7.0f, 1, 3, 0.2f, 0.45f, 0.8f, 0.35f, 0.9f,
                    0.1f, 0.25f, 0.25f, 2.8f, 2.0f, 2.0f, 12, 0.3f, 0.08f, 0.2f, 0.35f, 0, 2};
        case kPgInteriorLiveOak:
            return {0.13f, kPgBrOak, 0.10f, 0.22f, 4.5f, 7.0f, 1, 3, 0.15f, 0.5f, 0.95f, 0.10f, 0.8f,
                    0.2f, 0.25f, 0.2f, 2.8f, 2.0f, 2.2f, 12, 0.3f, 0.08f, 0.2f, 0.35f, 0, 2};
        case kPgCalBuckeye:
            return {0.12f, kPgBrOak, 0.05f, 0.15f, 4.0f, 6.0f, 1, 3, 0.2f, 0.5f, 1.0f, 0.10f, 0.6f,
                    0.25f, 0.25f, 0.2f, 2.8f, 2.2f, 2.4f, 12, 0.3f, 0.08f, 0.12f, 0.3f, 0, 1};
        case kPgBigleafMaple:
            // (user 2026-11-17, deck 205: "fix" -- a lollipop, a flat platform of level limbs on a tall bare bole: the fork
            //  at 15-26% of the height, not 25-40%, the lowest limbs climbing 0.45, not 0.3, less sag -- a rounded crown
            //  low on its stout limbs)
            //  (...and no limb past 0.8 of the whorl's length: deck 207's one long low limb)
            return {0.11f, kPgBrOak, 0.15f, 0.26f, 5.5f, 8.5f, 1, 3, 0.2f, 0.45f, 0.8f, 0.45f, 1.1f,
                    0.1f, 0.3f, 0.3f, 3.4f, 2.6f, 2.8f, 14, 0.3f, 0.08f, 0.15f, 0.35f, 0, 2};
        case kPgPacDogwood:
            return {0.08f, kPgBrOak, 0.15f, 0.30f, 3.5f, 5.0f, 2, 3, 0.15f, 0.5f, 0.9f, -0.05f, 0.25f,
                    0.1f, 0.25f, 0.2f, 2.6f, 2.0f, 2.2f, 12, 0.3f, 0.05f, 0.1f, 0.3f, 0, 1};
        // ...THE NORTH CASCADES' (2026-11-27): the redcedar the incense cedar's sprays on a far stouter, flared foot (a 60 m
        // tree ~2.2 m through), its limbs DROOPING (pitch well below level) and turning up hard at the tips (the J: a big
        // rise), the sprays hanging; the silver fir the white fir's sprays on short NEAR-LEVEL limbs, a symmetric narrow
        // spire low on the stem; the western hemlock the mountain hemlock's nodding, drooping sprays, longer and taller;
        // western larch a SHORT open crown high on a clean bole (the top third to half), few short level limbs, the
        // needles in tufts on the spurs; subalpine larch the whitebark's gnarled upswept limbs, sparse; red alder the white
        // alder's rounded crown, a little narrower and higher on the straight stem
        // (deck round 1, 2026-11-27: a generic fir cone -- the J was too weak to read: the limbs now leave the stem well
        //  below level all the way up, sag more mid-branch and turn up harder at the tips; the foot stouter)
        case kPgWRedcedar:
            return {0.20f, kPgBrFir, 0.05f, 0.14f, 5.5f, 8.0f, 4, 6, 0.12f, 0.75f, 1.2f, -0.65f, -0.15f,
                    0.30f, 0.45f, 0.25f, 5.6f, 2.6f, 2.4f, 0, 0.12f, 0.06f, 0.15f, 0.5f, 2, 5};
        case kPgSilverFir:
            return {0.12f, kPgBrFir, 0.10f, 0.20f, 4.5f, 6.5f, 5, 6, 0.05f, 0.8f, 1.05f, -0.20f, 0.15f,
                    0.10f, 0.14f, 0.10f, 4.6f, 2.2f, 2.0f, 0, 0.1f, 0.04f, 0.12f, 0.5f, 2, 4};
        case kPgWHemlock:
            return {0.13f, kPgBrHem, 0.12f, 0.25f, 4.5f, 6.5f, 4, 6, 0.1f, 0.72f, 1.15f, -0.40f, 0.05f,
                    0.10f, -0.02f, -0.5f, 4.8f, 2.4f, 2.0f, 0, 0.15f, 0.045f, 0.15f, 0.4f, 2, 5};
        // (deck round 1: the western larch a TUFT on a bare 45 m pole -- the crown now from a third of the way up, more
        //  limbs a whorl, closer whorls, the twigs and tufts longer: an open narrow pyramid on the clean lower bole; the
        //  subalpine larch's crown low on the stem; the red alder's from a third up, not half)
        case kPgWLarch:
            return {0.11f, kPgBrPine, 0.30f, 0.42f, 4.5f, 6.5f, 4, 6, 0.2f, 0.65f, 1.05f, -0.12f, 0.20f,
                    0.12f, 0.2f, 0.2f, 3.4f, 3.0f, 2.8f, 12, 0.3f, 0.035f, 0.2f, 0.5f, 4, 9};
        case kPgSubLarch:
            return {0.18f, kPgBrUp, 0.04f, 0.14f, 3.0f, 4.5f, 3, 5, 0.25f, 0.6f, 1.1f, 0.05f, 0.40f,
                    0.06f, 0.25f, 0.6f, 2.4f, 2.4f, 2.6f, 10, 0.35f, 0.07f, 0.2f, 0.3f, 1, 3};
        case kPgRedAlder:
            return {0.10f, kPgBrOak, 0.28f, 0.40f, 5.0f, 7.5f, 1, 2, 0.2f, 0.45f, 0.85f, 0.45f, 1.2f,
                    0.12f, 0.25f, 0.3f, 3.0f, 2.2f, 2.3f, 12, 0.3f, 0.05f, 0.15f, 0.3f, 0, 2};
        default:  // mountain hemlock
            return {0.13f, kPgBrHem, 0.06f, 0.14f, 4.0f, 6.0f, 4, 6, 0.12f, 0.7f, 1.1f, -0.45f, 0.05f,
                    0.06f, -0.02f, -0.55f, 4.0f, 2.2f, 2.0f, 0, 0.15f, 0.04f, 0.15f, 0.4f, 2, 4};
    }
}

// ============================================================================
// THE SLOTS
// ============================================================================
struct PgSlot {
    int sx, sy, sz;
    int kind;
    float age;   // < 1 young (the fraction of the species' mature height), >= 1 adult
    // HOW MANY TIMES ITS MEASURED SIZE THE TREE IS GROWN (user 2026-09-27:
    // "double the height of the oak and birch trees ... keep things
    // proportional ... not just scale up the current voxel models"). The box
    // and height arrive already multiplied; this undoes it where a MEASURED
    // equation reads the height (the DBH fit is not linear in it, so a doubled
    // birch would come out four times as thick), and lets the foliage pads
    // keep their density in a crown eight times the volume. Leaves, twigs and
    // bark stay their real size on the same 10 cm voxels -- a bigger tree has
    // more of them, not bigger ones.
    float grow = 1.0f;
};

// FORTY-FIVE ADULTS AND FIVE YOUNG TREES, EVERY ONE AN INDIVIDUAL (user 2026-09-27:
// "you seem to have just made existing pine trees smaller. I want you to
// create 40 procedurally generated and unique pine trees that are adults").
// So a slot is not a species and a height: it is a hand-assigned ARCHETYPE --
// a form plus the traits that happened to this tree -- and its own seed. No
// two adults share a form+trait set, and the probe draws them side by side.
//
// wr is the box width over the height, asp the y width over the x width (a
// flagged or one-sided crown is laid along x, so its box is narrower in y).
struct PgSlotSpec {
    int kind;
    float hM;
    float wr, asp;
    int form;
    uint32_t tr;
    const char *arch;
};
// THE SNAGS ARE THE LAST kPgSnagCount SLOTS, [kPgLiveCount, kPgPineCount): the
// scatter picks a live tree from [0, kPgLiveCount) exactly as it did when the
// set was fifty, and a separate roll turns a measured tree into the snag
// nearest its height (ChunkMesher::snagFor). Appended rather than interleaved
// so every live slot keeps its index, its seed and so its shape.
// (the Great Basin's seven, 2026-10-23, are live slots 50..56: the snags moved up, and every slot before them kept
//  its index, its seed and so its shape; the Rockies' eighteen, 2026-10-24, are 57..74 the same way; the Sierra's own
//  thirty-nine, 2026-10-25, 75..113; the Klamath's madrone and tanoak, 2026-10-28, 114..121; the giant sequoia,
//  2026-10-29, 122..126; Yosemite's own twelve, 2026-10-29, 127..138; Big Sur's coast redwood, coast live oak and bay laurel, 2026-11-04,
//  139..150; New York's street and park trees, 2026-11-04, 151..162; the Great Smoky Mountains', 2026-11-13, 163..204;
//  Yosemite's foothills and Valley understorey, 2026-11-17, 205..222; the North Cascades' own, 2026-11-27, 223..243)
inline constexpr int kPgLiveCount = 332;   // (289 until the second looks, 289..331, 2026-11-27 night; 284 before the tallest five)
// (was:) kPgLiveCount = 284;   // (244 until 2026-11-27: + the Cascades' six understorey saplings 244..249, six poles 250..255;
                                           //  256 until that night: + the heights filled in, 256..283 -- kPgFit0)
inline constexpr int kPgFit0 = 256, kPgFitN = 76;   // (28 until the tallest five, 33 until the second looks, 11-27 night)   // (the North Cascades' filled-in heights -- North Cascades only)
inline bool pgIsFitSlot(int i) { return i >= kPgFit0 && i < kPgFit0 + kPgFitN; }
// THE SECOND LOOKS (2026-11-27 night): slot kPgVar0 + v is another tree of slot kPgVarBase[v] -- the same spec on its own
// seed. pgBaseSlot: the slot whose rules (young or adult) and whose place in kindFor's pick a slot takes.
inline constexpr int kPgVar0 = 289, kPgVarN = 43;
inline constexpr int kPgVarBase[kPgVarN] = {247, 68, 4, 270, 229, 269, 253, 271, 230, 67, 280, 245, 234, 233, 246, 268, 256, 248, 251, 252, 250, 65, 267, 249, 62, 227, 231, 47, 86, 3, 266, 244, 260, 275, 257, 259, 87, 232, 38, 258, 247, 68, 4};
inline constexpr int pgBaseSlot(int i) { return i >= kPgVar0 && i < kPgVar0 + kPgVarN ? kPgVarBase[i - kPgVar0] : i; }
inline constexpr int kPgPnw0 = 223, kPgPnwN = 33;   // (the North Cascades' own slots -- generatePines pnw)
inline constexpr int kPgUnder0 = 244, kPgUnderN = 6;   // (...the last six of them its understorey saplings -- young)
inline constexpr int kPgSmokies0 = 163, kPgSmokiesN = 42;
inline constexpr int kPgYosemite0 = 127, kPgYosemiteN = 12;   // (Yosemite's own slots -- generatePines yosemite)
inline constexpr int kPgYosFoot0 = 205, kPgYosFootN = 18;     // (...and its foothills' and Valley's, 2026-11-17 -- the same switch)
inline bool pgIsYosemiteSlot(int i) {
    return (i >= kPgYosemite0 && i < kPgYosemite0 + kPgYosemiteN) || (i >= kPgYosFoot0 && i < kPgYosFoot0 + kPgYosFootN);
}
// SLOTS TAKEN OUT OF THE GAME (user 2026-10-30: "remove tree 10 from the map and asset editor. remove 50." -- deck 10 =
// slot 9, the 8 m krummholz mountain hemlock clump; deck 50 = slot 49, the 16 m treeline twin hemlock): left EMPTY like
// the Sierra juniper's, so every other slot keeps its index and seed and the map's hemlocks take the other hemlock models
// ...AND (user 2026-10-30, "REMOVE TREE 102 FROM THE ASSET EDITOR BUT ALSO THE WORLD") deck 102 = slot 107, the 40 m old
// black cottonwood with broken limbs: the map's cottonwoods take the other three (slots 106, 108, 109)
// ...AND (user 2026-11-04, "remove tree 84. the douglas fir") deck 84 = slot 85, the 58 m old-growth Douglas-fir with few
// heavy limbs: the map's Douglas-firs take the other models (slots 84, 86, 87 and the Rockies' own)
inline bool pgIsRemovedSlot(int i) { return i == 9 || i == 49 || i == 85 || i == 107; }
inline constexpr int kPgSnagCount = 14;   // (8 until 2026-11-27 late: + the North Cascades' six, kPgPnwSnag0..)
inline constexpr int kPgPnwSnag0 = kPgLiveCount + 8, kPgPnwSnagN = 6;
inline bool pgIsPnwSnagSlot(int i) { return i >= kPgPnwSnag0 && i < kPgPnwSnag0 + kPgPnwSnagN; }
inline constexpr int kPgPineCount = kPgLiveCount + kPgSnagCount;
inline constexpr int kPgYoungCount = 5;
// (BALANCED, user 2026-10-29 on the asset editor's deck numbers 15, 30, 47, 62, 80: "they are not balanced properly.
//  they seem to be missing one half of their data on the other side" -- kPgFlag / kPgOneSide grew their limbs on one
//  side only, and an `asp` of 0.66-0.8 squeezed the box on the other axis, the limbs cut off at its wall; both gone
//  from those five, asp 0.95, and the Jeffrey's and the spruce's whole-stem lean (it carried the crown off the foot).
//  ...and deck 23 (slot 22, krummholz lodgepole: flag, lean, twist off), 25 (slot 24, shaded lodgepole: one-side off) and
//  39 (slot 38, the whitebark mat: flag and twist off -- "its missing a chunk in it"), 63 (slot 62, krummholz spruce:
//  flag off), 69 (slot 68, the subalpine fir mat: flag off), 73 (slot 72, the limber pine: flag and twist off), each asp
//  0.95. Deck 50 (slot 49, the treeline hemlock -- "make the base much smaller ... it expands
//  outwards too dramatically at the bottom"): its box 0.56 -> 0.26 of its height (its low limbs reach to the box), no lean. Eleven more slots still carry the flag/one-side trait -- not touched unasked)
inline constexpr std::array<PgSlotSpec, kPgPineCount> kPgSlotSpecs{{
    // -- the young: 0..4 (user 2026-09-27: "only have 5 growing pine trees") ----
    {kPgJeffrey, 5.0f, 0.56f, 0.94f, kPgFull, kPgDense, "open-grown sapling cone"},
    {kPgLodgepole, 7.0f, 0.22f, 0.9f, kPgSpire, kPgGappy | kPgLean | kPgSnags, "suppressed sapling under canopy"},
    {kPgRedFir, 3.5f, 0.5f, 0.9f, kPgSpire, kPgDense, "fir seedling, dense little spire"},
    {kPgWhitePine, 11.0f, 0.36f, 0.95f, kPgSpire, 0, "whorled pole"},
    {kPgHemlock, 6.0f, 0.42f, 0.9f, kPgSpire, kPgNod | kPgDroop, "nodding sapling"},
    // -- SHORT ADULTS: 5..9 ----------------------------------------------------------
    // Old trees that never got tall -- rock, wind, snow and a short season --
    // so the small trees the lidar measures (median ~9 m) are drawn as the
    // stunted veterans most of them are, not as saplings.
    {kPgJeffrey, 10.0f, 0.9f, 0.84f, kPgDome, kPgStunted | kPgTwist | kPgSnags, "stunted veteran in a granite crack"},
    {kPgWhitePine, 12.0f, 0.72f, 0.64f, kPgOpen, kPgStunted | kPgFlag | kPgLean, "wind-bent old ridge pine"},
    {kPgRedFir, 13.0f, 0.34f, 0.9f, kPgSpire, kPgPistol | kPgLichen, "snow-bent J-butt at the snowline"},
    {kPgLodgepole, 9.0f, 0.6f, 0.92f, kPgDome, kPgStunted | kPgTwist | kPgGappy, "stunted open-grown on a granite bench"},
    {kPgHemlock, 8.0f, 0.82f, 0.7f, kPgSpire, kPgMulti | kPgFlag | kPgNod | kPgDroop, "layered krummholz clump"},
    // -- Jeffrey pine: 10..18 -----------------------------------------------------
    {kPgJeffrey, 28.0f, 0.4f, 0.95f, kPgOpen, kPgCones, "textbook open crown"},
    {kPgJeffrey, 44.0f, 0.4f, 0.95f, kPgUmbrella, kPgSnags, "old growth, broad dome of clumps"},
    // (no candelabra -- user 2026-10-17: "it has the springs sticking out the top. I thought this was fixed": the
    //  10-13 fix took them off the red fir (slot 44) only; these thin bare leaders over the crown are the same springs)
    {kPgJeffrey, 38.0f, 0.42f, 0.9f, kPgOpen, 0, "open crown"},
    {kPgJeffrey, 48.0f, 0.36f, 0.9f, kPgSparse, kPgCatface | kPgSnags, "fire-scarred veteran, few massive limbs"},
    {kPgJeffrey, 18.0f, 0.8f, 0.95f, kPgOpen, kPgTwist, "wind-sculpted dome Jeffrey (balanced 2026-10-29)"},
    {kPgJeffrey, 34.0f, 0.44f, 0.8f, kPgOpen, kPgFork, "forked trunk"},
    {kPgJeffrey, 31.0f, 0.4f, 0.9f, kPgOpen, kPgPistol | kPgGappy, "pistol-grip slope tree"},
    {kPgJeffrey, 41.0f, 0.36f, 0.9f, kPgOpen, kPgLightning | kPgSpike, "lightning-struck, dead spike top"},
    {kPgJeffrey, 22.0f, 0.44f, 0.95f, kPgOpen, kPgBrooms, "mistletoe witches' brooms"},
    // -- lodgepole pine: 19..26 ---------------------------------------------------
    {kPgLodgepole, 24.0f, 0.15f, 0.95f, kPgHigh, 0, "doghair pole"},
    {kPgLodgepole, 16.0f, 0.42f, 0.95f, kPgFull, kPgDense, "meadow-edge open-grown"},
    {kPgLodgepole, 21.0f, 0.3f, 0.9f, kPgOpen, kPgBrooms | kPgSnags, "witches'-broomed"},
    {kPgLodgepole, 15.5f, 0.46f, 0.95f, kPgOpen, 0, "subalpine krummholz lodgepole (balanced 2026-10-29)"},
    {kPgLodgepole, 27.0f, 0.3f, 0.8f, kPgSpire, kPgTwin, "basal twin stem"},
    {kPgLodgepole, 22.0f, 0.3f, 0.95f, kPgSpire, 0, "shaded lodgepole (balanced 2026-10-29)"},
    {kPgLodgepole, 32.0f, 0.22f, 0.9f, kPgHigh, kPgSnags | kPgLichen, "snag-laden stand pole, wolf lichen"},
    {kPgLodgepole, 19.0f, 0.34f, 0.95f, kPgDome, kPgBroken, "broken top, bushy crown of new tips"},
    // -- western white pine: 27..31 -------------------------------------------------
    {kPgWhitePine, 36.0f, 0.32f, 0.95f, kPgSpire, kPgCones, "symmetric whorled spire"},
    {kPgWhitePine, 45.0f, 0.38f, 0.9f, kPgSparse, kPgSpike | kPgCones, "old silver pine, few heavy limbs"},
    {kPgWhitePine, 25.0f, 0.46f, 0.95f, kPgOpen, 0, "ridge western white pine (balanced 2026-10-29)"},
    {kPgWhitePine, 30.0f, 0.4f, 0.85f, kPgOpen, kPgFork | kPgCones, "double top from the upper third"},
    {kPgWhitePine, 40.0f, 0.3f, 0.9f, kPgSpire, kPgGappy | kPgPistol, "gappy, missing whorls, pistol butt"},
    // -- sugar pine: 32..36 ---------------------------------------------------------
    {kPgSugarPine, 52.0f, 0.38f, 0.95f, kPgArms, kPgCones, "classic long-armed sugar pine"},
    {kPgSugarPine, 55.0f, 0.4f, 0.9f, kPgArms, kPgCones | kPgSnags, "ancient, long arms"},   // (no candelabra -- the springs, 2026-10-17)
    {kPgSugarPine, 38.0f, 0.32f, 0.95f, kPgSpire, kPgCones, "young-mature, first arms"},
    {kPgSugarPine, 46.0f, 0.4f, 0.72f, kPgArms, kPgOneSide | kPgLean | kPgCones, "lopsided arms, leaning"},
    {kPgSugarPine, 42.0f, 0.38f, 0.9f, kPgArms, kPgSpike | kPgCones, "dead top above live arms"},
    // -- whitebark pine: 37..40 ------------------------------------------------------
    {kPgWhitebark, 9.0f, 0.86f, 0.9f, kPgDome, kPgMulti | kPgCones, "five-stemmed clump"},
    {kPgWhitebark, 6.0f, 1.0f, 0.95f, kPgDome, kPgMulti, "treeline whitebark mat (balanced 2026-10-29)"},
    {kPgWhitebark, 14.0f, 0.56f, 0.9f, kPgOpen, kPgCandelabra | kPgLichen | kPgCones, "single stem, several upswept leaders"},
    {kPgWhitebark, 11.0f, 0.72f, 0.85f, kPgDome, kPgMulti | kPgDeadStem | kPgLichen, "clump with silver dead stems"},
    // -- red fir: 41..46 ----------------------------------------------------------------
    {kPgRedFir, 40.0f, 0.3f, 0.95f, kPgSpire, kPgCones, "symmetric spire"},
    {kPgRedFir, 46.0f, 0.19f, 0.95f, kPgColumn, 0, "narrow snow-shedding column"},
    {kPgRedFir, 50.0f, 0.26f, 0.9f, kPgColumn, kPgSpike | kPgLichen, "spike top over a new leader, wolf lichen"},
    // (NO CANDELABRA, user 2026-10-13: "theres a tree with weird legs artifacts coming out the top of the tree ...
    //  remove those springs" -- its five leaders rose bare and thin, a third again over the crown)
    {kPgRedFir, 36.0f, 0.34f, 0.9f, kPgOpen, kPgLichen, "open crown, wolf lichen"},
    {kPgRedFir, 22.0f, 0.4f, 0.95f, kPgFull, kPgDense | kPgCones, "dense full crown, upright cones"},
    {kPgRedFir, 33.0f, 0.3f, 0.95f, kPgSpire, kPgLichen | kPgSnags, "broken limbs, wolf lichen (balanced 2026-10-29)"},
    // -- mountain hemlock: 47..49 ------------------------------------------------------
    {kPgHemlock, 26.0f, 0.36f, 0.95f, kPgSpire, kPgNod | kPgDroop, "classic nodding leader"},
    {kPgHemlock, 30.0f, 0.24f, 0.9f, kPgColumn, kPgNod | kPgDroop | kPgLichen, "old columnar hemlock"},
    {kPgHemlock, 16.0f, 0.26f, 0.95f, kPgSpire, kPgTwin | kPgDroop | kPgNod, "treeline twin hemlock (narrowed 2026-10-29)"},
    // -- singleleaf pinyon: 50..53 (the pinyon-juniper woodland east of the Carson Range) --------------------------
    {kPgPinyon, 7.0f, 0.9f, 0.9f, kPgFull, kPgDense | kPgCones, "rounded open-grown pinyon, green to the ground"},
    {kPgPinyon, 10.0f, 0.85f, 0.85f, kPgFull, kPgCones | kPgGappy, "irregular broad crown, low limbs"},
    {kPgPinyon, 5.0f, 1.0f, 0.8f, kPgDome, kPgMulti | kPgStunted | kPgTwist, "many-stemmed pinyon on a rocky slope"},
    // (9 m and as wide, a dome: 12 m and narrow grew a spindly pole, 2026-10-23 render -- an old pinyon spreads)
    {kPgPinyon, 9.0f, 1.0f, 0.85f, kPgDome, kPgFork | kPgSnags | kPgCones, "old forked pinyon, dead stubs"},
    // -- Utah juniper: 54..56 --------------------------------------------------------------------------------------
    {kPgJuniper, 4.0f, 1.0f, 0.85f, kPgDome, kPgMulti | kPgTwist | kPgDense, "bushy many-stemmed juniper"},
    {kPgJuniper, 6.0f, 0.9f, 0.8f, kPgDome, kPgStunted | kPgTwist | kPgCones, "twisted old juniper, blue berries"},
    {kPgJuniper, 8.0f, 0.9f, 0.8f, kPgDome, kPgMulti | kPgDeadStem | kPgTwist | kPgCones, "ancient juniper, one silver dead stem"},
    // -- Engelmann spruce: 57..63 (the Elk Mountains' subalpine forest, 2026-10-24) --------------------------------------
    {kPgEngSpruce, 34.0f, 0.26f, 0.95f, kPgSpire, kPgCones, "old-growth spire, cones hanging at the top"},
    {kPgEngSpruce, 26.0f, 0.32f, 0.92f, kPgFull, kPgDense, "open-grown, skirted to the ground"},
    {kPgEngSpruce, 18.0f, 0.3f, 0.95f, kPgSpire, 0, "young-mature narrow pyramid"},
    {kPgEngSpruce, 38.0f, 0.22f, 0.9f, kPgColumn, kPgLichen | kPgSnags, "old column, dead lower limbs, hanging lichen"},
    {kPgEngSpruce, 14.5f, 0.42f, 0.95f, kPgSpire, 0, "timberline spruce over its mat (balanced 2026-10-29)"},
    {kPgEngSpruce, 6.0f, 1.0f, 0.95f, kPgSpire, kPgMulti | kPgStunted, "krummholz spruce above treeline (balanced 2026-10-29)"},
    {kPgEngSpruce, 30.0f, 0.28f, 0.9f, kPgSpire, kPgSpike | kPgCones, "dead spike top over a new leader"},
    // -- subalpine fir: 64..68 ---------------------------------------------------------------------------------------
    {kPgSubFir, 22.0f, 0.16f, 0.95f, kPgColumn, kPgCones, "church spire, dark cones upright on top"},
    {kPgSubFir, 15.0f, 0.2f, 0.95f, kPgSpire, kPgDense, "narrow dense spire"},
    {kPgSubFir, 26.0f, 0.18f, 0.9f, kPgColumn, kPgSpike | kPgLichen, "old fir, dead spire top"},
    {kPgSubFir, 10.0f, 0.34f, 0.9f, kPgFull, kPgDroop | kPgDense, "open-grown, lower limbs layering to the ground"},
    {kPgSubFir, 4.0f, 1.0f, 0.95f, kPgSpire, kPgMulti | kPgDroop, "layered subalpine fir mat (balanced 2026-10-29)"},
    // -- Douglas-fir: 69..70 ----------------------------------------------------------------------------------------------
    {kPgDougFir, 30.0f, 0.34f, 0.92f, kPgSpire, kPgCones, "Rocky Mountain Douglas-fir, broad pyramid"},
    {kPgDougFir, 22.0f, 0.4f, 0.85f, kPgOpen, kPgSnags | kPgGappy, "dry-slope Douglas-fir, irregular crown"},
    // -- limber pine: 71..73 (the windswept ridges) ------------------------------------------------------------------------
    {kPgLimber, 12.0f, 0.85f, 0.85f, kPgDome, kPgMulti | kPgCones, "many-stemmed limber pine from one nutcracker cache"},
    {kPgLimber, 8.0f, 0.95f, 0.95f, kPgOpen, kPgStunted, "ridge veteran limber pine (balanced 2026-10-29)"},
    {kPgLimber, 14.0f, 0.6f, 0.9f, kPgOpen, kPgCones | kPgSnags, "single stem, long upswept limbs"},
    // -- blue spruce: 74 (the streams) ------------------------------------------------------------------------------------
    {kPgBlueSpruce, 22.0f, 0.36f, 0.95f, kPgFull, kPgDense | kPgCones, "streamside blue spruce, silver-blue to the ground"},
    // -- THE SIERRA'S OWN: 75..113 (2026-10-25 -- no stand-ins) ---------------------------------------------------------
    // -- white fir: 75..79
    {kPgWhiteFir, 45.0f, 0.24f, 0.95f, kPgSpire, kPgCones, "old-growth white fir, narrow spire, cones erect on the top"},
    {kPgWhiteFir, 30.0f, 0.30f, 0.92f, kPgSpire, kPgDense | kPgDroop, "young-mature white fir, lower limbs drooping to the ground"},
    {kPgWhiteFir, 52.0f, 0.22f, 0.9f, kPgColumn, kPgSpike | kPgLichen, "veteran white fir column, dead spike top, wolf lichen"},
    {kPgWhiteFir, 18.0f, 0.36f, 0.95f, kPgFull, kPgDense, "understory white fir, dense to the ground"},
    {kPgWhiteFir, 38.0f, 0.30f, 0.95f, kPgSpire, kPgSnags, "white fir, dead lower limbs (balanced 2026-10-29)"},
    // -- incense cedar: 80..83
    {kPgIncenseCedar, 35.0f, 0.32f, 0.95f, kPgSpire, kPgDense, "dense pyramid incense cedar, sprays to the ground"},
    {kPgIncenseCedar, 48.0f, 0.30f, 0.9f, kPgOpen, kPgSpike | kPgSnags, "old incense cedar, open irregular crown, dead top"},
    {kPgIncenseCedar, 22.0f, 0.36f, 0.92f, kPgFull, kPgDense, "young incense cedar, full cone"},
    {kPgIncenseCedar, 40.0f, 0.28f, 0.85f, kPgSpire, kPgCatface | kPgLean, "fire-scarred leaning incense cedar"},
    // -- Douglas-fir (the west slope's): 84..87
    {kPgDouglasFirW, 50.0f, 0.30f, 0.92f, kPgSpire, kPgCones | kPgDroop, "tall Douglas-fir, drooping sprays, cones hanging"},
    // (58 m: kPgSparse until 2026-11-27 night -- user: "some of the really tall red woods seem a bit sparse": 9.9k leaf voxels
    //  against 45-120k on every other tall model, a bare pole with five tufts. A real old-growth Douglas-fir's crown is the
    //  top ~40% of it, irregular but full: now the giants' narrow column, the stubs and spike top kept)
    {kPgDouglasFirW, 58.0f, 0.32f, 0.9f, kPgColumn, kPgSnags | kPgSpike, "old-growth Douglas-fir, a heavy irregular crown"},
    {kPgDouglasFirW, 32.0f, 0.34f, 0.92f, kPgSpire, kPgDense, "young-mature Douglas-fir pyramid"},
    {kPgDouglasFirW, 42.0f, 0.36f, 0.8f, kPgOpen, kPgFork | kPgGappy, "forked Douglas-fir, irregular crown"},
    // -- ponderosa pine: 88..92
    {kPgPonderosa, 36.0f, 0.40f, 0.95f, kPgOpen, kPgCones, "textbook ponderosa, open crown"},
    {kPgPonderosa, 50.0f, 0.38f, 0.9f, kPgUmbrella, kPgSnags, "old-growth yellow-bark ponderosa, flat-topped dome"},
    {kPgPonderosa, 26.0f, 0.34f, 0.95f, kPgSpire, kPgDense, "young-mature ponderosa cone"},
    {kPgPonderosa, 44.0f, 0.36f, 0.85f, kPgSparse, kPgCatface | kPgSnags, "fire-scarred veteran ponderosa"},
    {kPgPonderosa, 16.0f, 0.50f, 0.9f, kPgFull, kPgDense, "open-grown young ponderosa"},
    // -- Sierra juniper: 93..96
    {kPgSierraJuniper, 12.0f, 0.85f, 0.85f, kPgDome, kPgStunted | kPgTwist | kPgSnags, "ancient granite juniper, massive cinnamon trunk"},
    {kPgSierraJuniper, 8.0f, 0.90f, 0.7f, kPgDome, kPgStunted | kPgFlag | kPgDeadStem, "wind-flagged ridge juniper, a silver dead stem"},
    {kPgSierraJuniper, 16.0f, 0.60f, 0.9f, kPgOpen, kPgStunted | kPgCones, "tall Sierra juniper, blue berries"},
    {kPgSierraJuniper, 5.0f, 1.0f, 0.8f, kPgDome, kPgMulti | kPgTwist, "low many-stemmed juniper in a granite crack"},
    // -- California black oak: 97..101
    {kPgCalBlackOak, 20.0f, 0.70f, 0.9f, kPgOpen, 0, "forest black oak, rounded crown"},
    {kPgCalBlackOak, 15.0f, 1.0f, 0.9f, kPgDome, kPgLowLimb, "open-grown black oak, broad dome"},
    {kPgCalBlackOak, 24.0f, 0.60f, 0.85f, kPgOpen, kPgFork | kPgDeadLimb, "old forked black oak, a dead limb"},
    {kPgCalBlackOak, 10.0f, 0.80f, 0.85f, kPgDome, kPgMulti, "sprout-clump black oak, many stems"},
    {kPgCalBlackOak, 28.0f, 0.55f, 0.85f, kPgOpen, kPgLean | kPgOneSide, "black oak leaning out of the conifers' shade"},
    // -- canyon live oak: 102..105
    {kPgCanyonOak, 14.0f, 1.1f, 0.85f, kPgDome, kPgLowLimb, "canyon live oak, spreading dome"},
    {kPgCanyonOak, 8.0f, 1.0f, 0.8f, kPgDome, kPgMulti | kPgTwist, "shrubby canyon live oak on the rock"},
    {kPgCanyonOak, 20.0f, 0.85f, 0.9f, kPgUmbrella, kPgDeadLimb, "big canyon-bottom live oak"},
    {kPgCanyonOak, 11.0f, 0.90f, 0.7f, kPgOpen, kPgLean | kPgTwist, "cliff live oak, leaning out"},
    // -- black cottonwood: 106..109
    {kPgCottonwood, 32.0f, 0.50f, 0.9f, kPgOpen, 0, "riverside black cottonwood, straight bole"},
    {kPgCottonwood, 40.0f, 0.55f, 0.85f, kPgUmbrella, kPgDeadLimb | kPgSnags, "old cottonwood, broken limbs"},
    {kPgCottonwood, 22.0f, 0.42f, 0.9f, kPgOpen, kPgThin, "young cottonwood, ascending limbs"},
    {kPgCottonwood, 28.0f, 0.60f, 0.8f, kPgOpen, kPgTwin | kPgLean, "twin-stemmed bank cottonwood, leaning to the water"},
    // -- white alder: 110..113
    {kPgWhiteAlder, 18.0f, 0.50f, 0.9f, kPgOpen, 0, "white alder, rounded open crown"},
    {kPgWhiteAlder, 12.0f, 0.60f, 0.85f, kPgDome, kPgMulti, "many-stemmed streamside alder"},
    {kPgWhiteAlder, 24.0f, 0.45f, 0.85f, kPgOpen, kPgLean, "tall alder leaning over the creek"},
    {kPgWhiteAlder, 9.0f, 0.55f, 0.9f, kPgOpen, kPgThin, "young alder"},
    // -- Pacific madrone: 114..117 (the Klamath's mixed evergreen forest, 2026-10-28)
    {kPgMadrone, 18.0f, 0.95f, 0.85f, kPgDome, kPgLean, "madrone leaning to the light, broad irregular crown"},
    {kPgMadrone, 12.0f, 0.90f, 0.85f, kPgDome, kPgMulti | kPgTwist, "many-stemmed madrone, crooked red limbs"},
    {kPgMadrone, 25.0f, 0.75f, 0.9f, kPgUmbrella, kPgFork, "big forked madrone, its crown over the oaks"},
    {kPgMadrone, 8.0f, 0.80f, 0.85f, kPgOpen, kPgLean | kPgThin, "young madrone under the Douglas-fir"},
    // -- tanoak: 118..121
    {kPgTanoak, 26.0f, 0.55f, 0.9f, kPgOpen, 0, "tanoak, dense ovoid crown"},
    {kPgTanoak, 16.0f, 0.60f, 0.9f, kPgFull, kPgDense, "open-grown tanoak, a broad cone"},
    {kPgTanoak, 34.0f, 0.45f, 0.9f, kPgOpen, kPgOneSide | kPgDeadLimb, "tall tanoak in the conifers' shade"},
    {kPgTanoak, 10.0f, 0.65f, 0.85f, kPgDome, kPgMulti, "sprout-clump tanoak"},
    // -- giant sequoia: 122..126 (2026-10-29) -- the old giants' domed crowns high on the bole, a lightning-killed top over
    //    a living crown, the mature tree's rounded crown, and the young spire and sapling cone dense to the ground
    {kPgSequoia, 82.0f, 0.30f, 0.95f, kPgUmbrella, kPgCatface | kPgDense, "ancient giant sequoia, a domed crown of massive limbs"},
    {kPgSequoia, 74.0f, 0.30f, 0.90f, kPgSparse, kPgCatface | kPgSpike, "old sequoia, a dead spike top over its living crown"},
    {kPgSequoia, 62.0f, 0.26f, 0.92f, kPgOpen, kPgCatface, "mature sequoia, a rounded crown high on the bole"},
    {kPgSequoia, 40.0f, 0.32f, 0.95f, kPgFull, kPgDense, "young giant sequoia, a dense blue-green spire to the ground"},
    {kPgSequoia, 18.0f, 0.38f, 0.95f, kPgFull, kPgDense, "sapling sequoia, a cone to the ground"},
    // -- YOSEMITE'S OWN: 127..138 (user 2026-10-29: "grow new model variants for its main species and put it in the asset
    //    editor along with the other. make sure to label them yosemite") -- the Half Dome / Tenaya high country's forest
    //    (NPS Yosemite vegetation, FEIS): red fir and lodgepole, Jeffrey on the granite, silver pine and hemlock under the
    //    peaks, the mixed conifer's sugar pine, white fir and incense cedar lower, the Valley's ponderosa. Each its own
    //    seed (its slot), balanced from the start (no flag, one-side or lean; asp 0.95). Grown only on the Yosemite map
    //    (generatePines yosemite) and on the asset editor's deck
    {kPgJeffrey, 15.0f, 0.70f, 0.95f, kPgUmbrella, kPgStunted, "granite-dome Jeffrey, a broad flat top"},
    {kPgJeffrey, 38.0f, 0.42f, 0.95f, kPgOpen, kPgCones, "Jeffrey on a granite bench, open crown"},
    {kPgLodgepole, 26.0f, 0.20f, 0.95f, kPgHigh, 0, "Tenaya lodgepole, a straight clean pole"},
    {kPgLodgepole, 16.0f, 0.30f, 0.95f, kPgColumn, kPgDense, "lodgepole at a meadow's edge"},
    {kPgRedFir, 52.0f, 0.28f, 0.95f, kPgSpire, kPgCones, "magnificent red fir, a tall even spire"},
    {kPgRedFir, 34.0f, 0.30f, 0.95f, kPgColumn, kPgLichen, "red fir column, wolf lichen"},
    {kPgWhitePine, 36.0f, 0.36f, 0.95f, kPgOpen, kPgCones, "silver pine above Tenaya Lake"},
    {kPgHemlock, 22.0f, 0.30f, 0.95f, kPgSpire, kPgNod | kPgDroop, "hemlock under Cathedral Peak"},
    {kPgSugarPine, 58.0f, 0.40f, 0.95f, kPgArms, kPgCones, "sugar pine, long arms and long cones"},
    {kPgWhiteFir, 46.0f, 0.28f, 0.95f, kPgColumn, 0, "white fir column of the mixed conifer"},
    {kPgIncenseCedar, 40.0f, 0.32f, 0.95f, kPgSpire, kPgDense, "incense cedar, a dense even spire"},
    {kPgPonderosa, 52.0f, 0.36f, 0.95f, kPgOpen, kPgCones, "Valley ponderosa, a tall clean bole"},
    // -- BIG SUR'S COAST REDWOOD: 139..143 (user 2026-11-04) -- the old canyon giant's tall narrow column, the mature
    //    spire, a fire-scarred tree, a second-growth sprout from a fairy ring, the young dense cone
    {kPgCoastRedwood, 62.0f, 0.24f, 0.95f, kPgColumn, kPgDense, "old-growth coast redwood, a tall narrow column in the canyon"},
    {kPgCoastRedwood, 50.0f, 0.26f, 0.95f, kPgSpire, 0, "mature coast redwood, an even spire of drooping sprays"},
    {kPgCoastRedwood, 42.0f, 0.24f, 0.95f, kPgHigh, kPgCatface, "fire-scarred redwood, its crown high on a charred bole"},
    {kPgCoastRedwood, 30.0f, 0.28f, 0.95f, kPgSpire, kPgDense, "second-growth redwood sprouted from a fairy ring"},
    {kPgCoastRedwood, 16.0f, 0.34f, 0.95f, kPgFull, kPgDense, "young coast redwood, a dense cone to the ground"},
    // -- coast live oak: 144..147; California bay laurel: 148..150 (balanced from the start: no flag, one-side or lean)
    {kPgCoastLiveOak, 14.0f, 1.25f, 0.9f, kPgDome, kPgLowLimb, "coast live oak, a broad dome to the ground"},
    {kPgCoastLiveOak, 20.0f, 1.10f, 0.9f, kPgUmbrella, kPgTwist | kPgDeadLimb, "old coast live oak, massive twisting limbs"},
    {kPgCoastLiveOak, 9.0f, 1.10f, 0.9f, kPgDome, kPgTwist, "wind-pruned live oak on the coast bluff"},
    {kPgCoastLiveOak, 7.0f, 0.95f, 0.9f, kPgDome, kPgMulti, "young many-stemmed coast live oak"},
    {kPgBayLaurel, 18.0f, 0.75f, 0.9f, kPgOpen, kPgMulti, "California bay, a many-stemmed dense rounded crown"},
    {kPgBayLaurel, 24.0f, 0.65f, 0.9f, kPgOpen, 0, "canyon bay laurel, a tall dense crown"},
    {kPgBayLaurel, 10.0f, 0.80f, 0.9f, kPgDome, kPgMulti, "bay laurel clump on the creek bank"},
    // -- NEW YORK'S: London plane 151..153, honey locust 154..156, pin oak 157..159, American elm 160..162 (2026-11-04;
    //    balanced from the start: no flag, one-side or lean)
    {kPgLondonPlane, 22.0f, 0.85f, 0.9f, kPgOpen, 0, "London plane street tree, a broad rounded crown over the avenue"},
    {kPgLondonPlane, 28.0f, 0.80f, 0.9f, kPgUmbrella, kPgLowLimb, "old London plane in the park, massive spreading limbs"},
    {kPgLondonPlane, 12.0f, 0.75f, 0.9f, kPgOpen, 0, "young London plane in a tree pit"},
    {kPgHoneyLocust, 16.0f, 0.85f, 0.9f, kPgOpen, kPgThin, "honey locust, an airy spreading crown"},
    {kPgHoneyLocust, 22.0f, 0.80f, 0.9f, kPgUmbrella, 0, "tall honey locust, fine dappled shade"},
    {kPgHoneyLocust, 9.0f, 0.75f, 0.9f, kPgOpen, kPgThin, "young honey locust on the sidewalk"},
    {kPgPinOak, 20.0f, 0.55f, 0.9f, kPgSpire, 0, "pin oak, a pyramid on a straight leader"},
    {kPgPinOak, 25.0f, 0.60f, 0.9f, kPgFull, kPgDeadLimb, "big pin oak, its low limbs drooping"},
    {kPgPinOak, 11.0f, 0.50f, 0.9f, kPgSpire, 0, "young pin oak"},
    {kPgAmElm, 26.0f, 0.95f, 0.9f, kPgUmbrella, 0, "American elm, a tall vase of arching limbs"},
    {kPgAmElm, 20.0f, 0.85f, 0.9f, kPgUmbrella, kPgFork, "elm on the Mall, forked low into a vase"},
    {kPgAmElm, 12.0f, 0.75f, 0.9f, kPgOpen, 0, "young American elm"},
    // -- THE GREAT SMOKY MOUNTAINS': 163..204 (user 2026-11-13: "build the new tree models for the smokies") -- the Hazel
    //    Creek oak wood's archetypes (oakgen.h, 2026-09-27) as streamed slots, and the coves' and the high hardwoods' new
    //    four. Forest-grown forms (the coves are closed canopy); balanced from the start: no flag, one-side or lean.
    //    tulip poplar 163..168 (2026-11-13 second cut: the first had kPgHigh -- an oak's SUPPRESSED form, its crown from
    //    60-70% up -- and boxes 0.4-0.7 of the height: lollipops on the deck)
    {kPgTulip, 38.0f, 0.60f, 0.9f, kPgOpen, 0, "tulip poplar, a clear bole half its height"},
    {kPgTulip, 42.0f, 0.58f, 0.9f, kPgOpen, kPgSnags, "tall cove tulip poplar"},
    {kPgTulip, 45.0f, 0.50f, 0.9f, kPgColumn, 0, "column of a tulip poplar in a cove"},
    {kPgTulip, 34.0f, 0.65f, 0.9f, kPgOpen, kPgDense, "tulip poplar, full bright crown"},
    {kPgTulip, 48.0f, 0.62f, 0.9f, kPgSparse, kPgDeadLimb, "old-growth tulip poplar, the cove giant"},
    {kPgTulip, 14.0f, 0.55f, 0.9f, kPgColumn, 0, "tulip poplar pole racing up a gap"},
    //    white oak 169..172
    {kPgWhiteOak, 27.0f, 0.85f, 0.9f, kPgOpen, 0, "stand white oak, clear bole, round crown"},
    {kPgWhiteOak, 30.0f, 0.80f, 0.9f, kPgOpen, kPgDense, "tall white oak, a full crown in the canopy"},
    {kPgWhiteOak, 28.0f, 0.90f, 0.9f, kPgOpen, kPgFork, "forked white oak"},
    {kPgWhiteOak, 32.0f, 0.90f, 0.9f, kPgSparse, kPgSnags, "old-growth white oak, dead limbs through the crown"},
    //    chestnut oak 173..176
    {kPgBurOak, 23.0f, 0.90f, 0.9f, kPgOpen, 0, "chestnut oak on a dry ridge, irregular crown"},
    {kPgBurOak, 21.0f, 0.95f, 0.9f, kPgOpen, kPgTwin, "twin chestnut oak from an old stump"},
    {kPgBurOak, 18.0f, 0.95f, 0.9f, kPgOpen, kPgTwist | kPgGappy, "gnarled chestnut oak on a rock outcrop"},
    {kPgBurOak, 27.0f, 0.80f, 0.9f, kPgOpen, kPgDense, "tall chestnut oak, clean bole"},
    //    northern red oak 177..180
    {kPgRedOak, 30.0f, 0.85f, 0.9f, kPgOpen, 0, "straight northern red oak"},
    {kPgRedOak, 33.0f, 0.80f, 0.9f, kPgOpen, kPgDense, "tall clean-boled red oak"},
    {kPgRedOak, 36.0f, 0.85f, 0.9f, kPgSparse, kPgDeadLimb | kPgSnags, "old-growth red oak, a metre through"},
    {kPgRedOak, 24.0f, 0.85f, 0.9f, kPgOpen, kPgBroken, "storm-broken red oak, new leaders"},
    //    scarlet oak (black oak's kind) 181..183
    {kPgBlackOak, 24.0f, 0.85f, 0.9f, kPgOpen, 0, "scarlet oak, open irregular crown"},
    {kPgBlackOak, 22.0f, 0.85f, 0.9f, kPgOpen, kPgThin | kPgGappy, "thin-crowned scarlet oak on a dry slope"},
    {kPgBlackOak, 21.0f, 0.85f, 0.9f, kPgOpen, kPgSpike, "scarlet oak, dead top"},
    //    hickory 184..186
    {kPgHickory, 27.0f, 0.65f, 0.9f, kPgColumn, 0, "pignut hickory, tall and narrow"},
    {kPgHickory, 25.0f, 0.75f, 0.9f, kPgOpen, 0, "stand hickory, a rounded crown"},
    {kPgHickory, 23.0f, 0.70f, 0.9f, kPgColumn, kPgFork, "forked mockernut hickory"},
    //    red maple / blackgum / sourwood 187..191
    {kPgHardwood, 21.0f, 0.85f, 0.9f, kPgOpen, kPgDense, "red maple, round mid-canopy crown"},
    {kPgHardwood, 19.0f, 0.90f, 0.9f, kPgOpen, kPgTwin, "red maple, twin stems from a sprout"},
    {kPgHardwood, 23.0f, 0.65f, 0.9f, kPgColumn, 0, "blackgum, a narrow crown"},
    {kPgHardwood, 15.0f, 0.80f, 0.9f, kPgOpen, kPgThin, "sourwood under the canopy"},
    {kPgHardwood, 8.0f, 0.75f, 0.9f, kPgSpire, 0, "red maple sapling, the understory's commonest tree"},
    //    American beech 192..194
    {kPgBeech, 24.0f, 0.95f, 0.9f, kPgOpen, kPgDense, "American beech, a dense low crown on a smooth grey bole"},
    {kPgBeech, 28.0f, 0.95f, 0.9f, kPgSparse, kPgDeadLimb, "old beech of a high gap, a dead limb"},
    {kPgBeech, 12.0f, 0.90f, 0.9f, kPgOpen, kPgDense, "beech from a root-sprout thicket"},
    //    yellow buckeye 195..197
    {kPgBuckeye, 32.0f, 0.70f, 0.9f, kPgOpen, 0, "yellow buckeye of the cove, a tall straight bole"},
    {kPgBuckeye, 26.0f, 0.75f, 0.9f, kPgOpen, kPgDense, "yellow buckeye, an oval crown of big leaves"},
    {kPgBuckeye, 38.0f, 0.70f, 0.9f, kPgSparse, kPgSnags, "old-growth yellow buckeye"},
    //    yellow birch 198..200
    {kPgYellowBirch, 22.0f, 0.85f, 0.9f, kPgOpen, 0, "yellow birch, bronze curling bark, an irregular crown"},
    {kPgYellowBirch, 18.0f, 0.90f, 0.9f, kPgOpen, kPgTwist, "yellow birch grown over a boulder"},
    {kPgYellowBirch, 26.0f, 0.85f, 0.9f, kPgSparse, kPgDeadLimb, "old yellow birch of the northern hardwoods"},
    //    eastern hemlock 201..204
    {kPgEHemlock, 32.0f, 0.40f, 0.95f, kPgSpire, kPgNod | kPgDroop | kPgDense, "eastern hemlock in the cove, a dark broad pyramid"},
    {kPgEHemlock, 40.0f, 0.36f, 0.95f, kPgColumn, kPgNod | kPgDroop, "old-growth eastern hemlock"},
    {kPgEHemlock, 22.0f, 0.44f, 0.95f, kPgFull, kPgNod | kPgDroop | kPgDense, "hemlock along the creek, green to the ground"},
    {kPgEHemlock, 10.0f, 0.50f, 0.95f, kPgFull, kPgNod | kPgDroop, "young hemlock in the shade"},
    // -- YOSEMITE'S FOOTHILLS AND THE VALLEY'S UNDERSTOREY: 205..222 (user 2026-11-17, the 50 km bake: "make sure to
    //    generate new tree models for the yosemite national park if needed") -- grown only on the Yosemite map, as its
    //    own twelve (pgIsYosemiteSlot), balanced from the start (no flag, one-side or lean)
    //    gray pine 205..208
    {kPgGrayPine, 22.0f, 0.60f, 0.95f, kPgSparse, kPgFork | kPgCones, "gray pine of the Merced canyon, forked into ascending stems"},
    {kPgGrayPine, 28.0f, 0.55f, 0.95f, kPgOpen, kPgFork | kPgCones, "tall gray pine, a see-through crown"},
    {kPgGrayPine, 16.0f, 0.65f, 0.95f, kPgSparse, kPgCones, "gray pine among the blue oaks, long grey needles hanging"},
    {kPgGrayPine, 11.0f, 0.60f, 0.95f, kPgFull, 0, "young gray pine on the chaparral slope"},
    //    blue oak 209..211
    // (kPgOpen, not kPgDome -- user 2026-11-17 "fix": the dome's fork at 12-19% of the height swept a long limb out along
    //  the ground on deck 197 and 199; the open form's 20-35% gave deck 198 its round crown on a short bole)
    {kPgBlueOak, 12.0f, 0.95f, 0.9f, kPgOpen, 0, "blue oak, a compact rounded crown on a short bole"},
    {kPgBlueOak, 16.0f, 0.90f, 0.9f, kPgOpen, kPgDeadLimb, "old blue oak of the foothill woodland"},
    {kPgBlueOak, 8.0f, 0.95f, 0.9f, kPgOpen, kPgDense, "young blue oak on the dry grass slope"},
    //    interior live oak 212..214
    {kPgInteriorLiveOak, 14.0f, 1.0f, 0.9f, kPgDome, kPgDense, "interior live oak, a dense dark rounded crown"},
    {kPgInteriorLiveOak, 18.0f, 0.90f, 0.9f, kPgOpen, kPgMulti, "interior live oak of the canyon, several stems"},
    {kPgInteriorLiveOak, 8.0f, 1.0f, 0.9f, kPgDome, kPgMulti | kPgTwist, "shrubby interior live oak on the rock"},
    //    California buckeye 215..216
    {kPgCalBuckeye, 8.0f, 1.20f, 0.9f, kPgDome, kPgMulti, "California buckeye, a broad dome on silver stems"},
    {kPgCalBuckeye, 11.0f, 1.10f, 0.9f, kPgDome, 0, "California buckeye by the Merced, wider than tall"},
    //    bigleaf maple 217..219
    {kPgBigleafMaple, 24.0f, 0.80f, 0.9f, kPgOpen, 0, "bigleaf maple on the Valley's talus, a broad rounded crown"},
    {kPgBigleafMaple, 30.0f, 0.75f, 0.9f, kPgOpen, kPgMulti, "old many-trunked bigleaf maple by the creek"},
    {kPgBigleafMaple, 16.0f, 0.85f, 0.9f, kPgOpen, kPgDense, "young bigleaf maple in the canyon shade"},
    //    Pacific dogwood 220..222
    {kPgPacDogwood, 12.0f, 0.85f, 0.9f, kPgOpen, 0, "Pacific dogwood under the Valley's pines, layered limbs"},
    {kPgPacDogwood, 8.0f, 0.90f, 0.9f, kPgOpen, kPgMulti, "small dogwood of the understorey"},
    {kPgPacDogwood, 15.0f, 0.80f, 0.9f, kPgOpen, 0, "tall Pacific dogwood by the Merced"},
    // -- THE NORTH CASCADES' OWN: 223..243 (user 2026-11-27, "do everything in one go") -- grown only on a pnw map (and the
    //    deck), balanced from the start (no flag, one-side or lean)
    //    western redcedar 223..226
    {kPgWRedcedar, 50.0f, 0.36f, 0.95f, kPgSpire, kPgDroop | kPgDense, "western redcedar of the valley floor, J-curved limbs, sprays to the ground"},
    {kPgWRedcedar, 60.0f, 0.34f, 0.95f, kPgOpen, kPgSpike | kPgSnags, "old-growth western redcedar, a spike top on a flared foot"},
    {kPgWRedcedar, 34.0f, 0.40f, 0.95f, kPgFull, kPgDroop | kPgDense, "young western redcedar, a full drooping cone"},
    {kPgWRedcedar, 42.0f, 0.36f, 0.95f, kPgSpire, kPgDroop, "western redcedar by the creek, hanging lacy sprays"},
    //    Pacific silver fir 227..230
    {kPgSilverFir, 45.0f, 0.28f, 0.95f, kPgSpire, kPgDense, "Pacific silver fir, a symmetric narrow spire"},
    {kPgSilverFir, 52.0f, 0.26f, 0.95f, kPgColumn, 0, "old Pacific silver fir, a narrow column of short limbs"},
    {kPgSilverFir, 30.0f, 0.32f, 0.95f, kPgFull, kPgDense, "young silver fir in the shade, limbs to the ground"},
    {kPgSilverFir, 38.0f, 0.28f, 0.95f, kPgSpire, kPgSnags, "silver fir of the upper slope"},
    //    western hemlock 231..234
    {kPgWHemlock, 48.0f, 0.34f, 0.95f, kPgSpire, kPgNod | kPgDroop, "western hemlock, the drooping leader, feathery sprays"},
    {kPgWHemlock, 58.0f, 0.30f, 0.95f, kPgColumn, kPgNod | kPgDroop | kPgSnags, "old-growth western hemlock"},
    {kPgWHemlock, 32.0f, 0.38f, 0.95f, kPgFull, kPgNod | kPgDroop | kPgDense, "young western hemlock in the understorey"},
    {kPgWHemlock, 40.0f, 0.34f, 0.95f, kPgSpire, kPgNod | kPgDroop | kPgDense, "western hemlock on the mossy slope"},
    //    western larch 235..237
    // (deck round 1: kPgHigh / kPgOpen left a tuft on a pole -- spires now, the open look from the larch's own limbs)
    {kPgWLarch, 45.0f, 0.28f, 0.95f, kPgSpire, kPgSnags, "western larch, an open narrow crown on a clean straight bole"},
    {kPgWLarch, 52.0f, 0.26f, 0.95f, kPgSpire, kPgSnags | kPgGappy, "old western larch, gappy whorls on a tall straight pole"},
    {kPgWLarch, 30.0f, 0.30f, 0.95f, kPgSpire, 0, "young western larch, a narrow open cone"},
    //    subalpine larch 238..240
    {kPgSubLarch, 14.0f, 0.50f, 0.95f, kPgOpen, kPgTwist, "subalpine larch at treeline, an open irregular crown"},
    {kPgSubLarch, 20.0f, 0.46f, 0.95f, kPgOpen, kPgDeadLimb | kPgTwist, "old subalpine larch, gnarled limbs"},
    {kPgSubLarch, 9.0f, 0.55f, 0.95f, kPgOpen, kPgMulti, "low many-stemmed subalpine larch on the talus"},
    //    red alder 241..243
    {kPgRedAlder, 24.0f, 0.55f, 0.9f, kPgOpen, 0, "red alder of the river bar, a narrow rounded crown"},
    {kPgRedAlder, 18.0f, 0.60f, 0.9f, kPgOpen, kPgMulti, "red alder clump on the landslide"},
    {kPgRedAlder, 28.0f, 0.50f, 0.9f, kPgOpen, kPgDense, "tall red alder, the white-blotched bark"},
    //    THE UNDERSTOREY 244..249 (user 2026-11-27: "implement all 4" -- #4, the small trees the lidar misses under the
    //    canopy): the shade-tolerant three a west-side wood regenerates with, as SAPLINGS -- young (age < 1), so their limbs
    //    run to the ground (the adults' crowns start 30% up -- see crownBaseV). TreeStream's understorey picks them by
    //    height (kindFor: the species' nearest), 2.5-7.5 m.
    {kPgWHemlock, 3.5f, 0.50f, 0.95f, kPgFull, kPgNod | kPgDroop | kPgDense, "western hemlock sapling in the shade, nodding tip"},
    {kPgWHemlock, 6.5f, 0.45f, 0.95f, kPgFull, kPgNod | kPgDroop, "young western hemlock under the canopy"},
    {kPgSilverFir, 3.0f, 0.55f, 0.95f, kPgFull, kPgDense, "Pacific silver fir sapling, flat sprays"},
    {kPgSilverFir, 6.0f, 0.45f, 0.95f, kPgFull, 0, "young Pacific silver fir in the shade"},
    {kPgWRedcedar, 4.0f, 0.55f, 0.95f, kPgFull, kPgDroop | kPgDense, "western redcedar sapling, lacy sprays to the ground"},
    {kPgWRedcedar, 7.5f, 0.50f, 0.95f, kPgFull, kPgDroop, "young western redcedar under the canopy"},
    //    THE POLES AND THE YOUNG-MATURE 250..255 (user 2026-11-27: "we're honestly just going for realism here"): the lidar's
    //    10-25 m hemlock, silver fir and redcedar took the 32 m model (nothing smaller), then -- for an hour -- the
    //    saplings; a crown is drawn by the species' model NEAREST its measured height (TreeStream::kindFor), so the
    //    species now has one there. Adults to pinegen (age 1: the stand's 30% crown base), the lidar's own -- the
    //    understorey never picks them.
    {kPgWHemlock, 13.0f, 0.36f, 0.95f, kPgSpire, kPgNod | kPgDroop, "pole western hemlock in the stand"},
    {kPgWHemlock, 21.0f, 0.34f, 0.95f, kPgSpire, kPgNod | kPgDroop | kPgDense, "young-mature western hemlock"},
    {kPgSilverFir, 12.0f, 0.32f, 0.95f, kPgSpire, kPgDense, "pole Pacific silver fir"},
    {kPgSilverFir, 20.0f, 0.30f, 0.95f, kPgSpire, 0, "young-mature Pacific silver fir"},
    {kPgWRedcedar, 14.0f, 0.40f, 0.95f, kPgSpire, kPgDroop, "pole western redcedar"},
    {kPgWRedcedar, 22.0f, 0.38f, 0.95f, kPgSpire, kPgDroop | kPgDense, "young-mature western redcedar"},
    //    THE HEIGHTS FILLED IN 256..283 (user 2026-11-27 late: "It needs to match the data exactly" -> "go ahead and build
    //    it"): a crown is drawn by its species' model NEAREST its lidar height, never scaled (10 cm voxels), and a census on
    //    the North Cascades (V2_TREE_FIT, 2 M trees) found 43% of the crowns under 10 m drawn 6-9 m too tall (the west-side
    //    Douglas-fir's smallest was 32 m, the alder's 18 m) and the 55-60 m giants 14 m short. These fill each common
    //    species' ladder to a step of ~4-6 m. North Cascades only (pgIsFitSlot -- pgSlotOnMap). The <= 6 m ones are young
    //    (pgMakeSlots: limbs to the ground), the rest adults.
    //      west-side Douglas-fir 256..261
    {kPgDouglasFirW, 5.0f, 0.50f, 0.95f, kPgFull, kPgDense, "Douglas-fir sapling, a full little pyramid"},
    {kPgDouglasFirW, 9.0f, 0.42f, 0.95f, kPgSpire, kPgDense, "young Douglas-fir in the opening"},
    {kPgDouglasFirW, 14.0f, 0.36f, 0.95f, kPgSpire, kPgDense, "pole Douglas-fir"},
    {kPgDouglasFirW, 19.0f, 0.34f, 0.95f, kPgSpire, 0, "young Douglas-fir in the stand"},
    {kPgDouglasFirW, 25.0f, 0.34f, 0.92f, kPgSpire, kPgDense, "young-mature Douglas-fir"},
    {kPgDouglasFirW, 61.0f, 0.21f, 0.9f, kPgColumn, kPgSnags | kPgSpike, "giant old-growth Douglas-fir, a narrow crown, a spike top"},   // (kPgSparse until 11-27 night: 4.9k leaf voxels, a bare pole -- as 85)
    //      interior (east-side) Douglas-fir 262..265
    {kPgDougFir, 6.0f, 0.50f, 0.9f, kPgFull, kPgDense, "interior Douglas-fir sapling"},
    {kPgDougFir, 12.0f, 0.40f, 0.9f, kPgSpire, 0, "young interior Douglas-fir on the dry slope"},
    {kPgDougFir, 16.0f, 0.38f, 0.88f, kPgSpire, kPgGappy, "pole interior Douglas-fir"},
    {kPgDougFir, 40.0f, 0.32f, 0.9f, kPgSpire, kPgCones | kPgSnags, "big interior Douglas-fir, thick bark"},
    //      western hemlock 266..268
    {kPgWHemlock, 9.0f, 0.40f, 0.95f, kPgSpire, kPgNod | kPgDroop | kPgDense, "young western hemlock, nodding tip"},
    {kPgWHemlock, 17.0f, 0.35f, 0.95f, kPgSpire, kPgNod | kPgDroop, "pole western hemlock"},
    {kPgWHemlock, 26.0f, 0.36f, 0.95f, kPgSpire, kPgNod | kPgDroop | kPgDense, "western hemlock in the stand"},
    //      Pacific silver fir 269..271
    {kPgSilverFir, 9.0f, 0.36f, 0.95f, kPgSpire, kPgDense, "young Pacific silver fir"},
    {kPgSilverFir, 16.0f, 0.31f, 0.95f, kPgSpire, kPgDense, "pole Pacific silver fir in the stand"},
    {kPgSilverFir, 25.0f, 0.30f, 0.95f, kPgSpire, 0, "Pacific silver fir, a narrow spire"},
    //      western redcedar 272..274
    {kPgWRedcedar, 10.0f, 0.44f, 0.95f, kPgFull, kPgDroop, "young western redcedar, a drooping cone"},
    {kPgWRedcedar, 18.0f, 0.39f, 0.95f, kPgSpire, kPgDroop, "pole western redcedar, lacy sprays"},
    {kPgWRedcedar, 28.0f, 0.38f, 0.95f, kPgSpire, kPgDroop | kPgDense, "western redcedar in the stand"},
    //      red alder 275..277
    {kPgRedAlder, 5.0f, 0.60f, 0.9f, kPgOpen, kPgDense, "red alder sapling on the bar"},
    {kPgRedAlder, 9.0f, 0.58f, 0.9f, kPgOpen, 0, "young red alder"},
    {kPgRedAlder, 13.0f, 0.56f, 0.9f, kPgOpen, kPgMulti, "red alder thicket stem"},
    //      bigleaf maple 278..279, mountain hemlock 280
    {kPgBigleafMaple, 6.0f, 0.85f, 0.9f, kPgOpen, kPgMulti, "young bigleaf maple sprouts"},
    {kPgBigleafMaple, 10.0f, 0.85f, 0.9f, kPgOpen, kPgDense, "young bigleaf maple by the creek"},
    {kPgHemlock, 11.0f, 0.36f, 0.95f, kPgSpire, kPgNod | kPgDroop, "young mountain hemlock, nodding tip"},
    //      THE GIANTS 281..283 (the census's 55-60 m band: 41k western hemlock, 25k silver fir, 6k redcedar drawn 14 m short --
    //      their lidar crowns are NARROW, 5.4-7.3 m in radius, and the old tall models' wide boxes lost the nearest pick to
    //      shorter ones): narrow old-growth columns at the lidar's own crown widths
    {kPgWHemlock, 64.0f, 0.19f, 0.95f, kPgColumn, kPgNod | kPgDroop | kPgSnags, "giant old-growth western hemlock, a narrow column"},
    {kPgSilverFir, 58.0f, 0.25f, 0.95f, kPgColumn, kPgSnags, "giant old Pacific silver fir, a narrow column"},
    {kPgWRedcedar, 56.0f, 0.20f, 0.95f, kPgColumn, kPgDroop | kPgSpike, "giant western redcedar, a narrow crown, a spike top"},
    //      THE TALLEST 284..288 (user 2026-11-27 night, the 60 m lidar cap -> "yes"): tools/giant_tops.py re-read ~198k capped
    //      crowns' real tops from the windows' surface.npz -- 57k of them 65-70 m, 23k 70-75, 7k over 75 (to 92 m, the Baker
    //      River's emergent Douglas-firs). Never scaled, so the ladder goes on up: narrow old-growth columns
    {kPgDouglasFirW, 68.0f, 0.21f, 0.9f, kPgColumn, kPgSnags | kPgSpike, "towering old-growth Douglas-fir, a narrow crown high on the bole"},
    {kPgDouglasFirW, 76.0f, 0.20f, 0.9f, kPgColumn, kPgSnags | kPgSpike, "emergent Douglas-fir over the old growth, a spike top"},
    {kPgWHemlock, 72.0f, 0.19f, 0.95f, kPgColumn, kPgNod | kPgDroop | kPgSnags, "towering western hemlock, a narrow column"},
    {kPgSilverFir, 66.0f, 0.23f, 0.95f, kPgColumn, kPgSnags, "tallest Pacific silver fir, a narrow column"},
    {kPgWRedcedar, 64.0f, 0.21f, 0.95f, kPgColumn, kPgDroop | kPgSpike, "towering western redcedar, a candelabra of spike tops"},
    //      THE SECOND LOOKS 289..331 (user 2026-11-27 night: "do all 5" -- #1, more than one model a height: a stand of one
    //      species was the same tree over and over). The census's most-drawn 40 slots (V2_TREE_FIT [tree use], ~92% of the
    //      crowns round /home) each a copy of their spec on its own seed -- the same kind, height, form and traits, another
    //      shape; the top three a third. kindFor picks the base by the data, then one of its looks by the crown's position
    //      (kPgVarBase / pgBaseSlot). North Cascades only (fit slots).
    {kPgSilverFir, 6.0f, 0.45f, 0.95f, kPgFull, 0, "young Pacific silver fir in the shade (another of slot 247)"},
    {kPgSubFir, 4.0f, 1.0f, 0.95f, kPgSpire, kPgMulti | kPgDroop, "layered subalpine fir mat (balanced 2026-10-29) (another of slot 68)"},
    {kPgHemlock, 6.0f, 0.42f, 0.9f, kPgSpire, kPgNod | kPgDroop, "nodding sapling (another of slot 4)"},
    {kPgSilverFir, 16.0f, 0.31f, 0.95f, kPgSpire, kPgDense, "pole Pacific silver fir in the stand (another of slot 270)"},
    {kPgSilverFir, 30.0f, 0.32f, 0.95f, kPgFull, kPgDense, "young silver fir in the shade, limbs to the ground (another of slot 229)"},
    {kPgSilverFir, 9.0f, 0.36f, 0.95f, kPgSpire, kPgDense, "young Pacific silver fir (another of slot 269)"},
    {kPgSilverFir, 20.0f, 0.30f, 0.95f, kPgSpire, 0, "young-mature Pacific silver fir (another of slot 253)"},
    {kPgSilverFir, 25.0f, 0.30f, 0.95f, kPgSpire, 0, "Pacific silver fir, a narrow spire (another of slot 271)"},
    {kPgSilverFir, 38.0f, 0.28f, 0.95f, kPgSpire, kPgSnags, "silver fir of the upper slope (another of slot 230)"},
    {kPgSubFir, 10.0f, 0.34f, 0.9f, kPgFull, kPgDroop | kPgDense, "open-grown, lower limbs layering to the ground (another of slot 67)"},
    {kPgHemlock, 11.0f, 0.36f, 0.95f, kPgSpire, kPgNod | kPgDroop, "young mountain hemlock, nodding tip (another of slot 280)"},
    {kPgWHemlock, 6.5f, 0.45f, 0.95f, kPgFull, kPgNod | kPgDroop, "young western hemlock under the canopy (another of slot 245)"},
    {kPgWHemlock, 40.0f, 0.34f, 0.95f, kPgSpire, kPgNod | kPgDroop | kPgDense, "western hemlock on the mossy slope (another of slot 234)"},
    {kPgWHemlock, 32.0f, 0.38f, 0.95f, kPgFull, kPgNod | kPgDroop | kPgDense, "young western hemlock in the understorey (another of slot 233)"},
    {kPgSilverFir, 3.0f, 0.55f, 0.95f, kPgFull, kPgDense, "Pacific silver fir sapling, flat sprays (another of slot 246)"},
    {kPgWHemlock, 26.0f, 0.36f, 0.95f, kPgSpire, kPgNod | kPgDroop | kPgDense, "western hemlock in the stand (another of slot 268)"},
    {kPgDouglasFirW, 5.0f, 0.50f, 0.95f, kPgFull, kPgDense, "Douglas-fir sapling, a full little pyramid (another of slot 256)"},
    {kPgWRedcedar, 4.0f, 0.55f, 0.95f, kPgFull, kPgDroop | kPgDense, "western redcedar sapling, lacy sprays to the ground (another of slot 248)"},
    {kPgWHemlock, 21.0f, 0.34f, 0.95f, kPgSpire, kPgNod | kPgDroop | kPgDense, "young-mature western hemlock (another of slot 251)"},
    {kPgSilverFir, 12.0f, 0.32f, 0.95f, kPgSpire, kPgDense, "pole Pacific silver fir (another of slot 252)"},
    {kPgWHemlock, 13.0f, 0.36f, 0.95f, kPgSpire, kPgNod | kPgDroop, "pole western hemlock in the stand (another of slot 250)"},
    {kPgSubFir, 15.0f, 0.2f, 0.95f, kPgSpire, kPgDense, "narrow dense spire (another of slot 65)"},
    {kPgWHemlock, 17.0f, 0.35f, 0.95f, kPgSpire, kPgNod | kPgDroop, "pole western hemlock (another of slot 267)"},
    {kPgWRedcedar, 7.5f, 0.50f, 0.95f, kPgFull, kPgDroop, "young western redcedar under the canopy (another of slot 249)"},
    {kPgEngSpruce, 6.0f, 1.0f, 0.95f, kPgSpire, kPgMulti | kPgStunted, "krummholz spruce above treeline (balanced 2026-10-29) (another of slot 62)"},
    {kPgSilverFir, 45.0f, 0.28f, 0.95f, kPgSpire, kPgDense, "Pacific silver fir, a symmetric narrow spire (another of slot 227)"},
    {kPgWHemlock, 48.0f, 0.34f, 0.95f, kPgSpire, kPgNod | kPgDroop, "western hemlock, the drooping leader, feathery sprays (another of slot 231)"},
    {kPgHemlock, 26.0f, 0.36f, 0.95f, kPgSpire, kPgNod | kPgDroop, "classic nodding leader (another of slot 47)"},
    {kPgDouglasFirW, 32.0f, 0.34f, 0.92f, kPgSpire, kPgDense, "young-mature Douglas-fir pyramid (another of slot 86)"},
    {kPgWhitePine, 11.0f, 0.36f, 0.95f, kPgSpire, 0, "whorled pole (another of slot 3)"},
    {kPgWHemlock, 9.0f, 0.40f, 0.95f, kPgSpire, kPgNod | kPgDroop | kPgDense, "young western hemlock, nodding tip (another of slot 266)"},
    {kPgWHemlock, 3.5f, 0.50f, 0.95f, kPgFull, kPgNod | kPgDroop | kPgDense, "western hemlock sapling in the shade, nodding tip (another of slot 244)"},
    {kPgDouglasFirW, 25.0f, 0.34f, 0.92f, kPgSpire, kPgDense, "young-mature Douglas-fir (another of slot 260)"},
    {kPgRedAlder, 5.0f, 0.60f, 0.9f, kPgOpen, kPgDense, "red alder sapling on the bar (another of slot 275)"},
    {kPgDouglasFirW, 9.0f, 0.42f, 0.95f, kPgSpire, kPgDense, "young Douglas-fir in the opening (another of slot 257)"},
    {kPgDouglasFirW, 19.0f, 0.34f, 0.95f, kPgSpire, 0, "young Douglas-fir in the stand (another of slot 259)"},
    {kPgDouglasFirW, 42.0f, 0.36f, 0.8f, kPgOpen, kPgFork | kPgGappy, "forked Douglas-fir, irregular crown (another of slot 87)"},
    {kPgWHemlock, 58.0f, 0.30f, 0.95f, kPgColumn, kPgNod | kPgDroop | kPgSnags, "old-growth western hemlock (another of slot 232)"},
    {kPgWhitebark, 6.0f, 1.0f, 0.95f, kPgDome, kPgMulti, "treeline whitebark mat (balanced 2026-10-29) (another of slot 38)"},
    {kPgDouglasFirW, 14.0f, 0.36f, 0.95f, kPgSpire, kPgDense, "pole Douglas-fir (another of slot 258)"},
    {kPgSilverFir, 6.0f, 0.45f, 0.95f, kPgFull, 0, "young Pacific silver fir in the shade (another of slot 247)"},
    {kPgSubFir, 4.0f, 1.0f, 0.95f, kPgSpire, kPgMulti | kPgDroop, "layered subalpine fir mat (balanced 2026-10-29) (another of slot 68)"},
    {kPgHemlock, 6.0f, 0.42f, 0.9f, kPgSpire, kPgNod | kPgDroop, "nodding sapling (another of slot 4)"},
    // -- SNAGS: 57..64 ------------------------------------------------------------------
    // What the 2012-16 drought and its bark beetles left standing: Jeffrey
    // (Jeffrey pine beetle), lodgepole (mountain pine beetle), red and white fir
    // (fir engraver) and the low-elevation sugar pines. Narrow boxes: a snag
    // keeps its stubs, not its crown. Every one carries lichen -- a tree needs a
    // foliage colour (pineGenSelfCheck), and on a snag that is the wolf lichen.
    {kPgJeffrey, 30.0f, 0.2f, 0.9f, kPgOpen, kPgDead | kPgLichen, "grey Jeffrey snag, bark sloughing"},
    {kPgJeffrey, 17.0f, 0.24f, 0.9f, kPgSparse, kPgDead | kPgLichen | kPgCatface, "fire-killed Jeffrey stub, charred foot"},
    {kPgLodgepole, 21.0f, 0.14f, 0.95f, kPgHigh, kPgDead | kPgLichen, "beetle-killed lodgepole pole"},
    {kPgLodgepole, 12.0f, 0.2f, 0.9f, kPgSpire, kPgDead | kPgLichen | kPgLean, "leaning lodgepole snag"},
    {kPgRedFir, 38.0f, 0.16f, 0.95f, kPgColumn, kPgDead | kPgLichen, "red fir snag, wolf lichen"},
    {kPgRedFir, 24.0f, 0.2f, 0.9f, kPgSpire, kPgDead | kPgLichen | kPgSnags, "snapped red fir, broken limbs"},
    {kPgSugarPine, 44.0f, 0.26f, 0.9f, kPgArms, kPgDead | kPgLichen, "drought-killed sugar pine, bare arms"},
    {kPgWhitePine, 27.0f, 0.18f, 0.9f, kPgSpire, kPgDead | kPgLichen | kPgPistol, "silver white pine snag"},
    // -- THE NORTH CASCADES' SNAGS (user 2026-11-27 late: "do all 3" -- #2, real dead trees and burn scars): where
    //    TreeMap's plots and MTBS's burns say a stand stands dead (TreeStream::loadStand, <map>.vbstand), a lidar crown is
    //    drawn as the snag of its species nearest its height. Their own trees' dead: the fire-killed Douglas-fir giants of
    //    the 2015-2023 burns, the spike-topped redcedar, hemlock and silver fir of the wet side, the subalpine fir of the
    //    beetle-killed high basins. North Cascades only (pgIsPnwSnagSlot).
    {kPgDouglasFirW, 52.0f, 0.16f, 0.9f, kPgSparse, kPgDead | kPgLichen | kPgSpike, "fire-killed Douglas-fir giant, grey, stubs"},
    {kPgDouglasFirW, 30.0f, 0.18f, 0.9f, kPgSpire, kPgDead | kPgLichen | kPgCatface, "burned Douglas-fir snag, charred foot"},
    {kPgWRedcedar, 40.0f, 0.18f, 0.95f, kPgOpen, kPgDead | kPgLichen | kPgSpike, "silver redcedar snag, a bleached spike"},
    {kPgWHemlock, 34.0f, 0.16f, 0.95f, kPgColumn, kPgDead | kPgLichen | kPgSnags, "western hemlock snag, broken top"},
    {kPgSilverFir, 22.0f, 0.18f, 0.95f, kPgSpire, kPgDead | kPgLichen, "Pacific silver fir snag"},
    {kPgSubFir, 14.0f, 0.22f, 0.9f, kPgSpire, kPgDead | kPgLichen, "beetle-killed subalpine fir, grey spire"},
}};
inline const char *pgSlotArchetype(int i) {
    return i >= 0 && i < kPgPineCount ? kPgSlotSpecs[size_t(i)].arch : "?";
}

// The height the species reaches as a mature tree: a young slot's age is its
// fraction of it; an adult's is at least 1 and grows past it into old growth.
inline float pgMatureM(int kind) {
    switch (kind) {
        case kPgLodgepole: return 20.0f;
        case kPgWhitebark: return 8.0f;
        case kPgHemlock: return 22.0f;
        case kPgSugarPine: return 35.0f;
        case kPgBirch: return 20.0f;
        case kPgQAspen: return 18.0f;
        // the oak wood, as a mature stand in southern Wisconsin (20-27 m)
        case kPgWhiteOak: return 24.0f;
        case kPgBurOak: return 24.0f;   // chestnut oak
        case kPgRedOak: return 25.0f;
        case kPgBlackOak: return 21.0f;
        case kPgHickory: return 23.0f;
        case kPgHardwood: return 22.0f;
        case kPgTulip: return 40.0f;
        // the tropics', mature on windward Oahu
        case kPgKukui: return 16.0f;
        case kPgHau: return 7.0f;
        case kPgMonkeypod: return 18.0f;
        case kPgIronwood: return 20.0f;
        case kPgOhia: return 12.0f;
        case kPgPinyon: return 9.0f;
        case kPgJuniper: return 6.0f;
        case kPgEngSpruce: return 30.0f;
        case kPgSubFir: return 22.0f;
        case kPgDougFir: return 28.0f;
        case kPgLimber: return 12.0f;
        case kPgBlueSpruce: return 24.0f;
        case kPgWhiteFir: return 45.0f;
        case kPgIncenseCedar: return 35.0f;
        case kPgDouglasFirW: return 50.0f;
        case kPgPonderosa: return 40.0f;
        case kPgSierraJuniper: return 12.0f;
        case kPgCalBlackOak: return 20.0f;
        case kPgCanyonOak: return 14.0f;
        case kPgCottonwood: return 32.0f;
        case kPgWhiteAlder: return 18.0f;
        case kPgMadrone: return 18.0f;
        case kPgTanoak: return 26.0f;
        case kPgSequoia: return 75.0f;
        case kPgCoastRedwood: return 50.0f;
        case kPgCoastLiveOak: return 15.0f;
        case kPgBayLaurel: return 18.0f;
        case kPgLondonPlane: return 25.0f;
        case kPgHoneyLocust: return 18.0f;
        case kPgPinOak: return 21.0f;
        case kPgAmElm: return 24.0f;
        case kPgBeech: return 24.0f;
        case kPgBuckeye: return 28.0f;
        case kPgYellowBirch: return 21.0f;
        case kPgEHemlock: return 30.0f;
        case kPgGrayPine: return 18.0f;
        case kPgBlueOak: return 12.0f;
        case kPgInteriorLiveOak: return 14.0f;
        case kPgCalBuckeye: return 8.0f;
        case kPgBigleafMaple: return 22.0f;
        case kPgPacDogwood: return 10.0f;
        case kPgWRedcedar: return 50.0f;
        case kPgSilverFir: return 40.0f;
        case kPgWHemlock: return 45.0f;
        case kPgWLarch: return 40.0f;
        case kPgSubLarch: return 15.0f;
        case kPgRedAlder: return 24.0f;
        default: return 28.0f;
    }
}

// THE BROADLEAVES' MEASURED SIZES (user 2026-09-27: "pull real measurements
// for paper birch and quaking aspen"):
//   DBH from height -- Mondino et al. 2020, Minnesota FIA, H(m) = a D(m)^b:
//     paper birch a 31.658 b 0.504, aspen a 36.966 b 0.530.
//   crown width from DBH -- Bechtold 2003, stand-grown CW(ft) = b0 + b1 D(in):
//     birch 5.2177 + 1.3332 D, aspen 4.6305 + 1.2798 D; open-grown (FVS Lake
//     States): birch 3.639 + 1.953 D, aspen 4.203 + 2.129 D.
//
// THE OAK WOOD'S MEASURED SIZES (Kettle Moraine, Southern Unit), all from the
// USFS Forest Vegetation Simulator's Lake States variant overview (FVS LS,
// July 2026), tables 4.1.1 and 4.4.1-2:
//   DBH from height -- inverted Curtis-Arney, H(ft) = 4.5 + P2 exp(-P3 D(in)^P4):
//     white oak 170.1331 3.2782 -0.4874   bur oak (scarlet oak surrogate) 196.0565 3.0067 -0.3850
//     red oak   700.0636 4.1061 -0.2139   black oak 224.7163 3.1165 -0.3598
//     shagbark hickory 337.6685 3.6273 -0.3208   sugar maple 209.8555 2.9528 -0.3679
//   forest-grown crown width, Bechtold 2003, FCW(ft) = a1 + a2 D + a4 CR% + a5 HI:
//     white oak 3.2375 1.5234 0.0455 -0.0324 (< 69 ft)   bur oak 1.7827 1.6549 0.0343 (< 61)
//     red oak   2.8908 1.4077 0.0643 (< 82)              black oak 2.8974 1.3697 0.0671 (< 52)
//     hickory   4.5453 1.3721 0.0430 (< 54)              sugar maple 4.9399 1.0727 0.1096 -0.0493 (< 54)
//   open-grown crown width, OCW(ft):
//     white oak 1.80 + 1.883 D (Krajicek 1961)   black oak 4.51 + 1.67 D (Krajicek)
//     bur oak 0.942 + 3.539 D^0.7952 (Ek 1974)   red oak 2.85 + 3.782 D^0.7968 (Ek)
//     hickory 2.36 + 3.548 D^0.7986 (Ek)         sugar maple 0.868 + 4.15 D^0.7514 (Ek)
//   HI, the Hopkins index, is 21.3 at the Southern Unit (42.85 N, 88.45 W, 950 ft).
// A forest tree's DBH is the fit's; a savanna veteran's is its own (oakgen.h
// gives it -- an open-grown oak is far stouter for its height than the fit)
// and its crown width follows from it through the open-grown equation.
struct PgCurtisArney {
    float p2, p3, p4;
};
inline PgCurtisArney pgOakHd(int kind) {
    switch (kind) {
        case kPgWhiteOak: return {170.1331f, 3.2782f, -0.4874f};
        case kPgBurOak: return {196.0565f, 3.0067f, -0.3850f};
        case kPgRedOak: return {700.0636f, 4.1061f, -0.2139f};
        case kPgBlackOak: return {224.7163f, 3.1165f, -0.3598f};
        case kPgHickory: return {337.6685f, 3.6273f, -0.3208f};
        default: return {209.8555f, 2.9528f, -0.3679f};   // sugar maple
    }
}
inline float pgOakCrownWidthM(int kind, float dbhM, bool open) {
    const float d = std::max(1.0f, dbhM * 39.37f);   // inches
    constexpr float kHopkins = 21.3f;
    // the species' stand-grown crown ratio, the middle of pgSp's crown base band
    const float cr = 100.0f * (1.0f - 0.5f * (pgSp(kind).baseA + pgSp(kind).baseB));
    float ft = 0.0f, cap = 60.0f;
    switch (kind) {
        case kPgWhiteOak:
            ft = open ? 1.80f + 1.883f * d : 3.2375f + 1.5234f * d + 0.0455f * cr - 0.0324f * kHopkins, cap = 69.0f;
            break;
        case kPgBurOak:
            ft = open ? 0.942f + 3.539f * std::pow(d, 0.7952f) : 1.7827f + 1.6549f * d + 0.0343f * cr;
            cap = open ? 78.0f : 61.0f;
            break;
        case kPgRedOak:
            ft = open ? 2.85f + 3.782f * std::pow(d, 0.7968f) : 2.8908f + 1.4077f * d + 0.0643f * cr, cap = 82.0f;
            break;
        case kPgBlackOak:
            ft = open ? 4.51f + 1.67f * d : 2.8974f + 1.3697f * d + 0.0671f * cr, cap = 52.0f;
            break;
        case kPgHickory:
            ft = open ? 2.36f + 3.548f * std::pow(d, 0.7986f) : 4.5453f + 1.3721f * d + 0.0430f * cr, cap = 54.0f;
            break;
        default:
            ft = open ? 0.868f + 4.15f * std::pow(d, 0.7514f) : 4.9399f + 1.0727f * d + 0.1096f * cr - 0.0493f * kHopkins;
            cap = 54.0f;
            break;
    }
    return std::min(ft, cap) * 0.3048f;
}
inline float pgDbhM(int kind, float hM) {
    // TULIP POPLAR grows tall fast: a forest-grown yellow-poplar is about 1.9 cm
    // of DBH per metre of height (a 40 m tree ~75 cm) -- the Lake States oak
    // fits above have no row for it.
    if (kind == kPgTulip) return 0.019f * hM;
    // THE TROPICS': a monkeypod's bole is massive for its height (an 18 m tree
    // ~1.1 m), an ironwood's slender, hau's stems thin and many
    if (kind == kPgKukui) return 0.035f * hM;
    if (kind == kPgHau) return 0.035f * hM;
    if (kind == kPgMonkeypod) return 0.06f * hM;
    if (kind == kPgIronwood) return 0.028f * hM;
    if (kind == kPgOhia) return 0.045f * hM;
    // THE SIERRA'S (FEIS): a 20 m California black oak ~0.6 m, a 14 m canyon live oak ~0.7 m (stout, spreading), a
    // 32 m black cottonwood ~1 m, an 18 m white alder ~0.35 m
    if (kind == kPgCalBlackOak) return 0.032f * hM;
    if (kind == kPgCanyonOak) return 0.05f * hM;
    if (kind == kPgCottonwood) return 0.03f * hM;
    if (kind == kPgWhiteAlder) return 0.02f * hM;
    // THE KLAMATH'S (FEIS): an 18 m madrone ~0.6 m (stout, often leaning), a 26 m tanoak ~0.6 m
    if (kind == kPgMadrone) return 0.035f * hM;
    if (kind == kPgTanoak) return 0.024f * hM;
    // BIG SUR'S (FEIS): a 15 m coast live oak ~0.75 m (stout, low-forked), an 18 m bay ~0.5 m a stem
    if (kind == kPgCoastLiveOak) return 0.05f * hM;
    if (kind == kPgBayLaurel) return 0.028f * hM;
    // NEW YORK'S (Silvics): a 25 m London plane ~1 m, an 18 m honey locust ~0.55 m, a 21 m pin oak ~0.6 m, a 24 m elm ~0.9 m
    if (kind == kPgLondonPlane) return 0.04f * hM;
    if (kind == kPgHoneyLocust) return 0.03f * hM;
    if (kind == kPgPinOak) return 0.03f * hM;
    if (kind == kPgAmElm) return 0.038f * hM;
    // THE SMOKIES' (Silvics): a 24 m beech ~0.6-0.75 m, a 30 m cove buckeye ~0.8 m, a 21 m yellow birch ~0.55 m
    if (kind == kPgBeech) return 0.03f * hM;
    if (kind == kPgBuckeye) return 0.027f * hM;
    if (kind == kPgYellowBirch) return 0.026f * hM;
    // YOSEMITE'S FOOTHILLS (FEIS / Silvics): a 12 m blue oak ~0.45 m (short and stout), a 14 m interior live oak ~0.5 m,
    // an 8 m buckeye ~0.3 m a stem, a 22 m bigleaf maple ~0.7 m, a 10 m dogwood ~0.25 m
    if (kind == kPgBlueOak) return 0.038f * hM;
    if (kind == kPgInteriorLiveOak) return 0.036f * hM;
    if (kind == kPgCalBuckeye) return 0.036f * hM;
    if (kind == kPgBigleafMaple) return 0.032f * hM;
    if (kind == kPgPacDogwood) return 0.024f * hM;
    // THE NORTH CASCADES' red alder (Silvics): a 24 m tree ~0.5 m
    if (kind == kPgRedAlder) return 0.021f * hM;
    if (pgIsOak(kind)) {
        const PgCurtisArney c = pgOakHd(kind);
        const float hft = std::min(hM * 3.2808f - 4.5f, c.p2 * 0.97f);
        return std::pow(std::log(c.p2 / std::max(1.0f, hft)) / c.p3, 1.0f / c.p4) / 39.37f;
    }
    return kind == kPgQAspen ? std::pow(hM / 36.966f, 1.0f / 0.530f) : std::pow(hM / 31.658f, 1.0f / 0.504f);
}
inline float pgCrownWidthM(int kind, float hM, bool open) {
    if (pgIsOak(kind)) return pgOakCrownWidthM(kind, pgDbhM(kind, hM), open);
    const float din = pgDbhM(kind, hM) * 39.37f;
    const float ft = kind == kPgQAspen ? (open ? 4.203f + 2.129f * din : 4.6305f + 1.2798f * din)
                                       : (open ? 3.639f + 1.953f * din : 5.2177f + 1.3332f * din);
    return ft * 0.3048f;
}

// THE PINES ARE GROWN AT THEIR MEASURED HEIGHT. They were grown half again
// (user 2026-09-27: "also make the pine trees 50% taller") and are back at 1x
// (user 2026-09-29: "restore the pine trees to their original 1x height ...
// make sure they get revoxelized properly and stay porportional"). This is the
// one knob: box and height scale together through PgSlot::grow, so every
// proportion holds and each pine is regrown on 10 cm voxels, never shrunk; the
// scatter's measuredH, the stand thinning (1/g^2) and the snowy copies all
// follow it, and pinegen.h is in the genmodels cache key so no 1.5x model is
// read back. kPgSlotSpecs keeps the measured heights.
inline constexpr float kPgGrow = 1.0f;
inline std::array<PgSlot, kPgPineCount> pgMakeSlots() {
    std::array<PgSlot, kPgPineCount> out{};
    for (int i = 0; i < kPgPineCount; ++i) {
        const PgSlotSpec &sp = kPgSlotSpecs[size_t(i)];
        const float a = sp.hM / pgMatureM(sp.kind);
        // (the Cascades' understorey saplings, kPgUnder0.., are young too -- grown as saplings, their limbs to the ground)
        // (...and the filled-in heights' <= 6 m ones, kPgFit0.. -- saplings too)
        const int bi = pgBaseSlot(i);   // (a second look grows by its base's rules)
        const bool youngSlot = bi < kPgYoungCount || (bi >= kPgUnder0 && bi < kPgUnder0 + kPgUnderN) || (pgIsFitSlot(bi) && sp.hM <= 6.0f);
        const float age = youngSlot ? std::clamp(a, 0.1f, 0.9f) : std::clamp(a, 1.0f, 1.8f);
        const int sz = int(sp.hM * kPgGrow * 10.0f + 0.5f);   // 10 cm voxels
        const float w = std::max(15.0f, float(sz) * sp.wr);
        const int sx = int(w) | 1;
        const int sy = std::max(15, int(w * sp.asp)) | 1;
        out[size_t(i)] = {sx, sy, sz, sp.kind, age, kPgGrow};
    }
    return out;
}
inline const std::array<PgSlot, kPgPineCount> kPgSlots = pgMakeSlots();

// ============================================================================
// THE GROWER
// ============================================================================

// One stem: a centre and radius per voxel layer from z0 to z1. Every stem is
// z-monotone and never flatter than 45 degrees, so a horizontal slice of it is
// one ellipse -- which is how it is drawn, and why a leader that takes off
// from a limb starts steep.
struct PgAxis {
    int z0 = 0, z1 = 0;
    std::vector<PgV3> c;
    std::vector<float> r;
    float deadAbove = 1e9f;   // bleached grey above this z (a spike top)
    bool bole = false;        // stands on the ground: part of the trunk for the ground strip
    bool dead = false;        // a whole silver snag stem
    bool broken = false;      // a jagged snapped top
    bool nod = false;         // hemlock's nodding tip
    bool oakTop = false;      // an oak's stem that ends where it divides into its limbs
    int oakZ1 = 0;            // ...and where it would have gone on to
    float cLo = 0, cHi = -1;  // whorl band, z (cHi < cLo: no crown)
    float rx = 1, ry = 1;     // crown radii at the widest
    float awayAz = 0, away = 0;  // shortens limbs pointing back at a partner stem
    PgV3 at(float z) const {
        const int n = int(c.size());
        const float fz = std::clamp(z, float(z0), float(z1)) - float(z0);
        const int i0 = std::clamp(int(fz), 0, n - 1), i1 = std::min(i0 + 1, n - 1);
        const float t = fz - float(i0);
        return c[size_t(i0)] + (c[size_t(i1)] - c[size_t(i0)]) * t;
    }
    float rad(float z) const {
        const int n = int(r.size());
        const float fz = std::clamp(z, float(z0), float(z1)) - float(z0);
        const int i0 = std::clamp(int(fz), 0, n - 1), i1 = std::min(i0 + 1, n - 1);
        const float t = fz - float(i0);
        return r[size_t(i0)] + (r[size_t(i1)] - r[size_t(i0)]) * t;
    }
};

// Space colonisation (Runions et al. 2007), as shrubgen.h: nodes grow toward
// the attraction points nearest them and branch where two groups pull apart.
// Here it grows the foliage PADS at the ends of old-growth limbs -- the
// clumped cloud a 400-year-old Jeffrey or sugar pine carries instead of whorls.
struct PgNode {
    PgV3 p;
    int parent = -1, kids = 0, tips = 0, depth = 0;
};
inline void pgColonize(std::vector<PgNode> &nodes, const std::vector<PgV3> &attr, float step, float influence,
                       float kill, int iters, PgV3 bias, PgRng &r) {
    const size_t na = attr.size();
    std::vector<int> nearI(na, -1);
    std::vector<float> nearD(na, 1e30f);
    std::vector<uint8_t> alive(na, 1);
    std::vector<PgV3> sum;
    std::vector<int> cnt;
    size_t fresh = 0;
    const float k2 = kill * kill, i2 = influence * influence;
    for (int it = 0; it < iters; ++it) {
        const size_t nn = nodes.size();
        for (size_t a = 0; a < na; ++a) {
            if (!alive[a]) continue;
            for (size_t j = fresh; j < nn; ++j) {
                const PgV3 d = attr[a] - nodes[j].p;
                const float d2 = pgDot(d, d);
                if (d2 < nearD[a]) nearD[a] = d2, nearI[a] = int(j);
            }
            if (nearD[a] < k2) alive[a] = 0;
        }
        fresh = nn;
        sum.assign(nn, PgV3{});
        cnt.assign(nn, 0);
        for (size_t a = 0; a < na; ++a)
            if (alive[a] && nearI[a] >= 0 && nearD[a] < i2) {
                const int j = nearI[a];
                sum[size_t(j)] = sum[size_t(j)] + pgNorm(attr[a] - nodes[size_t(j)].p);
                ++cnt[size_t(j)];
            }
        bool grew = false;
        for (size_t i = 0; i < nn; ++i) {
            if (!cnt[i]) continue;
            PgV3 d = pgNorm(sum[i]);
            const PgNode &n = nodes[i];
            if (n.parent >= 0) d = pgNorm(d * 0.7f + pgNorm(n.p - nodes[size_t(n.parent)].p) * 0.3f);
            d = pgNorm(d + bias + PgV3{r.range(-0.15f, 0.15f), r.range(-0.15f, 0.15f), r.range(-0.1f, 0.1f)});
            PgNode c;
            c.p = n.p + d * step;
            c.parent = int(i), c.depth = n.depth + 1;
            nodes.push_back(c);
            ++nodes[i].kids;
            grew = true;
        }
        if (!grew) break;
    }
    for (PgNode &n : nodes) n.tips = 0;
    for (size_t k = nodes.size(); k-- > 0;) {
        PgNode &n = nodes[k];
        if (!n.kids) n.tips += 1;
        if (n.parent >= 0) nodes[size_t(n.parent)].tips += n.tips;
    }
}

V2_GEN_INLINE VoxModel pgTreeFrom(uint32_t seed, const PgSlotSpec &spec, const PgSlot &sl, bool youngSlot);
// One tree: slot `slot` of kPgSlotSpecs, grown in its kPgSlots box.
inline VoxModel pgTree(uint32_t seed, int slot) {
    return pgTreeFrom(seed, kPgSlotSpecs[size_t(slot)], kPgSlots[size_t(slot)], pgBaseSlot(slot) < kPgYoungCount);
}
// ...or any spec in any box. THE BIRCH WOOD COMES THROUGH HERE TOO (user
// 2026-09-27: "rebuild the birch trees inside pgTree"): birchgen.h hands its
// archetypes to this same grower, and `broad` below is every place a paper
// birch or an aspen differs from a conifer -- the colours, the bark, a leaf
// spray where a needle tuft would be, the clumps, the crown's cap. Stems,
// whorls, limbs, twigs, clumps by space colonisation, the crown cap, the
// width promise and the ground rule are the pines' own code.
#if V2_GEN_DECL_ONLY
VoxModel pgTreeFrom(uint32_t seed, const PgSlotSpec &spec, const PgSlot &sl, bool youngSlot);   // defined in platform/gen.cpp -- see core/gensplit.h
#else
V2_GEN_INLINE VoxModel pgTreeFrom(uint32_t seed, const PgSlotSpec &spec, const PgSlot &sl, bool youngSlot) {
    const int kind = spec.kind, form = spec.form;
    const uint32_t tr = spec.tr;
    auto has = [tr](uint32_t b) { return (tr & b) != 0u; };
    const int hx = (sl.sx - 1) / 2, hy = (sl.sy - 1) / 2, H = sl.sz;
    const float age = sl.age;
    const bool young = youngSlot;
    // a stunted tree is OLD whatever its height: big plates, stubs, clumps
    const float old = std::max(age - 1.0f, (tr & kPgStunted) ? 0.7f : 0.0f);
    const float hm = float(H) * 0.1f;
    const float gr = std::max(1.0f, sl.grow);
    const float twoPi = 2.0f * kPgPi;
    PgRng r(seed);
    PgSp sp = pgSp(kind);
    // (the Rockies' spruces, firs and Douglas-fir grow on the fir's sprays; the limber pine as the whitebark)
    // (...and the Sierra's white fir, incense cedar and Douglas-fir on the same sprays, its juniper as the Utah one)
    // (...and the North Cascades' redcedar and silver fir on them too, their western hemlock the hemlocks' nodding sprays,
    //  their subalpine larch on the whitebark's upswept limbs -- 2026-11-27)
    const bool fir = kind == kPgRedFir || (pgIsRockies(kind) && kind != kPgLimber) || kind == kPgWhiteFir ||
                     kind == kPgIncenseCedar || kind == kPgDouglasFirW || kind == kPgWRedcedar || kind == kPgSilverFir,
               hem = kind == kPgHemlock || kind == kPgEHemlock || kind == kPgWHemlock;
    // THE DOUGLAS-FIRS' OWN SPRAY (user 2026-11-27 night: "improving the branch generation of the trees to match their real
    // life counterpart", with a coast Douglas-fir plate): still `fir` for the limbs, but not the true firs' flat comb --
    // see dfSpray
    // ...OFF the same night (user: "I dont like these new branches") -- kPgDfirBranches false: every dfir path below is
    // dead and the Douglas-firs grow exactly as before it (their pgSp numbers restored too)
    constexpr bool kPgDfirBranches = false;
    const bool dfir = kPgDfirBranches && (kind == kPgDouglasFirW || kind == kPgDougFir);
    // THE REDCEDAR'S HANGING SPRAYS (user 2026-11-27 night, "do all 5" -- #2, the species' own branching, shown first):
    // PG_CEDAR_SPRAY 0 until the user has seen it -- see cedarSpray
#ifndef PG_CEDAR_SPRAY
#define PG_CEDAR_SPRAY 1   // (ON since 2026-11-27 night, user: "turn on all 3")
#endif
    const bool cedarHang = PG_CEDAR_SPRAY && kind == kPgWRedcedar;
    const bool upPine = kind == kPgWhitebark || pgIsBasin(kind) || kind == kPgLimber || kind == kPgSierraJuniper || kind == kPgSequoia ||
                        kind == kPgSubLarch;
    const bool broad = kind == kPgBirch || kind == kPgQAspen;
    // THE OAK WOOD (oakgen.h): every place an oak or a hickory differs from a
    // pine or a birch is an `oak` branch. No line a pine or a birch reaches
    // draws from `r` differently for it, so those models are byte-identical.
    const bool oak = pgIsOak(kind);
    // open-grown: the savanna forms -- a short bole, a crown wider than tall
    const bool openOak = oak && (form == kPgDome || form == kPgUmbrella || form == kPgFull);

    // -- SIZE --------------------------------------------------------------------
    // Needles are needles at any height (a tuft is a tuft); whorl spacing grows
    // with the square root of height, as leader growth slows with age.
    const float s = float(H) / 265.0f;
    {
        const float gs = std::clamp(std::sqrt(s), 0.55f, 1.25f);
        sp.gapA *= gs, sp.gapB *= gs;
        sp.twigLen *= std::clamp(std::sqrt(s), 0.6f, 1.2f);
        // (a broadleaf's leaf spray keeps nearly its size on a small tree:
        // leaves are leaves, and a crown of specks reads as a bare one)
        const float ts = std::clamp(std::sqrt(s), (broad || oak) ? 0.85f : young ? 0.5f : 0.65f, 1.0f);
        sp.tuftLen *= ts;
        sp.tuftN = std::max(6, int(float(sp.tuftN) * ts));
        if (young) sp.deadChance *= 0.4f, sp.snagA = sp.snagA / 3, sp.snagB = std::max(sp.snagA, sp.snagB / 2);
    }
    if (has(kPgDroop) && hem) sp.twigUp -= 0.15f;
    if (has(kPgDroop) && broad) sp.twigUp -= 0.35f, sp.twigLen *= 1.3f;   // the weeping curtain

    // -- PALETTE: wood first, then foliage ------------------------------------
    PgPal pal;
    uint8_t cA = 0, cB = 0, cC = 0, cFis = 0, cDead = 0, cLimb = 0, cPale = 0, cChar = 0, cCone = 0, cCone2 = 0,
            cFleck = 0;
    switch (kind) {
        case kPgJeffrey:
            if (young) {
                // A young Jeffrey (a "blackjack") is dark grey-brown and finely
                // furrowed; the cinnamon plates come with age.
                cA = pal.add(kPgW1), cB = pal.add(kPgW0), cC = pal.add(kPgGrey), cFis = pal.add(kPgFissure);
                cDead = cC, cLimb = cB, cPale = cC, cChar = cFis, cCone = cA, cCone2 = cB, cFleck = cB;
            } else {
                cA = pal.add(kPgOrange), cB = pal.add(kPgRedBrown), cC = pal.add(kPgW3), cFis = pal.add(kPgFissure);
                cDead = pal.add(kPgGrey), cLimb = pal.add(kPgW0), cCone = cC, cCone2 = cB, cFleck = cB;
                cPale = has(kPgLightning) ? pal.add(kPgPaleBark) : cDead;
                cChar = has(kPgCatface) ? pal.add(kPgChar) : cFis;
            }
            break;
        case kPgLodgepole:
            cA = pal.add(kPgW2), cB = pal.add(kPgW1), cC = pal.add(kPgW3), cDead = pal.add(kPgGrey);
            cLimb = pal.add(kPgW0), cFleck = pal.add(kPgOrange);
            cFis = cLimb, cPale = cDead, cChar = cLimb, cCone = cC, cCone2 = cB;
            break;
        case kPgWhitePine:
            cA = pal.add(kPgW0), cB = pal.add(kPgGrey), cC = pal.add(kPgW1), cFis = pal.add(kPgFissure);
            cPale = pal.add(kPgPaleBark), cCone = pal.add(kPgW3);
            cDead = cB, cLimb = cA, cChar = cFis, cCone2 = cC, cFleck = cC;
            break;
        case kPgSugarPine:
            cA = pal.add(kPgSugarBark), cB = pal.add(kPgW1), cC = pal.add(kPgW0), cFis = pal.add(kPgFissure);
            cDead = pal.add(kPgGrey), cCone = pal.add(kPgW3), cCone2 = pal.add(kPgW2);
            cPale = has(kPgSpike) ? pal.add(kPgPaleBark) : cDead;
            cLimb = cC, cChar = cFis, cFleck = cB;
            break;
        case kPgWhitebark:
            cA = pal.add(kPgPaleBark), cB = pal.add(kPgChalk), cC = pal.add(kPgGrey), cLimb = pal.add(kPgW1);
            cCone = pal.add(kPgSugarBark);
            cFis = cC, cDead = cB, cPale = cB, cChar = cC, cCone2 = cCone, cFleck = cC;
            break;
        case kPgRedFir:
            cA = pal.add(kPgRedBrown), cB = pal.add(kPgW1), cC = pal.add(kPgW0), cFis = pal.add(kPgFissure);
            cDead = pal.add(kPgGrey), cPale = pal.add(kPgPaleBark), cCone = pal.add(kPgSugarBark);
            cLimb = cC, cChar = cFis, cCone2 = cCone, cFleck = cC;
            break;
        case kPgBirch:
        case kPgQAspen:
            // THE HAND-MADE BIRCHES' EIGHT COLOURS, EXACTLY -- the world's table
            // is full, and a tree that brings the same eight costs nothing.
            // Chalk and cream bark, the grey of dead wood, the black of the
            // lenticels, the eyes and an old foot. The limbs are pale, as a
            // birch's are; the fine twigs carry the cream.
            cA = pal.add(PgCol{244, 243, 238}), cB = pal.add(PgCol{223, 222, 214});
            cC = pal.add(PgCol{74, 74, 79}), cFis = pal.add(PgCol{43, 43, 47});
            cDead = cC, cLimb = cB, cPale = cA, cChar = cFis, cCone = cC, cCone2 = cFis, cFleck = cFis;
            break;
        // THE OAK WOOD'S BARKS, every colour one the pines or the birches
        // already put in the world's table (the palette is full): the
        // whitebark's pale bark and chalk, the birch's dark grey, the pine9
        // browns, the fissure dark, the hemlock's red-brown, the catface char
        // and the Jeffrey's cinnamon for a black oak's orange inner bark.
        // cA the plates, cB the second plate tone (the red oak's shiny
        // stripe), cC the third, cFis the furrows; twigs are grey.
        case kPgWhiteOak:   // light ash-grey, shallow fissures, scaly plates
            // NOT THE CHALK: (178,175,184) reads white in the sun and a white
            // oak stand read as a birch wood (2026-09-27 render). Ash-grey plates
            // with a brown cast, brown-black in the fissures.
            // (NOR THE WHITEBARK'S PALE as the main plate: the Smokies' deck render 2026-11-13 read every oak and tulip
            //  trunk white -- a mid ash-grey now)
            cA = pal.add(PgCol{124, 120, 114}), cB = pal.add(kPgW1), cC = pal.add(kPgGrey), cFis = pal.add(kPgFissure);
            cLimb = cC, cDead = cA;
            break;
        case kPgBurOak:     // CHESTNUT OAK: dark grey-brown, massive V-furrowed ridges
            cA = pal.add(kPgGrey), cB = pal.add(PgCol{108, 102, 96}), cC = pal.add(kPgW0), cFis = pal.add(kPgFissure);
            cLimb = cA, cDead = cB;
            break;
        case kPgRedOak:     // dark grey ridges with a pale shiny stripe down each: "ski tracks"
            cA = pal.add(kPgGrey), cB = pal.add(PgCol{122, 118, 114}), cC = pal.add(kPgHemBark), cFis = pal.add(kPgFissure);
            cLimb = cA, cDead = cB;
            break;
        case kPgBlackOak:   // near-black blocks, the orange inner bark in the furrows
            cA = pal.add(kPgChar), cB = pal.add(kPgGrey), cC = pal.add(kPgOrange), cFis = pal.add(kPgFissure);
            cLimb = cB, cDead = pal.add(kPgPaleBark);
            break;
        case kPgHickory:    // grey shaggy strips peeling away
            cA = pal.add(PgCol{112, 106, 100}), cB = pal.add(kPgGrey), cC = pal.add(kPgW1), cFis = pal.add(kPgFissure);
            cLimb = cB, cDead = pal.add(kPgChalk);
            break;
        case kPgHardwood:   // red maple / blackgum: grey furrowed plates
            cA = pal.add(kPgGrey), cB = pal.add(PgCol{104, 100, 96}), cC = pal.add(kPgW1), cFis = pal.add(kPgFissure);
            cLimb = cA, cDead = cB;
            break;
        case kPgTulip:      // light grey, interlacing furrows in a diamond net
            cA = pal.add(PgCol{116, 112, 104}), cB = pal.add(kPgGrey), cC = pal.add(kPgW1), cFis = pal.add(kPgFissure);
            cLimb = cB, cDead = cA;
            break;
        // THE TROPICS' BARKS (their own colour tables, World::privateOnly_)
        case kPgKukui:         // smooth grey-brown, faintly streaked
            cA = pal.add(PgCol{130, 120, 110}), cB = pal.add(PgCol{110, 100, 92}), cC = pal.add(PgCol{148, 138, 126});
            cFis = pal.add(PgCol{86, 76, 70});
            cLimb = cA, cDead = cC;
            break;
        case kPgHau:           // grey-brown, smooth on the many thin stems
            cA = pal.add(PgCol{112, 100, 88}), cB = pal.add(PgCol{92, 82, 74}), cC = pal.add(PgCol{130, 118, 104});
            cFis = pal.add(PgCol{66, 58, 52});
            cLimb = cA, cDead = cC;
            break;
        case kPgMonkeypod:     // dark, deeply furrowed, ferns and moss in the forks
            cA = pal.add(PgCol{88, 76, 66}), cB = pal.add(PgCol{70, 60, 54}), cC = pal.add(PgCol{106, 94, 82});
            cFis = pal.add(PgCol{48, 40, 36});
            cLimb = cA, cDead = cC;
            break;
        case kPgIronwood:      // rough, red-brown, flaking in long strips
            cA = pal.add(PgCol{106, 86, 72}), cB = pal.add(PgCol{86, 70, 60}), cC = pal.add(PgCol{126, 104, 88});
            cFis = pal.add(PgCol{60, 48, 42});
            cLimb = cA, cDead = cC;
            break;
        case kPgOhia:          // grey, shaggy, papery on the old
            cA = pal.add(PgCol{122, 112, 104}), cB = pal.add(PgCol{100, 90, 84}), cC = pal.add(PgCol{142, 130, 120});
            cFis = pal.add(PgCol{76, 66, 62});
            cLimb = cA, cDead = cC;
            break;
        case kPgPinyon:   // grey, breaking into small scaly red-brown plates; small round brown cones
            cA = pal.add(kPgGrey), cB = pal.add(kPgW1), cC = pal.add(kPgRedBrown), cFis = pal.add(kPgFissure);
            cDead = pal.add(kPgPaleBark), cCone = pal.add(kPgW3);
            cLimb = cA, cPale = cDead, cChar = cFis, cCone2 = cB, cFleck = cC;
            break;
        // THE ROCKIES' BARKS (FEIS): spruce thin, purplish-brown to russet, in loose scales; subalpine fir smooth grey,
        // resin-blistered; Douglas-fir thick, corky, red-brown, deep furrows; limber pine dark grey-brown blocks on an
        // old stem, the pale smooth grey above; blue spruce grey-brown scales
        case kPgEngSpruce:
            // (grey-brown scales with the purplish cast -- the sugar pine's purple-brown and the Jeffrey's red-brown
            //  read pink and orange in the sun, 2026-10-24 deck render)
            cA = pal.add(kPgGrey), cB = pal.add(kPgW1), cC = pal.add(kPgSugarBark), cFis = pal.add(kPgFissure);
            cDead = cA, cPale = pal.add(kPgPaleBark), cCone = pal.add(kPgW3);
            cLimb = pal.add(kPgW0), cChar = cFis, cCone2 = cB, cFleck = cC;
            break;
        case kPgSubFir:
            cA = pal.add(kPgGrey), cB = pal.add(kPgPaleBark), cC = pal.add(kPgW1), cFis = pal.add(kPgFissure);
            cDead = cB, cCone = pal.add(kPgSugarBark);
            cLimb = cA, cPale = cB, cChar = cFis, cCone2 = cCone, cFleck = cC;
            break;
        case kPgDougFir:
            cA = pal.add(kPgRedBrown), cB = pal.add(kPgW0), cC = pal.add(kPgW1), cFis = pal.add(kPgFissure);
            cDead = pal.add(kPgGrey), cCone = pal.add(kPgW3);
            cLimb = cB, cPale = cDead, cChar = cFis, cCone2 = cC, cFleck = cC;
            break;
        case kPgLimber:
            cA = pal.add(kPgW0), cB = pal.add(kPgGrey), cC = pal.add(kPgPaleBark), cFis = pal.add(kPgFissure);
            cDead = cC, cCone = pal.add(kPgW3);
            cLimb = cB, cPale = cC, cChar = cFis, cCone2 = cCone, cFleck = cB;
            break;
        case kPgBlueSpruce:
            cA = pal.add(kPgGrey), cB = pal.add(kPgW1), cC = pal.add(kPgPaleBark), cFis = pal.add(kPgFissure);
            cDead = cC, cCone = pal.add(kPgW3);
            cLimb = cB, cPale = cC, cChar = cFis, cCone2 = cCone, cFleck = cB;
            break;
        // THE SIERRA'S OWN BARKS (2026-10-25), every colour one the world's table holds (the palette is full):
        // white fir ash-grey furrowed ridges, the young smooth grey in the streaks; incense cedar cinnamon-red fibrous
        // ridges (the hemlock's purplish red-brown and the Jeffrey's red-brown); the west's Douglas-fir thick dark brown
        // corky ridges; ponderosa the yellow-orange plates in black fissures; Sierra juniper reddish-brown peeling strips
        case kPgWhiteFir:
            cA = pal.add(kPgGrey), cB = pal.add(kPgW1), cC = pal.add(kPgPaleBark), cFis = pal.add(kPgFissure);
            cDead = cA, cCone = pal.add(kPgW3);
            cLimb = cA, cPale = cC, cChar = cFis, cCone2 = cB, cFleck = cC;
            break;
        case kPgIncenseCedar:
            cA = pal.add(kPgRedBrown), cB = pal.add(kPgHemBark), cC = pal.add(kPgW1), cFis = pal.add(kPgFissure);
            cDead = pal.add(kPgGrey), cCone = pal.add(kPgW3);
            cLimb = cC, cPale = cDead, cChar = has(kPgCatface) ? pal.add(kPgChar) : cFis, cCone2 = cC, cFleck = cB;
            break;
        case kPgDouglasFirW:
            cA = pal.add(kPgW0), cB = pal.add(kPgRedBrown), cC = pal.add(kPgW1), cFis = pal.add(kPgFissure);
            cDead = pal.add(kPgGrey), cCone = pal.add(kPgW3);
            cLimb = cA, cPale = cDead, cChar = cFis, cCone2 = cC, cFleck = cB;
            break;
        case kPgPonderosa:
            cA = pal.add(kPgOrange), cB = pal.add(kPgW3), cC = pal.add(kPgRedBrown), cFis = pal.add(kPgFissure);
            cDead = pal.add(kPgGrey), cLimb = pal.add(kPgW0), cCone = pal.add(kPgW2), cCone2 = cC, cFleck = cC;
            cPale = cDead, cChar = has(kPgCatface) ? pal.add(kPgChar) : cFis;
            break;
        case kPgSierraJuniper:
            cA = pal.add(kPgRedBrown), cB = pal.add(kPgHemBark), cC = pal.add(kPgPaleBark), cFis = pal.add(kPgFissure);
            cDead = pal.add(kPgGrey), cCone = pal.add(kPgGlaucous);
            cLimb = cB, cPale = cC, cChar = cFis, cCone2 = cCone, cFleck = cC;
            break;
        // ...and its broadleaves': black oak dark grey plates; canyon live oak light grey scales; cottonwood grey,
        // deeply furrowed; white alder pale ash-grey, smooth, the chalk of its white lichens in the flecks
        case kPgCalBlackOak:
            cA = pal.add(kPgGrey), cB = pal.add(kPgChar), cC = pal.add(kPgW0), cFis = pal.add(kPgFissure);
            cLimb = cA, cDead = pal.add(kPgPaleBark);
            break;
        case kPgCanyonOak:
            cA = pal.add(kPgPaleBark), cB = pal.add(kPgGrey), cC = pal.add(kPgW1), cFis = pal.add(kPgFissure);
            cLimb = cA, cDead = cB;
            break;
        case kPgCottonwood:
            cA = pal.add(kPgGrey), cB = pal.add(kPgPaleBark), cC = pal.add(kPgW1), cFis = pal.add(kPgFissure);
            cLimb = cB, cDead = cB;
            break;
        case kPgWhiteAlder:
            cA = pal.add(kPgPaleBark), cB = pal.add(kPgGrey), cC = pal.add(kPgChalk), cFis = pal.add(kPgGrey);
            cLimb = cA, cDead = cB;
            break;
        // THE NORTH CASCADES' BARKS (2026-11-27, Silvics / FEIS): redcedar thin fibrous strips, cinnamon-red weathering
        // silver-grey; silver fir SMOOTH light silver-grey, chalky patches, resin blisters; western hemlock red-brown to dark
        // brown, scaly furrowed ridges; western larch thick cinnamon-red plates in dark furrows (the ponderosa's colours,
        // redder); subalpine larch thin grey-brown, furrowed; red alder smooth grey BLOTCHED WHITE with lichen
        case kPgWRedcedar:
            cA = pal.add(kPgRedBrown), cB = pal.add(kPgGrey), cC = pal.add(kPgHemBark), cFis = pal.add(kPgFissure);
            cDead = pal.add(kPgPaleBark), cCone = pal.add(kPgW3);
            cLimb = cC, cPale = cDead, cChar = cFis, cCone2 = cC, cFleck = cB;
            break;
        case kPgSilverFir:
            cA = pal.add(PgCol{150, 148, 140}), cB = pal.add(kPgGrey), cC = pal.add(kPgPaleBark), cFis = pal.add(PgCol{98, 94, 88});
            cDead = cB, cCone = pal.add(kPgSugarBark);
            cLimb = cB, cPale = cC, cChar = cFis, cCone2 = cCone, cFleck = cC;
            break;
        case kPgWHemlock:
            cA = pal.add(kPgHemBark), cB = pal.add(kPgRedBrown), cC = pal.add(kPgW1), cFis = pal.add(kPgFissure);
            cDead = pal.add(kPgGrey), cCone = pal.add(kPgW3);
            cLimb = cC, cPale = cDead, cChar = cFis, cCone2 = cC, cFleck = cB;
            break;
        case kPgWLarch:
            cA = pal.add(kPgRedBrown), cB = pal.add(kPgOrange), cC = pal.add(kPgW1), cFis = pal.add(kPgFissure);
            cDead = pal.add(kPgGrey), cLimb = pal.add(kPgW0), cCone = pal.add(kPgW3), cCone2 = cC, cFleck = cB;
            cPale = cDead, cChar = cFis;
            break;
        case kPgSubLarch:
            cA = pal.add(kPgGrey), cB = pal.add(kPgW1), cC = pal.add(kPgRedBrown), cFis = pal.add(kPgFissure);
            cDead = pal.add(kPgPaleBark), cCone = pal.add(kPgW3);
            cLimb = cB, cPale = cDead, cChar = cFis, cCone2 = cCone, cFleck = cC;
            break;
        case kPgRedAlder:
            cA = pal.add(PgCol{128, 128, 122}), cB = pal.add(PgCol{108, 108, 104}), cC = pal.add(PgCol{212, 210, 202});
            cFis = pal.add(PgCol{92, 92, 88});
            cLimb = cA, cDead = cB;
            break;
        // ...the madrone's smooth red-orange bark peeling to green-tan; the tanoak's smooth grey-brown
        case kPgMadrone:
            cA = pal.add(PgCol{164, 74, 42}), cB = pal.add(PgCol{186, 104, 60}), cC = pal.add(PgCol{150, 140, 96});
            cFis = pal.add(PgCol{112, 52, 34});
            cLimb = cA, cDead = pal.add(kPgGrey);
            break;
        case kPgTanoak:
            cA = pal.add(PgCol{98, 90, 84}), cB = pal.add(kPgGrey), cC = pal.add(PgCol{120, 110, 98}), cFis = pal.add(kPgFissure);
            cLimb = cA, cDead = cB;
            break;
        // ...the giant sequoia's soft fibrous cinnamon bark: rust-red ridges, a paler weathered orange, deep dark
        // furrows; a fire-scarred foot charred black
        case kPgSequoia:
            cA = pal.add(PgCol{150, 70, 42}), cB = pal.add(PgCol{176, 98, 60}), cC = pal.add(PgCol{126, 58, 38});
            cFis = pal.add(PgCol{78, 38, 26});
            cDead = pal.add(kPgGrey), cCone = pal.add(kPgW3);
            cLimb = cA, cPale = cB, cChar = has(kPgCatface) ? pal.add(kPgChar) : cFis, cCone2 = cC, cFleck = cB;
            break;
        // ...the coast redwood's: the same soft fibrous ridges, a duller RED-BROWN, weathering grey-brown, the furrows
        // dark; a fire scar's charcoal at the foot
        case kPgCoastRedwood:
            cA = pal.add(PgCol{124, 64, 46}), cB = pal.add(PgCol{146, 90, 66}), cC = pal.add(PgCol{108, 84, 70});
            cFis = pal.add(PgCol{62, 34, 26});
            cDead = pal.add(kPgGrey), cCone = pal.add(kPgW3);
            cLimb = cA, cPale = cC, cChar = has(kPgCatface) ? pal.add(kPgChar) : cFis, cCone2 = cC, cFleck = cB;
            break;
        // ...the coast live oak's smooth grey, darker in its furrows; the bay's thin grey-brown
        case kPgCoastLiveOak:
            cA = pal.add(kPgGrey), cB = pal.add(kPgPaleBark), cC = pal.add(kPgW1), cFis = pal.add(kPgFissure);
            cLimb = cA, cDead = cB;
            break;
        case kPgBayLaurel:
            cA = pal.add(PgCol{110, 98, 86}), cB = pal.add(kPgGrey), cC = pal.add(PgCol{128, 116, 100}), cFis = pal.add(kPgFissure);
            cLimb = cA, cDead = cB;
            break;
        // ...New York's: the plane's mottled cream, olive and grey-brown; the locust's dark grey-brown ridges; the pin
        // oak's smooth grey; the elm's dark grey interlacing ridges
        case kPgLondonPlane:
            cA = pal.add(PgCol{176, 168, 140}), cB = pal.add(PgCol{120, 118, 90}), cC = pal.add(PgCol{150, 132, 104});
            cFis = pal.add(PgCol{92, 84, 70});
            cLimb = cA, cDead = cB;
            break;
        case kPgHoneyLocust:
            cA = pal.add(PgCol{80, 70, 62}), cB = pal.add(PgCol{98, 86, 76}), cC = pal.add(PgCol{64, 56, 50});
            cFis = pal.add(PgCol{48, 42, 38});
            cLimb = cA, cDead = cB;
            break;
        case kPgPinOak:
            cA = pal.add(kPgGrey), cB = pal.add(kPgPaleBark), cC = pal.add(kPgW1), cFis = pal.add(kPgFissure);
            cLimb = cA, cDead = cB;
            break;
        case kPgAmElm:
            cA = pal.add(PgCol{96, 90, 84}), cB = pal.add(PgCol{120, 112, 104}), cC = pal.add(PgCol{80, 74, 70});
            cFis = pal.add(kPgFissure);
            cLimb = cA, cDead = cB;
            break;
        // ...the Smokies': the beech's smooth blue-grey (mid grey, not the chalk -- pale bark reads white in the sun); the
        // buckeye's grey-brown scaly plates; the yellow birch's bronze, its papery curls a lighter bronze
        case kPgBeech:
            cA = pal.add(PgCol{112, 112, 108}), cB = pal.add(PgCol{98, 100, 98}), cC = pal.add(PgCol{124, 122, 116});
            cFis = pal.add(PgCol{80, 80, 76});
            cLimb = cA, cDead = cB;
            break;
        case kPgBuckeye:
            cA = pal.add(PgCol{112, 102, 92}), cB = pal.add(PgCol{94, 86, 78}), cC = pal.add(PgCol{128, 118, 106});
            cFis = pal.add(PgCol{70, 62, 56});
            cLimb = cA, cDead = cC;
            break;
        // ...Yosemite's foothills: the gray pine's dark grey-brown furrowed bark; the blue oak's light grey checkered
        // scales (mid greys -- pale bark reads white in the sun); the interior live oak's smooth grey, darker furrows; the
        // buckeye's smooth silver-grey; the bigleaf maple's grey-brown ridges; the dogwood's thin smooth grey-brown
        case kPgGrayPine:
            cA = pal.add(PgCol{84, 76, 68}), cB = pal.add(PgCol{100, 92, 82}), cC = pal.add(PgCol{70, 62, 56});
            cFis = pal.add(kPgFissure);
            cDead = pal.add(kPgGrey), cLimb = cA, cCone = pal.add(kPgW2), cCone2 = cC, cFleck = cB;
            cPale = cDead, cChar = cFis;
            break;
        case kPgBlueOak:
            cA = pal.add(PgCol{132, 130, 122}), cB = pal.add(PgCol{116, 114, 108}), cC = pal.add(PgCol{146, 142, 132});
            cFis = pal.add(PgCol{84, 82, 78});
            cLimb = cA, cDead = cB;
            break;
        case kPgInteriorLiveOak:
            cA = pal.add(kPgGrey), cB = pal.add(PgCol{92, 88, 84}), cC = pal.add(kPgW1), cFis = pal.add(kPgFissure);
            cLimb = cA, cDead = cB;
            break;
        case kPgCalBuckeye:
            cA = pal.add(PgCol{150, 150, 144}), cB = pal.add(PgCol{134, 134, 128}), cC = pal.add(PgCol{164, 162, 154});
            cFis = pal.add(PgCol{104, 104, 100});
            cLimb = cA, cDead = cB;
            break;
        case kPgBigleafMaple:
            cA = pal.add(PgCol{108, 98, 86}), cB = pal.add(PgCol{90, 82, 72}), cC = pal.add(PgCol{96, 104, 70});   // (cC: the moss)
            cFis = pal.add(PgCol{66, 58, 50});
            cLimb = cA, cDead = cB;
            break;
        case kPgPacDogwood:
            cA = pal.add(PgCol{112, 104, 94}), cB = pal.add(PgCol{98, 90, 82}), cC = pal.add(PgCol{126, 118, 106});
            cFis = pal.add(PgCol{76, 70, 64});
            cLimb = cA, cDead = cB;
            break;
        case kPgYellowBirch:
            cA = pal.add(PgCol{156, 132, 94}), cB = pal.add(PgCol{134, 112, 80}), cC = pal.add(PgCol{176, 154, 114});
            cFis = pal.add(PgCol{92, 76, 58});
            cLimb = cB, cDead = cC;
            break;
        case kPgJuniper:  // grey-brown fibrous bark shredding in long strips, grey dead wood; the BERRIES blue-grey
            // (brown and grey, the pale only in streaks: the whitebark's pale bark and chalk as the plates read as a
            //  birch's white in the sun, 2026-10-23 deck render)
            cA = pal.add(kPgW1), cB = pal.add(kPgGrey), cC = pal.add(kPgPaleBark), cFis = pal.add(kPgFissure);
            cDead = cB, cCone = pal.add(kPgGlaucous);
            cLimb = cB, cPale = cDead, cChar = cFis, cCone2 = cCone, cFleck = cC;
            break;
        default:  // hemlock
            cA = pal.add(kPgHemBark), cB = pal.add(kPgW0), cFis = pal.add(kPgFissure), cDead = pal.add(kPgGrey);
            cCone = pal.add(kPgW1);
            cC = cDead, cLimb = cB, cPale = cDead, cChar = cFis, cCone2 = cCone, cFleck = cB;
            break;
    }
    // A SNAG'S SILVERED WOOD, where the bark has sloughed off (kPgDead): the
    // whitebark's pale bark and chalk, already in the world's table, so the full
    // palette pays nothing. Reused when this species already has the entry.
    const bool snag = has(kPgDead);
    auto addOnce = [&pal](PgCol k) -> uint8_t {
        for (size_t i = 0; i < pal.c.size(); ++i)
            if (pal.c[i][0] == k.r && pal.c[i][1] == k.g && pal.c[i][2] == k.b) return uint8_t(i + 1);
        return pal.add(k);
    };
    if (oak) {
        cPale = cDead, cCone = cA, cCone2 = cB, cFleck = cC;
        cChar = has(kPgCatface) ? addOnce(kPgChar) : cFis;   // a fire scar's charred hollow
    }
    const uint8_t cSilA = snag ? addOnce(kPgPaleBark) : cDead;
    const uint8_t cSilB = snag ? addOnce(kPgChalk) : cDead;
    const uint8_t firstLeaf = uint8_t(pal.c.size() + 1);
    std::vector<uint8_t> greens;
    switch (kind) {
        case kPgJeffrey: greens = {pal.add(kPgBG0), pal.add(kPgBG1), pal.add(kPgB4), pal.add(kPgB2)}; break;
        case kPgLodgepole: greens = {pal.add(kPgN0), pal.add(kPgN1), pal.add(kPgN2), pal.add(kPgN4)}; break;
        case kPgWhitePine: greens = {pal.add(kPgBG0), pal.add(kPgBG1), pal.add(kPgB0), pal.add(kPgGlaucous)}; break;
        case kPgSugarPine: greens = {pal.add(kPgBG0), pal.add(kPgBG1), pal.add(kPgB2), pal.add(kPgGlaucous)}; break;
        case kPgWhitebark: greens = {pal.add(kPgN1), pal.add(kPgB4), pal.add(kPgN4), pal.add(kPgB2)}; break;
        case kPgRedFir: greens = {pal.add(kPgBG0), pal.add(kPgBG1), pal.add(kPgB4), pal.add(kPgGlaucous)}; break;
        case kPgBirch:
        case kPgQAspen:   // the originals' four greens, dark to light
            greens = {pal.add(PgCol{82, 115, 47}), pal.add(PgCol{105, 143, 51}), pal.add(PgCol{107, 141, 77}),
                      pal.add(PgCol{134, 167, 89})};
            break;
        // THE OAK WOOD'S LEAVES, dark to light, all greens the pines or the
        // birches already mint: white and bur oak the bluer (the glaucous is
        // the white pine's), red oak glossier and brighter (the birch green),
        // black oak the deep shiny green, hickory's compound leaves the
        // yellow-green, the maples the birch set's four.
        case kPgWhiteOak: greens = {pal.add(kPgBG0), pal.add(kPgBG1), pal.add(kPgB4), pal.add(kPgGlaucous)}; break;
        // chestnut oak: the glossy yellow-green of a chestnut's leaf
        case kPgBurOak: greens = {pal.add(kPgBG0), pal.add(kPgB4), pal.add(PgCol{105, 143, 51}), pal.add(kPgB2)}; break;
        // tulip poplar: the brightest canopy on the mountain, yellow-green
        case kPgTulip:
            greens = {pal.add(kPgB4), pal.add(PgCol{134, 167, 89}), pal.add(PgCol{105, 143, 51}), pal.add(kPgB2)};
            break;
        case kPgRedOak:
            greens = {pal.add(kPgBG0), pal.add(kPgB4), pal.add(PgCol{105, 143, 51}), pal.add(kPgB2)};
            break;
        case kPgBlackOak: greens = {pal.add(kPgBG0), pal.add(kPgBG1), pal.add(kPgB4), pal.add(kPgB2)}; break;
        case kPgHickory:
            greens = {pal.add(kPgB4), pal.add(kPgN4), pal.add(PgCol{105, 143, 51}), pal.add(kPgB2)};
            break;
        case kPgHardwood:
            greens = {pal.add(kPgB4), pal.add(PgCol{105, 143, 51}), pal.add(kPgB2), pal.add(PgCol{134, 167, 89})};
            break;
        // the tropics', dark to light
        case kPgKukui:         // the candlenut's pale, silvery, floury green -- it marks every gulch
            greens = {pal.add(PgCol{104, 134, 92}), pal.add(PgCol{124, 152, 106}), pal.add(PgCol{144, 170, 122}), pal.add(PgCol{166, 186, 140})};
            break;
        case kPgHau:           // glossy dark hearts
            greens = {pal.add(PgCol{38, 80, 34}), pal.add(PgCol{50, 96, 40}), pal.add(PgCol{68, 114, 48}), pal.add(PgCol{90, 132, 58})};
            break;
        case kPgMonkeypod:     // fine bipinnate leaves, a deep even green
            greens = {pal.add(PgCol{46, 86, 36}), pal.add(PgCol{60, 102, 42}), pal.add(PgCol{78, 118, 50}), pal.add(PgCol{98, 134, 60})};
            break;
        case kPgIronwood:      // dull grey-green, drooping
            greens = {pal.add(PgCol{60, 82, 56}), pal.add(PgCol{72, 94, 64}), pal.add(PgCol{86, 106, 74}), pal.add(PgCol{100, 118, 86})};
            break;
        case kPgOhia:          // small grey-green leaves, the new growth red-tinged
            greens = {pal.add(PgCol{72, 98, 64}), pal.add(PgCol{86, 112, 74}), pal.add(PgCol{102, 126, 86}), pal.add(PgCol{118, 138, 98})};
            break;
        // pinyon: dark grey-green to the bluish (the single needles are glaucous); juniper: the scale leaves' dull
        // olive, dark to yellow-green (its berries took the glaucous; the lodgepole's bright greens read as a broadleaf)
        case kPgPinyon: greens = {pal.add(kPgBG0), pal.add(kPgBG1), pal.add(kPgGlaucous)}; break;
        case kPgJuniper: greens = {pal.add(kPgBG0), pal.add(kPgBG1), pal.add(kPgN1)}; break;
        // the Rockies: spruce deep blue-green, subalpine fir dark blue-green (silvery beneath), Douglas-fir blue-green,
        // limber pine dark green (whitebark's), blue spruce the silver-blue
        case kPgEngSpruce: greens = {pal.add(kPgBG0), pal.add(kPgBG1), pal.add(kPgGlaucous)}; break;
        case kPgSubFir: greens = {pal.add(kPgBG0), pal.add(kPgBG0), pal.add(kPgBG1), pal.add(kPgGlaucous)}; break;
        case kPgDougFir: greens = {pal.add(kPgBG0), pal.add(kPgBG1), pal.add(kPgB4), pal.add(kPgGlaucous)}; break;
        case kPgLimber: greens = {pal.add(kPgN1), pal.add(kPgBG0), pal.add(kPgB4), pal.add(kPgBG1)}; break;
        case kPgBlueSpruce: greens = {pal.add(kPgBG1), pal.add(kPgGlaucous), pal.add(kPgGlaucous)}; break;
        // the Sierra's own (2026-10-25): white fir silvery blue-green; incense cedar bright yellow-green sprays; the
        // west's Douglas-fir dark yellow-green; ponderosa YELLOW-green (the Jeffrey's are blue-green); Sierra juniper
        // grey-green; black oak bright yellow-green; canyon live oak dark leathery green, the golden-grey undersides in
        // the light; cottonwood dark green, the silvery undersides; alder dark green (the chinquapin's and the huckleberry
        // oak's greens are the shrubs', already in the table)
        case kPgWhiteFir: greens = {pal.add(kPgBG1), pal.add(kPgGlaucous), pal.add(kPgB0), pal.add(kPgGlaucous)}; break;
        case kPgIncenseCedar: greens = {pal.add(kPgN1), pal.add(kPgB4), pal.add(kPgN2), pal.add(PgCol{105, 143, 51})}; break;
        case kPgDouglasFirW: greens = {pal.add(kPgN0), pal.add(kPgBG1), pal.add(kPgN1), pal.add(kPgB4)}; break;
        case kPgPonderosa: greens = {pal.add(kPgN0), pal.add(kPgN1), pal.add(kPgN2), pal.add(kPgN4)}; break;
        case kPgSierraJuniper: greens = {pal.add(kPgBG0), pal.add(kPgBG1), pal.add(kPgGlaucous)}; break;
        case kPgCalBlackOak:
            greens = {pal.add(kPgB4), pal.add(PgCol{105, 143, 51}), pal.add(kPgB2), pal.add(PgCol{134, 167, 89})};
            break;
        case kPgCanyonOak:
            greens = {pal.add(PgCol{52, 72, 30}), pal.add(PgCol{66, 88, 36}), pal.add(PgCol{72, 88, 64}), pal.add(PgCol{90, 106, 80})};
            break;
        case kPgCottonwood:
            greens = {pal.add(PgCol{52, 72, 30}), pal.add(kPgB4), pal.add(PgCol{105, 143, 51}), pal.add(PgCol{120, 152, 136})};
            break;
        case kPgWhiteAlder:
            greens = {pal.add(PgCol{52, 72, 30}), pal.add(PgCol{66, 88, 36}), pal.add(kPgB4), pal.add(PgCol{105, 143, 51})};
            break;
        case kPgMadrone:   // glossy dark green, a lighter sheen
            greens = {pal.add(PgCol{44, 74, 30}), pal.add(PgCol{58, 92, 38}), pal.add(PgCol{76, 108, 46}), pal.add(PgCol{96, 124, 60})};
            break;
        case kPgTanoak:    // dark green, the rusty-grey of the leaves' undersides
            greens = {pal.add(PgCol{50, 70, 36}), pal.add(PgCol{64, 84, 44}), pal.add(PgCol{84, 96, 66}), pal.add(PgCol{108, 104, 78})};
            break;
        case kPgSequoia:   // blue-green scale leaves, a greyer sheen in the light
            greens = {pal.add(PgCol{46, 74, 50}), pal.add(PgCol{60, 90, 62}), pal.add(PgCol{78, 106, 78}), pal.add(PgCol{98, 122, 98})};
            break;
        case kPgCoastRedwood:   // dark yellow-green flat sprays, the paler grey-green of the sprays' tops in the fog light
            greens = {pal.add(PgCol{38, 60, 30}), pal.add(PgCol{50, 76, 36}), pal.add(PgCol{66, 92, 46}), pal.add(PgCol{92, 112, 76})};
            break;
        case kPgCoastLiveOak:   // glossy dark green, the sheen of the convex leaves
            greens = {pal.add(PgCol{40, 64, 28}), pal.add(PgCol{52, 78, 34}), pal.add(PgCol{66, 92, 42}), pal.add(PgCol{84, 104, 58})};
            break;
        case kPgBayLaurel:      // deep yellow-green
            greens = {pal.add(PgCol{58, 80, 34}), pal.add(PgCol{74, 98, 42}), pal.add(PgCol{92, 114, 54}), pal.add(PgCol{112, 130, 72})};
            break;
        case kPgLondonPlane:    // medium green, big leaves
            greens = {pal.add(PgCol{62, 96, 40}), pal.add(PgCol{76, 112, 48}), pal.add(PgCol{94, 128, 58}), pal.add(PgCol{110, 140, 70})};
            break;
        case kPgHoneyLocust:    // fine yellow-green leaflets
            greens = {pal.add(PgCol{96, 128, 46}), pal.add(PgCol{112, 142, 56}), pal.add(PgCol{128, 156, 68}), pal.add(PgCol{84, 116, 42})};
            break;
        case kPgPinOak:         // glossy dark green
            greens = {pal.add(PgCol{42, 78, 34}), pal.add(PgCol{54, 94, 40}), pal.add(PgCol{68, 108, 48}), pal.add(PgCol{82, 120, 58})};
            break;
        case kPgAmElm:          // dark green
            greens = {pal.add(PgCol{48, 80, 32}), pal.add(PgCol{60, 96, 40}), pal.add(PgCol{74, 110, 48}), pal.add(PgCol{90, 122, 60})};
            break;
        case kPgBeech:          // dark blue-green, glossy
            greens = {pal.add(PgCol{44, 78, 40}), pal.add(PgCol{58, 94, 48}), pal.add(PgCol{74, 108, 58}), pal.add(PgCol{92, 122, 72})};
            break;
        case kPgBuckeye:        // big palmate leaves, a bright yellow-green
            greens = {pal.add(PgCol{84, 120, 44}), pal.add(PgCol{100, 136, 52}), pal.add(PgCol{118, 150, 64}), pal.add(PgCol{138, 164, 80})};
            break;
        case kPgYellowBirch:    // medium green, finely toothed
            greens = {pal.add(PgCol{64, 100, 42}), pal.add(PgCol{80, 116, 50}), pal.add(PgCol{98, 130, 60}), pal.add(PgCol{116, 144, 74})};
            break;
        case kPgEHemlock:       // dark green sprays, silvered from below
            greens = {pal.add(PgCol{30, 56, 34}), pal.add(PgCol{40, 70, 42}), pal.add(PgCol{54, 84, 52}), pal.add(PgCol{80, 102, 76})};
            break;
        case kPgGrayPine:       // long GREY-GREEN needles -- the dusty sage of the foothills, not a pine's green
            greens = {pal.add(PgCol{86, 104, 82}), pal.add(PgCol{102, 118, 94}), pal.add(PgCol{118, 132, 108}), pal.add(PgCol{134, 146, 124})};
            break;
        case kPgBlueOak:        // small BLUE-green leaves
            greens = {pal.add(PgCol{70, 96, 76}), pal.add(PgCol{84, 110, 88}), pal.add(PgCol{100, 124, 102}), pal.add(PgCol{116, 136, 114})};
            break;
        case kPgInteriorLiveOak:   // flat glossy dark green
            greens = {pal.add(PgCol{36, 62, 28}), pal.add(PgCol{48, 76, 34}), pal.add(PgCol{62, 90, 42}), pal.add(PgCol{80, 104, 56})};
            break;
        case kPgCalBuckeye:     // bright palmate green
            greens = {pal.add(PgCol{80, 118, 44}), pal.add(PgCol{96, 134, 52}), pal.add(PgCol{114, 148, 62}), pal.add(PgCol{132, 160, 78})};
            break;
        case kPgBigleafMaple:   // big bright green leaves
            greens = {pal.add(PgCol{72, 112, 40}), pal.add(PgCol{88, 128, 48}), pal.add(PgCol{106, 142, 58}), pal.add(PgCol{124, 156, 72})};
            break;
        case kPgPacDogwood:     // medium green oval leaves
            greens = {pal.add(PgCol{56, 92, 40}), pal.add(PgCol{70, 106, 48}), pal.add(PgCol{86, 120, 58}), pal.add(PgCol{102, 132, 70})};
            break;
        // the North Cascades' (2026-11-27): redcedar glossy YELLOW-green lacy sprays; silver fir dark glossy green, the
        // silver-white undersides in the light; western hemlock dark yellowish-green; western larch the soft LIGHT green of
        // summer's needles; subalpine larch soft blue-green; red alder dark green
        case kPgWRedcedar:
            greens = {pal.add(PgCol{52, 86, 34}), pal.add(PgCol{70, 106, 40}), pal.add(PgCol{90, 124, 50}), pal.add(PgCol{112, 140, 64})};
            break;
        case kPgSilverFir:
            greens = {pal.add(PgCol{28, 54, 36}), pal.add(PgCol{38, 66, 44}), pal.add(PgCol{50, 80, 56}), pal.add(PgCol{120, 140, 132})};
            break;
        case kPgWHemlock:
            greens = {pal.add(PgCol{38, 64, 30}), pal.add(PgCol{50, 78, 36}), pal.add(PgCol{64, 92, 44}), pal.add(PgCol{84, 108, 60})};
            break;
        case kPgWLarch:
            greens = {pal.add(PgCol{92, 130, 56}), pal.add(PgCol{108, 146, 64}), pal.add(PgCol{124, 160, 74}), pal.add(PgCol{142, 174, 88})};
            break;
        case kPgSubLarch:
            greens = {pal.add(PgCol{96, 132, 100}), pal.add(PgCol{112, 148, 112}), pal.add(PgCol{128, 162, 122}), pal.add(PgCol{146, 176, 136})};
            break;
        case kPgRedAlder:
            greens = {pal.add(PgCol{44, 78, 32}), pal.add(PgCol{56, 94, 38}), pal.add(PgCol{72, 108, 48}), pal.add(PgCol{88, 122, 60})};
            break;
        default: greens = {pal.add(kPgBG0), pal.add(kPgBG1), pal.add(kPgGlaucous), pal.add(kPgB2)}; break;
    }
    // THE AIR'S COLOURS (user 2026-11-27 night, "do all 5" -- #4; tools/species_colour.py): NAIP 2023 over 200k sunlit
    // crowns in one-species stands, each against its own tile's conifer mean, has the North Cascades' conifers within a few
    // per cent of each other -- western hemlock the bluest (B/G 0.83, the firs 0.69-0.75), silver fir the darkest of the
    // big three, the redcedar the greenest-yellow (G/R 1.23) -- where the models' foliage ran far apart (redcedar ~40%
    // brighter than the rest, the west-side Douglas-fir near no blue at all, B/G 0.22). Each species' green ramp scaled by
    // (the forest's model mean x its NAIP ratio) / its own model mean, channel by channel -- the ramp's shading kept.
    // PG_NAIP_TINT 0 until the user has seen it (a look change: shown first, user 2026-11-27).
#ifndef PG_NAIP_TINT
#define PG_NAIP_TINT 1   // (ON since 2026-11-27 night, user: "turn on all 3")
#endif
    // (each ramp entry keeps its LIGHTNESS against the species' old mean and takes the target's hue -- three quarters; a
    //  quarter of its own hue kept for the ramp's play. A plain channel scale blew the Douglas-fir's one blue-green entry
    //  to bright blue.) T: the target mean, C: the models' measured mean (the probe, 2026-11-27 night)
    if (PG_NAIP_TINT) {
        float T[3] = {0, 0, 0}, C[3] = {0, 0, 0};
        auto set = [&](float t0, float t1, float t2, float c0, float c1, float c2) {
            T[0] = t0, T[1] = t1, T[2] = t2, C[0] = c0, C[1] = c1, C[2] = c2;
        };
        switch (kind) {
            case kPgSilverFir: set(99, 156, 90, 88, 141, 103); break;
            case kPgSubFir: set(103, 160, 90, 102, 166, 125); break;
            case kPgHemlock: set(103, 159, 87, 114, 180, 134); break;
            case kPgWHemlock: set(102, 162, 101, 94, 148, 69); break;
            case kPgDouglasFirW: set(101, 162, 97, 127, 182, 40); break;
            case kPgWRedcedar: set(98, 165, 96, 142, 209, 84); break;
            default: break;
        }
        if (T[1] > 0.0f) {
            auto lum = [](float r0, float g0, float b0) { return 0.3f * r0 + 0.59f * g0 + 0.11f * b0; };
            const float lC = lum(C[0], C[1], C[2]), lT = lum(T[0], T[1], T[2]);
            for (const uint8_t gi : greens) {
                std::array<uint8_t, 3> &c = pal.c[size_t(gi) - 1];
                const float k = lum(float(c[0]), float(c[1]), float(c[2])) / lC;   // its lightness against the old mean
                for (int ch = 0; ch < 3; ++ch) {
                    const float own = float(c[size_t(ch)]) * lT / lC, tgt = T[ch] * k;
                    c[size_t(ch)] = uint8_t(std::clamp(std::lround(0.25f * own + 0.75f * tgt), 0L, 255L));
                }
            }
        }
    }
    const bool lichen = has(kPgLichen);
    const uint8_t cLichen = lichen ? pal.add(kPgWolfLichen) : 0;
    const int nG = int(greens.size());
    const float shade = r.range(-0.08f, 0.08f);   // one tree a touch darker or lighter than the next
    auto green = [&](float b) { return greens[size_t(std::clamp(int((b + shade) * float(nG)), 0, nG - 1))]; };

    PgGrid g(hx, hy, H);
    g.firstLeaf = firstLeaf;

    // -- THE STEMS -------------------------------------------------------------
    const float halfMin = float(std::min(hx, hy));
    const float leaderLen = hem ? r.range(0.035f, 0.05f) * float(H) + 3.0f
                                : r.range(2.0f, 3.5f) * std::clamp(std::sqrt(s), 0.8f, 1.4f);
    // A flag, a lean, a one-sided crown, a pistol butt: all laid along x, the
    // long side of the box.
    const float leeAz = ((r.next() & 1u) ? 0.0f : kPgPi) + r.range(-0.25f, 0.25f);
    const PgV3 leeDir{std::cos(leeAz), std::sin(leeAz), 0.0f};
    float r0 = sp.rPerM * hm * r.range(0.9f, 1.1f) * (young ? 0.75f : 1.0f + 0.12f * old);
    // A BROADLEAF'S TRUNK IS THE MEASURED ONE: the DBH for its height, as a
    // radius at breast height (boleR's taper and flare undone so z = 13 reads
    // it). A 20 m birch is 40 cm through, a 10 m one 10 cm.
    if (broad)
        r0 = 5.0f * gr * pgDbhM(kind, hm / gr) / std::pow(std::max(0.2f, 1.0f - 13.0f / float(H)), 0.85f) *
             r.range(0.92f, 1.08f) * (1.0f + 0.1f * old);
    // AN OAK'S TRUNK IS THE MEASURED ONE TOO -- the FVS Lake States height-
    // diameter fit -- and an adult's `age` is how much STOUTER than the fit
    // it is: 1 for a forest tree, 2-3 for a savanna veteran whose DBH oakgen
    // gives (a 20 m open-grown bur oak is a metre through, a forest one 45 cm).
    if (oak)
        r0 = 5.0f * gr * pgDbhM(kind, hm / gr) / std::pow(std::max(0.2f, 1.0f - 13.0f / float(H)), 0.85f) *
             r.range(0.94f, 1.06f) * (young ? 1.0f : std::clamp(age, 1.0f, 3.5f));
    if (form == kPgHigh && !oak) r0 *= 0.72f;   // (an oak's fit is already a stand tree's)
    // THE STUNTED VETERAN: centuries of growth rings on a 10 m tree -- a
    // bole as thick as a 30 m tree's, short internodes, gnarled limbs.
    if (has(kPgStunted)) r0 *= 1.9f;
    if (has(kPgMulti)) r0 *= 0.55f;
    else if (has(kPgTwin)) r0 *= 0.72f;
    r0 = std::max(1.0f, r0);
    const float wa = r.range(0.4f, 1.6f) * (has(kPgTwist) ? 2.4f : 1.0f);
    const float wf1 = r.range(0.015f, 0.03f) * (has(kPgTwist) ? 2.0f : 1.0f), wf2 = r.range(0.012f, 0.025f);
    const float wp1 = r.range(0.0f, twoPi), wp2 = r.range(0.0f, twoPi);
    auto wobble = [=](float z) {
        const float fade = std::min(1.0f, z / 30.0f);  // the foot stays on the centre
        return PgV3{wa * fade * (std::sin(z * wf1 + wp1) - std::sin(wp1)),
                    wa * fade * (std::sin(z * wf2 + wp2) - std::sin(wp2)), 0.0f};
    };
    auto bend = [](float t) { t = std::clamp(t, 0.0f, 1.0f); return 1.0f - (1.0f - t) * (1.0f - t); };
    // THE PISTOL GRIP: snow creep on a slope bends a young stem downhill, and
    // the tree turns back up -- so the butt sweeps sideways and the stem above
    // it stands vertical. The foot stays on the box centre; the box holds the
    // offset. Slope at the foot <= 0.8 (a z-slice stays one ellipse).
    const float halfLee = std::fabs(leeDir.x) > 0.7f ? float(hx) : float(hy);
    const float pistolZ0 = float(H) * r.range(0.09f, 0.15f);
    // A FIR'S J-BUTT is the snowpack's: it bends the stem as deep as the
    // snow lies, 1.8-2.8 m, whatever the tree's height.
    const float pistolZ = fir ? std::max(pistolZ0, 18.0f + 10.0f * pgHashF(pgHash(seed ^ 0x5a0bu))) : pistolZ0;
    const float pistolD = has(kPgPistol) ? std::min(0.38f * pistolZ, (fir ? 0.3f : 0.2f) * halfLee) : 0.0f;
    const float leanD = has(kPgLean) ? halfLee * (has(kPgFlag) ? r.range(0.3f, 0.42f) : r.range(0.2f, 0.32f)) : 0.0f;
    float zTop = float(H - 1) - leaderLen;
    auto mainOff = [=](float z) {
        PgV3 p = wobble(z);
        p = p + leeDir * (pistolD * bend(z / pistolZ));
        p = p + leeDir * (leanD * std::pow(std::clamp(z / zTop, 0.0f, 1.0f), 1.4f));
        return p;
    };
    auto boleR = [](float z, float zt, float rr) {
        const float t = std::clamp(z / zt, 0.0f, 1.0f);
        return 0.3f + (rr - 0.3f) * std::pow(1.0f - t, 0.85f) + rr * 0.4f * std::exp(-z / (rr * 1.3f));
    };
    std::vector<PgAxis> ax;
    auto mk = [&](int z0, int z1, auto &&off, auto &&rad) {
        PgAxis a;
        a.z0 = z0, a.z1 = std::max(z0, z1);
        for (int z = a.z0; z <= a.z1; ++z) {
            PgV3 p = off(float(z));
            p.z = float(z);
            a.c.push_back(p);
            a.r.push_back(std::max(0.3f, rad(float(z))));
        }
        return a;
    };

    // crown base, before the stems: a candelabra's leaders take off above it
    float baseF = r.range(sp.baseA, sp.baseB);
    switch (form) {
        case kPgHigh: baseF = r.range(0.7f, 0.78f); break;
        case kPgFull: baseF = r.range(0.02f, 0.07f); break;
        case kPgDome: baseF = r.range(0.12f, 0.28f); break;
        case kPgColumn: baseF = r.range(0.08f, 0.18f); break;
        case kPgUmbrella: baseF = r.range(0.45f, 0.52f); break;
        case kPgSparse: baseF = r.range(0.42f, 0.52f); break;
        default: break;
    }
    // A BROADLEAF'S CROWN STARTS WHERE THE MEASURED RATIO PUTS IT: the species
    // band (pgSp: stand-grown crown ratio birch 0.44, aspen 0.39), lower only
    // for the open-grown forms. The conifer overrides above are a fir's column
    // and a doghair lodgepole's, not these.
    if (broad) {
        switch (form) {
            case kPgFull: baseF = r.range(0.08f, 0.16f); break;
            case kPgDome: baseF = r.range(0.22f, 0.32f); break;
            case kPgHigh: baseF = r.range(0.66f, 0.75f); break;
            case kPgSpire: baseF = r.range(0.06f, 0.14f); break;
            case kPgSparse: baseF = r.range(sp.baseA, sp.baseB) + 0.04f; break;
            default: baseF = r.range(sp.baseA, sp.baseB); break;
        }
    }
    // AN OAK'S CROWN BASE is the fork: where the bole divides into its
    // scaffold limbs. A stand tree's is the measured crown ratio (pgSp); an
    // open-grown oak forks low, 1.5-4 m up -- the savanna oak's short
    // massive bole -- and a suppressed one high.
    if (oak) {
        switch (form) {
            case kPgFull: baseF = r.range(0.07f, 0.12f); break;
            case kPgDome: baseF = r.range(0.12f, 0.19f); break;
            case kPgUmbrella: baseF = r.range(0.1f, 0.16f); break;
            case kPgHigh: baseF = r.range(0.6f, 0.7f); break;
            case kPgSpire: baseF = r.range(0.08f, 0.18f); break;
            case kPgSparse: baseF = r.range(0.3f, 0.4f); break;
            default: baseF = r.range(sp.baseA, sp.baseB); break;
        }
    }
    if (young && form != kPgHigh) baseF *= std::clamp(age * 0.9f, 0.15f, 0.8f);
    if (has(kPgGappy) && !young) baseF += 0.05f;
    if (has(kPgFlag)) baseF = std::min(baseF, r.range(0.14f, 0.28f));
    float crownBaseV = std::max(7.0f, float(H) * baseF);
    // THE TROPICS' LIMBS GO OVER YOUR HEAD (user 2026-10-02: "its very hard to
    // traverse through dense forest in the tropics ... maybe make the canopies
    // higher?"). Grown as oaks, they forked and limbed from 0.7-2 m up -- chest
    // height, and the lidar puts a tree every few metres. Now the first limbs are
    // at 2.6 m or more (a shrub's at 60% of it, so it keeps a crown): a rain
    // forest's trees run up clear boles toward the light. NOT THE HAU, the shore
    // and stream thicket, which is meant to be tangled and grows nowhere else.
    // V2_TROPICS_LOW_LIMBS=1: the old low limbs, for an A/B.
    static const bool lowLimbs = std::getenv("V2_TROPICS_LOW_LIMBS") != nullptr;
    if (pgIsTropics(kind) && kind != kPgHau && !lowLimbs)
        crownBaseV = std::max(crownBaseV, std::min(26.0f, float(H) * 0.6f));
    // ...AND THE NORTH CASCADES' TOO (user 2026-11-27: "the trees are so dense I cant really move through the forest" ->
    // "implement all 4"): on foot the player is walled by a tree's WOOD (needles pass), and the Cascades kinds limbed from
    // 0.7 m (kPgFull 2-7% of H, redcedar 5-14%, hemlock 12-25%) -- chest-high limbs every ~10 m. A mature conifer in a closed
    // stand self-prunes: its live crown starts 30-60% up the bole. An ADULT's crown now starts at 30% of its height, never
    // under 3 m, never over 15 m; the young (the understory, limbs to the ground in the shade) keep theirs.
    // V2_PNW_LOW_LIMBS=1: the old low limbs, for an A/B.
    static const bool pnwLowLimbs = std::getenv("V2_PNW_LOW_LIMBS") != nullptr;
    // (the Cascades' OWN kinds only: pgTree knows no map, and the borrowed ones -- Douglas-fir, ponderosa... -- grow on the
    //  Sierra maps too; the west slope's Douglas-fir already starts its crown 18-32% up)
    if (pgIsPnw(kind) && !young && !pnwLowLimbs)
        crownBaseV = std::max(crownBaseV, std::clamp(float(H) * 0.30f, 30.0f, 150.0f));
    // ...AND A DOUGLAS-FIR'S CROWN STARTS HIGH ON AN OLD TREE (2026-11-27 night; USFS Silvics: old trees "typically have a
    // narrow, cylindric crown beginning 65 to 130 feet above a branch-free bole"): 28% of a 30 m tree, rising to 55% of a
    // 70 m one -- the giants were limbed to 10% of their height
    if (dfir && !young && form != kPgHigh)
        crownBaseV = std::max(crownBaseV, float(H) * (0.28f + 0.27f * std::clamp((float(H) - 300.0f) / 400.0f, 0.0f, 1.0f)));
    const float crownBase = crownBaseV;

    if (has(kPgMulti)) {
        // THE WHITEBARK CLUMP: several stems from one root crown -- often
        // several trees from one Clark's nutcracker cache -- splaying early
        // and then growing up, one of them perhaps a silver snag.
        const int n = r.irange(3, 5);
        const float phi0 = r.range(0.0f, twoPi);
        for (int k = 0; k < n; ++k) {
            // a flagged clump's stems are laid over toward the lee: krummholz
            const float phi = has(kPgFlag) ? leeAz + (float(k) / float(std::max(1, n - 1)) - 0.5f) * 2.0f + r.range(-0.2f, 0.2f)
                                           : phi0 + twoPi * float(k) / float(n) + r.range(-0.25f, 0.25f);
            const PgV3 dir{std::cos(phi), std::sin(phi), 0.0f};
            const float foot = r0 * 0.9f;
            const float spread = has(kPgFlag) ? halfLee * r.range(0.35f, 0.55f) : halfMin * r.range(0.22f, 0.4f);
            const float zs = float(H) * r.range(0.35f, 0.55f);
            const bool deadStem = has(kPgDeadStem) && k == n - 1;
            const float top = k == 0 ? zTop : float(H) * (deadStem ? r.range(0.45f, 0.7f) : r.range(0.62f, 0.92f));
            const float rr = r0 * (k == 0 ? 1.0f : r.range(0.7f, 0.95f));
            const float wph = r.range(0.0f, twoPi);
            PgAxis a = mk(
                0, int(top),
                [&](float z) {
                    return dir * (foot + spread * bend(z / zs)) +
                           PgV3{std::sin(z * 0.05f + wph), std::cos(z * 0.043f + wph), 0.0f} *
                               (std::min(1.0f, z / 20.0f) * 1.2f);
                },
                [&](float z) { return boleR(z, top, rr); });
            a.bole = true, a.dead = deadStem;
            a.cLo = crownBase * r.range(0.8f, 1.3f), a.cHi = top - 1.0f;
            a.rx = has(kPgFlag) ? float(hx) - 1.0f : halfMin * 0.62f;
            a.ry = has(kPgFlag) ? float(hy) - 1.0f : halfMin * 0.62f;
            a.awayAz = phi, a.away = 0.55f;
            ax.push_back(std::move(a));
        }
    } else if (has(kPgTwin)) {
        // TWO STEMS FROM ONE ROOT: they part in the lowest third and then
        // stand up side by side, the smaller a little shorter.
        const float phi = leeAz + 1.5708f + r.range(-0.3f, 0.3f);
        for (int k = 0; k < 2; ++k) {
            const PgV3 dir = PgV3{std::cos(phi), std::sin(phi), 0.0f} * (k ? -1.0f : 1.0f);
            const float foot = r0 * 0.8f, spread = halfMin * r.range(0.1f, 0.18f);
            const float zs = float(H) * r.range(0.25f, 0.4f);
            const float top = k == 0 ? zTop : zTop * r.range(0.8f, 0.93f);
            const float rr = r0 * (k ? 0.85f : 1.0f);
            PgAxis a = mk(
                0, int(top),
                [&](float z) { return dir * (foot + spread * bend(z / zs)) + wobble(z) + leeDir * (leanD * std::pow(z / zTop, 1.4f)); },
                [&](float z) { return boleR(z, top, rr); });
            a.bole = true;
            a.cLo = crownBase, a.cHi = top - 2.0f;
            a.awayAz = std::atan2(dir.y, dir.x), a.away = 0.6f;
            ax.push_back(std::move(a));
        }
    } else {
        // the main bole
        const bool topLost = has(kPgCandelabra) || has(kPgBroken);
        const float zBreak = has(kPgCandelabra) ? float(H) * (kind == kPgSugarPine ? r.range(0.72f, 0.8f) : r.range(0.62f, 0.74f))
                                                 : float(H) * r.range(0.8f, 0.87f);
        float forkZ = 0.0f, forkD = 0.0f;
        PgV3 forkDir{};
        if (has(kPgFork)) {
            forkZ = float(H) * (young ? r.range(0.6f, 0.72f) : (kind == kPgWhitePine ? r.range(0.6f, 0.68f) : r.range(0.38f, 0.5f)));
            forkD = halfMin * r.range(0.24f, 0.32f);
            const float fa = leeAz + r.range(-0.3f, 0.3f);   // along x, the long side of the box
            forkDir = PgV3{std::cos(fa), std::sin(fa), 0.0f};
        }
        const float forkSpan = std::max(4.0f, 2.0f * forkD / 0.7f);
        const float mainTop = topLost ? zBreak : zTop;
        PgAxis a = mk(
            0, int(mainTop),
            [&](float z) {
                PgV3 p = mainOff(z);
                if (forkD > 0.0f && z > forkZ) p = p + forkDir * (forkD * bend((z - forkZ) / forkSpan));
                return p;
            },
            [&](float z) {
                float rr = boleR(z, topLost ? zTop : mainTop, r0);
                if (forkD > 0.0f && z > forkZ) rr *= 0.8f;
                // AN OAK'S BOLE LOSES ITSELF IN ITS LIMBS (deliquescent):
                // above the fork what goes on up is one limb among several --
                // wholly so in an open-grown oak, much less in a hickory
                if (oak && !young && z > crownBase)
                    rr *= 1.0f - (openOak ? 0.55f : kind == kPgHickory ? 0.15f : 0.35f) *
                                     std::min(1.0f, (z - crownBase) / std::max(8.0f, float(H) * 0.2f));
                return rr;
            });
        a.bole = true;
        a.broken = topLost;
        a.cLo = crownBase, a.cHi = mainTop - (topLost ? 3.0f : 1.0f);
        if (forkD > 0.0f) a.awayAz = std::atan2(forkDir.y, forkDir.x), a.away = 0.0f;
        ax.push_back(std::move(a));
        const PgAxis m = ax[0];   // a copy: ax grows below
        if (forkD > 0.0f) {
            // THE SECOND LEADER of a fork, from forkZ, as thick as the first
            const float top = zTop * r.range(0.88f, 0.97f);
            const float rf = m.rad(forkZ) * 0.8f;
            PgAxis b = mk(
                int(forkZ), int(top),
                [&](float z) { return mainOff(z) - forkDir * (forkD * bend((z - forkZ) / forkSpan)); },
                [&](float z) { return 0.3f + (rf - 0.3f) * std::pow(1.0f - std::clamp((z - forkZ) / (top - forkZ), 0.0f, 1.0f), 0.85f); });
            b.cLo = std::max(crownBase, forkZ + 2.0f), b.cHi = top - 1.0f;
            b.awayAz = std::atan2(-forkDir.y, -forkDir.x), b.away = 0.6f;
            ax[0].away = 0.6f;
            ax.push_back(std::move(b));
        }
        if (topLost) {
            // THE CANDELABRA: the leader snapped (snow, wind, lightning) and
            // the limbs of the whorls under the break turned up and became
            // leaders themselves -- several tops, none on the centre. A
            // broken lodgepole does the same thing smaller: a bushy top of new tips
            // round a grey stub.
            const bool cand = has(kPgCandelabra);
            const int n = cand ? (kind == kPgSugarPine ? r.irange(2, 3) : r.irange(3, 5)) : r.irange(2, 3);
            const float phi0 = r.range(0.0f, twoPi);
            for (int k = 0; k < n; ++k) {
                const float zs = zBreak - r.range(2.0f, float(H) * (cand ? 0.12f : 0.06f));
                const float phi = phi0 + twoPi * float(k) / float(n) + r.range(-0.4f, 0.4f);
                const PgV3 dir{std::cos(phi), std::sin(phi), 0.0f};
                const float D = halfMin * (cand ? (kind == kPgSugarPine ? r.range(0.22f, 0.32f) : r.range(0.3f, 0.45f))
                                                : r.range(0.08f, 0.16f));
                const float span = std::max(4.0f, 2.0f * D / 0.85f);
                const float top = k == 0 ? zTop : zTop - float(H) * r.range(0.02f, 0.14f);
                const float rs = std::max(1.0f, m.rad(zs) * (cand ? 0.55f : 0.4f));
                const PgV3 base = m.at(zs);
                PgAxis b = mk(
                    int(zs), int(top),
                    [&](float z) { return base + dir * (m.rad(zs) * 0.5f + D * bend((z - zs) / span)); },
                    [&](float z) { return 0.3f + (rs - 0.3f) * std::pow(1.0f - std::clamp((z - zs) / (top - zs), 0.0f, 1.0f), 0.9f); });
                b.cLo = zs + span * (kind == kPgSugarPine ? 0.35f : 0.55f), b.cHi = top - 1.0f;
                b.rx = b.ry = halfMin * (cand ? (upPine ? r.range(0.3f, 0.4f) : r.range(0.14f, 0.2f)) : r.range(0.3f, 0.45f));
                b.awayAz = phi, b.away = cand ? 0.6f : 0.3f;
                ax.push_back(std::move(b));
            }
            ax[0].cHi = std::min(ax[0].cHi, zBreak - float(H) * 0.04f);
        }
        // (an oak's stag head is its top limbs dying back: see the oak crown)
        if (has(kPgSpike) && !oak) {
            // THE SPIKE TOP: the leader died (lightning, drought, a bark
            // beetle) and stands on as a bleached spike; a limb just under it
            // turned up and carries on as the new leader.
            const float zD = float(H) * (1.0f - r.range(0.09f, 0.15f));
            ax[0].deadAbove = zD;
            ax[0].z1 = H - 1;
            // redo the spike's own extent to the box top
            {
                PgAxis &mm = ax[0];
                while (int(mm.c.size()) < mm.z1 - mm.z0 + 1) {
                    const float z = float(mm.z0 + int(mm.c.size()));
                    PgV3 p = mainOff(z);
                    p.z = z;
                    mm.c.push_back(p);
                    mm.r.push_back(0.35f);
                }
                for (int z = int(zD); z <= mm.z1; ++z) {
                    const float t = (float(z) - zD) / std::max(1.0f, float(mm.z1) - zD);
                    mm.r[size_t(z - mm.z0)] = std::max(0.35f, mm.r[size_t(int(zD) - mm.z0)] * (1.0f - 0.85f * t));
                }
            }
            ax[0].cHi = zD - 1.0f;
            const PgAxis &mm = ax[0];
            const float zs = zD - r.range(3.0f, 8.0f);
            const float phi = r.range(0.0f, twoPi);
            const PgV3 dir{std::cos(phi), std::sin(phi), 0.0f};
            const float D = r.range(2.0f, 3.0f) + mm.rad(zs);
            const float span = std::max(4.0f, 2.0f * D / 0.85f);
            const float top = zD + (float(H - 1) - zD) * r.range(0.3f, 0.55f);
            const float rs = std::max(1.0f, mm.rad(zs) * 0.4f);
            const PgV3 base = mm.at(zs);
            PgAxis b = mk(
                int(zs), int(top), [&](float z) { return base + dir * (D * bend((z - zs) / span)); },
                [&](float z) { return 0.3f + (rs - 0.3f) * (1.0f - std::clamp((z - zs) / (top - zs), 0.0f, 1.0f)); });
            b.cLo = zs + span * 0.5f, b.cHi = top - 1.0f;
            b.rx = b.ry = halfMin * 0.2f;
            b.awayAz = phi, b.away = 0.3f;
            ax.push_back(std::move(b));
        }
    }
    for (PgAxis &a : ax)
        if (hem && has(kPgNod) && !a.dead && !a.broken && a.deadAbove > 1e8f) a.nod = true;

    // -- A SNAG: EVERY STEM DEAD ------------------------------------------------------
    // The dead-stem path does the rest -- limbs grown short and grey, twigs
    // snapped, no needles, lichen on the dead wood, stubs up the bole (see
    // `dead` in spawn and branch). Most snags have lost their top; the break
    // is where the stem ends, at the thickness it had there, not a taper to a
    // point. Hashed off the seed, not drawn from `r`: no live tree's stream moves.
    if (snag) {
        for (PgAxis &a : ax) {
            a.dead = true;
            a.nod = false;
        }
        if (!ax.empty() && pgHashF(pgHash(seed ^ 0x51A6u)) < 0.7f) {
            PgAxis &m0 = ax[0];
            const int keep = std::max(8, int(float(m0.z1 - m0.z0) * (0.78f + 0.14f * pgHashF(pgHash(seed ^ 0x51A7u)))));
            if (keep < m0.z1 - m0.z0) {
                m0.z1 = m0.z0 + keep;
                m0.c.resize(size_t(keep) + 1);
                m0.r.resize(size_t(keep) + 1);
                m0.cHi = std::min(m0.cHi, float(m0.z1) - 2.0f);
                m0.broken = true;
            }
        }
    }

    // AN OAK'S STEM ENDS IN ITS LIMBS. Past the fork an oak has no leader:
    // the bole divides into scaffold limbs of nearly its own girth, and the
    // crown's top is theirs. So each crowned stem stops a little into its
    // crown (a fifth of the way on an open-grown or veteran oak, half on a
    // stand oak), tapering into the joint; the oak crown below grows the
    // limbs, and its tallest keep the apex the crown cap is drawn from. A
    // hickory (and a column) keeps its leader: its crown is excurrent.
    // (A storm-broken oak keeps its stub and the new leaders round it.)
    if (oak && !young && kind != kPgHickory && form != kPgColumn && !has(kPgBroken)) {
        const float frac = openOak || form == kPgSparse ? 0.22f : 0.45f;
        for (PgAxis &a : ax) {
            if (a.dead || a.broken || a.deadAbove < 1e8f || a.cHi <= a.cLo) continue;
            const int zc = int(a.cLo + (a.cHi - a.cLo) * frac);
            if (zc >= a.z1 - 4 || zc <= a.z0 + 6) continue;
            a.oakZ1 = a.z1;
            a.z1 = zc;
            a.c.resize(size_t(zc - a.z0) + 1);
            a.r.resize(size_t(zc - a.z0) + 1);
            for (int k = 0; k < 4; ++k) a.r[a.r.size() - 1 - size_t(k)] *= 0.7f + 0.075f * float(k);
            a.oakTop = true;
        }
    }

    // Crown radii: the box less how far the stem strays from the centre
    // through its crown, so a leaning tree's crown is not flattened on the wall.
    for (PgAxis &a : ax) {
        if (a.cHi <= a.cLo) continue;
        float mx = 0.0f, my = 0.0f;
        for (int z = std::max(a.z0, int(a.cLo)); z <= std::min(a.z1, int(a.cHi)); ++z) {
            const PgV3 c = a.at(float(z));
            mx = std::max(mx, std::fabs(c.x)), my = std::max(my, std::fabs(c.y));
        }
        if (a.rx <= 1.0f && has(kPgFlag)) {
            // a flag's limbs run out to the lee wall however far the stem leans
            a.rx = float(hx) - 1.0f, a.ry = float(hy) - 1.0f;
        } else if (a.rx <= 1.0f) {
            a.rx = std::max(4.0f, float(hx) - mx - 1.0f);
            a.ry = std::max(4.0f, float(hy) - my - 1.0f);
            if (ax.size() > 1) a.rx *= 0.7f, a.ry *= 0.7f;
        } else {
            a.rx = std::min(a.rx, std::max(4.0f, float(hx) - mx * 0.5f)), a.ry = std::min(a.ry, std::max(4.0f, float(hy) - my * 0.5f));
        }
    }

    // -- BARK ------------------------------------------------------------------
    // Plates on an unrolled cylinder of fixed circumference, so a plate is a
    // plate all the way up and the seam at +-pi is just another fissure.
    const uint32_t bs = pgHash(seed ^ 0xb5297a4du);
    struct PlateSpec {
        float pw, ph, fu, fv;
    };
    PlateSpec ps{0, 0, 0, 0};
    bool plates = true;
    switch (kind) {
        case kPgJeffrey:
            // JIGSAW PLATES: broad cinnamon-orange plates in an old tree
            ps = young ? PlateSpec{2.6f, 5.0f, 0.22f, 0.18f}
                       : PlateSpec{4.6f * (1.0f + 0.4f * old), 11.0f * (1.0f + 0.3f * old), 0.24f, 0.13f};
            break;
        case kPgWhitePine: ps = {2.6f, 2.8f, 0.26f, 0.26f}; break;          // small squarish checkers
        case kPgRedFir: ps = {3.8f, 17.0f, 0.32f, 0.06f}; break;            // deep long furrows
        case kPgSugarPine: ps = {3.2f, 22.0f, 0.3f, 0.05f}; break;          // long purple-brown ridges
        case kPgHemlock: case kPgEHemlock: ps = {3.0f, 8.0f, 0.34f, 0.12f}; break;   // deeply furrowed
        case kPgBeech: ps = {5.0f, 14.0f, 0.04f, 0.03f}; break;             // smooth, the faintest seams
        case kPgBuckeye: ps = {2.4f, 3.2f, 0.24f, 0.22f}; break;            // thin scaly plates
        case kPgGrayPine: ps = {2.8f, 7.0f, 0.3f, 0.14f}; break;            // rough irregular furrows
        case kPgBlueOak: ps = {2.0f, 2.4f, 0.2f, 0.2f}; break;              // small checkered scales
        case kPgInteriorLiveOak: ps = {3.0f, 9.0f, 0.2f, 0.1f}; break;      // smooth, shallow furrows old
        case kPgCalBuckeye: ps = {5.0f, 14.0f, 0.04f, 0.03f}; break;        // smooth silver-grey
        case kPgBigleafMaple: ps = {2.8f, 10.0f, 0.28f, 0.1f}; break;       // grey-brown ridges
        case kPgPacDogwood: ps = {2.0f, 2.2f, 0.14f, 0.14f}; break;         // thin, small plates
        // the North Cascades' (2026-11-27)
        case kPgWRedcedar: ps = {2.0f, 30.0f, 0.22f, 0.03f}; break;         // long narrow fibrous strips
        case kPgSilverFir: ps = {5.0f, 14.0f, 0.04f, 0.03f}; break;         // smooth, the faintest seams
        case kPgWHemlock: ps = {3.0f, 8.0f, 0.34f, 0.12f}; break;           // scaly furrowed ridges (the hemlocks')
        case kPgWLarch: ps = {4.2f, 10.0f, 0.26f, 0.14f}; break;            // thick plates in deep furrows
        case kPgSubLarch: ps = {2.6f, 6.0f, 0.28f, 0.16f}; break;           // thin furrowed scales
        case kPgRedAlder: ps = {5.0f, 14.0f, 0.04f, 0.03f}; break;          // smooth (the white blotches the flecks)
        case kPgYellowBirch: ps = {6.0f, 2.0f, 0.05f, 0.28f}; break;        // papery strips curling ACROSS the stem
        case kPgWhiteOak: ps = {2.6f, 4.0f, 0.2f, 0.22f}; break;            // small scaly plates, shallow
        case kPgBurOak: ps = {3.0f, 10.0f, 0.36f, 0.1f}; break;             // deep corky ridges
        case kPgRedOak: ps = {3.4f, 28.0f, 0.3f, 0.03f}; break;             // long flat ridges: ski tracks
        case kPgBlackOak: ps = {2.8f, 3.4f, 0.28f, 0.24f}; break;           // blocky, near black
        case kPgHickory: ps = {2.4f, 26.0f, 0.22f, 0.05f}; break;           // long loose strips
        case kPgHardwood: ps = {3.0f, 9.0f, 0.26f, 0.12f}; break;           // furrowed grey plates
        case kPgTulip: ps = {2.6f, 7.0f, 0.3f, 0.14f}; break;               // interlacing diamond furrows
        case kPgKukui: ps = {5.0f, 12.0f, 0.06f, 0.05f}; break;             // smooth, faint streaks
        case kPgHau: ps = {3.0f, 6.0f, 0.18f, 0.12f}; break;                // smooth, a few cracks
        case kPgMonkeypod: ps = {2.6f, 9.0f, 0.34f, 0.12f}; break;          // deep furrows
        case kPgIronwood: ps = {2.2f, 14.0f, 0.24f, 0.08f}; break;          // long flaking strips
        case kPgOhia: ps = {2.4f, 20.0f, 0.22f, 0.06f}; break;              // shaggy, papery
        case kPgPinyon: ps = {2.4f, 3.2f, 0.26f, 0.22f}; break;             // small irregular scaly plates
        case kPgJuniper: ps = {1.8f, 24.0f, 0.24f, 0.04f}; break;           // long fibrous strips
        case kPgEngSpruce: ps = {2.0f, 2.8f, 0.2f, 0.22f}; break;           // thin loose scales
        case kPgDougFir: ps = {4.2f, 16.0f, 0.36f, 0.07f}; break;           // thick corky ridges, deep furrows
        case kPgLimber: ps = {3.0f, 4.2f, 0.26f, 0.2f}; break;              // dark blocks on an old stem
        case kPgBlueSpruce: ps = {2.4f, 3.4f, 0.24f, 0.2f}; break;          // grey-brown scales
        // (subalpine fir: smooth, the default -- grey with pale resin-blister streaks)
        default: plates = false; break;                                      // lodgepole scales, whitebark smooth
    }
    // The birch's eyes -- shed-branch scars on each bole below its crown --
    // placed before the stamping reads them; its dark old foot; the aspen's
    // scarred height. See the `broad` branch of barkCol.
    struct PgEye { size_t ai; float z, az, w; };
    std::vector<PgEye> broadEyes;
    float broadFoot = 0.0f, broadScarTop = 0.0f;
    if (broad) {
        for (size_t ai = 0; ai < ax.size(); ++ai) {
            const PgAxis &a = ax[ai];
            if (!a.bole || a.dead) continue;
            const float lo = float(H) * 0.07f, hi = std::max(lo + 4.0f, a.cHi > a.cLo ? a.cLo : float(H) * 0.4f);
            const int n = young ? r.irange(0, 2) : (kind == kPgQAspen ? r.irange(6, 12) : r.irange(3, 8));
            for (int k = 0; k < n; ++k) broadEyes.push_back({ai, r.range(lo, hi), r.range(-kPgPi, kPgPi), r.range(1.5f, 3.2f)});
        }
        broadFoot = has(kPgOldFoot) ? float(H) * r.range(0.05f, 0.09f) : float(H) * 0.015f;
        broadScarTop = float(H) * r.range(0.18f, 0.3f);
    }
    const float r0Main = ax[0].rad(10.0f);
    const int ncol = std::max(5, int(std::lround(2.0f * kPgPi * r0Main / std::max(1.0f, ps.pw))));
    const bool smoothAll = young && (kind == kPgWhitePine || kind == kPgRedFir || kind == kPgSugarPine);
    const float smoothAbove = smoothAll ? -1.0f
                              : kind == kPgWhitePine ? crownBase + 12.0f
                              : kind == kPgRedFir    ? float(H) * 0.55f
                              : kind == kPgSugarPine ? float(H) * 0.8f
                                                     : 1e9f;
    // THE LIGHTNING SCAR: a strip a hand or two wide, spiralling down the bole
    // with the grain from the top, the bark gone and the wood bleached.
    const float stripW = r.range(1.1f, 1.8f), stripTwist = twoPi / r.range(90.0f, 160.0f), strip0 = r.range(0.0f, twoPi);
    const float stripLo = float(H) * r.range(0.04f, 0.12f);
    // THE CATFACE: a fire burned into the uphill side of the foot, where the
    // litter piles against it; a charred hollow, rolled callus at its edges.
    const float cfAz = r.range(0.0f, twoPi), cfH = std::min(float(H) * 0.14f, r.range(18.0f, 30.0f));
    const float cfW = r.range(0.7f, 1.0f);
    // how high a snag's bark still holds, 10-70% of the box (kPgDead)
    const float snagBarkZ = float(H) * (0.1f + 0.6f * pgHashF(pgHash(seed ^ 0xBA4Cu)));
    auto barkCol = [&](const PgAxis &a, size_t ai, int X, int Y, int z, float fx, float fy, float d, float rad,
                       bool *recess) -> uint8_t {
        *recess = false;
        const uint32_t h = pgHash3(X, Y, z, bs);
        // A SNAG KEEPS ITS BARK LOW and loses it from the top down: above a
        // ragged line the wood is silver, below it the species' own bark.
        if (a.dead && snag) {
            const float line = snagBarkZ + (pgNoise3(X * 0.3f, Y * 0.3f, z * 0.05f, bs ^ 0x5A6u) - 0.5f) * 40.0f;
            if (float(z) >= line)
                return pgHashF(h) < 0.18f ? cDead : (pgNoise3(X * 0.4f, Y * 0.4f, z * 0.12f, bs) > 0.5f ? cSilA : cSilB);
        } else if (a.dead) {
            return pgHashF(h) < 0.2f ? cC : (pgNoise3(X * 0.4f, Y * 0.4f, z * 0.12f, bs) > 0.5f ? cB : cA);
        }
        if (float(z) > a.deadAbove || (a.broken && z > a.z1 - 3)) return pgHashF(h) < 0.35f ? cDead : cPale;
        const float th = std::atan2(fy, fx) + kPgPi;
        if (ai == 0 && has(kPgLightning) && float(z) > stripLo) {
            const float ang = std::fabs(std::remainder(th - (strip0 + float(z) * stripTwist), twoPi));
            if (ang * rad < stripW) {
                if (d > rad - 0.7f) *recess = true;
                return cPale;
            }
        }
        if (ai == 0 && has(kPgCatface) && float(z) < cfH) {
            const float half = cfW * (1.0f - float(z) / cfH);
            const float ang = std::fabs(std::remainder(th - cfAz, twoPi));
            if (ang < half) {
                if (d > rad * 0.55f + 0.5f) *recess = true;
                return cChar;
            }
            if (ang < half + 0.3f) return cC;  // the callus roll
        }
        if (oak) {
            // THE OAK WOOD'S BARKS. A sapling's is smooth grey; an adult's is
            // plates on the unrolled cylinder like a pine's, coloured and cut
            // by species (see the palette above for what each colour is).
            if (young) {
                const float n = pgNoise3(X * 0.4f, Y * 0.4f, z * 0.15f, bs);
                if (pgHashF(h) < 0.05f) return cFis;
                return kind == kPgWhiteOak || kind == kPgHickory ? (n > 0.55f ? cB : cA) : (n > 0.6f ? cB : cA);
            }
            const float cu = th / twoPi * float(ncol);
            const int col = int(cu) % ncol;
            const float fu = cu - std::floor(cu);
            const float off = pgHashF(pgHash(uint32_t(col) * 0x9e3779b9u ^ bs)) * ps.ph;
            const float cv = (float(z) + off) / ps.ph;
            const int row = int(std::floor(cv));
            const float fv = cv - std::floor(cv);
            const float hp = pgHashF(pgHash3(col, row, 7, bs));
            const float fleck = pgHashF(pgHash3(X, Y, z, bs ^ 0x51u));
            const bool furrow = fu < ps.fu || fv < ps.fv;
            switch (kind) {
                case kPgWhiteOak:
                    // shallow fissures; pale plates, the upper ones loose
                    // scales lighter at their lower edge
                    if (furrow) {
                        if (fu < ps.fu * 0.5f && rad > 2.2f && d > rad - 0.7f) *recess = true;
                        return cC;
                    }
                    if (fleck < 0.06f) return cC;
                    return (hp < 0.55f) != (fv > 0.8f) ? cA : cB;
                case kPgBurOak:
                    if (furrow) {
                        if (rad > 2.2f && d > rad - 0.7f) *recess = true;
                        return fleck < 0.3f ? cC : cFis;
                    }
                    if (fleck < 0.1f) return cB;   // corky, light-catching
                    return hp < 0.55f ? cA : hp < 0.82f ? cC : cB;
                case kPgRedOak:
                    if (furrow) {
                        if (rad > 2.2f && d > rad - 0.7f) *recess = true;
                        return fleck < 0.4f ? cC : cFis;
                    }
                    // the stripe down the middle of each ridge
                    if (fu > 0.48f && fu < 0.78f && fleck > 0.08f) return cB;
                    return fleck < 0.05f ? cC : cA;
                case kPgBlackOak:
                    if (furrow) {
                        if (rad > 2.2f && d > rad - 0.7f) *recess = true;
                        return fleck < 0.18f ? cC : cFis;   // the orange inner bark
                    }
                    return hp < 0.62f ? cA : cB;
                case kPgHickory:
                    if (furrow) {
                        if (rad > 2.2f && d > rad - 0.7f) *recess = true;
                        return cFis;
                    }
                    return hp < 0.55f ? cA : hp < 0.85f ? cB : cC;
                default:   // maple / basswood
                    if (furrow) {
                        if (rad > 2.2f && d > rad - 0.7f) *recess = true;
                        return cFis;
                    }
                    return hp < 0.55f ? cA : hp < 0.85f ? cB : cC;
            }
        }
        if (broad) {
            // PAPER BIRCH AND ASPEN: chalk and cream in patches (an aspen's
            // creamier), LENTICEL DASHES -- short black horizontal runs a voxel
            // tall on rows 3-7 voxels apart -- the dark EYE of a shed branch on
            // the bare stem (a black chevron, its arms drooping from the scar),
            // a dark furrowed foot on an old tree, an aspen's black scarred bole.
            const float th2 = std::atan2(fy, fx);
            if (float(z) < broadFoot) {
                const float k = 1.0f - float(z) / broadFoot;
                if (pgHashF(h) < 0.2f + 0.55f * k) return (h & 3u) ? cC : cFis;
            }
            if (has(kPgScar) && float(z) < broadScarTop && a.bole) {
                const float n = pgNoise3(X * 0.3f, Y * 0.3f, z * 0.06f, bs ^ 0x5CA2u);
                if (n > 0.58f - 0.12f * (1.0f - float(z) / broadScarTop)) return n > 0.7f ? cFis : cC;
            }
            for (const PgEye &e : broadEyes) {
                if (e.ai != ai || std::fabs(float(z) - e.z) > 4.0f) continue;
                const float arc = std::fabs(std::remainder(th2 - e.az, twoPi)) * rad;
                if (arc > e.w) continue;
                if (std::fabs((float(z) - e.z) + arc * 0.45f) < 0.75f) return cFis;
                if (arc < 0.8f && std::fabs(float(z) - e.z) < 1.0f) return cFis;
            }
            const float n = pgNoise3(X * 0.25f, Y * 0.25f, z * 0.08f, bs ^ 0xC3u);
            uint8_t c = n > (kind == kPgQAspen ? 0.5f : 0.62f) ? cB : cA;
            const uint32_t rowH = pgHash(uint32_t(z) * 0x9E3779B1u ^ bs);
            if ((rowH & 3u) == 0u || (z % 5) == int((rowH >> 29) % 5u)) {
                const float a01 = (th2 + kPgPi) * (1.0f / twoPi);
                const uint32_t seg = uint32_t(a01 * (kind == kPgQAspen ? 9.0f : 6.0f));
                if (pgHash(rowH ^ seg * 0x85EBCA6Bu) % (kind == kPgQAspen ? 4u : 3u) == 0u) c = cFis;
            }
            return c;
        }
        if (kind == kPgLodgepole) {  // thin orange-grey scales
            const float n = pgNoise3(X * 0.45f, Y * 0.45f, z * 0.2f, bs);
            if (pgHashF(h) < 0.05f) return cC;
            if (pgHashF(h >> 3) < 0.03f) return cFleck;
            return n > 0.64f ? cDead : (n < 0.3f ? cB : cA);
        }
        if (kind == kPgWhitebark) {  // smooth pale; a scaly grey foot on an old stem
            const float n = pgNoise3(X * 0.5f, Y * 0.5f, z * 0.15f, bs);
            if (float(z) < float(H) * 0.12f && n < 0.45f) return cC;
            return n > 0.58f ? cB : (pgHashF(h) < 0.06f ? cC : cA);
        }
        if (float(z) > smoothAbove || !plates) {
            const float n = pgNoise3(X * 0.45f, Y * 0.45f, z * 0.2f, bs);
            if (kind == kPgWhitePine) return n > 0.4f ? cB : (n > 0.25f ? cC : cPale);
            if (kind == kPgRedFir) return n > 0.5f ? cPale : cDead;  // silver-grey upper bole
            return n > 0.45f ? cB : cA;
        }
        const float cu = th / twoPi * float(ncol);
        const int col = int(cu) % ncol;
        const float fu = cu - std::floor(cu);
        const float off = pgHashF(pgHash(uint32_t(col) * 0x9e3779b9u ^ bs)) * ps.ph;
        const float cv = (float(z) + off) / ps.ph;
        const int row = int(std::floor(cv));
        const float fv = cv - std::floor(cv);
        if (fu < ps.fu || fv < ps.fv) {
            if (rad > 2.2f && d > rad - 0.7f) *recess = true;
            return cFis;
        }
        const float hp = pgHashF(pgHash3(col, row, 7, bs));
        const float fleck = pgHashF(pgHash3(X, Y, z, bs ^ 0x51u));
        switch (kind) {
            case kPgJeffrey:
                if (fleck < 0.08f) return cB;
                return hp < 0.48f ? cA : (hp < 0.84f ? cB : cC);
            case kPgWhitePine: return hp < 0.45f ? cB : (hp < 0.82f ? cA : cC);
            case kPgSugarPine:
                if (fleck < 0.06f) return cC;
                return hp < 0.6f ? cA : (hp < 0.88f ? cB : cC);
            case kPgHemlock: case kPgEHemlock: case kPgWHemlock: return hp < 0.62f ? cA : (hp < 0.9f ? cB : cDead);
            // (the redcedar's weathered silver-grey strips among the cinnamon; the alder's white lichen blotches)
            case kPgWRedcedar: return hp < 0.5f ? cA : (hp < 0.82f ? cB : cC);
            case kPgRedAlder:
                if (fleck < 0.14f) return cC;
                return hp < 0.6f ? cA : cB;
            case kPgPinyon: return hp < 0.5f ? cA : (hp < 0.85f ? cB : cC);
            case kPgJuniper:
                if (fleck < 0.1f) return cC;
                return hp < 0.55f ? cA : (hp < 0.88f ? cB : cC);
            default:  // red fir
                if (fleck < 0.06f) return cC;
                return hp < 0.62f ? cA : (hp < 0.9f ? cB : cC);
        }
    };
    for (size_t ai = 0; ai < ax.size(); ++ai) {
        const PgAxis &a = ax[ai];
        for (int z = a.z0; z <= a.z1; ++z) {
            const PgV3 c = a.at(float(z)), cn = a.at(float(z + 1)), cp = a.at(float(z - 1));
            const float rad = a.rad(float(z));
            PgV3 tilt{(cn.x - cp.x) * 0.5f, (cn.y - cp.y) * 0.5f, 0.0f};
            const float tl = pgLen(tilt);
            const float stretch = std::min(1.6f, std::sqrt(1.0f + tl * tl));
            tilt = tl > 1e-4f ? tilt * (1.0f / tl) : PgV3{1, 0, 0};
            const int ri = int(std::ceil(rad * stretch)) + 1;
            const int X0 = int(std::lround(c.x)), Y0 = int(std::lround(c.y));
            // a snapped top is jagged: its last few layers lose voxels
            const float jag = a.broken ? std::clamp(float(z - (a.z1 - 4)) / 4.0f, 0.0f, 1.0f) : 0.0f;
            for (int dy = -ri; dy <= ri; ++dy)
                for (int dx = -ri; dx <= ri; ++dx) {
                    const int X = X0 + dx, Y = Y0 + dy;
                    const float fx = float(X) - c.x, fy = float(Y) - c.y;
                    const float par = fx * tilt.x + fy * tilt.y, perp = -fx * tilt.y + fy * tilt.x;
                    const float d = std::sqrt(par * par / (stretch * stretch) + perp * perp);
                    if (d > rad + 0.3f) continue;
                    if (jag > 0.0f && pgHashF(pgHash3(X, Y, z, bs ^ 0x1a6u)) < jag * 0.8f && d > 0.8f) continue;
                    bool rec = false;
                    const uint8_t col = barkCol(a, ai, X, Y, z, fx, fy, d, rad, &rec);
                    if (rec && z > 0) continue;
                    g.put(X, Y, z, col);
                }
        }
    }

    // -- A BIRCH'S BARK PEELS, AND AN OLD ONE CARRIES A CONK ------------------
    //
    // (user 2026-09-27: "peeling bark curls on older paper birches".) Paper
    // birch sheds its bark in thin horizontal sheets that curl away from the
    // trunk: a strip a hand or two wide, lifted off the surface, its edges
    // rolling further out. Drawn as a short arc one voxel off the bark, cream
    // on the face and grey where it turns under -- more of them on an older
    // tree, all on the bare bole below the crown. Aspen bark does not peel.
    if (broad) {
        for (size_t ai = 0; ai < ax.size(); ++ai) {
            const PgAxis &a = ax[ai];
            if (!a.bole || a.dead || kind != kPgBirch || young) break;
            const float zTopCurl = std::max(12.0f, a.cHi > a.cLo ? a.cLo : float(H) * 0.5f);
            const int n = int(float(H) / 14.0f * (0.4f + old)) + (has(kPgOldFoot) ? 3 : 0);
            for (int k = 0; k < n; ++k) {
                const float z0 = r.range(8.0f, zTopCurl), az = r.range(0.0f, twoPi);
                const float rad = a.rad(z0);
                const float w = r.range(1.5f, 3.2f);          // half-width of the strip, voxels of arc
                const int rows = r.irange(1, 2);
                for (int dz = 0; dz < rows; ++dz)
                    for (float sw = -w; sw <= w; sw += 0.5f) {
                        const float th = az + sw / std::max(1.0f, rad);
                        const float lift = 0.9f + 0.6f * std::fabs(sw) / w;   // the edges roll out further
                        const PgV3 c = a.at(z0 + float(dz));
                        const PgV3 p{c.x + std::cos(th) * (rad + lift), c.y + std::sin(th) * (rad + lift), z0 + float(dz)};
                        g.putf(p, std::fabs(sw) > w * 0.7f ? cC : cB);
                    }
            }
            break;   // the main bole only
        }
        if (has(kPgConk) && !ax.empty()) {
            const PgAxis &a = ax[0];
            const float z = float(H) * r.range(0.2f, 0.38f), az = r.range(0.0f, twoPi);
            const PgV3 d{std::cos(az), std::sin(az), 0.0f};
            const PgV3 p = a.at(z) + d * (a.rad(z) + 0.4f);
            const float rc = r.range(1.3f, 2.0f);
            pgLimb(g, p - PgV3{0, 0, rc * 0.5f}, p + d * 0.6f + PgV3{0, 0, rc * 0.4f}, rc, rc * 0.7f, cFis);
        }
    }
    // -- A SHAGBARK'S STRIPS --------------------------------------------------
    // The hickory's name: long plates of bark, a hand wide and a foot or two
    // long, loose at both ends and curling away from the trunk, held on in
    // the middle. Drawn as a vertical run of voxels off the bark, lifted
    // further toward each end; grey on the face, brown where it turns out.
    if (oak && kind == kPgHickory && !young) {
        const PgAxis &a = ax[0];
        const float zHi = std::max(14.0f, a.cHi > a.cLo ? a.cLo : float(H) * 0.5f);
        const int n = int(float(H) / 5.0f);
        for (int k = 0; k < n; ++k) {
            const float z0 = r.range(6.0f, zHi), az = r.range(0.0f, twoPi);
            const float len = r.range(6.0f, 16.0f);
            const int w = r.irange(1, 2);
            for (float t = 0.0f; t <= 1.0f; t += 0.5f / len) {
                const float z = z0 + t * len;
                const float end = std::fabs(t - 0.5f) * 2.0f;
                const float lift = 0.7f + 1.8f * end * end;
                const PgV3 c = a.at(z);
                const float rad = a.rad(z);
                for (int q = 0; q < w; ++q) {
                    const float th = az + float(q) / std::max(1.0f, rad);
                    const PgV3 p{c.x + std::cos(th) * (rad + lift), c.y + std::sin(th) * (rad + lift), z};
                    g.putf(p, end > 0.75f ? cC : (q ? cB : cA));
                }
            }
        }
    }

    // -- FOLIAGE ---------------------------------------------------------------
    // A pine's bottle-brush: strands of needles radiating forward and up from a
    // twig end round a small dark core. Strands are lines, so a tuft is always
    // connected to its twig and always has light through it.
    auto tuft = [&](PgV3 p, PgV3 f, float len, int n, float bright, uint32_t h, float spread = 1.05f) {
        PgRng tr2(h);
        if (oak) {
            // AN OAK'S LEAF CLUSTER. Oak leaves are 10-20 cm -- one or two
            // voxels -- and crowd at the ends of the twigs (the buds cluster
            // at the tip), so a spray is a dense, slightly flattened clump,
            // darker at its heart and lighter on top: the dark-green mass an
            // oak crown is built of. A hickory's compound leaves make a
            // looser, longer spray held out along the shoot.
            (void)n, (void)spread;
            const bool hick = kind == kPgHickory;
            const float rad = std::max(1.6f, len * (hick ? 1.1f : 1.0f));
            const PgV3 c = p + f * (rad * (hick ? 0.6f : 0.4f));
            const int R = int(std::ceil(rad)) + 1;
            for (int dz = -R; dz <= R; ++dz)
                for (int dy = -R; dy <= R; ++dy)
                    for (int dx = -R; dx <= R; ++dx) {
                        const float fz = float(dz) / (rad * 0.7f);
                        // a cluster at a shoot's top (the crown's apex) narrows upward to a point
                        const float taper = f.z > 0.9f ? 1.0f + 1.4f * std::max(0.0f, fz) : 1.0f;
                        const float fx = float(dx) / rad * taper, fy = float(dy) / rad * taper;
                        const float d = std::sqrt(fx * fx + fy * fy + fz * fz);
                        if (d > 1.05f) continue;
                        if (tr2.f() < (hick ? 0.15f : 0.06f) + (hick ? 0.45f : 0.38f) * d) continue;
                        const PgV3 q = c + PgV3{float(dx), float(dy), float(dz)};
                        if (q.z < 7.0f) continue;
                        g.putf(q, green(bright - 0.12f + 0.25f * fz - 0.15f * (1.0f - d) + tr2.range(-0.2f, 0.2f)));
                    }
            return;
        }
        if (broad) {
            // A LEAF SPRAY, NOT A NEEDLE BRUSH. A birch's or an aspen's leaves
            // are a few centimetres -- under a voxel -- and grow in small
            // bunches on the short shoots; so a spray is a small, flattened,
            // porous bunch a little out along the shoot, denser at its heart,
            // lighter on top, and on a paper birch a leaf or two hanging under
            // it off the pendulous twig. Every caller that asks for a tuft --
            // twig ends, limb tips, clumps, the leader -- gets this instead.
            (void)n, (void)spread;
            // ~5 voxels across at a birch's scale: the originals' leaf masses
            // are 10-25 voxels, built here out of several of these.
            const float rad = std::max(1.4f, len * 0.95f);
            const PgV3 c = p + f * (rad * 0.35f);
            const int R = int(std::ceil(rad)) + 1;
            for (int dz = -R; dz <= R; ++dz)
                for (int dy = -R; dy <= R; ++dy)
                    for (int dx = -R; dx <= R; ++dx) {
                        const float fx = float(dx) / rad, fy = float(dy) / rad, fz = float(dz) / (rad * 0.7f);
                        const float d = std::sqrt(fx * fx + fy * fy + fz * fz);
                        if (d > 1.1f) continue;
                        if (tr2.f() < 0.12f + 0.4f * d) continue;
                        const PgV3 q = c + PgV3{float(dx), float(dy), float(dz)};
                        if (q.z < 7.0f) continue;
                        // darker than a needle's light: the originals' leaves
                        // are half their darkest green
                        g.putf(q, green(bright - 0.2f + 0.2f * fz + tr2.range(-0.25f, 0.25f)));
                    }
            if (sp.twigUp < 0.0f)
                for (int k = 0; k < 2; ++k)
                    if (tr2.f() < 0.6f) {
                        const PgV3 q = c + PgV3{tr2.range(-rad, rad) * 0.6f, tr2.range(-rad, rad) * 0.6f, -rad - float(k)};
                        if (q.z >= 7.0f) g.putf(q, green(bright - 0.15f));
                    }
            return;
        }
        for (int dz = -1; dz <= 1; ++dz)
            for (int dy = -1; dy <= 1; ++dy)
                for (int dx = -1; dx <= 1; ++dx)
                    if (std::abs(dx) + std::abs(dy) + std::abs(dz) <= 1 && tr2.f() < 0.8f)
                        g.putf(p + PgV3{float(dx), float(dy), float(dz)}, green(bright - 0.3f));
        for (int i = 0; i < n; ++i) {
            const PgV3 u = tr2.unit();
            const PgV3 d = pgNorm(f * 0.9f + u * spread + PgV3{0, 0, sp.twigUp * 0.6f});
            const float l = len * tr2.range(0.55f, 1.0f);
            const float base = bright + 0.3f * d.z + tr2.range(-0.2f, 0.2f);
            const PgV3 s0 = p - f * tr2.range(0.0f, 1.5f);
            pgLine(s0, s0 + d * l, [&](int x, int y, int z, float t) { g.put(x, y, z, green(base + 0.25f * t)); });
        }
    };
    // A fir spray: needles in two flat ranks either side of the twig and a
    // shorter rank curving up off its top ("hockey-stick" needles on the upper
    // branches), lined along the whole twig.
    auto spray = [&](PgV3 a, PgV3 b, float bright, uint32_t h) {
        const PgV3 d = pgNorm(b - a);
        const PgV3 side = pgNorm(PgV3{-d.y, d.x, 0});
        const float L = pgLen(b - a);
        const int n = std::max(1, int(L * 1.5f));
        for (int i = 0; i <= n; ++i) {
            const float t = float(i) / float(n);
            const PgV3 p = a + (b - a) * t;
            const int w = (t > 0.85f || L < 3.0f) ? 1 : 2;  // a short spray is one rank each side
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
    // A DOUGLAS-FIR SPRAY (2026-11-27 night). The true firs' comb above is needles in two ranks straight along the twig;
    // a Douglas-fir's shoot is PINNATE -- its lateral shoots ramify again and again in the branch's plane (Ishii & Ford's
    // plagiotropic shoot clusters: one or two daughter shoots a lateral a year), so a spray is a flat, ragged, triangular
    // frond, broadest at its base, of side shoots each clothed in needles spreading from the sides and below and parted on
    // top (NRCan's factsheet: "spreading out from the sides in 2 ranks or from 3 sides, parted on the upper side"). On the
    // coast tree the side shoots HANG -- the curtains of the plate's lower crown -- more the lower in the crown; the interior
    // tree's are held more level (its branches "more ascending"). u: the height in the crown, 0..1.
    float curU = 0.5f;
    auto dfSpray = [&](PgV3 a, PgV3 b, float bright, uint32_t h, float u) {
        const PgV3 d = pgNorm(b - a);
        const PgV3 side = pgNorm(PgV3{-d.y, d.x, 0});
        const float L = pgLen(b - a);
        const float droop = kind == kPgDouglasFirW ? 0.2f + 1.0f * std::pow(1.0f - u, 1.5f) : 0.08f + 0.3f * (1.0f - u);
        auto needles = [&](PgV3 p, PgV3 sd, float br, uint32_t hh) {
            g.putf(p, green(br - 0.1f));
            if (pgHashF(hh) < 0.8f) g.putf(p + sd, green(br + (pgHashF(hh >> 3) - 0.5f) * 0.4f));
            if (pgHashF(hh >> 6) < 0.8f) g.putf(p - sd, green(br + (pgHashF(hh >> 9) - 0.5f) * 0.4f));
            if (pgHashF(hh >> 12) < 0.55f) g.putf(p + PgV3{0, 0, -1}, green(br - 0.3f));
            if (pgHashF(hh >> 15) < 0.2f) g.putf(p + PgV3{0, 0, 1}, green(br + 0.3f));
        };
        // the main shoot, clothed
        const int n = std::max(1, int(L * 1.3f));
        for (int i = 0; i <= n; ++i) needles(a + (b - a) * (float(i) / float(n)), side, bright, pgHash(h + uint32_t(i) * 7u));
        // its side shoots, alternate, ~55 deg forward, the frond's outline a triangle
        int sg = (h & 1u) ? 1 : -1;
        const float step = 1.6f;
        int k = 0;
        for (float sA = 0.6f; sA < L - 0.8f; sA += step, ++k) {
            sg = -sg;
            const uint32_t hk = pgHash(h ^ (0x9E37u + uint32_t(k) * 131u));
            if (pgHashF(hk) < 0.12f) continue;   // a shoot lost
            const float t = sA / L;
            const float sl = L * (0.6f - 0.45f * t) * (0.7f + 0.6f * pgHashF(hk >> 4));
            if (sl < 0.8f) continue;
            const PgV3 o = a + d * sA;
            const PgV3 sd = pgNorm(d * 0.6f + side * (0.85f * float(sg)));
            const PgV3 sideOfS = pgNorm(PgV3{-sd.y, sd.x, 0});
            const PgV3 e = o + sd * sl + PgV3{0, 0, -droop * sl * (0.6f + 0.8f * pgHashF(hk >> 8))};
            const int m = std::max(1, int(pgLen(e - o) * 1.3f));
            for (int j = 1; j <= m; ++j) {
                const float tj = float(j) / float(m);
                // (a hanging shoot curves: down more toward its tip)
                const PgV3 q = o + (e - o) * tj + PgV3{0, 0, -droop * sl * 0.35f * tj * (1.0f - tj)};
                if (q.z < 7.0f) break;
                needles(q, sideOfS, bright + 0.08f * tj, pgHash(hk + uint32_t(j) * 13u));
            }
            // a long side shoot ramifies once more (the third order), out along the frond
            if (sl > 3.5f && pgHashF(hk >> 12) < 0.6f) {
                const PgV3 o2 = o + (e - o) * 0.45f;
                const PgV3 sd2 = pgNorm(sd * 0.7f + side * (0.6f * float(sg)));
                const PgV3 e2 = o2 + sd2 * (sl * 0.4f) + PgV3{0, 0, -droop * sl * 0.3f};
                const int m2 = std::max(1, int(pgLen(e2 - o2) * 1.3f));
                for (int j = 1; j <= m2; ++j) {
                    const PgV3 q = o2 + (e2 - o2) * (float(j) / float(m2));
                    if (q.z < 7.0f) break;
                    needles(q, pgNorm(PgV3{-sd2.y, sd2.x, 0}), bright + 0.1f, pgHash(hk + 0x51u + uint32_t(j) * 17u));
                }
            }
        }
    };
    // A REDCEDAR SPRAY (2026-11-27 night). Not a fir's comb: NRCan -- "shoot complexes elongated, tapering, often fern-like
    // and pendulous"; Virginia Tech -- "pendulous, frond-like branches"; the secondary and tertiary branches off the long
    // laterals "loop downwards". So the spray HANGS from its twig: its axis falls steeply out and down, a flat frond in the
    // plane of that fall and the twig's side, its side shoots alternate and short (scale leaves -- the frond's own flat
    // ranks, nothing above or below it), longest near its top and tapering to the tip. u: the height in the crown (the
    // upper crown's hang less).
    auto cedarSpray = [&](PgV3 a, PgV3 b, float bright, uint32_t h, float u) {
        const PgV3 d0 = pgNorm(b - a);
        const PgV3 side = pgNorm(PgV3{-d0.y, d0.x, 0});
        const float L = pgLen(b - a) * 1.1f;
        const float hang = 0.55f + 0.35f * (1.0f - u);   // how steeply the frond falls
        const PgV3 d = pgNorm(PgV3{d0.x, d0.y, 0} * (1.0f - hang) + PgV3{0, 0, -1} * hang);
        const PgV3 e = a + d * L;
        const int n = std::max(1, int(L * 1.4f));
        for (int i = 0; i <= n; ++i) {   // the frond's axis, its scales either side
            const float t = float(i) / float(n);
            const PgV3 q = a + (e - a) * t + PgV3{0, 0, 0.6f * L * t * (1.0f - t)};   // (an arc: out, then down)
            if (q.z < 7.0f) break;
            g.putf(q, green(bright - 0.05f));
            const uint32_t hh = pgHash(h + uint32_t(i) * 11u);
            if (pgHashF(hh) < 0.85f) g.putf(q + side, green(bright + (pgHashF(hh >> 3) - 0.5f) * 0.3f));
            if (pgHashF(hh >> 6) < 0.85f) g.putf(q - side, green(bright + (pgHashF(hh >> 9) - 0.5f) * 0.3f));
        }
        int sg = (h & 1u) ? 1 : -1;
        int k = 0;
        for (float sA = 0.5f; sA < L - 0.6f; sA += 1.3f, ++k) {
            sg = -sg;
            const uint32_t hk = pgHash(h ^ (0xCEDu + uint32_t(k) * 97u));
            const float t = sA / L;
            const PgV3 o = a + (e - a) * t + PgV3{0, 0, 0.6f * L * t * (1.0f - t)};
            const float sl = L * (0.32f - 0.26f * t) * (0.75f + 0.5f * pgHashF(hk));
            if (sl < 0.8f) continue;
            const PgV3 sd = pgNorm(d * 0.55f + side * (0.85f * float(sg)));
            const int m = std::max(1, int(sl * 1.4f));
            for (int j = 1; j <= m; ++j) {
                const PgV3 q = o + sd * (sl * float(j) / float(m));
                if (q.z < 7.0f) break;
                g.putf(q, green(bright + 0.05f + (pgHashF(pgHash(hk + uint32_t(j))) - 0.5f) * 0.3f));
                if (pgHashF(pgHash(hk + 0x77u + uint32_t(j))) < 0.6f) g.putf(q + d * 0.8f, green(bright));
            }
        }
    };
    // A hemlock spray: short needles all round a drooping twig (a star in
    // section, where a fir's are two flat ranks), its tip hanging.
    auto hemSpray = [&](PgV3 a, PgV3 b, float bright, uint32_t h) {
        const PgV3 d = pgNorm(b - a);
        const PgV3 side = pgNorm(PgV3{-d.y, d.x, 0});
        const float L = pgLen(b - a);
        const int n = std::max(1, int(L * 1.5f));
        for (int i = 0; i <= n; ++i) {
            const float t = float(i) / float(n);
            const PgV3 p = a + (b - a) * t;
            const PgV3 o[5] = {side, side * -1.0f, PgV3{0, 0, 1}, PgV3{0, 0, -1}, side * 1.6f + PgV3{0, 0, -1}};
            for (int k = 0; k < 5; ++k) {
                const uint32_t hh = pgHash(h + uint32_t(i * 16 + k));
                if (pgHashF(hh) > (k < 4 ? 0.7f : 0.25f)) continue;
                g.putf(p + o[k], green(bright + (k == 2 ? 0.25f : k == 3 ? -0.3f : 0.0f) + (pgHashF(hh >> 4) - 0.5f) * 0.4f));
            }
        }
        const PgV3 e = b + PgV3{d.x * 0.5f, d.y * 0.5f, -1.6f};
        pgLine(b, e, [&](int x, int y, int z, float) { g.put(x, y, std::max(z, 6), green(bright - 0.1f)); });
    };

    // -- DETAIL: cones, brooms, lichen ------------------------------------------
    auto hangCone = [&](PgV3 p, int len, bool wide) {  // sugar / white pine: hangs from the tip
        const int X = int(std::lround(p.x)), Y = int(std::lround(p.y)), Z = int(std::lround(p.z));
        for (int k = 1; k <= len; ++k) {
            if (Z - k < 7) break;
            g.put(X, Y, Z - k, (k & 1) ? cCone : cCone2);
            if (wide && k > 1 && k < len) g.put(X + 1, Y, Z - k, (k & 1) ? cCone2 : cCone);
        }
    };
    auto uprightCone = [&](PgV3 p) {  // a fir's barrels stand on the upper limbs
        const int X = int(std::lround(p.x)), Y = int(std::lround(p.y)), Z = int(std::lround(p.z));
        if (Z + 3 > H - 3) return;
        for (int k = 1; k <= 3; ++k)
            for (int q = 0; q < (k < 3 ? 2 : 1); ++q) g.put(X + q, Y, Z + k, (k + q) & 1 ? cCone : cCone2);
    };
    auto lichenAt = [&](PgV3 p, uint32_t h) {
        if (!lichen || p.z < 7.0f) return;
        // on a snag, patches above the winter snow -- not a coat on every stub
        if (snag && (p.z < 25.0f || pgHashF(h ^ 0x11C4u) > 0.3f)) return;
        g.putf(p, cLichen);
        if (pgHashF(h) < 0.5f) g.putf(p + PgV3{0, 0, 1}, cLichen);
        if (pgHashF(h >> 5) < 0.3f) g.putf(p + PgV3{pgHashF(h >> 9) < 0.5f ? 1.0f : -1.0f, 0, 0}, cLichen);
    };
    // DWARF MISTLETOE'S WITCHES' BROOMS: the parasite makes the limb throw a
    // dense ball of short twigs -- a dark clot in an otherwise open crown. Some
    // brooms are dead, grey and needleless.
    auto broom = [&](PgV3 p, float rad, uint32_t h) {
        PgRng br(h);
        // a broom is a clot in the crown, never a lid on it: none in the top
        // eighth, and none reaching into the top 7%
        if (p.z > float(H) * 0.88f || p.z + rad + 3.0f > float(H) * 0.93f) return;
        const bool deadB = br.f() < 0.25f;
        const int n = 14 + int(rad * 6.0f);
        for (int i = 0; i < n; ++i) {
            const PgV3 d = pgNorm(br.unit() + PgV3{0, 0, 0.35f});
            const PgV3 e = p + d * (rad * br.range(0.5f, 1.0f));
            if (e.z < 8.0f) continue;
            pgLine(p, e, [&](int x, int y, int z, float) { g.put(x, y, z, deadB ? cDead : cLimb); });
            if (deadB) continue;
            for (int k = 0; k < 11; ++k) {
                const PgV3 q = e + br.unit() * br.range(0.5f, 2.6f);
                pgLine(e, q, [&](int x, int y, int z, float) { g.put(x, y, z, greens[size_t(br.irange(0, 1))]); });
            }
        }
    };

    // -- A BRANCH ---------------------------------------------------------------
    uint32_t hs = pgHash(seed ^ 0x3c6ef372u);
    // how far foliage stands out past the end of a limb
    // (a fir seedling's sprays are small: its margin shrinks with the tree, or
    // a 3.5 m fir is a column the width of its foliage)
    const float fol = fir ? 2.5f * std::clamp(float(H) / 120.0f, 0.5f, 1.0f) : hem ? 3.0f : sp.tuftLen * 0.75f + 1.0f;
    const bool flag = has(kPgFlag), oneSide = has(kPgOneSide);
    const float sideAmt = r.range(0.55f, 0.75f);
    auto wallDist = [&](PgV3 p, float az) {
        const float dx = std::cos(az), dy = std::sin(az);
        const float Wx = float(hx) - 0.5f, Wy = float(hy) - 0.5f;
        float t = 1e9f;
        if (dx > 1e-4f) t = std::min(t, (Wx - p.x) / dx);
        else if (dx < -1e-4f) t = std::min(t, (-Wx - p.x) / dx);
        if (dy > 1e-4f) t = std::min(t, (Wy - p.y) / dy);
        else if (dy < -1e-4f) t = std::min(t, (-Wy - p.y) / dy);
        return std::max(0.0f, t);
    };
    // big limbs carry the trunk's bark a little way out
    const uint8_t cLimbBig = oak ? cA   // an oak's limbs are its trunk's bark
                             : (kind == kPgJeffrey && !young) ? cB
                             : (kind == kPgSugarPine || kind == kPgRedFir || upPine || pgIsRockies(kind) || hem) ? cA
                                                                                                           : cLimb;
    auto foliage = [&](PgV3 p, PgV3 e, PgV3 td, float bright, float tl) {
        hs = pgHash(hs + 1u);
        if (dfir) {
            dfSpray(p, e, bright, hs, curU);
        } else if (cedarHang) {
            cedarSpray(p, e, bright, hs, curU);
        } else if (fir) {
            spray(p, e, bright, hs);
        } else if (hem) {
            hemSpray(p, e, bright, hs);
        } else {
            tuft(e, td, sp.tuftLen, sp.tuftN, bright, hs);
            if (tl > 3.0f && pgHashF(hs >> 5) < 0.5f)
                tuft(p + td * (tl * 0.5f), td, sp.tuftLen * 0.7f, sp.tuftN / 2, bright - 0.1f, hs ^ 0x77u);
        }
    };
    const float zMinTip = 7.0f + fol, zMaxTip = float(H) - 1.5f - fol;

    // THE CROWN CAP -- NO FLAT TOPS (user 2026-09-27: "some of the trees have
    // flat tops: fix this"). A branch tip, a twig end or a pad that rises
    // into the box ceiling is clipped by the grid into a PLATE, and a crown
    // grown by rules that know only the box meets the ceiling across its whole
    // width. So every stem's top is an APEX -- the tip of its leader, or of
    // its dead spike or broken stub -- and nothing live may rise above a
    // surface falling away from the nearest apex: a cone near the tip (the
    // leader always stands clear) rounding into a dome. Limbs high in the
    // crown are shortened to stay under it, tips and twig ends are held a
    // foliage length below it, and pads grow only beneath it, so an old
    // Jeffrey is a rounded dome of clumps and a candelabra has one pointed top
    // per leader. capRc is the dome's radius of curvature: tight for the
    // spires, broad for the old-growth forms.
    size_t tallest = 0;
    for (size_t ai = 0; ai < ax.size(); ++ai)
        if (ax[ai].z1 > ax[tallest].z1 && !ax[ai].dead) tallest = ai;
    auto tipZOf = [&](size_t ai) {
        const PgAxis &a = ax[ai];
        if (a.dead || a.broken || a.deadAbove < 1e8f) return float(a.z1);
        if (a.oakTop) return ai == tallest ? float(H - 1) : std::min(float(H - 1), float(a.oakZ1) + leaderLen);
        return ai == tallest ? float(H - 1) : std::min(float(H - 1), float(a.z1) + leaderLen);
    };
    std::vector<PgV3> apex;
    for (size_t ai = 0; ai < ax.size(); ++ai) {
        const PgV3 c = ax[ai].at(float(ax[ai].z1));
        apex.push_back(PgV3{c.x, c.y, tipZOf(ai)});
    }
    // (a lodgepole is a narrow pointed tree whatever its crown form)
    // (an oak's crown is a broad round dome, broadest when open-grown; a
    // hickory's a narrow rounded column)
    const float capRc = oak ? float(std::max(hx, hy)) * (openOak ? 0.8f : form == kPgColumn || form == kPgHigh ? 0.4f : 0.5f)
                        : float(std::max(hx, hy)) *
                        (form == kPgSpire || form == kPgColumn || form == kPgHigh || kind == kPgLodgepole ? 0.3f
                         : form == kPgUmbrella || form == kPgSparse               ? 0.75f
                         : form == kPgArms                                         ? 0.55f
                                                                                   : 0.45f);
    // The cone near the apex is steeper on the pointed forms; the surface is
    // LUMPY (value noise round the apex, a foliage length either way), so the
    // dome breaks into clumps with tips poking up rather than a smooth lid.
    const float capCone = form == kPgUmbrella || form == kPgSparse ? 0.3f
                          : form == kPgArms                           ? 0.4f
                          : broad                                      ? 0.45f   // a broadleaf's crown is rounded
                          : oak                                        ? (openOak ? 0.12f : 0.4f)
                          : kind == kPgJeffrey || kind == kPgWhitebark || kind == kPgPonderosa ? 0.65f   // (ponderosa: Jeffrey's twin)
                          : pgIsBasin(kind) || kind == kPgLimber || kind == kPgSierraJuniper ? 0.5f    // the pinyon's, juniper's, limber's rounded tops
                                                                       : 0.8f;   // the pointed species
    const uint32_t capSeed = pgHash(seed ^ 0xc4b5u);
    auto capZ = [&](PgV3 p) {
        float best = -1e9f;
        for (const PgV3 &q : apex) {
            const float dx = p.x - q.x, dy = p.y - q.y;
            const float d2 = dx * dx + dy * dy, d = std::sqrt(d2);
            // lumps grow in away from the apex, and nothing but the leader
            // itself ever reaches the apex's height
            const float lump = (pgNoise3(dx * 0.12f, dy * 0.12f, 0.0f, capSeed) - 0.5f) * 2.0f * fol * std::min(1.0f, d / 12.0f);
            best = std::max(best, std::min(q.z - (d > 1.5f ? 1.5f : 0.0f), q.z - capCone * d - d2 / (2.0f * capRc) + lump));
        }
        return best;
    };
    float limbCx = 0.55f, limbCz = 0.2f;   // where a veteran's limb bends up (kPgBrLimb)
    // A branch: its centreline is returned so a caller can hang a pad or a
    // cone off it. `u` is the height in the crown (0 bottom, 1 top); `dead`
    // makes it a grey skeleton with twig stubs and no needles; `lift` is how
    // far a massive limb (kPgBrLimb) climbs.
    auto branch = [&](PgV3 A, float az, float L, float u, bool dead, float rb, int style, bool mayFork,
                      float lift) -> std::vector<PgV3> {
        const PgV3 hd{std::cos(az), std::sin(az), 0};
        std::vector<PgV3> P;
        curU = u;
        const float pitch = sp.pitchLo + (sp.pitchHi - sp.pitchLo) * u + r.range(-0.12f, 0.12f);
        if (style == kPgBrArm) {
            // A SUGAR PINE ARM: long, near level, kinked where it lost its
            // leading shoot and a side shoot took over; the end turns up.
            const int nk = r.irange(3, 5);
            const float seg = L / float(nk);
            PgV3 p = A;
            float a = az;
            P.push_back(p);
            for (int k = 0; k < nk; ++k) {
                a += r.range(-0.28f, 0.28f);
                const bool last = k == nk - 1;
                const float dz = seg * (pitch * 0.4f + r.range(-0.12f, 0.1f)) + (last ? seg * r.range(0.2f, 0.45f) : 0.0f);
                PgV3 q = p + PgV3{std::cos(a), std::sin(a), 0} * seg + PgV3{0, 0, dz};
                q.z = std::clamp(std::min(q.z, capZ(q) - fol), zMinTip, zMaxTip);
                const int ns = std::max(1, int(seg / 2.0f));
                for (int j = 1; j <= ns; ++j) P.push_back(p + (q - p) * (float(j) / float(ns)));
                p = q;
            }
        } else {
            PgV3 B, C;
            // (the curve's random factors drawn once, in the order they always were -- see the cut back below)
            const float fDip = style == kPgBrLimb ? 0.0f : r.range(0.6f, 1.3f);
            const float fRise = style == kPgBrLimb ? 0.0f : r.range(0.7f, 1.3f);
            auto shape = [&](float Ln) {
                if (style == kPgBrLimb) {
                    // A VETERAN'S LIMB: out, then up -- the upcurve of an old pine
                    B = A + hd * Ln + PgV3{0, 0, lift};
                    C = A + hd * (Ln * limbCx) + PgV3{0, 0, lift * limbCz};
                } else {
                    const float dip = Ln * sp.dip * (1.0f - 0.6f * u) * fDip;
                    const float up = style == kPgBrUp ? 0.35f : (hem ? 0.05f : 0.25f);
                    const float rise = Ln * (sp.rise + up * u) * fRise * (dead ? 0.3f : 1.0f);
                    B = A + hd * Ln + PgV3{0, 0, Ln * pitch + rise};
                    C = A + hd * (Ln * 0.5f) + PgV3{0, 0, Ln * pitch * 0.5f - dip};
                }
                B.z = std::clamp(std::min(B.z, capZ(B) - fol), zMinTip, zMaxTip);
                C.z = std::max(std::min(C.z, capZ(C) - fol * 0.5f), 6.0f);
            };
            shape(L);
            // NO LIMB HANGING DOWN OUT OF THE CROWN (user 2026-10-29, deck trees 6 and 15: "a limb sticking out awkwardly
            // ... remove that limb"): a limb longer than the crown reached past its outline, and the tip, held under the
            // outline (capZ), was pulled down its steep edge -- a long limb bent to the ground. Cut back (a fifth at a
            // time, to a third at most) until its tip falls no more than half what it reaches out; the hemlock's
            // drooping sprays are its own and stay. 5 limbs in all: slots 5, 8, 14, 55, 56
            // ...and an UPSWEPT species' limb (limber, whitebark, pinyon, juniper: kPgBrUp) no more than a quarter -- its
            // limbs sweep up, never hang (user 2026-10-29, deck 73's limber pine: "has an awkward limb: remove it")
            // ...and an ASPEN's not at all (its limbs are short, stiff and upswept -- user 2026-10-29, deck 142's twin aspen:
            // a 10 m limb out past the crown, hanging: 14 such limbs on 9 aspens)
            // (...and the western redcedar's DROOP is its J -- 2026-11-27: 0.5 cut its limbs back into a plain fir cone)
            // (...and the Douglas-fir's low limbs SAG and turn up at the tip -- 2026-11-27 night: at 0.5 every low limb was
            //  cut back to a third, the crown's foot came out narrow and the width promise sent one lone limb to the wall)
            const float dropMax = style == kPgBrAspen ? 0.05f : style == kPgBrUp ? 0.25f : kind == kPgWRedcedar ? 0.85f
                                  : dfir ? 0.8f : 0.5f;
            if (!hem)
                for (int cut = 0; cut < 5; ++cut) {
                    const float reach = std::sqrt((B.x - A.x) * (B.x - A.x) + (B.y - A.y) * (B.y - A.y));
                    // (an aspen's reach no more than 0.6 of its box's half: its crown is a narrow column -- a limb out past
                    //  it is the one that stuck out, level or not)
                    const bool tooFar = style == kPgBrAspen && reach > 0.6f * float(hx);
                    if (reach < 15.0f || (B.z >= A.z - dropMax * reach && !tooFar)) break;
                    L *= 0.8f;
                    shape(L);
                }
            const int n = std::max(2, int(std::ceil(L / 2.0f)));
            for (int i = 0; i <= n; ++i) P.push_back(pgBez(A, C, B, float(i) / float(n)));
            if (hem && !dead) {
                // the pendulous tip
                const PgV3 T = B + hd * (L * 0.12f) + PgV3{0, 0, -L * 0.12f};
                P.push_back(B + (T - B) * 0.5f);
                P.push_back(PgV3{T.x, T.y, std::max(T.z, zMinTip - 1.0f)});
            }
        }
        std::vector<float> cum(P.size(), 0.0f);
        for (size_t i = 1; i < P.size(); ++i) cum[i] = cum[i - 1] + pgLen(P[i] - P[i - 1]);
        const float total = std::max(1.0f, cum.back());
        auto atArc = [&](float sA, PgV3 *tan) {
            size_t i = 1;
            while (i + 1 < P.size() && cum[i] < sA) ++i;
            const float seg = std::max(1e-4f, cum[i] - cum[i - 1]);
            const float t = std::clamp((sA - cum[i - 1]) / seg, 0.0f, 1.0f);
            if (tan) *tan = pgNorm(P[i] - P[i - 1]);
            return P[i - 1] + (P[i] - P[i - 1]) * t;
        };
        // wood
        for (size_t i = 0; i + 1 < P.size(); ++i) {
            const float t0 = cum[i] / total, t1 = cum[i + 1] / total;
            const float ra = rb * (1.0f - 0.8f * t0), rc = rb * (1.0f - 0.8f * t1);
            pgLimb(g, P[i], P[i + 1], ra, rc, dead ? cDead : (ra > 1.3f ? cLimbBig : cLimb));
        }
        const float bright = 0.25f + 0.45f * u;
        const bool bigLimb = style == kPgBrLimb || style == kPgBrArm;
        // (a Douglas-fir's foliage runs most of the limb's length: its epicormic shoots keep re-clothing the inner branch --
        //  Ishii & Ford 2001, they "distribute foliage more uniformly within branches")
        const float tw0 = dead ? 0.4f : (bigLimb ? 0.5f : (dfir ? 0.12f : (L > 14.0f ? sp.twigFrom : 0.1f)));
        const float gap = sp.twigGap * r.range(0.85f, 1.15f) * (style == kPgBrLimb ? 1.3f : 1.0f);
        int side = (r.next() & 1u) ? 1 : -1;
        for (float sA = tw0 * total; sA < total - 1.0f; sA += gap) {
            const float t = sA / total;
            PgV3 tan;
            const PgV3 p = atArc(sA, &tan);
            const PgV3 perp = pgNorm(PgV3{-tan.y, tan.x, 0});
            side = -side;
            const float a = r.range(0.7f, 1.25f);
            const float up = style == kPgBrUp ? 0.9f : sp.twigUp;
            const PgV3 td = pgNorm(tan * std::cos(a) + perp * (std::sin(a) * float(side)) + PgV3{0, 0, up * r.range(0.5f, 1.2f)});
            // a fir's sprays are a flat fan, longest mid-branch; a pine's
            // twigs shorten toward the tip
            const float along = fir ? 0.45f + 0.55f * std::sin(kPgPi * t)
                                : hem ? 0.5f + 0.5f * std::sin(kPgPi * t)
                                      : 1.0f - 0.45f * t;
            // a short upper branch has short twigs: the spire comes to a point
            const float tl = sp.twigLen * r.range(0.6f, 1.15f) * along * std::min(1.0f, 0.15f + L / 20.0f);
            // a dead limb keeps only some of its twigs, snapped short
            if (dead && pgHashF(pgHash(hs += 3u)) < 0.5f) continue;
            PgV3 e = p + td * (dead ? tl * 0.35f : tl);
            e.z = std::max(std::min(e.z, capZ(e) - fol), 7.0f);
            pgLine(p, e, [&](int x, int y, int z, float) { g.put(x, y, z, dead ? cDead : cLimb); });
            if (dead) {
                if (pgHashF(pgHash(hs += 7u)) < 0.4f) lichenAt(e + PgV3{0, 0, 1}, hs);
                continue;
            }
            foliage(p, e, td, bright, tl);
            // TERTIARY: a long twig throws its own side shoot
            if (tl > 3.5f && r.f() < 0.45f) {
                const PgV3 q = p + td * (tl * r.range(0.35f, 0.6f));
                const float rot = r.range(0.5f, 0.9f) * ((r.next() & 1u) ? 1.0f : -1.0f);
                const PgV3 td2 = pgNorm(PgV3{td.x * std::cos(rot) - td.y * std::sin(rot),
                                             td.x * std::sin(rot) + td.y * std::cos(rot), td.z + 0.1f});
                PgV3 e2 = q + td2 * (tl * r.range(0.4f, 0.6f));
                e2.z = std::max(std::min(e2.z, capZ(e2) - fol), 7.0f);
                pgLine(q, e2, [&](int x, int y, int z, float) { g.put(x, y, z, cLimb); });
                foliage(q, e2, td2, bright - 0.05f, tl * 0.5f);
            }
        }
        if (lichen && dead)
            for (size_t i = 0; i < P.size(); i += 2)
                if (pgHashF(pgHash(hs += 13u)) < 0.35f) lichenAt(P[i] + PgV3{0, 0, 1.0f + rb * 0.8f}, hs);
        if (dead) return P;
        PgV3 tanE;
        const PgV3 B = atArc(total, &tanE);
        const PgV3 tipDir = pgNorm(tanE + PgV3{0, 0, hem ? -0.3f : 0.4f});
        hs = pgHash(hs + 1u);
        if (dfir) {
            const float tipL = 2.5f * std::min(1.0f, 0.3f + L / 10.0f);
            dfSpray(atArc(total * 0.55f, nullptr), B + tipDir * tipL, bright + 0.1f, hs, u);
            pgLine(B, B + tipDir * tipL, [&](int x, int y, int z, float) { g.put(x, y, z, cLimb); });
        } else if (cedarHang) {
            cedarSpray(atArc(total * 0.5f, nullptr), B, bright + 0.1f, hs, u);
        } else if (fir) {
            spray(atArc(total * 0.4f, nullptr), B, bright, hs);
            const float tipL = 2.5f * std::min(1.0f, 0.3f + L / 10.0f);
            spray(B, B + tipDir * tipL, bright + 0.1f, hs ^ 9u);
            pgLine(B, B + tipDir * tipL, [&](int x, int y, int z, float) { g.put(x, y, z, cLimb); });
        } else if (hem) {
            hemSpray(atArc(total * 0.5f, nullptr), B, bright, hs);
        } else {
            tuft(B, tipDir, sp.tuftLen * 1.15f, sp.tuftN + 4, bright + 0.1f, hs);
        }
        // CONES
        {
            const float cr = r.f();
            const bool many = has(kPgCones);
            switch (kind) {
                case kPgBirch:
                case kPgQAspen:
                case kPgWhiteOak:
                case kPgBurOak:
                case kPgRedOak:
                case kPgBlackOak:
                case kPgHickory:
                case kPgHardwood:
                case kPgTulip:
                case kPgKukui:
                case kPgHau:
                case kPgMonkeypod:
                case kPgIronwood:
                case kPgOhia:
                    break;   // no cones on a broadleaf
                case kPgSugarPine:
                    if (u > 0.45f && cr < (many ? 0.35f : 0.12f)) hangCone(B, r.irange(3, 5), true);
                    break;
                case kPgWhitePine:
                    if (u > 0.55f && cr < (many ? 0.45f : 0.12f)) hangCone(B, r.irange(2, 3), false);
                    break;
                case kPgRedFir:
                case kPgSubFir:   // (FEIS: "erect, borne near the top of the crown")
                    if (u > 0.72f && cr < (many ? 0.6f : 0.12f)) uprightCone(atArc(total * r.range(0.3f, 0.6f), nullptr));
                    break;
                case kPgEngSpruce:
                case kPgBlueSpruce:   // light brown cones hanging in the upper crown
                    if (u > 0.6f && cr < (many ? 0.4f : 0.08f)) hangCone(B, 2, false);
                    break;
                case kPgJeffrey:
                    if (!young && u > 0.45f && cr < (many ? 0.35f : 0.1f)) hangCone(B, 2, true);
                    break;
                case kPgWhitebark:
                    if (u > 0.4f && cr < (many ? 0.15f : 0.04f)) uprightCone(B);
                    break;
                case kPgPinyon:    // small round cones at the shoot tips
                    if (u > 0.4f && cr < (many ? 0.25f : 0.06f)) uprightCone(B);
                    break;
                case kPgJuniper:   // the berries, many and small, all through the outer crown
                    if (cr < (many ? 0.45f : 0.12f)) uprightCone(B);
                    break;
                default:
                    if (u > 0.4f && cr < 0.2f) hangCone(B, 2, false);
                    break;
            }
        }
        // brooms sit mostly in the lower crown, out toward the limb ends,
        // where they show as dark clots against the sky
        if (has(kPgBrooms) && r.f() < (u < 0.5f ? 0.3f : 0.1f))
            broom(atArc(total * r.range(0.55f, 0.9f), nullptr), r.range(4.0f, 7.0f) * std::clamp(s, 0.7f, 1.3f),
                  pgHash(hs += 0x51u));
        // long lower limbs of a pine fork once or twice: its clumps are forks
        if (mayFork && L > 16.0f && !fir && !hem) {
            const int nf = L > 26.0f ? 2 : 1;
            for (int k = 0; k < nf; ++k) {
                const float t = r.range(0.4f, 0.7f);
                const PgV3 p = atArc(total * t, nullptr);
                const float faz = az + r.range(0.35f, 0.8f) * ((k & 1) ? -1.0f : 1.0f);
                const float fl = std::min(L * (1.0f - t) * r.range(0.55f, 0.85f), wallDist(p, faz) - fol);
                if (fl < 3.0f) continue;
                const PgV3 fh{std::cos(faz), std::sin(faz), 0};
                PgV3 fb = p + fh * fl + PgV3{0, 0, fl * (0.35f + sp.rise)};
                fb.z = std::clamp(std::min(fb.z, capZ(fb) - fol), zMinTip, zMaxTip);
                const PgV3 fc = p + fh * (fl * 0.5f) + PgV3{0, 0, -fl * 0.05f};
                const float fr = std::max(0.0f, rb * 0.4f);
                pgLimb(g, p, fc, fr, fr * 0.6f, cLimb);
                pgLimb(g, fc, fb, fr * 0.6f, 0.0f, cLimb);
                for (float s2 = 0.3f; s2 < 1.0f; s2 += gap / std::max(4.0f, fl)) {
                    const PgV3 q = pgBez(p, fc, fb, s2);
                    const PgV3 tn = pgBezTan(p, fc, fb, s2);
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
        return P;
    };

    // A FOLIAGE PAD at the end of a veteran's limb, grown by space
    // colonisation from the limb's outer part into an ellipsoid of attraction
    // points: the clumped cloud of an old pine's crown, with its own secondary
    // and tertiary branching and the light through it. Returns the tips.
    auto pad = [&](const std::vector<PgV3> &P, size_t i0, PgV3 E, float prx, float prz, float bright, float rWood) {
        PgRng pr(pgHash(hs += 0x9e37u));
        std::vector<PgNode> nodes;
        for (size_t i = std::min(i0, P.size() - 1); i < P.size(); i += 2) {
            PgNode n;
            n.p = P[i];
            n.parent = nodes.empty() ? -1 : int(nodes.size() - 1);
            if (n.parent >= 0) ++nodes[size_t(n.parent)].kids;
            nodes.push_back(n);
        }
        const size_t nSeed = nodes.size();
        const float vol = 4.19f * prx * prx * prz;
        const int na = std::clamp(int(vol * 0.025f), 20, int(600.0f * gr * gr * gr));
        std::vector<PgV3> at;
        for (int tries = 0; tries < na * 4 && int(at.size()) < na; ++tries) {
            const PgV3 q{pr.range(-1, 1), pr.range(-1, 1), pr.range(-1, 1)};
            if (pgDot(q, q) > 1.0f) continue;
            const PgV3 p = E + PgV3{q.x * prx, q.y * prx, q.z * prz + prz * 0.35f};
            // a pad's tip tufts reach 1.15 tuft lengths past its attractors
            if (p.z < 10.0f || p.z > std::min(float(H) - 1.0f - fol * 0.6f, capZ(p) - sp.tuftLen * 1.2f - 1.0f)) continue;
            if (std::fabs(p.x) > float(hx) - fol || std::fabs(p.y) > float(hy) - fol) continue;
            at.push_back(p);
        }
        pgColonize(nodes, at, 1.6f, std::max(5.0f, prx * 0.7f), 2.4f, 36, PgV3{0, 0, 0.12f}, pr);
        // growth can overshoot an attraction point: the new nodes are held
        // under the cap too, a tip tuft's reach below it
        for (size_t i = nSeed; i < nodes.size(); ++i)
            nodes[i].p.z = std::min(nodes[i].p.z, capZ(nodes[i].p) - sp.tuftLen * 1.25f - 1.5f);
        for (size_t i = nSeed; i < nodes.size(); ++i) {
            const PgNode &n = nodes[i];
            const PgV3 q = nodes[size_t(n.parent)].p;
            const float rr = std::min(rWood * 0.7f, 0.32f * std::sqrt(float(n.tips)) - 0.3f);
            if (rr > 0.4f) pgLimb(g, q, n.p, rr, rr, cLimb);
            else pgLine(q, n.p, [&](int x, int y, int z, float) { g.put(x, y, z, cLimb); });
        }
        std::vector<PgV3> tips;
        for (size_t i = nSeed; i < nodes.size(); ++i) {
            const PgNode &n = nodes[i];
            if (n.kids && pr.f() > 0.3f) continue;
            const PgV3 q = nodes[size_t(n.parent)].p;
            const PgV3 d = pgNorm(n.p - q + PgV3{0, 0, 0.6f});
            hs = pgHash(hs + 1u);
            const float b = bright + 0.25f * (n.p.z - E.z) / std::max(1.0f, prz);
            if (dfir) dfSpray(q, n.p + d, b, hs, curU);
            else if (cedarHang) cedarSpray(q, n.p + d, b, hs, curU);
            else if (fir) spray(q, n.p + d, b, hs);
            else tuft(n.p, d, sp.tuftLen * (n.kids ? 0.8f : 1.15f), n.kids ? sp.tuftN / 2 : sp.tuftN + 2, b, hs);
            if (!n.kids) tips.push_back(n.p);
        }
        return tips;
    };

    // -- THE CROWN ---------------------------------------------------------------
    const float cpE = r.range(0.85f, 1.1f), uc = r.range(0.66f, 0.8f);
    const float rt = (kind == kPgJeffrey && old > 0.1f) ? r.range(2.2f, 3.6f) : r.range(1.2f, 2.2f);
    auto profile0 = [&](float u) -> float {
        switch (form) {
            case kPgSpire: return std::pow(1.0f - u, cpE) * (0.82f + 0.18f * std::min(1.0f, u * 6.0f));
            case kPgColumn: return u < uc ? 1.0f - 0.2f * u / uc : 0.8f * std::pow((1.0f - u) / (1.0f - uc), 0.85f);
            case kPgHigh: return std::pow(1.0f - u, 0.85f);
            case kPgFull: return std::pow(1.0f - u, 0.95f);
            case kPgDome: return std::sqrt(std::max(0.0f, 1.0f - u * u)) * (0.65f + 0.35f * std::min(1.0f, u * 3.0f));
            default: {
                const float sm = std::clamp(u / 0.35f, 0.0f, 1.0f);
                return std::pow(std::max(0.0f, 1.0f - std::pow(u, rt)), 0.75f) * (0.55f + 0.45f * sm * sm * (3 - 2 * sm));
            }
        }
    };
    // Normalised so the widest whorl reaches the envelope: the box is the
    // crown's, and a crown that never reaches it gets a lone branch to the
    // wall from the fix-up below -- the thing that makes a tree look drawn.
    float pMax = 1e-3f, uMax = 0.0f;
    for (int i = 0; i <= 64; ++i) {
        const float p = profile0(float(i) / 64.0f);
        if (p > pMax) pMax = p, uMax = float(i) / 64.0f;
    }
    auto profile = [&](float u) { return profile0(u) / pMax; };
    auto maskAz = [&](const PgAxis &a, float az) {
        float m = 1.0f;
        if (a.away > 0.0f) m *= 1.0f - a.away * 0.5f * (1.0f - std::cos(az - a.awayAz));
        const float d = std::cos(az - leeAz);
        if (flag) m *= d > -0.25f ? 0.3f + 0.7f * std::pow((d + 0.25f) / 1.25f, 0.8f) : 0.0f;
        if (oneSide) m *= 1.0f - sideAmt * 0.5f * (1.0f - d);
        return m;
    };
    float skip = sp.skip, whorlSkip = 0.04f, jitA = sp.jitA, jitB = sp.jitB, brokenP = 0.0f;
    int nbA = sp.nbA, nbB = sp.nbB;
    float gapA = sp.gapA, gapB = sp.gapB;
    if (has(kPgDense)) skip *= 0.4f, nbB += 1, gapA *= 0.8f, gapB *= 0.8f;
    if (has(kPgStunted)) gapA *= 0.7f, gapB *= 0.75f, sp.rMaxPerM *= 1.8f, jitA = std::min(jitA, 0.45f);
    if (has(kPgGappy)) whorlSkip = 0.3f, skip = std::min(0.6f, skip * 1.6f);
    if (has(kPgSnags)) brokenP = 0.12f, sp.deadChance = std::min(0.9f, sp.deadChance + 0.25f), sp.deadFrac += 0.15f;
    // (a Douglas-fir's self-pruning is its high crown base now -- crownBase -- so the live crown above it is not killed a
    //  second time: at the snags' 20% / 40% three in four of the 61 m giant's lowest limbs were grey -- 2026-11-27 night)
    if (dfir) sp.deadFrac = std::min(sp.deadFrac, 0.08f), sp.deadChance = std::min(sp.deadChance, 0.3f);
    if (kind == kPgJeffrey) skip = std::min(0.62f, skip * (1.0f + 0.5f * old));
    if (form == kPgUmbrella || form == kPgSparse) skip = 0.8f, jitA = 0.25f, jitB = 0.55f;
    if (form == kPgArms) skip = 0.5f, jitA = 0.3f, jitB = 0.6f;
    if (form == kPgHigh) sp.deadFrac = 0.0f;
    if (has(kPgThin)) skip = std::min(0.7f, skip * 1.8f), whorlSkip = std::max(whorlSkip, 0.15f);
    if (snag) skip = std::max(skip, 0.45f), whorlSkip = std::max(whorlSkip, 0.2f);   // limbs fall off a snag
    // A FLAG is carved by the prevailing wind on a ridge: the survivors are
    // the leeward limbs, long and near level, low on a leaning stem.
    if (flag) sp.pitchLo -= 0.12f, sp.pitchHi -= 0.3f, jitA = std::max(jitA, 0.8f);
    const int style0 = sp.style;
    const float padS = std::clamp(std::sqrt(s), 0.8f, 1.4f);
    const float clumpP = young ? 0.0f
                         : has(kPgStunted) && !fir && !hem ? 0.6f
                         : kind == kPgJeffrey   ? 0.55f
                         : kind == kPgSugarPine ? 0.6f
                         : kind == kPgWhitePine ? (old > 0.2f ? 0.35f : 0.1f)
                         // A BROADLEAF'S LIMBS END IN CLUMPS -- the sympodial
                         // lumps of a birch's crown, grown by the same
                         // colonisation as an old pine's pads.
                         : broad                ? (has(kPgThin) ? 0.45f : 0.8f)
                         // an oak's limbs end in the dense clumps of its crown
                         : oak                  ? (has(kPgThin) ? 0.45f : 0.8f)
                                                : 0.0f;

    // mode 0: a whorl branch; mode 2: a branch right to the box wall
    auto spawn = [&](size_t ai, float z, float az, float jit, int mode) {
        const PgAxis &a = ax[ai];
        const float u = std::clamp((z - a.cLo) / std::max(1.0f, a.cHi - a.cLo), 0.0f, 1.0f);
        const float rad = a.rad(z);
        const PgV3 A = a.at(z) + PgV3{std::cos(az), std::sin(az), 0} * (rad * 0.5f);
        // THE KRUMMHOLZ SKIRT: at treeline the wind kills every shoot that
        // stands above the winter snow, and the snow shields what is under it
        // -- so a flagged whitebark keeps a dense mat all round its foot and
        // flags only above it.
        // (...and the Rockies' FLAG FORM -- FEIS, subalpine fir: "an upright trunk rises above a krummholz-like mat,
        //  branches only on the leeward side" -- the spruces and firs flag over a mat too)
        const bool skirt = ((flag && (upPine || hem || (fir && pgIsRockies(kind)))) || (hem && has(kPgTwin))) && u < 0.28f;
        const float m = skirt ? 1.0f : maskAz(a, az);
        bool dead = a.dead || z > a.deadAbove;
        if (mode == 0 && m < 0.12f) {
            if (!flag || r.f() > 0.35f) return;
            dead = true;  // the windward side of a flag: grey stubs
        }
        const float c = std::cos(az), sn = std::sin(az);
        const float env = 1.0f / std::sqrt(c * c / (a.rx * a.rx) + sn * sn / (a.ry * a.ry));
        const float wall = wallDist(A, az) / (hem ? 1.12f : 1.0f);
        float L;
        if (mode == 2) L = wallDist(A, az) - 1.0f;
        else if (skirt) L = (wall - fol) * jit * 0.9f - rad * 0.5f;   // the skirt spreads to the box
        else L = std::min((env - fol) * profile(u) * jit * std::max(m, 0.15f), wall - fol) - rad * 0.5f;
        L = std::max(H < 60 ? 0.8f : 1.5f, L);
        // under the crown cap a high limb is shortened, not bent down into it
        const PgV3 hd{c, sn, 0.0f};
        if (mode != 2)
            for (int k = 0; k < 14 && L > 2.5f && capZ(A + hd * L) - fol < A.z; ++k) L *= 0.88f;
        if (mode == 0) dead = dead || (u < sp.deadFrac && r.f() < sp.deadChance);
        const bool broken = mode == 0 && !dead && r.f() < brokenP;
        const float rb = std::min({sp.rMaxPerM * hm, 0.25f + L * 0.03f, rad * 0.6f});
        if (dead) L *= r.range(0.4f, 0.75f);
        if (broken) L *= r.range(0.15f, 0.35f);
        const std::vector<PgV3> P = branch(A, az, L, u, dead || broken, rb, style0, true, 0.0f);
        // CLUMPS: a mature pine's long limb does not end in one tuft but in a
        // clump of its own branchlets -- the open, clumpy crown of an adult
        // Jeffrey or sugar pine, and of an old white pine.
        if (!dead && !broken && mode == 0 && L > ((broad || oak) ? 5.0f : kind == kPgSugarPine || has(kPgStunted) ? 8.0f : 16.0f) &&
            r.f() < clumpP) {
            const float prx = std::min(L * r.range(0.16f, 0.24f) + 2.0f, 12.0f * padS);
            pad(P, P.size() * 6 / 10, P.back(), prx, prx * r.range(0.45f, 0.6f), 0.3f + 0.45f * u, rb);
        }
    };

    // -- THE OAK CROWN: SCAFFOLD LIMBS ------------------------------------------------
    //
    // An oak is not whorled. Its bole runs up clear and then DIVIDES -- low and
    // into four to six huge limbs flung out near level when it grew in the
    // open (the savanna oak, as wide as it is tall), higher and into three or
    // four climbing ones in a stand -- and each limb goes out in a zig-zag, a
    // kink wherever a shoot died and a side bud took over, throwing secondary
    // limbs to either side that end in the dense clumps of leaves the crown is
    // made of. So here, for each crown stem: the scaffold limbs from the fork,
    // thick, sinuous and bark-coloured; their secondaries (pgTree's own
    // branch(), twigs and leaf clusters); a clump at every end (pad, space
    // colonisation); then the whorl loop below fills the crown above the fork
    // with the central stem's lesser limbs. A limb can be dead and snapped
    // (kPgDeadLimb), the top limbs' tips dead above the leaves (kPgSpike: the
    // stag-headed oak), and a savanna oak can carry one huge low limb out to
    // the rim (kPgLowLimb).
    if (oak && !young) {
        // bark carried out along a limb in streaks; dead wood grey
        auto limbCol = [&](int x, int y, int z, float rr, bool dead) -> uint8_t {
            const float n = pgNoise3(float(x) * 0.3f, float(y) * 0.3f, float(z) * 0.3f, bs ^ 0x0A4Bu);
            if (dead) return n > 0.62f ? cLimb : cDead;
            if (rr < 1.2f) return cLimb;
            return n < 0.5f ? cA : n < 0.68f ? cB : cFis;
        };
        auto oakLimb = [&](PgV3 a, PgV3 b, float ra, float rb2, bool dead) {
            pgLine(a, b, [&](int x, int y, int z, float) { g.put(x, y, z, limbCol(x, y, z, ra, dead)); });
            const float rm = std::max(ra, rb2) + 1.0f;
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
                        const float rr = ra + (rb2 - ra) * t + 0.35f;
                        if (pgDot(dd, dd) <= rr * rr) g.put(x, y, z, limbCol(x, y, z, rr, dead));
                    }
        };
        const float padMax = 10.0f * padS;
        // `top`: one of the limbs the stem ends in, climbing steeply to make
        // the crown's top; `low`: the savanna oak's long low limb
        // `lead`: the top limb that goes on to the apex and ends in the
        // crown's highest clump, so the top is a point and not a plateau
        // `toWall`: out to the box wall at the ordinary climb (the width promise)
        auto scaffold = [&](size_t ai, float z, float az, float u, float m, bool deadL, bool stagTip, bool low, bool top,
                            bool lead = false, bool toWall = false) {
            const PgAxis &a = ax[ai];
            const float c = std::cos(az), sn = std::sin(az);
            const PgV3 dir{c, sn, 0.0f}, perp{-sn, c, 0.0f};
            const float rad = a.rad(z);
            const PgV3 A = a.at(z) + dir * (rad * 0.4f);
            const float env = 1.0f / std::sqrt(c * c / (a.rx * a.rx) + sn * sn / (a.ry * a.ry));
            const float padR = std::min(3.0f + env * 0.22f, padMax);   // the end clump
            const float przE = padR * r.range(0.65f, 0.8f);   // an oak's clumps are rounded, not a pine's pads
            float reach = (low || toWall) ? wallDist(A, az) - fol - padR * 0.4f
                          : top ? env * r.range(0.3f, 0.55f) * std::max(m, 0.45f)
                                : env * r.range(0.72f, 0.95f) * std::max(m, 0.45f) - padR * 0.4f;
            reach = std::min(reach, wallDist(A, az) - fol - padR * 0.6f);
            // under the crown cap a limb is shortened, not bent down into it
            for (int k = 0; k < 14 && !top && reach > 5.0f && capZ(A + dir * reach) - przE * 1.4f - fol < A.z + 2.0f; ++k)
                reach *= 0.88f;
            if (reach < 5.0f) return;
            // how steeply it climbs: an open-grown oak's lowest limbs run out
            // near level, a stand oak's climb, a hickory's climb steeply
            float elev = low ? r.range(0.03f, 0.12f)
                         : top ? r.range(1.6f, 3.2f)
                         : openOak ? 0.1f + 0.8f * u + r.range(-0.06f, 0.1f)
                         : form == kPgSparse ? 0.3f + 0.8f * u + r.range(-0.1f, 0.1f)
                                             : 0.3f + 0.9f * u + r.range(-0.1f, 0.15f);
            if (kind == kPgHickory || form == kPgColumn || form == kPgHigh) elev += 0.5f;
            PgV3 E = A + dir * reach + PgV3{0.0f, 0.0f, reach * elev};
            if (lead) {
                const PgV3 ap = a.at(float(a.z1));
                E = PgV3{ap.x + r.range(-1.5f, 1.5f), ap.y + r.range(-1.5f, 1.5f), tipZOf(ai) - sp.tuftLen * 1.2f};
            } else {
                E.z = stagTip ? std::min(float(H) - 4.0f, capZ(E) - 1.0f)   // dead, standing out of the leaves
                              : std::min(E.z, capZ(E) - przE * 1.4f - fol);
                E.z = std::clamp(E.z, std::max(zMinTip, 10.0f), zMaxTip);
            }
            const float len = pgLen(E - A);
            const int nseg = std::clamp(int(len / 9.0f), 3, 10);
            // THE ZIG-ZAG: each joint stepped to alternate sides of the line
            const float kinkAmp = r.range(0.22f, 0.38f) * len / float(nseg);
            // a long near-level limb bows down mid-way and turns up at its end
            const float sag = (low || (openOak && u < 0.35f)) ? r.range(0.05f, 0.1f) * reach : 0.0f;
            const float limX = float(hx) - 1.0f - fol, limY = float(hy) - 1.0f - fol;
            std::vector<PgV3> K{A};
            int side = (r.next() & 1u) ? 1 : -1;
            for (int k = 1; k <= nseg; ++k) {
                const float t = float(k) / float(nseg);
                PgV3 q = A + (E - A) * t;
                q.z -= sag * std::sin(kPgPi * t);
                if (k < nseg) {
                    q = q + perp * (float(side) * kinkAmp * r.range(0.6f, 1.2f));
                    q.z += r.range(-0.5f, 0.5f) * kinkAmp;
                }
                side = -side;
                q.x = std::clamp(q.x, -limX, limX), q.y = std::clamp(q.y, -limY, limY);
                q.z = std::clamp(std::min(q.z, capZ(q) - fol), 8.0f, zMaxTip);
                K.push_back(q);
            }
            std::vector<float> cum(K.size(), 0.0f);
            for (size_t i = 1; i < K.size(); ++i) cum[i] = cum[i - 1] + pgLen(K[i] - K[i - 1]);
            const float total = std::max(1.0f, cum.back());
            const float rb0 = std::max(1.0f, rad * (openOak ? r.range(0.5f, 0.62f) : r.range(0.4f, 0.54f)) * (low ? 0.85f : 1.0f));
            auto radAt = [&](float t) { return std::max(0.5f, rb0 * (1.0f - 0.62f * t)); };
            // a dead limb snapped part-way out; a stag-headed top dead past here
            const int keepSeg = deadL ? std::max(1, int(float(nseg) * r.range(0.4f, 0.7f))) : nseg;
            const float deadFrom = stagTip ? r.range(0.55f, 0.72f) : 2.0f;
            for (int i = 0; i < keepSeg; ++i) {
                const float t0 = cum[size_t(i)] / total, t1 = cum[size_t(i) + 1] / total;
                oakLimb(K[size_t(i)], K[size_t(i) + 1], radAt(t0), radAt(t1), deadL || t0 >= deadFrom);
            }
            auto atK = [&](float sA, PgV3 *tan) {
                size_t i = 1;
                while (i + 1 < K.size() && cum[i] < sA) ++i;
                const float sg = std::max(1e-4f, cum[i] - cum[i - 1]);
                const float t = std::clamp((sA - cum[i - 1]) / sg, 0.0f, 1.0f);
                if (tan) *tan = pgNorm(K[i] - K[i - 1]);
                return K[i - 1] + (K[i] - K[i - 1]) * t;
            };
            // SECONDARY LIMBS, to alternate sides, each ending in a clump
            const float gap2 = r.range(5.0f, 8.0f) * std::clamp(std::sqrt(s), 0.8f, 1.3f);
            const float endArc = cum[size_t(keepSeg)];
            int sd = (r.next() & 1u) ? 1 : -1;
            for (float sA = total * (openOak ? 0.15f : 0.2f); sA < endArc - 2.0f; sA += gap2 * r.range(0.75f, 1.25f)) {
                const float t = sA / total;
                PgV3 tn;
                const PgV3 p = atK(sA, &tn);
                sd = -sd;
                const bool dS = deadL || t >= deadFrom;
                const float taz = std::atan2(tn.y, tn.x) + float(sd) * r.range(0.5f, 1.15f);
                const PgV3 hd{std::cos(taz), std::sin(taz), 0.0f};
                float L = std::min((total - sA) * r.range(0.35f, 0.6f) + reach * r.range(0.15f, 0.25f),
                                   wallDist(p, taz) - fol - 1.0f);
                // inside the crown's envelope about its stem, and under the cap
                const PgV3 o = a.at(p.z);
                for (int k = 0; k < 12 && L > 3.0f; ++k) {
                    const PgV3 q = p + hd * L;
                    const float ex = (q.x - o.x) / a.rx, ey = (q.y - o.y) / a.ry;
                    if (ex * ex + ey * ey <= 1.0f && capZ(q) - fol > p.z) break;
                    L *= 0.85f;
                }
                if (L < 3.0f) continue;
                if (dS) L *= r.range(0.3f, 0.6f);
                const float uu = std::clamp((p.z - crownBase) / std::max(1.0f, float(H) - crownBase), 0.0f, 1.0f);
                const float rbS = std::max(0.35f, radAt(t) * r.range(0.35f, 0.5f));
                const bool snapped = !dS && has(kPgSnags) && r.f() < 0.12f;
                const std::vector<PgV3> Q = branch(p, taz, snapped ? L * 0.3f : L, uu, dS || snapped, rbS, style0, true, 0.0f);
                if (!dS && !snapped && L > 4.0f && r.f() < clumpP) {
                    const float prx = std::min(L * r.range(0.25f, 0.35f) + 3.0f, padMax);
                    pad(Q, Q.size() * 6 / 10, Q.back(), prx, prx * r.range(0.65f, 0.85f), 0.3f + 0.45f * uu, rbS);
                }
            }
            // the limb's own end: the big clump it carries out to the rim --
            // or, on the leading limb, the leaf cluster that is the crown's top
            if (lead && !stagTip) {
                tuft(E, PgV3{0.0f, 0.0f, 1.0f}, sp.tuftLen, sp.tuftN, 0.8f, pgHash(hs += 0x1eadu));
                pad(K, K.size() - 1, E - PgV3{0.0f, 0.0f, przE}, padR * 0.6f, przE * 0.8f, 0.7f, radAt(1.0f));
            } else if (!deadL && !stagTip) {
                pad(K, K.size() - 1, E, padR, przE, 0.35f + 0.4f * u, radAt(1.0f));
            }
        };

        const float rMain = std::max(1.0f, ax[0].rad(ax[0].cLo));
        std::vector<size_t> crownAx;
        for (size_t ai = 0; ai < ax.size(); ++ai)
            if (!ax[ai].dead && ax[ai].cHi > ax[ai].cLo + 6.0f) crownAx.push_back(ai);
        bool first = true;
        for (size_t ai : crownAx) {
            PgAxis &a = ax[ai];
            const float span = a.cHi - a.cLo;
            const float share = std::clamp(a.rad(a.cLo) / rMain, 0.35f, 1.0f);
            int nS = openOak ? r.irange(5, 7)
                     : form == kPgSparse ? r.irange(4, 6)
                     : (form == kPgColumn || form == kPgHigh) ? r.irange(3, 4)
                                                              : r.irange(4, 5);
            nS = std::max(1, int(std::lround(float(nS) * share * (crownAx.size() > 1 ? 0.65f : 1.0f))));
            // the limbs leave the stem between the fork and where it ends
            const float zoneF = a.oakTop ? (float(a.z1) - a.cLo) / std::max(1.0f, span) : 0.4f;
            const float az0 = r.range(0.0f, twoPi);
            const int deadI = (first && has(kPgDeadLimb)) ? r.irange(0, nS - 1) : -1;
            for (int i = 0; i < nS; ++i) {
                const float fi = (float(i) + r.range(0.0f, 0.8f)) / float(nS);
                const float z = a.cLo + span * zoneF * fi;
                const float az = az0 + float(i) * 2.39996f + r.range(-0.45f, 0.45f);
                const float m = maskAz(a, az);
                if (m < 0.15f) continue;
                scaffold(ai, z, az, fi, m, i == deadI, false, false, false);
            }
            // ...and the limbs it ends in, climbing to the crown's top. A
            // stag-headed oak's are dead past the leaves.
            if (a.oakTop) {
                const int nT = r.irange(2, 3);
                const float azT = r.range(0.0f, twoPi);
                for (int k = 0; k < nT; ++k) {
                    const float az = azT + twoPi * float(k) / float(nT) + r.range(-0.4f, 0.4f);
                    scaffold(ai, float(a.z1) - 1.0f, az, 1.0f, std::max(0.5f, maskAz(a, az)), false,
                             has(kPgSpike) && first && k < 2, false, true, k == 0);
                }
            }
            if (first && has(kPgLowLimb)) {
                // out along the box's long side (the lit side of a one-sided tree)
                const float zl = std::max(12.0f, std::min(a.cLo - 2.0f, float(H) * r.range(0.07f, 0.12f)));
                scaffold(ai, std::max(zl, float(a.z0) + 1.0f), leeAz + r.range(-0.3f, 0.3f), 0.0f, 1.0f, false, false, true, false);
            }
            // the whorl loop fills the crown above the scaffolds of a stem
            // that goes on up (a hickory's); an oak's own stem has ended
            if (a.oakTop) a.cHi = a.cLo - 1.0f;
            else a.cLo += span * zoneF * 0.8f;
            first = false;
        }
        // THE WIDTH PROMISE, KEPT BY A LIMB: pgTree's own (below) sends a
        // thin branch to the wall; an oak short of its box on an axis grows
        // another scaffold that way instead, from the fork, out near level.
        if (!crownAx.empty())
            for (int axis = 0; axis < 2; ++axis)
                for (int tries = 0; tries < 2; ++tries) {
                    int ext = 0;
                    for (int zz = 0; zz < g.nz; ++zz)
                        for (int yy = 0; yy < g.ny; ++yy) {
                            const uint8_t *row = &g.v[g.idx(0, yy, zz)];
                            for (int xx = 0; xx < g.nx; ++xx)
                                if (row[xx]) ext = std::max(ext, axis == 0 ? std::abs(xx - g.cx) : std::abs(yy - g.cy));
                        }
                    const int half = axis == 0 ? hx : hy;
                    if (float(ext) >= float(half) * 0.95f) break;
                    const size_t ai = crownAx[0];
                    const PgAxis &a = ax[ai];
                    const float base = axis == 0 ? 0.0f : 1.5708f;
                    const bool neg = maskAz(a, base + kPgPi) > maskAz(a, base) + 0.05f ? true
                                     : maskAz(a, base) > maskAz(a, base + kPgPi) + 0.05f ? false
                                                                                           : (r.next() & 1u) != 0u;
                    const float zs = std::min(float(a.z1) - 1.0f, a.cLo + r.range(0.0f, 0.15f) * float(H));
                    scaffold(ai, std::max(zs, float(a.z0) + 8.0f), base + (neg ? kPgPi : 0.0f) + r.range(-0.12f, 0.12f), 0.3f,
                             1.0f, false, false, openOak, false, false, true);
                }
    }

    for (size_t ai = 0; ai < ax.size(); ++ai) {
        const PgAxis &a = ax[ai];
        if (a.cHi <= a.cLo) continue;
        float z = a.cLo + r.range(0.0f, gapA * 0.5f);
        float azW = r.range(0.0f, twoPi);
        while (z < a.cHi) {
            const float u = std::clamp((z - a.cLo) / (a.cHi - a.cLo), 0.0f, 1.0f);
            const float gz = r.range(gapA, gapB) * (1.0f - 0.45f * u);
            if (u < 0.9f && r.f() < whorlSkip) {  // a missing whorl: a dry year, a browsed leader
                z += gz;
                continue;
            }
            const int nb = r.irange(nbA, nbB);
            azW += 2.39996f;  // golden turn between whorls
            // the old-growth forms thin only the main stem's whorls (their
            // limbs and arms are grown below); a reiterated leader is young wood
            const bool thin = ai == 0 || !(form == kPgArms || form == kPgUmbrella || form == kPgSparse);
            const float sk = thin ? skip : sp.skip;
            for (int k = 0; k < nb; ++k) {
                if (r.f() < sk * (u > 0.85f ? 0.3f : 1.0f)) continue;
                const float az = azW + twoPi * float(k) / float(nb) + r.range(-0.35f, 0.35f);
                spawn(ai, z, az, thin ? r.range(jitA, jitB) : r.range(sp.jitA, sp.jitB), 0);
            }
            // A DOUGLAS-FIR'S LESSER BRANCHES BETWEEN THE WHORLS (NRCan: "principal branches in irregular whorls at the
            // annual nodes, lesser branches in between"): one to three, shorter, in the gap below the next whorl
            if (dfir && u < 0.92f) {
                const int ni = r.irange(1, 3);
                for (int k = 0; k < ni; ++k) {
                    const float zi = z + gz * r.range(0.25f, 0.75f);
                    if (zi >= a.cHi) break;
                    spawn(ai, zi, r.range(0.0f, twoPi), r.range(jitA, jitB) * r.range(0.4f, 0.65f), 0);
                }
            }
            z += gz;
        }
    }

    // -- THE OLD-GROWTH CROWNS ---------------------------------------------------
    // (an oak's veteran forms are its scaffold limbs, grown above)
    if ((form == kPgSparse || form == kPgUmbrella) && !oak) {
        // A VETERAN'S FEW MASSIVE LIMBS, each ending in a pad, with sky
        // between them; or, for the broad dome, limbs that climb until their
        // pads all end level with the leader.
        PgAxis &a = ax[0];
        const bool umb = form == kPgUmbrella;
        const int nL = umb ? r.irange(8, 11) : r.irange(5, 8);
        const float z0 = umb ? float(H) * 0.6f : a.cLo, z1 = umb ? float(H) * 0.88f : a.cHi - float(H) * 0.03f;
        // the dome's limbs rise early and then run out level; a
        // veteran's run out and then turn up
        limbCx = umb ? 0.3f : 0.55f, limbCz = umb ? 0.6f : 0.2f;
        const float az0 = r.range(0.0f, twoPi);
        for (int i = 0; i < nL; ++i) {
            const float z = z0 + (z1 - z0) * (float(i) + r.range(0.0f, 0.8f)) / float(nL);
            if (z > a.deadAbove) continue;
            const float az = az0 + float(i) * 2.39996f + r.range(-0.5f, 0.5f);
            const float u = std::clamp((z - a.cLo) / std::max(1.0f, a.cHi - a.cLo), 0.0f, 1.0f);
            const float rad = a.rad(z);
            const PgV3 A = a.at(z) + PgV3{std::cos(az), std::sin(az), 0} * (rad * 0.5f);
            const float c = std::cos(az), sn = std::sin(az);
            const float env = 1.0f / std::sqrt(c * c / (a.rx * a.rx) + sn * sn / (a.ry * a.ry));
            const float prz = umb ? r.range(3.0f, 5.0f) * padS : 0.0f;
            float L = env * (umb ? r.range(0.55f, 0.95f) : r.range(0.6f, 0.95f) * (0.75f + 0.25f * std::sin(kPgPi * (0.2f + 0.7f * u))));
            float prx = L * r.range(0.24f, 0.34f) + 3.0f;
            L = std::min(L - prx * 0.4f, wallDist(A, az) - prx * 0.7f - fol);
            {
                const PgV3 hd{c, sn, 0.0f};
                for (int k = 0; k < 14 && L > 4.0f && capZ(A + hd * L) - prx * 0.5f - fol < A.z + L * 0.15f; ++k)
                    L *= 0.88f;
            }
            if (L < 4.0f) continue;
            prx = std::min(prx, L * 0.5f + 3.0f);
            const float przU = umb ? prz : prx * r.range(0.38f, 0.55f);
            // the dome droops toward its rim: a dome, never a table
            const float rim = std::clamp(L / std::max(1.0f, env), 0.0f, 1.0f);
            // the pads of the old dome end just under the crown cap
            const PgV3 endH = A + PgV3{c, sn, 0.0f} * L;
            const float lift0 = umb ? float(H) - 1.0f - przU * 1.5f - (r.range(0.0f, 0.02f) + 0.05f * rim) * float(H) - A.z
                                    : L * r.range(0.3f, 0.75f) * (1.0f - 0.3f * u);
            const float lift = std::max(L * 0.15f, std::min(lift0, capZ(endH) - przU * 1.4f - fol - A.z));
            const float rb = std::min({sp.rMaxPerM * hm * 1.5f, rad * 0.55f, 0.4f + L * 0.045f});
            // (a snag's limbs are all dead: `snag ||` first, so a live tree's
            // stream draws exactly what it always drew)
            if (snag || (has(kPgSnags) && r.f() < 0.18f)) {  // a limb broken off short, long dead
                branch(A, az, L * r.range(0.3f, 0.55f), u, true, rb, kPgBrLimb, false, lift * 0.4f);
                continue;
            }
            const std::vector<PgV3> P = branch(A, az, L, u, false, rb, kPgBrLimb, false, lift);
            pad(P, P.size() * 5 / 10, P.back(), prx, przU, 0.3f + 0.4f * u, rb);
            if (r.f() < (umb ? 0.7f : 0.45f)) {  // a second, smaller pad part-way out
                const size_t mid = P.size() * size_t(r.irange(45, 65)) / 100;
                pad(P, mid * 6 / 10, P[mid], prx * 0.6f, przU * 0.8f, 0.25f + 0.4f * u, rb * 0.6f);
            }
        }
        if (umb) {  // the leader ends in a pad too, level with the rest
            const PgV3 top = a.at(float(a.z1));
            std::vector<PgV3> P{a.at(float(a.z1) - 6.0f), top};
            pad(P, 0, top, halfMin * 0.25f, r.range(3.0f, 4.5f) * padS, 0.75f, a.rad(float(a.z1)));
        }
    }
    if (form == kPgArms) {
        // THE SUGAR PINE'S ARMS: few, long, near level, high on a clean bole,
        // the upper ones nearly as long as the lower -- so the crown is broad
        // and ragged -- with foliage in clumps along them and the huge cones
        // hanging from their ends.
        PgAxis &a = ax[0];
        const int nA = r.irange(11, 15) + (H > 480 ? 2 : 0);
        const float az0 = r.range(0.0f, twoPi);
        const float zHi = std::min(a.cHi, a.deadAbove - 2.0f);
        for (int i = 0; i < nA; ++i) {
            const float z = a.cLo + (zHi - a.cLo) * (float(i) + r.range(0.0f, 0.85f)) / float(nA);
            const float az = az0 + float(i) * 2.39996f + r.range(-0.4f, 0.4f);
            const float u = std::clamp((z - a.cLo) / std::max(1.0f, a.cHi - a.cLo), 0.0f, 1.0f);
            const float m = maskAz(a, az);
            if (m < 0.2f) continue;
            const float rad = a.rad(z);
            const PgV3 A = a.at(z) + PgV3{std::cos(az), std::sin(az), 0} * (rad * 0.5f);
            const float c = std::cos(az), sn = std::sin(az);
            const float env = 1.0f / std::sqrt(c * c / (a.rx * a.rx) + sn * sn / (a.ry * a.ry));
            const float prx = r.range(5.0f, 8.0f) * padS;
            // long arms high on the bole -- but they shorten over the last
            // few, so the top is a ragged point, not a lid
            const float topTaper = 1.0f - 0.55f * std::clamp((u - 0.7f) / 0.3f, 0.0f, 1.0f);
            const float prof = (0.55f + 0.45f * std::sin(kPgPi * (0.1f + 0.75f * u))) * topTaper;
            float L = std::min(env * prof * r.range(0.8f, 1.05f) * m, wallDist(A, az) - fol - prx * 0.8f);
            {
                const PgV3 hd{c, sn, 0.0f};
                for (int k = 0; k < 14 && L > 6.0f && capZ(A + hd * L) - prx * 0.6f - fol < A.z; ++k) L *= 0.88f;
            }
            if (L < 6.0f) continue;
            const float rb = std::min({sp.rMaxPerM * hm * 1.6f, rad * 0.5f, 0.5f + L * 0.04f});
            // a dead sugar pine keeps its long bare arms (see the note above)
            if (snag || (has(kPgSnags) && r.f() < 0.15f)) {
                branch(A, az, L * (snag ? r.range(0.5f, 0.85f) : r.range(0.25f, 0.5f)), u, true, rb, kPgBrArm, false, 0.0f);
                continue;
            }
            const std::vector<PgV3> P = branch(A, az, L, u, false, rb, kPgBrArm, false, 0.0f);
            const size_t n = P.size();
            const float ts[3] = {0.5f, 0.76f, 1.0f};
            for (int k = 0; k < 3; ++k) {
                if (k < 2 && r.f() < 0.15f) continue;
                const size_t idx = std::min(n - 1, size_t(float(n - 1) * ts[k]));
                const size_t i0 = size_t(std::max(0.0f, float(idx) - float(n) * 0.15f));
                const float kx = prx * (k == 2 ? 1.15f : 0.85f);
                const std::vector<PgV3> tips = pad(P, i0, P[idx], kx, kx * 0.6f, 0.35f + 0.4f * u, rb * 0.5f);
                if (k == 2 && has(kPgCones)) {
                    // THE CONES: 25-50 cm, hanging in twos and threes from the
                    // arm's end -- the sugar pine's signature
                    const int nc = r.irange(2, 4);
                    for (int q = 0; q < nc && !tips.empty(); ++q) {
                        const PgV3 t = tips[size_t(r.irange(0, int(tips.size()) - 1))];
                        hangCone(t, r.irange(3, 5), true);
                    }
                    hangCone(P.back(), r.irange(4, 5), true);
                }
            }
        }
    }

    // -- LEADERS AND TOPS ------------------------------------------------------------
    for (size_t ai = 0; ai < ax.size(); ++ai) {
        const PgAxis &a = ax[ai];
        if (a.dead || a.broken || a.deadAbove < 1e8f) continue;
        if (a.oakTop) continue;   // an oak's limbs are its top
        // (the broad dome keeps its leader too: a tip poking up out of the clumps)
        const PgV3 top = a.at(float(a.z1));
        const float tipZ = tipZOf(ai);
        const PgV3 tip = PgV3{top.x, top.y, tipZ};
        hs = pgHash(hs + 1u);
        if (a.nod) {
            // THE NODDING LEADER, a mountain hemlock's mark at any distance:
            // the new leader climbs, turns over in a tight crook -- a
            // shepherd's crook, not a rounded arch, so its top is a point --
            // and hangs, never quite upright.
            const float naz = r.range(0.0f, twoPi);
            const PgV3 nd{std::cos(naz), std::sin(naz), 0};
            const PgV3 perp{-nd.y, nd.x, 0};
            const PgV3 peak{top.x, top.y, tipZ};
            std::vector<PgV3> P{top, peak - PgV3{0, 0, 1.0f}, peak + nd * 1.0f, peak + nd * 2.0f - PgV3{0, 0, 1.0f}};
            const int nh = std::max(2, int((tipZ - top.z) * 0.35f));
            for (int k = 1; k <= nh; ++k) P.push_back(peak + nd * (2.0f + 0.5f * float(k)) - PgV3{0, 0, 1.0f + float(k)});
            for (size_t i = 0; i + 1 < P.size(); ++i)
                pgLine(P[i], P[i + 1], [&](int x, int y, int z, float) { g.put(x, y, z, cLimb); });
            // drooping sprays up the rising shoot, shorter toward the crook;
            // the crook itself is bare
            for (float z = top.z + 1.0f; z < tipZ - 2.5f; z += 2.0f) {
                const float t = (z - top.z) / std::max(1.0f, tipZ - top.z);
                const float l = 2.5f * (1.0f - t) + 1.0f;
                const PgV3 p{top.x, top.y, z};
                hemSpray(p, p + perp * l + PgV3{0, 0, -0.8f}, 0.8f, hs + uint32_t(z * 3.0f));
                hemSpray(p, p - perp * l + PgV3{0, 0, -0.8f}, 0.8f, hs + uint32_t(z * 7.0f));
            }
            // and a few short ones hanging off the drooping end
            for (size_t i = 5; i < P.size(); i += 2) hemSpray(P[i], P[i] + perp * 1.5f + PgV3{0, 0, -1.0f}, 0.85f, hs ^ uint32_t(i));
        } else if (fir) {
            // a fir's leader is a bare spike with a ring of short sprays under it
            pgLimb(g, top, tip, 0.3f, 0.0f, cLimb);
            const float ringL = std::min(2.5f, 0.8f + float(H) * 0.012f);  // a seedling's ring is small
            for (int k = 0; k < 4; ++k) {
                const float an = 1.5708f * float(k) + 0.4f;
                const PgV3 p = top + PgV3{0, 0, -1.0f};
                spray(p, p + PgV3{std::cos(an) * ringL, std::sin(an) * ringL, 1.0f}, 0.8f, hs + uint32_t(k));
            }
            spray(top + (tip - top) * 0.3f, tip - PgV3{0, 0, 2.5f}, 0.85f, hs ^ 0x33u);
        } else if (hem) {
            pgLimb(g, top, tip, 0.3f, 0.0f, cLimb);
            hemSpray(top, tip - PgV3{0, 0, 1.5f}, 0.8f, hs);
        } else {
            pgLimb(g, top, tip, 0.3f, 0.0f, cLimb);
            // the leader tuft's strands end at the tip: a point, never a plate
            tuft(tip - PgV3{0, 0, sp.tuftLen + 0.5f}, PgV3{0, 0, 1}, sp.tuftLen, sp.tuftN + 4, 0.75f, hs, 0.5f);
            if (kind == kPgSugarPine && ai > 0) {  // a reiterated sugar pine leader ends in a clump
                const std::vector<PgV3> P{a.at(float(a.z1) - 8.0f), top};
                pad(P, 0, top - PgV3{0, 0, 3.0f}, 7.0f * padS, 4.0f * padS, 0.7f, a.rad(float(a.z1) - 8.0f));
            }
            if (upPine) tuft(tip - PgV3{0, 0, sp.tuftLen + 2.5f}, PgV3{0.5f, 0, 0.8f}, sp.tuftLen, sp.tuftN, 0.7f, hs ^ 5u);
        }
    }
    // the dead spike and a dead stem carry grey stubs of their old whorls
    for (size_t ai = 0; ai < ax.size(); ++ai) {
        const PgAxis &a = ax[ai];
        if (a.deadAbove > 1e8f && !a.dead) continue;
        const float zLo = a.dead ? float(H) * 0.25f : a.deadAbove;
        for (float z = zLo + 2.0f; z < float(a.z1) - 2.0f; z += r.range(4.0f, 8.0f)) {
            const float az = r.range(0.0f, twoPi);
            const float rad = a.rad(z);
            const PgV3 A = a.at(z);
            const float L = std::min(rad + r.range(2.0f, 7.0f) * (1.0f - (z - zLo) / std::max(1.0f, float(a.z1) - zLo)) + 1.0f,
                                     wallDist(A, az) - 1.0f);
            if (L < 1.5f) continue;
            PgV3 B = A + PgV3{std::cos(az), std::sin(az), 0} * L + PgV3{0, 0, L * r.range(-0.3f, 0.3f)};
            B.z = std::min(B.z, float(H - 1));
            pgLimb(g, A, B, 0.45f, 0.0f, cDead);
            if (lichen && r.f() < 0.4f) lichenAt(B + PgV3{0, 0, 1}, pgHash(hs += 3u));
        }
    }

    // -- DEAD STUBS ON THE BARE BOLE -----------------------------------------------
    {
        int ns = r.irange(sp.snagA, sp.snagB);
        if (has(kPgSnags)) ns = int(float(ns) * 2.5f) + 2;
        if (form == kPgHigh) ns += 8;  // a doghair pole is all stubs below its crown
        for (int i = 0; i < ns; ++i) {
            const size_t ai = size_t(r.irange(0, int(ax.size()) - 1));
            const PgAxis &a = ax[ai];
            if (!a.bole) continue;
            const float top = std::max(9.0f, std::min(a.cLo, float(a.z1) * 0.9f));
            const float sz = r.range(8.0f, top);
            const float az = r.range(0.0f, twoPi);
            const float rad = a.rad(sz);
            const PgV3 A = a.at(sz) + PgV3{std::cos(az), std::sin(az), 0} * (rad * 0.6f);
            const float L = std::min(rad + r.range(2.0f, kind == kPgLodgepole ? 11.0f : 7.0f) * (has(kPgSnags) ? 1.4f : 1.0f),
                                     wallDist(A, az) - 1.0f);
            if (L < 1.5f) continue;
            PgV3 B = A + PgV3{std::cos(az) * L, std::sin(az) * L, L * r.range(-0.45f, 0.1f)};
            B.z = std::max(B.z, 7.0f);
            pgLimb(g, A, B, r.range(0.3f, 0.7f), 0.0f, cDead);
            if (L > 7.0f && r.f() < 0.5f) {  // a broken side twig
                const PgV3 p = A + (B - A) * r.range(0.5f, 0.8f);
                const float a2 = az + r.range(0.5f, 1.0f) * ((r.next() & 1u) ? 1.0f : -1.0f);
                PgV3 q = p + PgV3{std::cos(a2) * 3.0f, std::sin(a2) * 3.0f, r.range(-1.0f, 1.5f)};
                q.z = std::max(q.z, 7.0f);
                pgLine(p, q, [&](int x, int y, int zz, float) { g.put(x, y, zz, cDead); });
            }
            if (lichen) lichenAt(B + PgV3{0, 0, 1}, pgHash(hs += 5u));
        }
    }

    // -- WOLF LICHEN -----------------------------------------------------------------
    // Letharia vulpina, the chartreuse lichen of the Desolation's red fir and
    // lodgepole. It does not grow under the snowpack, so it starts at the
    // winter snow line -- 2.5 to 3.5 m up -- a sharp lower edge that is the
    // snow depth, read off the trunk.
    if (lichen) {
        const float snow = r.range(25.0f, 35.0f);
        for (const PgAxis &a : ax) {
            const float zEnd = std::min(float(a.z1), a.cHi > a.cLo ? a.cHi : float(a.z1));
            for (int z = int(snow); z <= int(zEnd); ++z) {
                const float fall = 1.0f - 0.7f * (float(z) - snow) / std::max(1.0f, zEnd - snow);
                const float rad = a.rad(float(z));
                const PgV3 c = a.at(float(z));
                const int nt = std::max(2, int(2.0f * kPgPi * rad * 0.4f));
                for (int i = 0; i < nt; ++i) {
                    const uint32_t h = pgHash3(i, z, int(a.z0), bs ^ 0x71c4u);
                    const float th = pgHashF(h) * twoPi;
                    if (pgNoise3(std::cos(th) * 2.0f + 5.0f, std::sin(th) * 2.0f, float(z) * 0.09f, bs) < 0.56f) continue;
                    if (pgHashF(h >> 7) > 0.35f * fall) continue;
                    lichenAt(c + PgV3{std::cos(th), std::sin(th), 0} * (rad + 0.8f), h);
                }
            }
        }
    }
    // a big broom on the bole itself
    if (has(kPgBrooms)) {
        const PgAxis &a = ax[0];
        for (int k = 0; k < 2; ++k) {
            const float z = a.cLo + (a.cHi - a.cLo) * r.range(0.1f, 0.6f);
            const float az = r.range(0.0f, twoPi);
            broom(a.at(z) + PgV3{std::cos(az), std::sin(az), 0} * (a.rad(z) + 1.0f), r.range(4.0f, 7.0f) * std::clamp(s, 0.7f, 1.3f),
                  pgHash(hs += 0x99u));
        }
    }

    // -- THE SLOT'S WIDTH IS A PROMISE -------------------------------------------------
    // The crop is symmetric, so the furthest voxel either side of the axis
    // sets the width. If the grown crown falls short of 94% of the box on an
    // axis, a branch goes out to the wall along it -- on the side the crown
    // actually grows (a flag's lee, the lit side of a one-sided tree).
    {
        size_t fa = 0;
        for (size_t ai = 0; ai < ax.size(); ++ai)
            if (ax[ai].cHi > ax[ai].cLo && !ax[ai].dead) { fa = ai; break; }
        for (int axis = 0; axis < 2; ++axis)
            for (int tries = 0; tries < 3; ++tries) {
                int ext = 0;
                for (int zz = 0; zz < g.nz; ++zz)
                    for (int yy = 0; yy < g.ny; ++yy) {
                        const uint8_t *row = &g.v[g.idx(0, yy, zz)];
                        for (int xx = 0; xx < g.nx; ++xx)
                            if (row[xx]) ext = std::max(ext, axis == 0 ? std::abs(xx - g.cx) : std::abs(yy - g.cy));
                    }
                const int half = axis == 0 ? hx : hy;
                if (float(ext) >= float(half) * 0.94f) break;
                const float base = axis == 0 ? 0.0f : 1.5708f;
                const PgAxis &a = ax[fa];
                const bool neg = maskAz(a, base + kPgPi) > maskAz(a, base) + 0.05f ? true
                                 : maskAz(a, base) > maskAz(a, base + kPgPi) + 0.05f ? false
                                                                                       : (r.next() & 1u) != 0u;
                const float az = base + (neg ? kPgPi : 0.0f) + r.range(-0.1f, 0.1f);
                const float zz = a.cLo + (a.cHi - a.cLo) * std::clamp(uMax + r.range(-0.04f, 0.08f), 0.03f, 0.9f);
                spawn(fa, zz, az, -2.0f, 2);
            }
    }

    // -- NOTHING BUT THE BOLE BELOW HALF A METRE -----------------------------------------
    // The fell reads "still standing" as "connected to the model's bottom
    // rows" (World::looseFraction seeds its flood from the bottom two voxel
    // rows), so a limb that droops to the ground ANCHORS THE CROWN: cut the
    // trunk and the tree stays up. Limbs are clamped to end above z=6; this
    // strip is the guarantee. Below kPgGroundClear only voxels within a bole
    // stem's radius + 1.5 survive -- every stem that stands on the ground (a
    // twin's two, a clump's five) is bole.
    constexpr int kPgGroundClear = 5;
    for (int zz = 0; zz < std::min(kPgGroundClear, g.nz); ++zz)
        for (int yy = 0; yy < g.ny; ++yy)
            for (int xx = 0; xx < g.nx; ++xx) {
                uint8_t &v = g.v[g.idx(xx, yy, zz)];
                if (!v) continue;
                bool keep = false;
                if (v < g.firstLeaf)
                    for (const PgAxis &a : ax) {
                        if (!a.bole) continue;
                        const PgV3 c = a.at(float(zz));
                        const float k = a.rad(float(zz)) + 1.5f;
                        const float dx = float(xx - g.cx) - c.x, dy = float(yy - g.cy) - c.y;
                        if (dx * dx + dy * dy <= k * k) {
                            keep = true;
                            break;
                        }
                    }
                if (!keep) v = 0;
            }

    // -- THE MANGROVES' ROOTS (the island, 2026-10-01) ----------------------------------
    // Drawn AFTER the ground rule above, which would have cut them: they are
    // meant to reach the mud. A red mangrove's PROP ROOTS leave the bole (and
    // the low limbs) and arch out and down into the ground, 1-3 m from the foot;
    // a black mangrove's PENCIL ROOTS stand up out of the mud all round it, a
    // hand high, off cable roots running out just under the surface. By hash,
    // never from `r`, so nothing above moves.
    if ((tr & (kPgPropRoots | kPgPencilRoots)) && !ax.empty()) {
        const PgAxis &bole = ax[0];
        const uint32_t rs = pgHash(seed ^ 0x2007u);
        const float lim = float(std::min(hx, hy)) - 1.0f;
        if (tr & kPgPropRoots) {
            const int nr = 10 + int(pgHash(rs) % 9u);
            for (int k = 0; k < nr; ++k) {
                const uint32_t q = pgHash(rs + uint32_t(k) * 0x9E3779B1u);
                const float a = pgHashF(q) * twoPi;
                const PgV3 d{std::cos(a), std::sin(a), 0.0f};
                const float z0 = float(H) * (0.06f + 0.24f * pgHashF(pgHash(q ^ 1u)));
                const PgV3 c0 = bole.at(z0);
                const float reach = std::min(lim, float(H) * (0.14f + 0.22f * pgHashF(pgHash(q ^ 2u))) + z0 * 0.3f);
                const PgV3 s0 = PgV3{c0.x, c0.y, z0} + d * (bole.rad(z0) * 0.8f);
                const PgV3 s2 = PgV3{c0.x, c0.y, 0.0f} + d * reach;
                const PgV3 s1 = s0 + d * (reach * 0.55f) + PgV3{0.0f, 0.0f, z0 * 0.15f};
                const float rr = std::max(0.6f, bole.rad(z0) * 0.3f);
                PgV3 prev = s0;
                for (int t8 = 1; t8 <= 10; ++t8) {   // a quadratic arch
                    const float t = float(t8) / 10.0f;
                    const PgV3 pt = s0 * ((1 - t) * (1 - t)) + s1 * (2 * t * (1 - t)) + s2 * (t * t);
                    pgLimb(g, prev, pt, rr, rr, t8 & 1 ? cA : cB);
                    prev = pt;
                }
            }
        }
        if (tr & kPgPencilRoots) {
            const PgV3 c0 = bole.at(0.0f);
            for (int k = 0; k < 8; ++k) {   // the cable roots, along the ground
                const float a = twoPi * float(k) / 8.0f + pgHashF(pgHash(rs ^ uint32_t(k))) * 0.5f;
                pgLimb(g, c0, c0 + PgV3{std::cos(a) * lim * 0.85f, std::sin(a) * lim * 0.85f, 0.0f}, 0.6f, 0.5f, cB);
            }
            const int np = 90 + int(pgHash(rs ^ 0x9u) % 60u);
            for (int k = 0; k < np; ++k) {
                const uint32_t q = pgHash(rs + 0x51u + uint32_t(k) * 0x85EBCA6Bu);
                const int ray = int(q % 8u);
                const float a = twoPi * float(ray) / 8.0f + pgHashF(pgHash(rs ^ uint32_t(ray))) * 0.5f;
                const float d = (bole.rad(0.0f) + 2.0f) + (lim * 0.85f - bole.rad(0.0f) - 2.0f) * pgHashF(pgHash(q ^ 3u));
                const PgV3 p{c0.x + std::cos(a) * d + (pgHashF(pgHash(q ^ 4u)) - 0.5f) * 3.0f,
                             c0.y + std::sin(a) * d + (pgHashF(pgHash(q ^ 5u)) - 0.5f) * 3.0f, 0.0f};
                const int hgt = 1 + int(pgHash(q ^ 6u) % 3u);
                for (int z = 0; z <= hgt; ++z) g.put(int(std::lround(p.x)), int(std::lround(p.y)), z, cB);
            }
        }
    }
    return pgFinish(g, pal);
}
#endif

// ============================================================================
// BIRCHES -- paper birch and quaking aspen, for the wet basins and lake shores
// ============================================================================
//
// Sixteen slots, replacing game/assets/foilage/birch_trees/1.vox .. 16.vox at
// the same sizes (slot k is file k+1). Slender chalk-white trunks with black
// horizontal lenticels, dark "eye" scars where branches were shed and a dark,
// furrowed foot; single stems and clumps of two to four from one root, leaning
// apart; the lower 30-55% bare; an airy OVAL crown of thin upswept branches
// ending in small round leaf clusters, with sky between them. Paper birch has
// the whiter bark, long lenticels, longer arching limbs and a few dead lower
// branches kept; aspen the creamier bark, short lenticels, more eye scars and
// short steeply-rising branches.
//
// THE COLOURS, AND WHY THESE (see World::loadPines / deriveGroundFromTrees)
//   * LEAVES are the hand-made birches' four greens, EXACTLY. Pines load
//     first and pgTree already mints two of them -- (82,115,47) and
//     (107,141,77) -- so those are the pines' entries; the other two,
//     (105,143,51) and (134,167,89), are minted by the birches alone, and
//     "the entries only the birches carry" is precisely what
//     deriveGroundFromTrees builds the BGRASS ramp from. Using the same two
//     keeps the birch floor exactly the green it is with the .vox birches.
//     No autumn yellow for that reason: a new, lighter green-dominant yellow
//     would become the top (the pivot) of the BGRASS ramp.
//   * BARK: the dark grey (74,74,79) is the originals' and already the pines'
//     dead wood. The originals' white (244,243,238), cream (223,222,214) and
//     black (43,43,47) sit ONE step from green-dominant (g+5 > max(r,b)), so
//     each is moved a few units to the nearest colour that keeps the margin:
//     three new entries, which replace three the .vox birches minted and
//     nothing else uses -- net zero once the generated set is served.
//
// THE SLOTS: kind, stems, and the bare fraction of the stem under the crown.
// The crop is symmetric about the clump's centre, so an even slot width comes
// out one voxel narrower; heights are the slot's to the voxel, and a crown
// short of 94% of the box on an axis gets a limb out to the wall (as pgTree),
// so every width lands within 90-100% of its slot (tests/birchgen_probe.cpp
// checks 21 seeds). MEASURED: 12k-59k voxels a tree, ~65% of them leaves,
// against 12k-105k for the hand-made set; ~140 ms for all sixteen,
// single-threaded, -O2.
inline constexpr PgCol kPgBirchWhite{247, 242, 236};  // NEW: chalk white   (was 244,243,238)
inline constexpr PgCol kPgBirchCream{227, 222, 214};  // NEW: cream-grey    (was 223,222,214)
inline constexpr PgCol kPgBirchBlack{44, 42, 47};     // NEW: lenticel black (was 43,43,47)
inline constexpr PgCol kPgBirchLeaf{105, 143, 51};    // the birch green (birch-only entry)
inline constexpr PgCol kPgBirchLight{134, 167, 89};   // the birch light green (birch-only entry)
inline constexpr std::array<PgCol, 3> kPgBirchNewColours{kPgBirchWhite, kPgBirchCream, kPgBirchBlack};

enum PgBirchKind : int { kPgPaperBirch = 0, kPgAspen = 1 };
inline const char *pgBirchKindName(int k) { return k == kPgAspen ? "quaking aspen" : "paper birch"; }

struct PgBirchSlot {
    int sx, sy, sz;
    int kind;
    int stems;   // 1 = single stem, 2..4 = a clump from one root
    float bare;  // fraction of the main stem below the crown
};
inline constexpr std::array<PgBirchSlot, 16> kPgBirchSlots{{
    {77, 62, 183, kPgPaperBirch, 2, 0.40f},   //  1.vox
    {43, 52, 184, kPgAspen, 1, 0.45f},        //  2.vox
    {49, 43, 194, kPgAspen, 1, 0.48f},        //  3.vox
    {60, 57, 198, kPgPaperBirch, 1, 0.34f},   //  4.vox
    {37, 42, 210, kPgAspen, 1, 0.50f},        //  5.vox
    {86, 76, 272, kPgPaperBirch, 3, 0.38f},   //  6.vox
    {107, 115, 275, kPgPaperBirch, 4, 0.42f}, //  7.vox
    {60, 58, 283, kPgAspen, 1, 0.54f},        //  8.vox
    {108, 111, 283, kPgPaperBirch, 3, 0.44f}, //  9.vox
    {100, 114, 287, kPgPaperBirch, 2, 0.42f}, // 10.vox
    {99, 95, 291, kPgPaperBirch, 1, 0.40f},   // 11.vox
    {75, 69, 294, kPgAspen, 2, 0.50f},        // 12.vox
    {67, 78, 300, kPgAspen, 1, 0.52f},        // 13.vox
    {98, 90, 300, kPgPaperBirch, 3, 0.45f},   // 14.vox
    {66, 78, 300, kPgAspen, 1, 0.55f},        // 15.vox
    {81, 93, 305, kPgPaperBirch, 2, 0.48f},   // 16.vox
}};

// One stem of a birch: a quadratic curve from its foot to its top whose
// control sits at half height, so z is linear in the curve parameter and the
// stem splays early and then grows straight up -- the shape of a clump.
struct PgStem {
    PgV3 foot, ctl, top;
    float h = 1.0f, r0 = 2.0f, flare = 0.9f;
    float az = 0.0f;     // the direction it leans
    float reach = 1e9f;  // how far its crown may spread from it
    float zDark = 0.0f;  // top of the dark rough foot
    float zCrown = 0.0f; // bottom of the crown
    float wa = 0.0f, wf = 0.03f, wp = 0.0f;
    PgV3 at(float z) const {
        const float t = std::clamp(z / h, 0.0f, 1.0f);
        PgV3 p = pgBez(foot, ctl, top, t);
        const float fade = std::min(1.0f, z / 20.0f);
        p.x += wa * fade * std::sin(z * wf + wp);
        p.y += wa * fade * std::cos(z * wf * 1.3f + wp);
        p.z = z;
        return p;
    }
    float radius(float z) const {
        const float t = std::clamp(z / h, 0.0f, 1.0f);
        return 0.45f + (r0 - 0.45f) * std::pow(1.0f - t, 0.7f) + flare * std::exp(-z / 3.5f);
    }
};

inline VoxModel pgBirch(uint32_t seed, const PgBirchSlot &sl) {
    PgRng r(seed);
    const bool aspen = sl.kind == kPgAspen;
    const int hx = (sl.sx - 1) / 2, hy = (sl.sy - 1) / 2, H = sl.sz;
    const float twoPi = 2.0f * kPgPi;

    // -- palette: bark first, then leaves dark to light -------------------------
    PgPal pal;
    const uint8_t cWhite = pal.add(kPgBirchWhite), cCream = pal.add(kPgBirchCream);
    const uint8_t cGrey = pal.add(kPgGrey), cBlack = pal.add(kPgBirchBlack);
    const uint8_t firstLeaf = uint8_t(pal.c.size() + 1);
    const uint8_t gDark = pal.add(kPgB4), gMuted = pal.add(kPgB2);
    const uint8_t gMid = pal.add(kPgBirchLeaf), gLight = pal.add(kPgBirchLight);

    PgGrid g(hx, hy, H);
    g.firstLeaf = firstLeaf;
    const uint32_t bs = pgHash(seed ^ 0xb1c4a11u);

    // Distance from (px,py) along (dx,dy) to the ellipse inscribed in the box:
    // crowns are round in plan, and this is the wall they grow to.
    const float ex = std::max(2.0f, float(hx) - 1.0f), ey = std::max(2.0f, float(hy) - 1.0f);
    auto toWall = [&](float px, float py, float dx, float dy) -> float {
        const float a = dx * dx / (ex * ex) + dy * dy / (ey * ey);
        const float b = 2.0f * (px * dx / (ex * ex) + py * dy / (ey * ey));
        const float c = px * px / (ex * ex) + py * py / (ey * ey) - 1.0f;
        const float disc = b * b - 4.0f * a * c;
        if (a < 1e-9f || disc < 0.0f) return 0.0f;
        return std::max(0.0f, (-b + std::sqrt(disc)) / (2.0f * a));
    };
    auto angDist = [twoPi](float a, float b) { return std::fabs(std::remainder(a - b, twoPi)); };

    // -- the stems ------------------------------------------------------------
    const int n = std::clamp(sl.stems, 1, 4);
    std::vector<PgStem> stems(static_cast<size_t>(n));
    const float phi0 = r.range(0.0f, twoPi);
    const float rBase = 1.45f + 0.8f * std::clamp((float(H) - 180.0f) / 125.0f, 0.0f, 1.0f);
    for (int k = 0; k < n; ++k) {
        PgStem &s = stems[size_t(k)];
        s.az = n == 1 ? r.range(0.0f, twoPi) : phi0 + twoPi * float(k) / float(n) + r.range(-0.3f, 0.3f);
        const PgV3 dir{std::cos(s.az), std::sin(s.az), 0.0f};
        const float rf = n == 1 ? 0.0f : (n == 2 ? 1.5f : 2.1f);
        s.foot = dir * rf;
        s.h = k == 0 ? float(H - 1) : float(H - 1) * r.range(0.78f, 0.93f);
        s.r0 = rBase * (n == 1 ? 1.0f : (k == 0 ? 0.88f : 0.8f)) * r.range(0.92f, 1.08f);
        s.flare = n == 1 ? 0.9f : 0.5f;
        const float wall = toWall(0.0f, 0.0f, dir.x, dir.y);
        const float lean = n == 1 ? r.range(0.8f, 3.5f)
                                  : std::min(s.h * r.range(0.07f, 0.11f) * (k == 0 ? 0.6f : 1.0f), wall * 0.42f);
        s.top = s.foot + dir * lean + PgV3{0.0f, 0.0f, s.h};
        s.ctl = s.foot + dir * (lean * 0.85f) + PgV3{0.0f, 0.0f, s.h * 0.5f};
        s.wa = r.range(0.3f, 1.1f), s.wf = r.range(0.02f, 0.045f), s.wp = r.range(0.0f, twoPi);
        s.zDark = float(H) * (aspen ? r.range(0.05f, 0.09f) : r.range(0.04f, 0.08f));
        s.zCrown = s.h * std::clamp(sl.bare + r.range(-0.04f, 0.04f) + (k ? 0.05f : 0.0f), 0.2f, 0.75f);
        s.reach = n == 1 ? 1e9f : float(std::max(hx, hy)) * (n == 2 ? 0.66f : (n == 3 ? 0.58f : 0.52f));
    }

    // -- bark -----------------------------------------------------------------
    // th is the angle round stem k. A dark furrowed foot with a ragged top
    // edge; above it chalk white with cream peel, and horizontal lenticels --
    // whole ROWS, each a dash of arc round the stem.
    auto bark = [&](int k, float th, int X, int Y, int z) -> uint8_t {
        const PgStem &s = stems[size_t(k)];
        const float ct = std::cos(th), st = std::sin(th), fz = float(z);
        const uint32_t ks = bs + uint32_t(k) * 0x9e3779b9u;
        const uint32_t hv = pgHash3(X, Y, z, ks);
        const float edge = s.zDark + (pgNoise3(ct * 1.6f, st * 1.6f, fz * 0.09f, ks ^ 0x11u) - 0.5f) * 14.0f;
        if (fz < edge) {
            if (fz > edge - 5.0f && pgHashF(hv) < (fz - edge + 5.0f) / 7.0f) return cWhite;
            const float nf = pgNoise3(ct * 2.6f, st * 2.6f, fz * 0.22f, ks ^ 0x22u);
            if (nf > 0.66f) return cBlack;
            if (nf < 0.36f) return pgHashF(hv) < 0.6f ? cCream : cWhite;
            return pgHashF(hv) < 0.12f ? cBlack : cGrey;
        }
        const uint32_t hrow = pgHash3(k, z, 91, ks);
        if (pgHashF(hrow) < (aspen ? 0.11f : 0.19f)) {
            const float thc = pgHashF(pgHash(hrow)) * twoPi;
            const float w = aspen ? 0.35f + 0.7f * pgHashF(pgHash(hrow ^ 0x5u))
                                  : 0.8f + 1.4f * pgHashF(pgHash(hrow ^ 0x5u));
            if (angDist(th, thc) < w) return pgHashF(pgHash(hrow ^ 0x9u)) < 0.72f ? cBlack : cGrey;
        }
        const float np = pgNoise3(ct * 1.3f, st * 1.3f, fz * 0.3f, ks ^ 0x33u);
        if (np > (aspen ? 0.55f : 0.64f)) return cCream;
        if (pgHashF(hv) < 0.012f) return cGrey;
        return cWhite;
    };

    // one root for a clump: a low dark collar the stems rise out of
    if (n > 1) {
        const float rc = (n == 2 ? 1.5f : 2.1f) + rBase * 0.8f;
        for (int z = 0; z <= 4; ++z) {
            const float rr = rc - 0.35f * float(z);
            const int ri = int(std::ceil(rr));
            for (int dy = -ri; dy <= ri; ++dy)
                for (int dx = -ri; dx <= ri; ++dx)
                    if (float(dx * dx + dy * dy) <= rr * rr)
                        g.put(dx, dy, z, pgHashF(pgHash3(dx, dy, z, bs ^ 0x44u)) < 0.45f ? cBlack : cGrey);
        }
    }
    for (int k = 0; k < n; ++k) {
        const PgStem &s = stems[size_t(k)];
        for (int z = 0; z <= int(s.h); ++z) {
            const PgV3 c = s.at(float(z));
            const float rad = s.radius(float(z));
            const int ri = int(std::ceil(rad)) + 1;
            const int X0 = int(std::lround(c.x)), Y0 = int(std::lround(c.y));
            for (int dy = -ri; dy <= ri; ++dy)
                for (int dx = -ri; dx <= ri; ++dx) {
                    const int X = X0 + dx, Y = Y0 + dy;
                    const float fx = float(X) - c.x, fy = float(Y) - c.y;
                    if (fx * fx + fy * fy > (rad + 0.3f) * (rad + 0.3f)) continue;
                    g.put(X, Y, z, bark(k, std::atan2(fy, fx), X, Y, z));
                }
        }
    }

    // -- shed-branch scars on the bare stem, a few with a dead stub ----------
    for (int k = 0; k < n; ++k) {
        const PgStem &s = stems[size_t(k)];
        const int nk = aspen ? r.irange(5, 10) : r.irange(3, 7);
        for (int i = 0; i < nk; ++i) {
            const float zk = r.range(s.zDark + 5.0f, s.zCrown + 4.0f);
            const float thk = r.range(0.0f, twoPi);
            const bool eye = aspen || r.f() < 0.5f;
            const bool stub = r.f() < (aspen ? 0.15f : 0.3f);
            if (zk <= s.zDark + 4.0f) continue;
            for (int dz = -1; dz <= 2; ++dz) {
                const int z = int(zk) + dz;
                const PgV3 c = s.at(float(z));
                const float rad = s.radius(float(z));
                const int ri = int(std::ceil(rad)) + 1;
                const int X0 = int(std::lround(c.x)), Y0 = int(std::lround(c.y));
                for (int dy = -ri; dy <= ri; ++dy)
                    for (int dx = -ri; dx <= ri; ++dx) {
                        const int X = X0 + dx, Y = Y0 + dy;
                        const float fx = float(X) - c.x, fy = float(Y) - c.y;
                        const float d = std::sqrt(fx * fx + fy * fy);
                        if (d > rad + 0.3f || d < rad - 0.9f) continue;
                        const float arc = angDist(std::atan2(fy, fx), thk) * std::max(rad, 1.0f);
                        const bool mark = (dz <= 0 && arc <= 1.1f) ||
                                          (eye && dz >= 1 && arc >= 0.4f + 0.8f * float(dz) &&
                                           arc <= 1.2f + 0.8f * float(dz));
                        if (mark) g.put(X, Y, z, cBlack);
                    }
            }
            if (stub) {
                const PgV3 dir{std::cos(thk), std::sin(thk), r.range(-0.3f, 0.45f)};
                const PgV3 A = s.at(zk) + PgV3{dir.x, dir.y, 0.0f} * (s.radius(zk) * 0.7f);
                const PgV3 B = A + dir * r.range(2.0f, 6.0f);
                pgLimb(g, A, B, 0.35f, 0.0f, r.f() < 0.5f ? cGrey : cCream);
            }
        }
    }

    // -- leaves ---------------------------------------------------------------
    // Shade from dark to light: the lower and inner side of a cluster is in
    // its own shade, the top of the crown catches the sun.
    auto leafCol = [&](float sh, uint32_t hh) -> uint8_t {
        if (sh < 0.40f) return gDark;
        if (sh < 0.80f) return pgHashF(pgHash(hh ^ 0x3u)) < 0.4f ? gMuted : gMid;
        return gLight;
    };
    // A small round cluster of leaves, flattened a little, with holes in it.
    auto cluster = [&](PgV3 p, float rl, float u) {
        const float rz = rl * 0.78f;
        const int ix = int(std::ceil(rl)), iz = int(std::ceil(rz));
        const int px = int(std::lround(p.x)), py = int(std::lround(p.y)), pz = int(std::lround(p.z));
        for (int dz = -iz; dz <= iz; ++dz)
            for (int dy = -ix; dy <= ix; ++dy)
                for (int dx = -ix; dx <= ix; ++dx) {
                    const float q = float(dx * dx + dy * dy) / (rl * rl) + float(dz * dz) / (rz * rz);
                    if (q > 1.0f) continue;
                    const uint32_t hh = pgHash3(px + dx, py + dy, pz + dz, bs ^ 0x7ea5u);
                    if (pgHashF(hh) > 0.86f - 0.4f * q) continue;
                    const float sh = 0.28f + 0.3f * float(dz) / rz + 0.25f * u + (pgHashF(pgHash(hh)) - 0.5f) * 0.55f;
                    g.put(px + dx, py + dy, pz + dz, leafCol(sh, hh));
                }
    };
    // Twigs off a curved limb A-C-B from parameter t0 on, each ending in a
    // leaf cluster (and often one more half way along); `dead` leaves them bare.
    auto twigs = [&](PgV3 A, PgV3 C, PgV3 B, float t0, float scale, float u, bool dead) {
        const float arcLen = pgLen(C - A) + pgLen(B - C);
        const float step = aspen ? r.range(1.8f, 2.6f) : r.range(2.0f, 3.0f);
        int side = (r.next() & 1) ? 1 : -1;
        for (float sa = t0 * arcLen; sa < arcLen - 1.0f; sa += step) {
            const float tt = sa / arcLen;
            const PgV3 p = pgBez(A, C, B, tt);
            const PgV3 tan = pgBezTan(A, C, B, tt);
            const PgV3 perp = pgNorm(PgV3{-tan.y, tan.x, 0.0f});
            side = -side;
            // an aspen's twigs rise; a paper birch's hang as often as not
            const float up = aspen ? r.range(0.2f, 0.8f) : r.range(-0.45f, 0.6f);
            const PgV3 td = pgNorm(tan * 0.45f + perp * (0.9f * float(side)) + PgV3{0.0f, 0.0f, up});
            const float tl = r.range(2.5f, 6.5f) * (1.0f - 0.35f * tt) * scale;
            const PgV3 e = p + td * (dead ? tl * 0.6f : tl);
            pgLine(p, e, [&](int x, int y, int zz, float) { g.put(x, y, zz, cGrey); });
            if (dead) continue;
            const float rl = r.range(1.8f, 3.0f) * (aspen ? 0.9f : 1.0f);
            cluster(e, rl, u);
            if (r.f() < 0.35f)  // a bunch, not a bead on a string
                cluster(e + PgV3{r.range(-1.8f, 1.8f), r.range(-1.8f, 1.8f), r.range(-1.2f, 1.5f)}, rl * 0.8f, u);
            if (tl > 3.5f && r.f() < 0.6f) cluster(p + td * (tl * 0.5f), rl * 0.7f, u - 0.05f);
        }
    };
    // A limb from A on the stem to B on the crown's envelope: it leaves the
    // stem steeply and bends outward, and a paper birch's lower ones nod at
    // the tip. White where it is thick, grey twig where it is thin.
    auto limb = [&](PgV3 A, PgV3 B, float u, bool dead) {
        const PgV3 dh{B.x - A.x, B.y - A.y, 0.0f};
        const float Lh = pgLen(dh);
        if (Lh < 1.0f) return;
        const PgV3 hd = dh * (1.0f / Lh);
        PgV3 C = A + hd * (Lh * 0.28f) + PgV3{0.0f, 0.0f, (B.z - A.z) * 0.78f};
        if (!aspen && !dead && u < 0.55f) B.z -= Lh * r.range(0.0f, 0.18f);
        // under the box top by a cluster's height, or the crown is shorn flat
        B.z = std::min(B.z, float(H) - 5.0f);
        C.z = std::min(C.z, float(H) - 4.0f);
        const float L = pgLen(B - A);
        const float rb = std::clamp(0.25f + L * 0.018f, 0.3f, 1.1f) * (dead ? 0.7f : 1.0f);
        const int nseg = std::max(2, int(L / 3.0f));
        const uint32_t lh = pgHash(r.next());
        for (int i = 0; i < nseg; ++i) {
            const float s0 = float(i) / float(nseg), s1 = float(i + 1) / float(nseg);
            const bool pale = pgHashF(pgHash(lh + uint32_t(i))) < 0.75f;
            const uint8_t wc = dead ? (pale ? cCream : cGrey) : (s0 < 0.6f ? (pale ? cWhite : cCream) : cGrey);
            pgLimb(g, pgBez(A, C, B, s0), pgBez(A, C, B, s1), rb * (1.0f - 0.8f * s0), rb * (1.0f - 0.8f * s1), wc);
        }
        const float scale = std::min(1.0f, 0.4f + L / 25.0f);
        twigs(A, C, B, dead ? 0.4f : 0.3f, scale, u, dead);
        if (dead) return;
        const PgV3 tipDir = pgNorm(pgBezTan(A, C, B, 1.0f) + PgV3{0.0f, 0.0f, aspen ? 0.4f : 0.0f});
        const PgV3 tip = B + tipDir * 1.5f;
        pgLine(B, tip, [&](int x, int y, int zz, float) { g.put(x, y, zz, cGrey); });
        cluster(tip, r.range(2.2f, 3.2f), u + 0.1f);
        // a long limb forks once or twice
        if (L > 18.0f) {
            const int nf = L > 30.0f ? 2 : 1;
            const float laz = std::atan2(hd.y, hd.x);
            for (int kf = 0; kf < nf; ++kf) {
                const float t = r.range(0.35f, 0.65f);
                const PgV3 p = pgBez(A, C, B, t);
                const float faz = laz + r.range(0.45f, 1.0f) * ((kf & 1) ? -1.0f : 1.0f);
                const PgV3 fh{std::cos(faz), std::sin(faz), 0.0f};
                const float fl = std::min(Lh * (1.0f - t) * r.range(0.55f, 0.85f), toWall(p.x, p.y, fh.x, fh.y) - 2.0f);
                if (fl < 3.0f) continue;
                PgV3 fb = p + fh * fl + PgV3{0.0f, 0.0f, fl * (aspen ? 0.8f : 0.5f)};
                fb.z = std::min(fb.z, float(H) - 5.0f);
                const PgV3 fc = p + fh * (fl * 0.35f) + PgV3{0.0f, 0.0f, (fb.z - p.z) * 0.75f};
                const float fr = std::max(0.3f, rb * 0.45f);
                pgLimb(g, p, fc, fr, fr * 0.6f, cGrey);
                pgLimb(g, fc, fb, fr * 0.6f, 0.0f, cGrey);
                twigs(p, fc, fb, 0.2f, scale * 0.85f, u, false);
                cluster(fb, r.range(2.0f, 2.8f), u + 0.1f);
            }
        }
    };

    // -- the crowns -------------------------------------------------------------
    // Each stem's crown is an OVAL: limbs leave the stem all the way up the
    // crown and each runs up and out to a point on the oval's surface, so the
    // lower limbs fill the middle of the crown and the upper ones round its top.
    for (int k = 0; k < n; ++k) {
        const PgStem &s = stems[size_t(k)];
        const float zb = s.zCrown, zt = k == 0 ? float(H - 1) : s.h + 1.0f;
        const float span = std::max(8.0f, zt - zb);
        const float zw = zb + span * (aspen ? 0.45f : 0.4f);  // the widest point
        auto env = [&](float zq) {
            const float e = zq < zw ? (zw - zq) / (zw - zb) : (zq - zw) / (zt - zw);
            return std::pow(std::max(0.0f, 1.0f - std::pow(std::fabs(e), 2.6f)), 0.385f);  // fuller than an ellipse
        };
        const float gap = span / (aspen ? 34.0f : 28.0f);  // ~30 limbs, whatever the size
        float z = zb;
        float az = r.range(0.0f, twoPi);
        while (z < zb + span * 0.93f) {
            az += 2.39996f + r.range(-0.45f, 0.45f);
            // in a clump the limbs face out, away from the other stems
            const float face = n > 1 ? 0.5f + 0.5f * std::cos(az - s.az) : 1.0f;
            if (n > 1 && r.f() > 0.3f + 0.7f * face) {
                z += gap * 0.3f;
                continue;
            }
            const PgV3 c = s.at(z);
            const float ze = std::min(zt - 5.0f, z + span * (aspen ? r.range(0.12f, 0.35f) : r.range(0.06f, 0.3f)));
            const PgV3 ce = s.at(std::min(ze, s.h));
            const PgV3 hd{std::cos(az), std::sin(az), 0.0f};
            const float wall = toWall(ce.x, ce.y, hd.x, hd.y) - 2.5f;
            const float want = n == 1 ? wall : s.reach * (0.55f + 0.45f * face);
            const float Rt = std::min(wall, want * env(ze) * r.range(0.78f, 1.02f));
            if (Rt >= 2.5f)
                limb(c + hd * (s.radius(z) * 0.5f), PgV3{ce.x + hd.x * Rt, ce.y + hd.y * Rt, ze}, (ze - zb) / span, false);
            // short leafy sprays straight off the stem fill the crown's middle
            for (int sp = r.irange(1, 2); sp > 0; --sp) {
                const float saz = r.range(0.0f, twoPi);
                const PgV3 sd = pgNorm(PgV3{std::cos(saz), std::sin(saz), r.range(0.3f, 1.2f)});
                const PgV3 a0 = s.at(z + r.range(0.0f, gap));
                const PgV3 e = a0 + sd * r.range(2.0f, 6.0f);
                pgLine(a0, e, [&](int x, int y, int zz, float) { g.put(x, y, zz, cGrey); });
                cluster(e, r.range(1.8f, 2.8f), (z - zb) / span);
            }
            z += gap * r.range(0.6f, 1.4f);
        }
        // the leader and its top cluster; the main stem's reaches the box top
        const PgV3 top = s.at(s.h);
        pgLine(top, PgV3{top.x, top.y, zt}, [&](int x, int y, int zz, float) { g.put(x, y, zz, cGrey); });
        cluster(PgV3{top.x, top.y, zt - 1.2f}, 1.8f, 1.0f);
        for (int i = 0; i < 5; ++i) {  // a rounded cap, not a spike
            const float caz = r.range(0.0f, twoPi), cr = r.range(1.5f, 5.0f), cz = zt - r.range(4.0f, 10.0f);
            const PgV3 cc{top.x + std::cos(caz) * cr, top.y + std::sin(caz) * cr, cz};
            pgLine(PgV3{top.x, top.y, cz - 2.0f}, cc, [&](int x, int y, int zz, float) { g.put(x, y, zz, cGrey); });
            cluster(cc, r.range(2.2f, 3.0f), 0.95f);
        }
        // a paper birch keeps a few dead limbs under its crown
        const int nd = aspen ? r.irange(0, 1) : r.irange(1, 3);
        for (int i = 0; i < nd; ++i) {
            const float zd = s.zCrown - r.range(2.0f, 22.0f);
            if (zd < s.zDark + 8.0f) continue;
            const float daz = r.range(0.0f, twoPi);
            const PgV3 c = s.at(zd);
            const PgV3 hd{std::cos(daz), std::sin(daz), 0.0f};
            const float Lh = std::min(toWall(c.x, c.y, hd.x, hd.y) - 1.0f, r.range(4.0f, 13.0f));
            if (Lh > 2.0f) limb(c, c + hd * Lh + PgV3{0.0f, 0.0f, Lh * std::tan(r.range(0.25f, 0.6f))}, 0.0f, true);
        }
    }

    // THE SLOT'S WIDTH IS A PROMISE (see pgTree): measured on the voxels, and
    // if the crown is short of 94% of the box on an axis, a limb goes out to
    // the wall along it, from the stem that leans furthest that way.
    for (int axis = 0; axis < 2; ++axis)
        for (int tries = 0; tries < 3; ++tries) {
            int extLo = 0, extHi = 0;
            for (int zz = 0; zz < g.nz; ++zz)
                for (int yy = 0; yy < g.ny; ++yy)
                    for (int xx = 0; xx < g.nx; ++xx)
                        if (g.v[g.idx(xx, yy, zz)]) {
                            const int d = axis == 0 ? xx - g.cx : yy - g.cy;
                            extLo = std::max(extLo, -d), extHi = std::max(extHi, d);
                        }
            const int half = axis == 0 ? hx : hy;
            if (float(std::max(extLo, extHi)) >= float(half) * 0.94f) break;
            // grow the side that is already fuller; a tie picks at random
            const float sgn = extHi > extLo ? 1.0f : (extLo > extHi ? -1.0f : ((r.next() & 1) ? 1.0f : -1.0f));
            int best = 0;
            float bestLean = -1e9f;
            for (int k = 0; k < n; ++k) {
                const PgV3 t = stems[size_t(k)].top;
                const float lean = sgn * (axis == 0 ? t.x : t.y);
                if (lean > bestLean) bestLean = lean, best = k;
            }
            const PgStem &s = stems[size_t(best)];
            const float az = (axis == 0 ? 0.0f : 0.5f * kPgPi) + (sgn < 0.0f ? kPgPi : 0.0f) + r.range(-0.12f, 0.12f);
            const float zFix = s.zCrown + (s.h - s.zCrown) * r.range(0.25f, 0.45f);
            const PgV3 c = s.at(zFix);
            const float Lh = toWall(c.x, c.y, std::cos(az), std::sin(az)) - 0.5f;
            const PgV3 hd{std::cos(az), std::sin(az), 0.0f};
            if (Lh > 2.0f) limb(c, c + hd * Lh + PgV3{0.0f, 0.0f, Lh * 0.45f}, 0.35f, false);
        }
    return pgFinish(g, pal);
}

}  // namespace pinegen

// WHICH SLOTS A MAP GROWS -- generatePines' filter, and TreeStream::loadTreeMap's (tmKindOnMap_) so a pick never names a
// model that is not there. pnw: THE NORTH CASCADES' map (2026-11-27 -- TreeStream pnw_): their own kinds (pgIsPnw), the
// Pacific slope's that pinegen grows for other maps (pgIsPnwBorrowed, the Yosemite-only maple and dogwood slots included)
// and the Rockies' Engelmann spruce, subalpine fir and interior Douglas-fir -- but not the Rockies' limber pine and blue
// spruce, which do not grow there
inline bool pgSlotOnMap(size_t i, bool rockies, bool sequoias, bool yosemite, bool coast, bool city, bool east, bool pnw) {
    using namespace pinegen;
    const int k = kPgSlots[i].kind;
    if (!rockies && pgIsRockies(k)) return false;
    if (rockies && pgIsWestSierra(k) && !(pnw && pgIsPnwBorrowed(k))) return false;   // (and the Sierra's own not on the Rockies')
    if (pnw && (k == kPgLimber || k == kPgBlueSpruce)) return false;
    // (...nor, on it, the live slots of California's Jeffrey, red fir and sugar pine and the Great Basin's pinyon and
    //  juniper -- nothing there picks them since 2026-11-27, and 36 models were ~1 GB of the first run's over-budget;
    //  their SNAGS stay, the grey dead the scatter draws by height)
    // (the five young slots kept whatever their kind -- the saplings)
    if (pnw && i >= size_t(kPgYoungCount) && i < size_t(kPgLiveCount) &&
        (k == kPgJeffrey || k == kPgRedFir || k == kPgSugarPine || pgIsBasin(k)))
        return false;
    if (!pnw && pgIsPnw(k)) return false;
    if (!pnw && pgIsFitSlot(int(i))) return false;   // (the North Cascades' filled-in heights: theirs alone -- kPgFit0)
    if (!pnw && pgIsPnwSnagSlot(int(i))) return false;   // (...and their snags -- kPgPnwSnag0)
    // (NOR THE SIERRA JUNIPER, anywhere -- user 2026-10-25: "remove all of the sierra juniper trees from the map. they
    //  look bad": its slots stay, empty, so every other keeps its index and seed)
    if (k == kPgSierraJuniper) return false;
    if (pgIsRemovedSlot(int(i))) return false;   // (nor the slots taken out -- pgIsRemovedSlot)
    if (!sequoias && k == kPgSequoia) return false;
    if (!coast && pgIsCoast(k)) return false;
    if (!city && pgIsCity(k)) return false;
    if (!east && pgIsSmokies(k)) return false;   // (the Smokies' 42: only their map, and the deck)
    if (!yosemite && pgIsYosemiteSlot(int(i)) && !(pnw && pgIsPnwBorrowed(k))) return false;
    return true;
}

// Fifty pines, in slot order (see kPgSlots). Grown on every hardware thread:
// each tree has its own seed and its own grid, so the order they finish in
// changes nothing and the set is as deterministic as it was single-threaded.
#if V2_GEN_DECL_ONLY
std::vector<VoxModel> generatePines(uint32_t seed, bool rockies = true, bool sequoias = false, bool all = false, bool yosemite = false, bool coast = false, bool city = false, bool east = false, bool pnw = false);   // defined in platform/gen.cpp -- see core/gensplit.h
#else
// (rockies false: the Rockies' slots are left EMPTY -- a map with none of their types never draws them, so Lake Tahoe
//  does not grow, mesh and hold eighteen trees it cannot use; every other slot keeps its index and seed)
// (sequoias false: the giant sequoia's slots EMPTY too -- only a map with a grove grows its five 40-82 m giants)
// (all: every slot -- the asset editor's whole deck, V2_DECK_ALL -- but the Sierra juniper's, gone from the game)
// (yosemite false: Yosemite's own twelve EMPTY -- only its map grows them, and the deck)
// (coast false: Big Sur's twelve EMPTY -- the coast redwood, coast live oak and bay; only a map with LANDFIRE's redwood
//  forest or the coast's mixed evergreen woodland (7015 / 7014) grows them)
// (city false: New York's twelve EMPTY -- only a city place (place.h city) grows them)
// (east false: the Great Smoky Mountains' forty-two EMPTY -- only the Smokies grow them (TreeStream east_))

// PINECONES IN THE TREES (user 2026-11-20: "are pinecones on the forest floor and in the trees? if not make it so" -- the
// floor's were there (understorygen kCones, under every crown); the trees' (10-26's hangCones) never reached this engine).
// Stamped into each grown model once, so every tree on every map carries them for nothing. A cone hangs DOWN from a
// needle cell whose cells below are air (never on top of the foliage), in the OUTER part of a whorl (the shoots' tips,
// where they grow) and the upper crown; a true fir's stand UPRIGHT on its top boughs. Lengths in 10 cm voxels from the
// species' real cones: sugar pine 4 (25-50 cm), Jeffrey / ponderosa / gray pine 2, the firs 2 (upright 8-15 cm), the small
// ones 1 (lodgepole, white, whitebark, limber, pinyon, Douglas-fir, spruce, hemlock, sequoia). Cedars, junipers, redwood
// (cones under 3 cm) and the broadleaves: none. Colours: two browns already in the table (kPgW2, kPgRedBrown -- nothing
// minted) and never past the 12-colour budget (pineGenSelfCheck) -- with no room the tree's own darkest bark.
// V2_NO_CONES=1: none (the A/B).
// ...THE USER'S OWN CONE SINCE 2026-11-20 ("use my pinecone.vox and put them in the pine trees"): every cone hung is
// game/assets/decoration/pinecone.vox (uservox.h, 3 x 3 x 5) -- hanging, its stalk (z 4) just under the needle cell and its
// tip down; a true fir's standing on its bough, the stalk on it and the tip up. Its seven browns go into the tree's own
// palette as two (light and dark by the file's own shading -- the 12-colour budget), and the whole 3 x 3 x 5 must be air.
// Fewer than the old stubs, it being bigger: one a ~2500 needle cells, 3 to 24 a tree
inline void pgHangCones(VoxModel &m, int kind, uint32_t seed) {
    using namespace pinegen;
    int len = 0;
    bool upright = false, upper = true;
    switch (kind) {
    case kPgSugarPine: len = 4; break;
    case kPgJeffrey: case kPgPonderosa: case kPgGrayPine: len = 2; break;
    case kPgRedFir: case kPgSubFir: case kPgWhiteFir: case kPgSilverFir: len = 2, upright = true; break;
    case kPgLodgepole: case kPgWhitePine: case kPgWhitebark: case kPgLimber: case kPgPinyon: case kPgSequoia:
    case kPgWLarch: case kPgSubLarch: len = 1; break;
    case kPgDougFir: case kPgDouglasFirW: case kPgEngSpruce: case kPgBlueSpruce: case kPgHemlock: case kPgEHemlock: case kPgWHemlock:
        len = 1, upper = false; break;   // (all through the crown)
    default: return;
    }
    if (m.sx <= 0 || m.sz < 40) return;   // (a sapling under 4 m bears none)
    const size_t sxy = size_t(m.sx) * size_t(m.sy);
    auto idx = [&](int x, int y, int z) { return size_t(x) + size_t(y) * size_t(m.sx) + size_t(z) * sxy; };
    bool inUse[256] = {}, leaf[256] = {};
    for (uint8_t c : m.m) inUse[c] = true;
    int used = 0, darkBark = 0, darkSum = 1 << 30;
    for (int c = 1; c < 256; ++c) {
        if (!inUse[c]) continue;
        ++used;
        const auto &p = m.pal[size_t(c - 1)];
        leaf[c] = p[1] >= std::max(p[0], p[2]) + 8;
        if (!leaf[c] && p[0] + p[1] + p[2] < darkSum) darkSum = p[0] + p[1] + p[2], darkBark = c;
    }
    auto colour = [&](PgCol k) -> int {
        for (int c = 1; c < 256; ++c)
            if (inUse[c] && m.pal[size_t(c - 1)][0] == k.r && m.pal[size_t(c - 1)][1] == k.g && m.pal[size_t(c - 1)][2] == k.b) return c;
        if (used >= 12) return darkBark;
        for (int c = 1; c < 256; ++c)
            if (!inUse[c] && m.pal[size_t(c - 1)][3] == 0) {
                m.pal[size_t(c - 1)] = {k.r, k.g, k.b, 255};
                inUse[c] = true, ++used;
                return c;
            }
        return darkBark;
    };
    // the crown: its height range and each row's widest reach from the trunk's axis
    const float cx = 0.5f * float(m.sx - 1), cy = 0.5f * float(m.sy - 1);
    std::vector<float> reach2(size_t(m.sz), 0.0f);
    int zLo = m.sz, zHi = -1;
    size_t nLeaf = 0;
    for (int z = 0; z < m.sz; ++z)
        for (int y = 0; y < m.sy; ++y)
            for (int x = 0; x < m.sx; ++x)
                if (leaf[m.m[idx(x, y, z)]]) {
                    const float d2 = (float(x) - cx) * (float(x) - cx) + (float(y) - cy) * (float(y) - cy);
                    reach2[size_t(z)] = std::max(reach2[size_t(z)], d2);
                    zLo = std::min(zLo, z), zHi = std::max(zHi, z), ++nLeaf;
                }
    if (zHi < 0 || !darkBark) return;
    const int zFrom = zLo + int((zHi - zLo) * (upright ? 0.8f : upper ? 0.35f : 0.15f));
    (void)len;
    const VoxModel &cone = uservox::get(uservox::kPinecone);
    const int cw = cone.sx, cd = cone.sy, ch = cone.sz;
    // where the cone's (cx, cy, cz) lands under (over, upright) the needle cell at (x, y, z)
    auto spot = [&](int x, int y, int z, int kx, int ky, int kz, int *tx, int *ty, int *tz) {
        *tx = x + kx - cw / 2, *ty = y + ky - cd / 2;
        *tz = upright ? z + (ch - kz) : z - (ch - kz);
    };
    auto clear = [&](int x, int y, int z) {   // every cell the cone takes is inside the model and air
        for (int kz = 0; kz < ch; ++kz)
            for (int ky = 0; ky < cd; ++ky)
                for (int kx = 0; kx < cw; ++kx) {
                    if (!cone.at(kx, ky, kz)) continue;
                    int tx, ty, tz;
                    spot(x, y, z, kx, ky, kz, &tx, &ty, &tz);
                    if (tx < 0 || ty < 0 || tz < 1 || tx >= m.sx || ty >= m.sy || tz >= m.sz || m.m[idx(tx, ty, tz)]) return false;
                }
        return true;
    };
    std::vector<uint32_t> cand;
    for (int z = std::max(zFrom, 1); z <= zHi; ++z)
        for (int y = 0; y < m.sy; ++y)
            for (int x = 0; x < m.sx; ++x) {
                if (!leaf[m.m[idx(x, y, z)]]) continue;
                const float d2 = (float(x) - cx) * (float(x) - cx) + (float(y) - cy) * (float(y) - cy);
                if (d2 < 0.3f * reach2[size_t(z)]) continue;   // (the outer ~45% of the whorl)
                if (clear(x, y, z)) cand.push_back(uint32_t(idx(x, y, z)));
            }
    if (cand.empty()) return;
    const int want = std::clamp(int(nLeaf / size_t(2500)), 3, 24);
    // the file's browns as two of the tree's: its lighter half and its darker
    int lum[256] = {};
    int lumLo = 1 << 30, lumHi = -1;
    for (uint8_t c : cone.m)
        if (c) {
            const auto &q = cone.pal[size_t(c - 1)];
            lum[c] = q[0] + q[1] + q[2];
            lumLo = std::min(lumLo, lum[c]), lumHi = std::max(lumHi, lum[c]);
        }
    const int lumMid = (lumLo + lumHi) / 2;
    int light = darkBark, dark = darkBark;
    {
        int nL = 0, nD = 0, sL[3] = {}, sD[3] = {};
        for (uint8_t c : cone.m)
            if (c) {
                const auto &q = cone.pal[size_t(c - 1)];
                int *acc = lum[c] >= lumMid ? sL : sD;
                (lum[c] >= lumMid ? nL : nD) += 1;
                for (int k = 0; k < 3; ++k) acc[k] += q[size_t(k)];
            }
        if (nL) light = colour(PgCol{uint8_t(sL[0] / nL), uint8_t(sL[1] / nL), uint8_t(sL[2] / nL)});
        dark = nD ? colour(PgCol{uint8_t(sD[0] / nD), uint8_t(sD[1] / nD), uint8_t(sD[2] / nD)}) : light;
    }
    PgRng r(seed);
    int placed = 0;
    // ONE CONE, NEVER A BUNCH (user 2026-11-21: "it looks like your grouping pine cones together... prevent that from
    // happening. just one pinecone"): air alone let two hang side by side as one clump -- each now keeps 0.6 m (6 voxels,
    // centre to centre) from every cone already hung
    constexpr int kConeGap2 = 6 * 6;
    std::vector<std::array<int, 3>> hung;
    for (size_t i = 0; i < cand.size() && placed < want; ++i) {
        const size_t j = i + size_t(r.next() % uint32_t(cand.size() - i));
        std::swap(cand[i], cand[j]);
        const size_t at = cand[i];
        const int z = int(at / sxy), y = int((at % sxy) / size_t(m.sx)), x = int(at % size_t(m.sx));
        bool crowded = false;   // (not `near` -- a Windows macro)
        for (const auto &q : hung)
            if ((q[0] - x) * (q[0] - x) + (q[1] - y) * (q[1] - y) + (q[2] - z) * (q[2] - z) < kConeGap2) { crowded = true; break; }
        if (crowded) continue;
        if (!clear(x, y, z)) continue;   // (a cone stamped since took its air)
        hung.push_back({x, y, z});
        for (int kz = 0; kz < ch; ++kz)
            for (int ky = 0; ky < cd; ++ky)
                for (int kx = 0; kx < cw; ++kx) {
                    const uint8_t c = cone.at(kx, ky, kz);
                    if (!c) continue;
                    int tx, ty, tz;
                    spot(x, y, z, kx, ky, kz, &tx, &ty, &tz);
                    m.m[idx(tx, ty, tz)] = uint8_t(lum[c] >= lumMid ? light : dark);
                }
        ++placed;
    }
}

// THE WET SIDE'S MOSS AND LICHEN (user 2026-11-27 night, "do all 5" -- #5): the North Cascades' west-side old growth wears
// its epiphytes -- witch's hair / old man's beard (Alectoria, Usnea) hanging pale grey-green off the limbs of the old
// hemlocks, Douglas-firs, silver firs and redcedars, moss mats along the limbs' tops and up the trunks' feet, and the
// bigleaf maple, the valley's moss tree, clothed in it. Stamped into the grown model as the cones are: lichen strands
// 2-6 voxels (0.2-0.6 m) hanging under limb wood with air below in the crown's middle and upper parts; moss one voxel on
// a limb's top and on the trunk's outside up to a quarter of the tree. Both are needle-class colours (they sway and snow
// as the foliage does) and stay in the 12-colour budget (no room: none). PG_DRAPE 0 until the user has seen it (a look
// change -- shown first).
#ifndef PG_DRAPE
#define PG_DRAPE 1   // (ON since 2026-11-27 night, user: "turn on all 3")
#endif
inline void pgDrape(VoxModel &m, int slot, uint32_t seed) {
    using namespace pinegen;
    if (!PG_DRAPE || m.sx <= 0 || m.sz < 80) return;
    const PgSlotSpec &spec = kPgSlotSpecs[size_t(slot)];
    const std::string arch = spec.arch;
    const bool maple = spec.kind == kPgBigleafMaple;
    const bool wet = spec.kind == kPgWHemlock || spec.kind == kPgWRedcedar || spec.kind == kPgSilverFir || spec.kind == kPgDouglasFirW;
    const bool oldTree = arch.find("old") != std::string::npos || arch.find("giant") != std::string::npos ||
                         arch.find("mossy") != std::string::npos || arch.find("valley") != std::string::npos || spec.hM >= 45.0f;
    if (!maple && !(wet && oldTree)) return;
    const float pLichen = maple ? 0.01f : 0.05f, pMossLimb = maple ? 0.7f : 0.25f, pMossTrunk = maple ? 0.8f : 0.35f;
    const float trunkTop = maple ? 0.6f : 0.25f;
    const size_t sxy = size_t(m.sx) * size_t(m.sy);
    auto idx = [&](int x, int y, int z) { return size_t(x) + size_t(y) * size_t(m.sx) + size_t(z) * sxy; };
    bool inUse[256] = {}, leaf[256] = {};
    for (uint8_t c : m.m) inUse[c] = true;
    int used = 0;
    for (int c = 1; c < 256; ++c) {
        if (!inUse[c]) continue;
        ++used;
        const auto &p = m.pal[size_t(c - 1)];
        leaf[c] = p[1] >= std::max(p[0], p[2]) + 8;
    }
    auto colour = [&](PgCol k) -> int {
        for (int c = 1; c < 256; ++c)
            if (inUse[c] && m.pal[size_t(c - 1)][0] == k.r && m.pal[size_t(c - 1)][1] == k.g && m.pal[size_t(c - 1)][2] == k.b) return c;
        if (used >= 12) return 0;
        for (int c = 1; c < 256; ++c)
            if (!inUse[c] && m.pal[size_t(c - 1)][3] == 0) {
                m.pal[size_t(c - 1)] = {k.r, k.g, k.b, 255};
                inUse[c] = true, leaf[c] = true, ++used;
                return c;
            }
        return 0;
    };
    int cMoss = colour(PgCol{86, 116, 44});      // a feather moss mat, damp
    if (!cMoss) {   // (no room in the 12: the tree's own green nearest it -- the mats still read on the bark)
        int best = 1 << 30;
        for (int c = 1; c < 256; ++c)
            if (inUse[c] && leaf[c]) {
                const auto &p = m.pal[size_t(c - 1)];
                const int d = std::abs(p[0] - 86) + std::abs(p[1] - 116) + std::abs(p[2] - 44);
                if (d < best) best = d, cMoss = c;
            }
    }
    const int cLichen = maple ? 0 : colour(PgCol{170, 186, 152});   // witch's hair, pale grey-green
    if (!cMoss && !cLichen) return;
    // the trunk's radius a layer: its wood within a tenth of the box round the axis
    const float cx = 0.5f * float(m.sx - 1), cy = 0.5f * float(m.sy - 1);
    const float core = 0.1f * float(std::min(m.sx, m.sy));
    std::vector<float> rT(size_t(m.sz), 0.0f);
    for (int z = 0; z < m.sz; ++z) {
        int n = 0;
        for (int y = 0; y < m.sy; ++y)
            for (int x = 0; x < m.sx; ++x) {
                const uint8_t c = m.m[idx(x, y, z)];
                if (!c || leaf[c]) continue;
                const float dx = float(x) - cx, dy = float(y) - cy;
                if (dx * dx + dy * dy <= core * core) ++n;
            }
        rT[size_t(z)] = std::sqrt(float(n) / 3.14159f);
    }
    PgRng rr(seed);
    std::vector<size_t> put;   // (written after the scan: a strand never seeds another)
    std::vector<uint8_t> putC;
    for (int z = 1; z + 1 < m.sz; ++z) {
        const float u = float(z) / float(m.sz);
        for (int y = 1; y + 1 < m.sy; ++y)
            for (int x = 1; x + 1 < m.sx; ++x) {
                const uint8_t c = m.m[idx(x, y, z)];
                if (!c || leaf[c]) continue;
                const float dx = float(x) - cx, dy = float(y) - cy, d = std::sqrt(dx * dx + dy * dy);
                const bool trunk = d <= rT[size_t(z)] + 1.0f;
                // (a maple's leaning, forked stems are not the axis's trunk: below its moss line every bark voxel takes it on
                //  an open side)
                if (maple && cMoss && u <= trunkTop) {
                    if (rr.f() >= pMossTrunk) continue;
                    static const int kD[4][2] = {{1, 0}, {-1, 0}, {0, 1}, {0, -1}};
                    const int k0 = int(rr.f() * 4.0f) & 3;
                    for (int q = 0; q < 4; ++q) {
                        const int ox = x + kD[(k0 + q) & 3][0], oy = y + kD[(k0 + q) & 3][1];
                        if (!m.m[idx(ox, oy, z)]) {
                            put.push_back(idx(ox, oy, z)), putC.push_back(uint8_t(cMoss));
                            break;
                        }
                    }
                    if (!m.m[idx(x, y, z + 1)]) put.push_back(idx(x, y, z + 1)), putC.push_back(uint8_t(cMoss));
                    continue;
                }
                if (trunk) {
                    // moss on the trunk's outside, low: the empty neighbour outward
                    if (!cMoss || u > trunkTop || rr.f() >= pMossTrunk) continue;
                    const int ox = x + (dx > 0.5f ? 1 : dx < -0.5f ? -1 : 0), oy = y + (dy > 0.5f ? 1 : dy < -0.5f ? -1 : 0);
                    if ((ox != x || oy != y) && !m.m[idx(ox, oy, z)]) put.push_back(idx(ox, oy, z)), putC.push_back(uint8_t(cMoss));
                    continue;
                }
                // a limb: moss on its top, lichen hanging from its underside
                if (cMoss && u < 0.8f && !m.m[idx(x, y, z + 1)] && rr.f() < pMossLimb) put.push_back(idx(x, y, z + 1)), putC.push_back(uint8_t(cMoss));
                if (cLichen && u > 0.3f && u < 0.92f && !m.m[idx(x, y, z - 1)] && rr.f() < pLichen) {
                    const int len = 2 + int(rr.f() * 5.0f);
                    int sx2 = x, sy2 = y;
                    for (int k = 1; k <= len && z - k >= 1; ++k) {
                        if (k > 2 && rr.f() < 0.25f) sx2 += rr.f() < 0.5f ? 1 : -1;   // (a strand sways a little)
                        if (sx2 < 0 || sx2 >= m.sx || m.m[idx(sx2, sy2, z - k)]) break;
                        put.push_back(idx(sx2, sy2, z - k)), putC.push_back(uint8_t(cLichen));
                    }
                }
            }
    }
    for (size_t k = 0; k < put.size(); ++k)
        if (!m.m[put[k]]) m.m[put[k]] = putC[k];
}

V2_GEN_INLINE std::vector<VoxModel> generatePines(uint32_t seed, bool rockies, bool sequoias, bool all, bool yosemite, bool coast, bool city, bool east,
                                                  bool pnw = false) {
    using namespace pinegen;
    std::vector<VoxModel> out(kPgSlots.size());
    std::atomic<size_t> next{0};
    const bool noCones = std::getenv("V2_NO_CONES") != nullptr;   // (pgHangCones)
    auto work = [&] {
        for (size_t i = next++; i < kPgSlots.size(); i = next++) {
            if (!all && !pgSlotOnMap(i, rockies, sequoias, yosemite, coast, city, east, pnw)) continue;
            // (the deck -- all -- grows every slot but the Sierra juniper's and the removed: pgSlotOnMap's two rules for all)
            if (all && (kPgSlots[i].kind == kPgSierraJuniper || pgIsRemovedSlot(int(i)))) continue;
            out[i] = pgTree(pgHash(seed * 31u + 0x5100u + uint32_t(i)), int(i));
            if (i < size_t(kPgLiveCount) && !noCones) pgHangCones(out[i], kPgSlots[i].kind, pgHash(seed * 31u + 0xC0E5u + uint32_t(i)));
            if (i < size_t(kPgLiveCount)) pgDrape(out[i], int(i), pgHash(seed * 31u + 0xD4A9u + uint32_t(i)));
        }
    };
    const unsigned nt = std::max(1u, std::min(16u, std::thread::hardware_concurrency()));
    std::vector<std::thread> pool;
    for (unsigned t = 1; t < nt; ++t) pool.emplace_back(work);
    work();
    for (std::thread &t : pool) t.join();
    return out;
}
#endif

// Sixteen birches and aspens, in slot order: slot k replaces
// game/assets/foilage/birch_trees/(k+1).vox (see kPgBirchSlots).
// -- SNOW ON THE BOUGHS, AS VOXELS ------------------------------------------------
//
// (user 2026-09-27: "the snow on top of trees seem to be just flat pixels. the
//  snow needs to be represented as voxels on top of trees where there is snow
//  at the peaks.")
//
// The shader's snow bit (treeFlags 4) paints the upward FACES white, which is
// flat: a painted lid. Snow on a conifer is a LAYER -- it sits on each branch
// tier's upper side and humps up on the crown -- so a tree in the snowpack now
// stands as its own snow-dressed copy: every top surface open to the sky gets
// two voxels of snow (one where the wind took some), a surface sheltered by a
// little of the tree above gets one, one under thick boughs gets none. The
// white is the birch bark's exact (244,243,238): the pines load first and mint
// it, the birches then share it, so the full palette pays nothing. The model
// grows three voxels taller to hold the cap; its base is untouched, so it stands
// exactly where the bare tree would.
#if V2_GEN_DECL_ONLY
VoxModel pgSnowDressed(const VoxModel &m, uint32_t seed);   // defined in platform/gen.cpp -- see core/gensplit.h
#else
V2_GEN_INLINE VoxModel pgSnowDressed(const VoxModel &m, uint32_t seed) {
    VoxModel s;
    s.sx = m.sx, s.sy = m.sy, s.sz = m.sz + 3;
    s.pal = m.pal;
    int snow = 0;
    for (int i = 0; i < 255; ++i)
        if (!s.pal[size_t(i)][3]) { snow = i + 1; break; }
    if (!snow) return m;   // a full model palette: leave it bare
    s.pal[size_t(snow - 1)] = {244, 243, 238, 255};
    s.m.assign(size_t(s.sx) * s.sy * s.sz, 0);
    const size_t layer = size_t(m.sx) * m.sy;
    for (int z = 0; z < m.sz; ++z)
        std::copy(m.m.begin() + ptrdiff_t(layer * size_t(z)), m.m.begin() + ptrdiff_t(layer * size_t(z + 1)),
                  s.m.begin() + ptrdiff_t(layer * size_t(z)));
    auto put = [&](int x, int y, int z) {
        uint8_t &c = s.m[size_t(x) + size_t(y) * s.sx + size_t(z) * layer];
        if (!c) c = uint8_t(snow);
    };
    for (int y = 0; y < m.sy; ++y)
        for (int x = 0; x < m.sx; ++x) {
            int above = 0;   // solid voxels over this one in the column: how sheltered it is
            for (int z = m.sz - 1; z >= 1; --z) {
                if (!m.at(x, y, z)) continue;
                if (!m.at(x, y, z + 1)) {
                    const float h = pinegen::pgHashF(pinegen::pgHash3(x, y, z, seed));
                    // the peaks' pack is deep (to 1.2 m): up to three voxels on
                    // what the sky sees, one under a thin shelter of boughs
                    const int depth = above == 0 ? (h < 0.35f ? 3 : h < 0.85f ? 2 : 1)
                                      : above <= 3 ? (h < 0.7f ? 1 : 0) : 0;
                    for (int k = 1; k <= depth; ++k) put(x, y, z + k);
                }
                ++above;
            }
        }
    return s;
}
#endif

inline std::vector<VoxModel> generateBirches(uint32_t seed) {
    using namespace pinegen;
    std::vector<VoxModel> out;
    out.reserve(kPgBirchSlots.size());
    for (size_t i = 0; i < kPgBirchSlots.size(); ++i)
        out.push_back(pgBirch(pgHash(seed * 31u + 0xB1C0u + uint32_t(i)), kPgBirchSlots[i]));
    return out;
}

// One small cone, 3 x 3 x 5: the tip at z=0 on the centre column, rings of
// scales at z=1..3, the stalk at z=4 -- the pinecone.vox layout, which is hung
// by its TOP from a perch. Uses pinecone.vox's own seven browns.
#if V2_GEN_DECL_ONLY
VoxModel generatePinecone(uint32_t seed);   // defined in platform/gen.cpp -- see core/gensplit.h
#else
V2_GEN_INLINE VoxModel generatePinecone(uint32_t seed) {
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
#endif

// The contract, checked: one 26-connected component reached from z=0; a
// non-empty z=0 layer of bark near the x/y centre; every colour clearly needle
// (g >= max(r,b)+8) or clearly bark (g+5 <= max(r,b)), at least one bark and --
// for anything tree-sized -- at least one needle colour; at most 12 colours.
#if V2_GEN_DECL_ONLY
bool pineGenSelfCheck(const VoxModel &m, std::string *why);   // defined in platform/gen.cpp -- see core/gensplit.h
#else
V2_GEN_INLINE bool pineGenSelfCheck(const VoxModel &m, std::string *why) {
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
#endif

}  // namespace v2
