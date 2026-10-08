// ---------------------------------------------------------------------------
// swampgen.h -- THE ATCHAFALAYA'S TREES, GROWN FROM A SEED.
//
// (user 2026-09-28: "add the cypress swamp to the biome mix. make sure to
//  procedurally generate it like youve procedurally generated everything else".)
//
// The measured block is Lake Fausse Pointe on the Atchafalaya Basin, Louisiana
// -- the largest swamp in the US, 80% cypress-tupelo bottomland by LANDFIRE.
// What grows there, and what each has to read as at ten centimetres a voxel:
//
//   BALD CYPRESS   Taxodium distichum, the state tree: 10-40 m, a hugely
//                  FLARED, fluted buttress at the waterline, a straight
//                  grey-to-red-brown stringy bole, KNEES standing out of the
//                  water around it, a flat-topped irregular crown of feathery
//                  spring-green needles in layered sprays -- and SPANISH MOSS
//                  hanging in grey-green beards from every limb.
//   WATER TUPELO   Nyssa aquatica: a swollen bottle base in the water, a long
//                  clear grey bole, a narrow uneven crown of broad leaves.
//   LIVE OAK       Quercus virginiana, on the natural levees: a short trunk
//                  and enormous near-horizontal limbs, a wide dark evergreen
//                  crown dripping with moss.
//   BOTTOMLAND     water oak, sweetgum, hackberry: rounded mid-green crowns.
//   RED MAPLE / BLACK WILLOW: the wet edges -- a small multi-stemmed maple,
//                  a leaning willow with narrow pale leaves.
//
//   UNDERSTORY (decor kind 8, after the desert's shrubs)
//   DWARF PALMETTO Sabal minor: stiff green fans on stalks from the ground.
//   BUTTONBUSH     Cephalanthus: a rounded shrub with white ball flowers.
//
// desertgen.h's grid and primitives, so shrubgen's contract holds (nothing
// floats, z = 0 wood only, centred odd crop, WOOD / LEAVES / ACCENT palette).
// Spanish moss is a LEAF colour (grey-GREEN, green-dominant) so a felled
// cypress's collider is its wood, not its beard.
// ---------------------------------------------------------------------------
#pragma once

#include "world/desertgen.h"

namespace v2 {

namespace swampgen {

using namespace desertgen;

enum SwSpecies : int {
    kSwCypress = 0,
    kSwTupelo,
    kSwLiveOak,
    kSwBottomland,
    kSwMaple,
    kSwWillow,
    kSwPalmetto,
    kSwButtonbush,
    // A DEAD BALD CYPRESS -- the "ghost cypress" of every Louisiana swamp: a
    // silvered bole with its top snapped off, a few broken stubs, still on its
    // buttress in the water. Last so no index above moves.
    kSwSnag,
};
// The vegmap's SWAMP_MIX column each species is drawn for (tools/evt2veg.py):
// cypress, tupelo, liveoak, bottomland, maple (red maple and willow), palmetto.
inline int swMixOf(int species) {
    switch (species) {
        case kSwCypress: case kSwSnag: return 0;
        case kSwTupelo: return 1;
        case kSwLiveOak: return 2;
        case kSwBottomland: return 3;
        case kSwMaple: case kSwWillow: return 4;
        default: return 5;
    }
}
// THE SPECIES THAT STAND IN WATER -- the scatter lets these (and only these)
// root in the swamp's shallows.
inline bool swInWater(int species) { return species == kSwCypress || species == kSwTupelo || species == kSwSnag; }

struct SwSlot {
    int species;
    float heightM;
    int variant;
};
// PINE-LEVEL VARIETY (user 2026-09-28: "bring the swamp up to pine level
// vareity"): fifty live slots and eight snags, as pinegen has. Every slot is
// its own seed, and swTree / swCypress also shift its bark and leaf colours a
// little, so no two slots are the same tree even at one height. Heights span
// what the lidar measured here (p10 4 m, p50 15, p90 22, max 33).
//   cypress 18   young cones to the old flat-topped giants (variant 0/1/2)
//   tupelo 9, live oak 6, bottomland 10 (water oak / sweetgum / hackberry),
//   red maple 4, black willow 3, snags 8
inline constexpr SwSlot kTreeSlots[] = {
    {kSwCypress, 6.0f, 0},     {kSwCypress, 8.0f, 0},     {kSwCypress, 10.0f, 0},    {kSwCypress, 12.0f, 0},
    {kSwCypress, 14.0f, 0},    {kSwCypress, 15.0f, 1},    {kSwCypress, 17.0f, 0},    {kSwCypress, 18.0f, 1},
    {kSwCypress, 20.0f, 1},    {kSwCypress, 21.0f, 0},    {kSwCypress, 23.0f, 1},    {kSwCypress, 24.0f, 2},
    {kSwCypress, 26.0f, 1},    {kSwCypress, 27.0f, 2},    {kSwCypress, 29.0f, 1},    {kSwCypress, 31.0f, 2},
    {kSwCypress, 33.0f, 2},    {kSwCypress, 36.0f, 2},
    {kSwTupelo, 8.0f, 0},      {kSwTupelo, 10.0f, 1},     {kSwTupelo, 12.0f, 0},     {kSwTupelo, 14.0f, 1},
    {kSwTupelo, 16.0f, 0},     {kSwTupelo, 18.0f, 1},     {kSwTupelo, 20.0f, 0},     {kSwTupelo, 23.0f, 1},
    {kSwTupelo, 26.0f, 0},
    {kSwLiveOak, 7.0f, 0},     {kSwLiveOak, 9.0f, 1},     {kSwLiveOak, 11.0f, 2},    {kSwLiveOak, 13.0f, 0},
    {kSwLiveOak, 15.0f, 1},    {kSwLiveOak, 17.0f, 2},
    {kSwBottomland, 10.0f, 0}, {kSwBottomland, 12.0f, 1}, {kSwBottomland, 14.0f, 2}, {kSwBottomland, 16.0f, 0},
    {kSwBottomland, 18.0f, 1}, {kSwBottomland, 20.0f, 2}, {kSwBottomland, 22.0f, 0}, {kSwBottomland, 24.0f, 1},
    {kSwBottomland, 26.0f, 2}, {kSwBottomland, 28.0f, 0},
    {kSwMaple, 6.0f, 0},       {kSwMaple, 8.0f, 1},       {kSwMaple, 10.0f, 0},      {kSwMaple, 12.0f, 1},
    {kSwWillow, 7.0f, 0},      {kSwWillow, 10.0f, 1},     {kSwWillow, 13.0f, 0},
    {kSwSnag, 6.0f, 0},        {kSwSnag, 9.0f, 1},        {kSwSnag, 12.0f, 0},       {kSwSnag, 15.0f, 1},
    {kSwSnag, 18.0f, 0},       {kSwSnag, 21.0f, 1},       {kSwSnag, 24.0f, 0},       {kSwSnag, 28.0f, 1}};
inline constexpr int kTreeCount = int(sizeof(kTreeSlots) / sizeof(kTreeSlots[0]));
inline constexpr SwSlot kShrubSlots[] = {
    {kSwPalmetto, 1.2f, 0}, {kSwPalmetto, 1.8f, 1}, {kSwButtonbush, 1.6f, 0}, {kSwButtonbush, 2.4f, 1}};
inline constexpr int kShrubCount = int(sizeof(kShrubSlots) / sizeof(kShrubSlots[0]));
inline int treeSpeciesOf(int k) { return (k >= 0 && k < kTreeCount) ? kTreeSlots[k].species : -1; }
inline int shrubSpeciesOf(int k) { return (k >= 0 && k < kShrubCount) ? kShrubSlots[k].species : -1; }

// ONE SLOT'S OWN SHADE: a colour moved a little in brightness and warmth, so
// two slots of one species are not the same tree painted twice.
inline std::array<uint8_t, 3> swShade(const std::array<uint8_t, 3> &c, float bright, float warm) {
    auto ch = [](float v) { return uint8_t(std::clamp(v, 0.0f, 255.0f)); };
    return {ch(float(c[0]) * bright * (1.0f + warm)), ch(float(c[1]) * bright), ch(float(c[2]) * bright * (1.0f - warm))};
}
inline void swShadeSet(std::array<std::array<uint8_t, 3>, 3> &set, DgRng &r, float bAmt, float wAmt) {
    const float b = 1.0f + r.r(-bAmt, bAmt), w = r.r(-wAmt, wAmt);
    for (auto &c : set) c = swShade(c, b, w);
}

// -- SPANISH MOSS: grey-green beards hanging from branch ends --------------------
inline void swMoss(DgGrid &g, DgRng &r, const std::vector<DgV3> &from, float share, float maxLen, uint8_t m0, uint8_t m1,
                   uint8_t m2) {
    for (const DgV3 &p0 : from) {
        if (r.u() > share) continue;
        const int strands = 3 + int(r.u() * 4.0f);
        for (int s = 0; s < strands; ++s) {
            DgV3 p = p0 + DgV3{r.r(-1.8f, 1.8f), r.r(-1.8f, 1.8f), r.r(-1.5f, 0.0f)};
            const float len = maxLen * r.r(0.35f, 1.0f);
            for (float d = 0.0f; d < len; d += 1.0f) {
                if (p.z < 2.0f) break;
                const float h = r.u();
                g.putM(p.x, p.y, p.z, h < 0.5f ? m0 : (h < 0.8f ? m1 : m2));
                // a beard is a few strands wide near the top, one at the tip
                if (d < len * 0.35f && h < 0.5f) g.putM(p.x + 1.0f, p.y, p.z, m1);
                p = p + DgV3{r.r(-0.3f, 0.3f), r.r(-0.3f, 0.3f), -1.0f};
            }
        }
    }
}

// -- NATURAL STEMS (user 2026-09-28) ---------------------------------------------
//
// "the stems of the swamp trees are too perfect. it needs to look more natural.
//  are you using similar methods to generate the swamp tree that was used to
//  generate the pine trees for example?"
//
// THEY WERE NOT. Every swamp stem was desertgen's dgCapsule: a straight line
// swept by a perfect circle, one noise colour per voxel. pinegen grows a stem
// as a CENTRELINE THAT WANDERS with its own radius per layer -- butt swell,
// taper -- and draws the bark as PLATES AND FISSURES on an unrolled cylinder;
// its branches are CURVES. This is that method for the swamp:
//
//   swBole  a stem as a wandering polyline: two slow sine sweeps across it,
//           zero at the foot so the base stays planted; a radius that tapers
//           on a curve and SWELLS at the butt
//   swTube  each span of it drawn with a NON-ROUND section -- the species'
//           flutes round the stem plus low-frequency lumps (burls, swellings)
//           -- and the bark coloured by angle and length along the stem:
//           fissures running up it that wander, plate crests between
//   swBent  a limb as a quadratic curve -- rising on an oak, sagging on a
//           cypress or willow -- with a collar where it leaves its parent
//
// SwBark holds the species' numbers; the colours are the tree's own.
struct SwBark {
    int flutes = 5;
    float fluteAmp = 0.06f;   // ridges round the stem, of its radius
    float lumps = 0.10f;      // noise swellings, of its radius
    int furrows = 9;          // bark fissures round the circumference
    float furrowW = 0.28f;    // ...and how much of it they take
    float sweep = 0.02f;      // how far a bole wanders across, of its length
    float bend = 0.06f;       // limb curve: + rises (oak), - sags (cypress, willow)
    uint8_t c0 = 0, c1 = 0, c2 = 0, fis = 0;   // plate, plate, crest, fissure
};
inline uint8_t swBarkAt(const SwBark &K, int x, int y, int z, float th, float s, bool skin, uint32_t seed) {
    const float h = dgHashF3(x, y, z, seed);
    if (skin) {
        // THE FISSURES WANDER as they climb, and branch where two meet
        const float wob = (dgNoise(0.0f, s * 0.09f, th * 0.6f, seed ^ 0xF17u) - 0.5f) * 5.0f;
        const float f = std::cos(float(K.furrows) * th + wob);
        if (f > 1.0f - 2.0f * K.furrowW) return K.fis;
        if (f < -0.75f && h < 0.55f) return K.c2;   // the plate's crest catches light
    }
    return h < 0.55f ? K.c0 : (h < 0.85f ? K.c1 : K.c2);
}
// -- the buttressed base and the knees ------------------------------------------
// THE BUTTRESS AS ROOTS, IN THE TRUNK'S OWN BARK (2026-10-06, user: "some of the
// swamp tree bases look bad: fix it", a screenshot of a cypress foot). It was a
// round cone -- ridges only +-22% of its radius -- and every voxel drew one of
// three bark shades at random, so the foot read as a speckled, stepped pile
// under a fissured trunk. Now: 5-8 ROOT RIDGES, each its own reach, with deep
// valleys between them (a quarter of the flare), twisting a little as they climb
// and dying into the trunk; and the bark is swBarkAt -- the same wandering
// fissures and plate crests the bole wears, carried down to the ground.
inline void swButtress(DgGrid &g, DgRng &r, float trunkR, float flareH, float flareR, const SwBark &K, uint32_t seed,
                       bool knees) {
    const int ridges = r.i(5, 8);
    const float a0 = r.r(0.0f, 6.28f), twist = r.r(-0.35f, 0.35f);
    float reach[8];
    for (float &v : reach) v = r.r(0.7f, 1.1f);
    for (int z = 0; z < int(flareH); ++z) {
        const float t = float(z) / std::max(1.0f, flareH);
        const float swell = (1.0f - t) * (1.0f - t);   // the flare's profile: wide at the foot
        const int R = int(trunkR + (flareR - trunkR) * swell * 1.15f + trunkR * 0.2f) + 3;
        for (int y = -R; y <= R; ++y)
            for (int x = -R; x <= R; ++x) {
                const float fx = float(x) + 0.5f, fy = float(y) + 0.5f;
                const float th = std::atan2(fy, fx), d = std::sqrt(fx * fx + fy * fy);
                // which ridge this angle belongs to, and how far round from its line
                const float u = (th - a0 - twist * t) * float(ridges) / 6.2831853f;
                const float k = std::floor(u + 0.5f), off = u - k;   // -0.5..0.5
                const int ri = ((int(k) % ridges) + ridges) % ridges;
                const float ridge = std::pow(std::cos(off * 3.14159265f), 3.0f);   // 1 on the ridge, 0 in the valley
                const float lump = (dgNoise(fx * 0.25f, fy * 0.25f, float(z) * 0.25f, seed) - 0.5f) * 0.25f;
                const float rad = trunkR * (1.0f + 0.15f * swell + lump) +
                                  (flareR - trunkR) * swell * (0.25f + 0.75f * ridge * reach[ri]);
                if (d > rad) continue;
                // the bark's angle and length, as the bole's: s = height, th = round it
                g.putM(fx, fy, float(z), swBarkAt(K, x, y, z, th, float(z), d > rad - 1.2f, seed));
            }
    }
    if (!knees) return;
    const uint8_t b1 = K.c1, b2 = K.c2;   // the knees: two of the bark's shades
    // KNEES: knobbly woody cones standing up round the tree
    const int n = r.i(5, 12);
    for (int k = 0; k < n; ++k) {
        const float a = r.r(0.0f, 6.28f), d = r.r(flareR + 2.0f, flareR + 14.0f);
        // Under the player's 0.62 m step-up (Player::blockedAt): a knee is
        // walked past, never a wall -- user 2026-09-28, "roots ... blocking".
        const float kh = r.r(3.0f, 5.5f), kr = r.r(0.8f, 1.8f);
        const DgV3 b{std::cos(a) * d, std::sin(a) * d, 0.0f};
        dgCapsule(g, b, b + DgV3{r.r(-0.6f, 0.6f), r.r(-0.6f, 0.6f), kh}, kr, 0.55f, [&](int x, int y, int z, float, float) {
            return dgHashF3(x, y, z, seed ^ 0x4EEu) < 0.6f ? b1 : b2;
        });
    }
}

// One span of a stem, a to b, radius ra to rb, arc length s0 to s1 along it.
inline void swTube(DgGrid &g, DgV3 a, DgV3 b, float ra, float rb, float s0, float s1, const SwBark &K, uint32_t seed) {
    const DgV3 ab = b - a;
    const float L2 = std::max(1e-6f, dgDot(ab, ab));
    const DgV3 u = dgNorm(ab);
    const DgV3 ref = std::fabs(u.z) < 0.9f ? DgV3{0.0f, 0.0f, 1.0f} : DgV3{1.0f, 0.0f, 0.0f};
    const DgV3 e1 = dgNorm(dgCross(ref, u)), e2 = dgCross(u, e1);
    // a twig is not fluted: the section's shaping fades out under 2 voxels of radius
    const float rbig = std::max(ra, rb);
    const float shape = std::clamp((rbig - 0.8f) / 1.5f, 0.0f, 1.0f);
    const float fa = K.fluteAmp * shape, la = K.lumps * shape;
    const float rmax = std::max(rbig, 0.55f) * (1.0f + fa + la) + 0.6f;
    const int x0 = int(std::floor(std::min(a.x, b.x) - rmax + g.cx)) - 1, x1 = int(std::ceil(std::max(a.x, b.x) + rmax + g.cx)) + 1;
    const int y0 = int(std::floor(std::min(a.y, b.y) - rmax + g.cy)) - 1, y1 = int(std::ceil(std::max(a.y, b.y) + rmax + g.cy)) + 1;
    const int z0 = int(std::floor(std::min(a.z, b.z) - rmax)) - 1, z1 = int(std::ceil(std::max(a.z, b.z) + rmax)) + 1;
    for (int z = std::max(0, z0); z <= std::min(g.Z - 1, z1); ++z)
        for (int y = std::max(0, y0); y <= std::min(g.Y - 1, y1); ++y)
            for (int x = std::max(0, x0); x <= std::min(g.X - 1, x1); ++x) {
                const DgV3 p{float(x) + 0.5f - g.cx, float(y) + 0.5f - g.cy, float(z) + 0.5f};
                const float t = std::clamp(dgDot(p - a, ab) / L2, 0.0f, 1.0f);
                const DgV3 d = p - (a + ab * t);
                const float dl2 = dgDot(d, d);
                if (dl2 > rmax * rmax) continue;
                const float th = std::atan2(dgDot(d, e2), dgDot(d, e1));
                const float s = s0 + (s1 - s0) * t;
                const float r = ra + (rb - ra) * t;
                const float lump = (dgNoise(p.x * 0.22f, p.y * 0.22f, p.z * 0.22f, seed) - 0.5f) * 2.0f;
                const float R = std::max(0.55f, r * (1.0f + fa * std::cos(float(K.flutes) * th + s * 0.015f) + la * lump));
                if (dl2 > R * R) continue;
                g.put(x, y, z, swBarkAt(K, x, y, z, th, s, std::sqrt(dl2) > R - 1.2f, seed));
            }
}
// A stem that wanders: returns its polyline (foot first). Radius r0 at the foot
// (plus the butt swell) to r1 at the top.
inline std::vector<DgV3> swBole(DgGrid &g, DgRng &r, DgV3 base, DgV3 dir, float len, float r0, float r1, const SwBark &K,
                                uint32_t seed) {
    const DgV3 u = dgNorm(dir);
    const DgV3 ref = std::fabs(u.z) < 0.9f ? DgV3{0.0f, 0.0f, 1.0f} : DgV3{1.0f, 0.0f, 0.0f};
    const DgV3 e1 = dgNorm(dgCross(ref, u)), e2 = dgCross(u, e1);
    const float p1 = r.r(0.0f, 6.28f), p2 = r.r(0.0f, 6.28f), f1 = r.r(0.7f, 1.4f), f2 = r.r(1.6f, 2.8f);
    const float sw = K.sweep * len;
    auto at = [&](float t) {
        return base + u * (len * t) + e1 * (sw * (std::sin(t * 3.14159f * f1 + p1) - std::sin(p1))) +
               e2 * (sw * 0.7f * (std::sin(t * 3.14159f * f2 + p2) - std::sin(p2)));
    };
    auto rad = [&](float t) { return r1 + (r0 - r1) * std::pow(1.0f - t, 1.5f) + r0 * 0.3f * std::exp(-t * 10.0f); };
    const int n = std::max(3, int(len / 6.0f) + 1);
    std::vector<DgV3> pts{at(0.0f)};
    float s = 0.0f;
    for (int i = 1; i <= n; ++i) {
        const float t0 = float(i - 1) / float(n), t1 = float(i) / float(n);
        pts.push_back(at(t1));
        swTube(g, pts[size_t(i - 1)], pts[size_t(i)], rad(t0), rad(t1), s, s + len / float(n), K, seed);
        s += len / float(n);
    }
    return pts;
}
// Where a (z-monotone) stem's polyline is at height z -- for hanging limbs on it.
inline DgV3 swAtZ(const std::vector<DgV3> &pts, float z) {
    for (size_t i = 1; i < pts.size(); ++i)
        if (pts[i].z >= z || i + 1 == pts.size()) {
            const float t = std::clamp((z - pts[i - 1].z) / std::max(1e-3f, pts[i].z - pts[i - 1].z), 0.0f, 1.0f);
            return pts[i - 1] + (pts[i] - pts[i - 1]) * t;
        }
    return pts.empty() ? DgV3{0.0f, 0.0f, z} : pts.back();
}
// A curved limb p -> q (the ends are exact, so everything hung on q stays put).
inline void swBent(DgGrid &g, DgRng &r, DgV3 p, DgV3 q, float ra, float rb, const SwBark &K, uint32_t seed) {
    const DgV3 pq = q - p;
    const float len = dgLen(pq);
    const DgV3 m = (p + q) * 0.5f + DgV3{r.r(-1.0f, 1.0f), r.r(-1.0f, 1.0f), 0.0f} * (len * 0.1f) +
                   DgV3{0.0f, 0.0f, K.bend * len};
    // THE COLLAR where it leaves the parent -- a swelling, not a pipe joint
    swTube(g, p, p + dgNorm(pq) * std::min(2.0f, len * 0.15f), ra * 1.25f, ra, 0.0f, 2.0f, K, seed ^ 0xC011u);
    const int n = len > 8.0f ? 4 : (len > 3.0f ? 3 : 2);
    DgV3 prev = p;
    float s = 0.0f;
    for (int i = 1; i <= n; ++i) {
        const float t = float(i) / float(n), t0 = float(i - 1) / float(n);
        const DgV3 c = p * ((1 - t) * (1 - t)) + m * (2 * (1 - t) * t) + q * (t * t);
        swTube(g, prev, c, ra + (rb - ra) * t0, ra + (rb - ra) * t, s, s + len / float(n), K, seed);
        prev = c;
        s += len / float(n);
    }
}

// -- FOLIAGE AS SPRAYS, NOT BALLS (user 2026-09-28) ------------------------------
//
// "some of the trees leaves look very sphereical which looks stale ... the
//  trees for example that look like they have discs for foilage look good."
//
// The discs were the cypress: flat sprays laid along each limb. Every other
// swamp tree ended each twig in ONE noise ball (dgLimb's clump), and a crown of
// balls is the stale look. A real broadleaf crown is foliage in SPRAYS: at a
// twig's end the leaves fan out flat and outward, a few overlapping pads with
// sky between them -- in tiers on a sweetgum, an umbrella of pads along the
// live oak's long limbs, sparse clusters on a tupelo, curtains on a willow.
// So a twig's end is SEVERAL FLAT DISCS thrown outward along the twig and
// staggered in height; the heavier species clothe the last limbs mid-way too.
struct SwLeaf {
    int pads = 3;          // discs per twig end
    float padRz = 1.6f;    // their thickness, voxels -- the whole difference from a ball
    bool mid = false;      // also a smaller spray half-way along the last limbs
    bool weep = false;     // hanging curtains (the willow)
};
template <class LeafFn>
inline void swSpray(DgGrid &g, DgRng &r, const DgTreeSpec &S, const SwLeaf &L, DgV3 c, DgV3 d, float scale,
                    uint32_t seed, LeafFn leaf) {
    DgV3 h{d.x, d.y, 0.0f};
    const float hl = std::sqrt(h.x * h.x + h.y * h.y);
    if (hl < 0.2f) {
        const float a = r.r(0.0f, 6.28f);
        h = {std::cos(a), std::sin(a), 0.0f};
    } else {
        h = h * (1.0f / hl);
    }
    const DgV3 side{-h.y, h.x, 0.0f};
    // A SPRAY HAS DEPTH AS WELL AS SPREAD: pads staggered over three tiers, so
    // a crown of them is full without closing into a ball (the first cut, one
    // tier at the twig tips, read as an acacia's umbrella).
    const float R = S.clumpR * scale * 1.25f;
    for (int i = 0; i < L.pads; ++i) {
        const DgV3 off = h * (R * r.r(-0.3f, 0.9f)) + side * (R * r.r(-0.8f, 0.8f)) +
                         DgV3{0.0f, 0.0f, r.r(-1.5f, 1.5f) + float(i % 3 - 1) * 2.2f};
        dgClump(g, c + off, R * r.r(0.55f, 0.95f), L.padRz * r.r(0.8f, 1.2f), S.leafDensity,
                seed ^ uint32_t(i + 1) * 0x2C1Bu, leaf, true);
    }
    if (L.weep) {   // the willow's curtain: strands falling from the spray
        const int n = 6 + int(r.u() * 6.0f);
        for (int k = 0; k < n; ++k) {
            DgV3 p = c + h * (R * r.r(-0.3f, 0.9f)) + side * (R * r.r(-0.8f, 0.8f));
            const float len = R * r.r(1.2f, 2.6f);
            for (float t = 0.0f; t < len && p.z > 3.0f; t += 1.0f) {
                g.putM(p.x, p.y, p.z, leaf(0.4f, dgHashF3(int(p.x), int(p.y), int(p.z), seed)));
                p = p + DgV3{r.r(-0.25f, 0.25f), r.r(-0.25f, 0.25f), -1.0f};
            }
        }
    }
}
// dgLimb's branching, with sprays where it put balls.
template <class LeafFn>
inline void swLimb(DgGrid &g, DgRng &r, const DgTreeSpec &S, const SwLeaf &L, DgV3 p, DgV3 d, float len, float rad,
                   int depth, uint32_t seed, const SwBark &K, LeafFn leaf, std::vector<DgV3> *ends) {
    const DgV3 q = p + d * len;
    swBent(g, r, p, q, rad, std::max(0.5f, rad * 0.72f), K, seed);
    if (depth <= 0 || len < 1.2f) {
        swSpray(g, r, S, L, q, d, r.r(0.85f, 1.15f), seed, leaf);
        if (ends) ends->push_back(q);
        return;
    }
    // THE INNER LIMBS CARRY LEAVES TOO -- two limb orders in, not only the last
    if (depth <= 2 && L.mid) swSpray(g, r, S, L, p + d * (len * 0.55f), d, depth <= 1 ? 0.8f : 0.65f, seed ^ 9u, leaf);
    const int kids = (depth == S.depth) ? S.forks : (r.u() < 0.65f ? 2 : 3);
    for (int k = 0; k < kids; ++k) {
        const float az = r.r(0.0f, 6.28f);
        DgV3 nd = d + DgV3{std::cos(az) * S.spread, std::sin(az) * S.spread, 0.0f} * r.r(0.6f, 1.2f);
        nd = dgNorm(nd + DgV3{0.0f, 0.0f, S.upBias - S.droop * float(S.depth - depth) * 0.3f});
        swLimb(g, r, S, L, q, nd, len * S.lenDecay * r.r(0.85f, 1.15f), std::max(0.5f, rad * 0.68f), depth - 1,
               seed ^ uint32_t(k + 1) * 0x9E37u, K, leaf, ends);
    }
}

// -- one tree ----------------------------------------------------------------------
inline VoxModel swTree(int species, float hM, int variant, uint32_t seed) {
    DgRng r(seed);
    const int H = dgVox(hM);
    DgTreeSpec S;
    S.blob = true;
    std::array<std::array<uint8_t, 3>, 3> barkC{}, leafC{};
    // MOSS RAISED 2026-09-29 (user: "make the swamp seem more swampy", photos of
    // cypress bearded to the water): every share up, beards longer -- see swMoss.
    float wide = 1.0f, flareM = 0.0f, flareMul = 1.0f, mossShare = 0.75f;
    bool knees = false;
    SwLeaf L;   // how its foliage sprays -- see SwLeaf
    SwBark K;   // how its stems grow and its bark reads -- see SwBark
    switch (species) {
        case kSwCypress:
            barkC = {{{122, 98, 84}, {100, 82, 72}, {142, 120, 104}}};
            leafC = {{{112, 146, 70}, {96, 130, 60}, {132, 162, 84}}};   // spring: feathery fresh green
            S.trunks = 1; S.trunkFrac = r.r(0.55f, 0.68f);   // a long clear bole, the crown on top
            S.trunkR = std::max(2.0f, float(H) * 0.03f);
            S.forks = r.i(4, 6); S.depth = 3; S.spread = 1.5f; S.upBias = 0.12f; S.lenDecay = 0.62f;   // flat-topped
            S.clumpR = std::max(3.0f, float(H) * 0.06f); S.clumpRz = S.clumpR * 0.45f; S.leafDensity = 0.62f;
            wide = 0.9f; flareM = 2.2f + hM * 0.06f; flareMul = 2.6f; knees = true; mossShare = 0.95f;
            break;
        case kSwTupelo:
            barkC = {{{112, 106, 98}, {94, 88, 82}, {128, 122, 112}}};
            leafC = {{{88, 124, 54}, {104, 140, 64}, {74, 108, 46}}};
            // THE CROWN OVER THE UPPER HALF, open and irregular -- not a Y and a lid
            S.trunks = 1; S.trunkFrac = r.r(0.4f, 0.48f);
            S.trunkR = std::max(1.8f, float(H) * 0.026f);
            S.forks = r.i(4, 5); S.depth = 4; S.spread = 0.7f; S.upBias = 0.6f; S.lenDecay = 0.68f;
            S.clumpR = std::max(3.0f, float(H) * 0.07f); S.clumpRz = S.clumpR * 0.8f; S.leafDensity = 0.66f;
            wide = 0.7f; flareM = 1.6f + hM * 0.04f; flareMul = 2.2f; mossShare = 0.7f;
            L.pads = 4; L.padRz = 1.4f; L.mid = true;   // open clusters, sky through the crown
            // a swollen, lightly fluted base; long shallow grey ridges
            K.flutes = 5; K.fluteAmp = 0.07f; K.lumps = 0.10f; K.furrows = 10; K.furrowW = 0.24f; K.sweep = 0.018f; K.bend = 0.05f;
            break;
        case kSwLiveOak:
            barkC = {{{78, 70, 64}, {62, 56, 52}, {96, 88, 80}}};
            leafC = {{{58, 86, 48}, {72, 100, 56}, {48, 74, 42}}};   // evergreen, dark
            S.trunks = 1; S.trunkFrac = r.r(0.14f, 0.2f);
            S.trunkR = std::max(2.5f, float(H) * 0.07f);
            S.forks = r.i(4, 6); S.depth = 4; S.spread = 1.5f; S.upBias = 0.18f; S.lenDecay = 0.72f;   // sprawling
            S.clumpR = std::max(3.5f, float(H) * 0.09f); S.clumpRz = S.clumpR * 0.6f; S.leafDensity = 0.72f;
            wide = 2.2f; mossShare = 0.95f;
            L.pads = 6; L.padRz = 1.8f; L.mid = true;   // an umbrella of pads along the long limbs
            // a squat, lumpy, leaning trunk; dark blocky furrowed bark; limbs that
            // go out long and near level, rising only at the end
            K.flutes = 4; K.fluteAmp = 0.09f; K.lumps = 0.16f; K.furrows = 12; K.furrowW = 0.32f; K.sweep = 0.05f; K.bend = 0.10f;
            if (variant == 1) { S.forks = r.i(3, 4); S.upBias = 0.3f; wide = 1.8f; }   // a younger, rounder oak
            if (variant == 2) { S.trunks = 2; S.trunkLean = 0.3f; S.upBias = 0.12f; }   // split low, sprawling
            break;
        case kSwMaple:
            barkC = {{{104, 100, 96}, {86, 82, 80}, {122, 118, 112}}};
            leafC = {{{110, 142, 62}, {126, 156, 72}, {96, 126, 54}}};
            S.trunks = r.i(2, 3); S.trunkLean = 0.25f; S.trunkFrac = 0.3f;
            S.trunkR = std::max(1.2f, float(H) * 0.035f);
            S.forks = 3; S.depth = 3; S.spread = 0.9f; S.upBias = 0.5f; S.lenDecay = 0.7f;
            S.clumpR = std::max(3.0f, float(H) * 0.08f); S.clumpRz = S.clumpR * 0.8f; S.leafDensity = 0.68f;
            wide = 1.0f; mossShare = 0.55f;
            L.pads = 5; L.padRz = 1.6f; L.mid = true;
            // smooth grey stems, faint shallow fissures, a little crooked
            K.flutes = 3; K.fluteAmp = 0.04f; K.lumps = 0.08f; K.furrows = 7; K.furrowW = 0.14f; K.sweep = 0.035f; K.bend = 0.06f;
            break;
        case kSwWillow:
            barkC = {{{92, 84, 70}, {74, 68, 58}, {108, 100, 84}}};
            leafC = {{{132, 156, 86}, {118, 144, 76}, {148, 168, 100}}};   // narrow pale leaves
            S.trunks = 2; S.trunkLean = 0.45f; S.trunkFrac = 0.25f;
            S.trunkR = std::max(1.3f, float(H) * 0.04f);
            S.forks = 3; S.depth = 3; S.spread = 1.1f; S.upBias = 0.35f; S.lenDecay = 0.72f; S.droop = 0.5f;
            S.clumpR = std::max(3.0f, float(H) * 0.07f); S.clumpRz = S.clumpR * 0.9f; S.leafDensity = 0.55f;
            wide = 1.2f; mossShare = 0.2f;
            L.pads = 3; L.padRz = 1.3f; L.mid = true; L.weep = true;   // curtains of narrow leaves
            // leaning, crooked stems with deep interlacing furrows; limbs that sag
            K.flutes = 4; K.fluteAmp = 0.07f; K.lumps = 0.14f; K.furrows = 11; K.furrowW = 0.36f; K.sweep = 0.07f; K.bend = -0.06f;
            break;
        default:   // kSwBottomland: 0 water oak, 1 sweetgum, 2 hackberry
            barkC = {{{96, 86, 76}, {78, 70, 62}, {112, 102, 90}}};
            leafC = variant == 1 ? std::array<std::array<uint8_t, 3>, 3>{{{92, 130, 56}, {108, 146, 64}, {80, 116, 50}}}
                                 : std::array<std::array<uint8_t, 3>, 3>{{{80, 118, 50}, {96, 134, 58}, {68, 102, 44}}};
            // WATER OAK: forks low into a TALL OVAL crown
            S.trunks = 1; S.trunkFrac = r.r(0.24f, 0.32f);
            S.trunkR = std::max(1.8f, float(H) * 0.035f);
            S.forks = r.i(4, 5); S.depth = 4; S.spread = 0.85f; S.upBias = 0.58f; S.lenDecay = 0.72f;
            S.clumpR = std::max(3.5f, float(H) * 0.08f); S.clumpRz = S.clumpR * 0.8f; S.leafDensity = 0.72f;
            wide = 1.0f; mossShare = 0.45f;
            L.pads = 5; L.padRz = 1.7f; L.mid = true;   // water oak: stacked sprays
            // water oak: smoothish grey-brown with shallow fissures, limbs rising
            K.flutes = 5; K.fluteAmp = 0.06f; K.lumps = 0.11f; K.furrows = 10; K.furrowW = 0.26f; K.sweep = 0.025f; K.bend = 0.08f;
            if (variant == 1) {   // SWEETGUM: a pyramid on a straight grey bole, bright leaves
                barkC = {{{108, 100, 92}, {88, 82, 76}, {124, 116, 106}}};
                S.trunkFrac = r.r(0.28f, 0.34f); S.spread = 0.6f; S.upBias = 0.8f; S.lenDecay = 0.66f;   // conical
                S.clumpRz = S.clumpR * 1.0f; wide = 0.8f; mossShare = 0.25f;
                L.pads = 4; L.padRz = 1.3f;   // flat tiers
                // deeply furrowed, corky; a straight bole
                K.furrows = 13; K.furrowW = 0.34f; K.sweep = 0.012f; K.bend = 0.04f;
            } else if (variant == 2) {   // HACKBERRY: warty pale bark, a wide open vase, paler leaves
                barkC = {{{132, 126, 116}, {110, 104, 96}, {150, 144, 132}}};
                leafC = {{{104, 136, 70}, {120, 150, 80}, {92, 124, 62}}};
                S.spread = 1.2f; S.upBias = 0.35f; S.leafDensity = 0.62f; wide = 1.2f; mossShare = 0.55f;
                L.pads = 4; L.padRz = 1.5f; L.mid = true;   // an open vase
                // warty: few fissures, many lumps
                K.furrows = 6; K.furrowW = 0.16f; K.lumps = 0.2f; K.sweep = 0.03f;
            }
            break;
    }
    // THIS SLOT'S OWN SHADE of its species -- see swShade.
    swShadeSet(barkC, r, 0.08f, 0.06f);
    swShadeSet(leafC, r, 0.07f, 0.05f);
    DgGrid g(int(float(H) * wide * 0.8f) + 18, int(float(H) * 1.25f) + 10);
    const uint8_t b0 = g.pal.add(barkC[0][0], barkC[0][1], barkC[0][2], kDgWood),
                  b1 = g.pal.add(barkC[1][0], barkC[1][1], barkC[1][2], kDgWood),
                  b2 = g.pal.add(barkC[2][0], barkC[2][1], barkC[2][2], kDgWood);
    const uint8_t l0 = g.pal.add(leafC[0][0], leafC[0][1], leafC[0][2], kDgLeaf),
                  l1 = g.pal.add(leafC[1][0], leafC[1][1], leafC[1][2], kDgLeaf),
                  l2 = g.pal.add(leafC[2][0], leafC[2][1], leafC[2][2], kDgLeaf);
    // THE FISSURE: the bark's own darkest shade
    K.c0 = b0, K.c1 = b1, K.c2 = b2;
    K.fis = g.pal.add(int(barkC[1][0] * 0.58f), int(barkC[1][1] * 0.58f), int(barkC[1][2] * 0.58f), kDgWood);
    // SPANISH MOSS -- grey-green, so the palette keeps it with the leaves
    const uint8_t m0 = g.pal.add(142, 152, 128, kDgLeaf), m1 = g.pal.add(126, 138, 114, kDgLeaf),
                  m2 = g.pal.add(158, 166, 142, kDgLeaf);
    auto leaf = [&](float t, float h) -> uint8_t {
        const float u = std::fmod(h * 5.37f, 1.0f);
        return t > 0.6f ? (u < 0.6f ? l2 : l0) : (u < 0.5f ? l0 : l1);
    };
    std::vector<DgV3> ends;
    const float forkZ = float(H) * S.trunkFrac;
    float sum = 0.0f, l = 1.0f;
    for (int d = 0; d <= S.depth; ++d) sum += l, l *= S.lenDecay;
    const float rise = 0.35f + 0.5f * S.upBias;
    // CAPPED: a flat-crowned species solves for long limbs, and uncapped a
    // 15 m live oak spread 56 m. The cap is the crown's real half-width.
    const float capFrac = species == kSwLiveOak ? 0.34f : (species == kSwTupelo || species == kSwBottomland) ? 0.26f : 0.2f;
    const float limb0 = std::min(float(H) * capFrac, std::max(2.0f, (float(H) - forkZ - S.clumpRz) / (sum * rise)));
    for (int t = 0; t < S.trunks; ++t) {
        const float a = r.r(0.0f, 6.28f);
        const float ln = S.trunks > 1 ? S.trunkLean + r.r(0.0f, 0.2f) : r.r(0.0f, 0.05f);
        const DgV3 base{std::cos(a) * (S.trunks > 1 ? 1.2f : 0.0f), std::sin(a) * (S.trunks > 1 ? 1.2f : 0.0f), 0.0f};
        const DgV3 dir = dgNorm({std::cos(a) * ln, std::sin(a) * ln, 1.0f});
        const float tr = S.trunkR * (S.trunks > 1 ? 0.8f : 1.0f);
        // THE BOLE WANDERS, SWELLS AT THE BUTT AND TAPERS -- see swBole
        const std::vector<DgV3> bole = swBole(g, r, base, dir, forkZ, tr * 1.15f, tr * 0.8f, K, seed ^ uint32_t(t * 977));
        const DgV3 fork = bole.back();
        // a cypress carries short side limbs up its bole too, each with a spray
        if (species == kSwCypress)
            for (float z = forkZ * 0.55f; z < forkZ; z += r.r(8.0f, 14.0f)) {
                const float aa = r.r(0.0f, 6.28f), len = r.r(4.0f, 9.0f);
                const DgV3 p = swAtZ(bole, z), q = p + DgV3{std::cos(aa) * len, std::sin(aa) * len, r.r(0.0f, 2.0f)};
                swBent(g, r, p, q, 0.8f, 0.55f, K, seed ^ uint32_t(z * 13.0f));
                dgClump(g, q, S.clumpR * 0.8f, S.clumpRz * 0.8f, S.leafDensity, seed ^ uint32_t(z), leaf, true);
                ends.push_back(q);
            }
        for (int k = 0; k < S.forks; ++k) {
            const float az = a + 6.2831853f * float(k) / float(S.forks) + r.r(-0.5f, 0.5f);
            const DgV3 d = dgNorm(DgV3{std::cos(az) * S.spread, std::sin(az) * S.spread, S.upBias + 0.4f});
            swLimb(g, r, S, L, fork, d, limb0 * r.r(0.85f, 1.1f), tr * 0.7f, S.depth - 1, seed ^ uint32_t(t * 31 + k) * 0x5bd1u,
                   K, leaf, &ends);
        }
    }
    if (flareM > 0.0f)
        swButtress(g, r, S.trunkR, float(dgVox(flareM)), S.trunkR * flareMul, K, seed ^ 0xB77u, knees);
    else {
        // THE ROOT FLARE: the same bark with its flutes deepened into root ridges
        SwBark F = K;
        F.fluteAmp = 0.28f;
        F.flutes = 5;
        swTube(g, {0.0f, 0.0f, 0.0f}, {0.0f, 0.0f, 2.5f}, S.trunkR * 1.5f, S.trunkR, 0.0f, 2.5f, F, seed ^ 0xF1A2u);
    }
    swMoss(g, r, ends, mossShare, std::max(14.0f, float(H) * 0.20f), m0, m1, m2);
    return dgFinish(g);
}

// -- the understory ------------------------------------------------------------
inline VoxModel swPalmetto(float hM, int variant, uint32_t seed) {
    DgRng r(seed);
    const int H = std::max(6, dgVox(hM));
    DgGrid g(H + 6, H + 4);
    const uint8_t stem = g.pal.add(118, 110, 76, kDgWood), crown = g.pal.add(96, 86, 62, kDgWood);
    const uint8_t f0 = g.pal.add(58, 98, 50, kDgLeaf), f1 = g.pal.add(70, 112, 58, kDgLeaf),
                  f2 = g.pal.add(84, 124, 64, kDgLeaf), dead = g.pal.add(170, 150, 100, kDgAccent);
    dgCapsule(g, {0.0f, 0.0f, 0.0f}, {0.0f, 0.0f, 2.0f}, 1.4f, 1.0f, crown);
    const int fans = 7 + variant * 3;
    for (int k = 0; k < fans; ++k) {
        const float a = 6.2831853f * float(k) / float(fans) + r.r(-0.25f, 0.25f);
        const float lift = r.r(0.5f, 1.4f);
        const DgV3 tip{std::cos(a) * float(H) * 0.45f, std::sin(a) * float(H) * 0.45f, float(H) * 0.55f * lift};
        dgCapsule(g, {0.0f, 0.0f, 2.0f}, tip, 0.55f, 0.5f, stem);   // the bare petiole
        // THE FAN: a half-disc of leaflets across the stalk's end
        const DgV3 out = dgNorm(DgV3{tip.x, tip.y, 0.0f});
        const DgV3 side{-out.y, out.x, 0.0f};
        const float R = float(H) * r.r(0.28f, 0.38f);
        const bool brown = r.u() < 0.12f;   // an old frond, dead and straw-coloured
        for (float u = -1.0f; u <= 1.0f; u += 0.08f)
            for (float s = 0.3f; s <= 1.0f; s += 0.08f) {
                const float ang = u * 1.35f;
                const DgV3 p = tip + side * (std::sin(ang) * R * s) + DgV3{0.0f, 0.0f, std::cos(ang) * R * s * 0.8f} +
                               out * (R * 0.15f * s);
                const float h = dgHashF3(int(p.x * 3.0f), int(p.y * 3.0f), int(p.z * 3.0f), seed);
                g.putM(p.x, p.y, p.z, brown ? dead : (h < 0.4f ? f0 : (h < 0.8f ? f1 : f2)));
            }
    }
    return dgFinish(g);
}

// NOT A BALL (user 2026-09-28: "you have bushes in the swamp that are perfect
// spheres, make them more natural and irregular"). It was one clump over six
// stems. A buttonbush is a straggly multi-stemmed shrub: stems of different
// lengths leaning out every way, each carrying its own loose, flattened sprays
// of leaves along its upper half -- lopsided, with gaps you see stems through,
// the white pincushion flowers at the sprays' outer edges.
inline VoxModel swButtonbush(float hM, int variant, uint32_t seed) {
    DgRng r(seed);
    const int H = std::max(6, dgVox(hM));
    const float Rw = float(H) * 0.55f;
    DgGrid g(int(Rw) + 9, H + 5);
    const uint8_t s0 = g.pal.add(110, 90, 70, kDgWood), s1 = g.pal.add(90, 74, 58, kDgWood);
    const uint8_t l0 = g.pal.add(88, 128, 56, kDgLeaf), l1 = g.pal.add(104, 142, 64, kDgLeaf),
                  l2 = g.pal.add(76, 112, 48, kDgLeaf);
    const uint8_t ball = g.pal.add(234, 232, 216, kDgAccent), ball2 = g.pal.add(212, 214, 188, kDgAccent);
    auto bark = [&](int x, int y, int z, float, float) { return dgHashF3(x, y, z, seed) < 0.6f ? s0 : s1; };
    auto leaf = [&](float t, float h) -> uint8_t {
        if (variant && t > 0.55f && h < 0.06f) return h < 0.035f ? ball : ball2;   // in flower, at the edges
        return h < 0.45f ? l0 : (h < 0.8f ? l1 : l2);
    };
    // LOPSIDED: the stems favour one side, so no two bushes are the same round
    const float bias = r.r(0.0f, 6.28f);
    const int n = r.i(5, 8);
    for (int k = 0; k < n; ++k) {
        const float a = bias + r.r(-2.2f, 2.2f);
        const float lean = r.r(0.25f, 0.7f), Ls = float(H) * r.r(0.55f, 1.0f);
        const DgV3 tip{std::cos(a) * Ls * lean, std::sin(a) * Ls * lean, Ls * r.r(0.75f, 1.0f)};
        dgCapsule(g, {0.0f, 0.0f, 0.0f}, tip, 0.75f, 0.5f, bark);
        for (float f = r.r(0.45f, 0.6f); f <= 1.0f; f += r.r(0.22f, 0.32f)) {
            const DgV3 p = tip * f + DgV3{r.r(-1.0f, 1.0f), r.r(-1.0f, 1.0f), r.r(-0.5f, 1.0f)};
            dgClump(g, p, Rw * r.r(0.22f, 0.4f), r.r(1.3f, 2.4f), 0.7f, seed ^ uint32_t(k * 131 + int(f * 97.0f)), leaf, true);
        }
    }
    return dgFinish(g);
}

// -- THE BALD CYPRESS, ITS OWN WAY ------------------------------------------------
// Not a branching broadleaf: a straight bole to the top and the crown in LAYERS
// of near-horizontal limbs, each carrying a flat feathery spray -- conical on a
// young tree, the old ones flat-topped and irregular -- with long beards of
// Spanish moss off the limbs, the buttress and the knees at the waterline.
inline VoxModel swCypress(float hM, int variant, uint32_t seed) {
    DgRng r(seed);
    const int H = dgVox(hM);
    const float R = float(H) * (0.2f + 0.04f * float(variant));   // the crown's half-width
    DgGrid g(int(R) + 22, H + 6);
    // BARK FROM GREY TO RED-BROWN -- a cypress's stringy bark is both, tree to
    // tree -- and each slot's own green. See swShade.
    std::array<std::array<uint8_t, 3>, 3> barkC{{{122, 98, 84}, {100, 82, 72}, {142, 120, 104}}};
    std::array<std::array<uint8_t, 3>, 3> leafC{{{112, 146, 70}, {96, 130, 60}, {132, 162, 84}}};
    swShadeSet(barkC, r, 0.10f, 0.09f);
    swShadeSet(leafC, r, 0.08f, 0.05f);
    const uint8_t b0 = g.pal.add(barkC[0][0], barkC[0][1], barkC[0][2], kDgWood),
                  b1 = g.pal.add(barkC[1][0], barkC[1][1], barkC[1][2], kDgWood),
                  b2 = g.pal.add(barkC[2][0], barkC[2][1], barkC[2][2], kDgWood);
    const uint8_t l0 = g.pal.add(leafC[0][0], leafC[0][1], leafC[0][2], kDgLeaf),
                  l1 = g.pal.add(leafC[1][0], leafC[1][1], leafC[1][2], kDgLeaf),
                  l2 = g.pal.add(leafC[2][0], leafC[2][1], leafC[2][2], kDgLeaf);
    const uint8_t m0 = g.pal.add(142, 152, 128, kDgLeaf), m1 = g.pal.add(126, 138, 114, kDgLeaf),
                  m2 = g.pal.add(158, 166, 142, kDgLeaf);
    auto leaf = [&](float t, float h) -> uint8_t {
        const float u = std::fmod(h * 5.37f, 1.0f);
        return t > 0.6f ? (u < 0.6f ? l2 : l0) : (u < 0.5f ? l0 : l1);
    };
    // THE CYPRESS BOLE: fluted all the way up, the bark in long fibrous strips
    // (many narrow furrows), barely wandering; its limbs level out and sag.
    SwBark K;
    K.flutes = 8; K.fluteAmp = 0.12f; K.lumps = 0.07f; K.furrows = 16; K.furrowW = 0.30f; K.sweep = 0.008f; K.bend = -0.05f;
    K.c0 = b0, K.c1 = b1, K.c2 = b2;
    K.fis = g.pal.add(int(barkC[1][0] * 0.58f), int(barkC[1][1] * 0.58f), int(barkC[1][2] * 0.58f), kDgWood);
    const float trunkR = std::max(1.8f, float(H) * 0.03f);
    const float la = r.r(0.0f, 6.28f), lean = r.r(0.0f, 0.03f);
    const std::vector<DgV3> bole = swBole(g, r, {0.0f, 0.0f, 0.0f}, {std::cos(la) * lean, std::sin(la) * lean, 1.0f},
                                          float(H) - 3.0f, trunkR, 0.7f, K, seed ^ 0xB01Eu);
    auto axis = [&](float z) { return swAtZ(bole, z); };
    const bool old = variant > 0;
    const float crown0 = float(H) * (old ? r.r(0.45f, 0.55f) : r.r(0.3f, 0.4f));
    std::vector<DgV3> limbs;
    for (float z = crown0; z < float(H) - 2.0f; z += r.r(3.5f, 5.5f)) {
        const float t = (z - crown0) / std::max(1.0f, float(H) - crown0);
        // young: a cone; old: full width almost to a flat top
        const float prof = old ? (0.75f + 0.25f * std::sin(t * 3.0f)) * (t > 0.88f ? 0.6f : 1.0f) : (1.0f - 0.85f * t);
        const int n = 2 + int(r.u() * 3.0f);
        for (int k = 0; k < n; ++k) {
            const float a = r.r(0.0f, 6.28f), len = R * prof * r.r(0.55f, 1.0f);
            if (len < 2.0f) continue;
            const DgV3 p = axis(z), q = p + DgV3{std::cos(a) * len, std::sin(a) * len, r.r(-1.0f, 2.5f)};
            swBent(g, r, p, q, std::max(0.6f, trunkR * 0.35f), 0.55f, K, seed ^ uint32_t(z * 29.0f + float(k)));
            // the flat spray, along the limb's outer half
            for (float f = 0.45f; f <= 1.0f; f += 0.27f) {
                const DgV3 c = p + (q - p) * f;
                dgClump(g, c, std::max(2.5f, len * 0.32f), 2.6f, 0.66f, seed ^ uint32_t(z * 17.0f) ^ uint32_t(k * 7 + int(f * 10.0f)),
                        leaf, true);
            }
            limbs.push_back(p + (q - p) * r.r(0.4f, 0.9f));
        }
    }
    dgClump(g, axis(float(H) - 2.0f), std::max(2.5f, R * 0.35f), 1.8f, 0.7f, seed ^ 0x70Fu, leaf, true);
    swButtress(g, r, trunkR, float(dgVox(2.2f + hM * 0.06f)), trunkR * 2.6f, K, seed ^ 0xB77u, true);
    swMoss(g, r, limbs, 0.8f, std::max(12.0f, float(H) * 0.1f), m0, m1, m2);
    return dgFinish(g);
}

// -- THE GHOST CYPRESS ------------------------------------------------------------
// Dead and still standing: the bole silvered by sun and water, the top snapped
// off ragged, a handful of broken limb stubs, the buttress and knees it grew
// alive -- and, on the odd variant, the moss that outlives the tree.
inline VoxModel swSnag(float hM, int variant, uint32_t seed) {
    DgRng r(seed);
    const int H = dgVox(hM);
    DgGrid g(int(float(H) * 0.25f) + 22, H + 6);
    std::array<std::array<uint8_t, 3>, 3> barkC{{{164, 160, 152}, {136, 132, 126}, {188, 184, 174}}};
    swShadeSet(barkC, r, 0.08f, 0.04f);
    const uint8_t b0 = g.pal.add(barkC[0][0], barkC[0][1], barkC[0][2], kDgWood),
                  b1 = g.pal.add(barkC[1][0], barkC[1][1], barkC[1][2], kDgWood),
                  b2 = g.pal.add(barkC[2][0], barkC[2][1], barkC[2][2], kDgWood);
    const uint8_t m0 = g.pal.add(142, 152, 128, kDgLeaf), m1 = g.pal.add(126, 138, 114, kDgLeaf),
                  m2 = g.pal.add(158, 166, 142, kDgLeaf);
    auto bark = [&](int x, int y, int z, float, float) {
        const float h = dgHashF3(x, y, z, seed);
        return h < 0.5f ? b0 : (h < 0.82f ? b1 : b2);
    };
    // WEATHERED GRAIN: the bark is gone, the wood checked into long cracks
    SwBark K;
    K.flutes = 7; K.fluteAmp = 0.10f; K.lumps = 0.09f; K.furrows = 13; K.furrowW = 0.22f; K.sweep = 0.015f; K.bend = -0.03f;
    K.c0 = b0, K.c1 = b1, K.c2 = b2;
    K.fis = g.pal.add(int(barkC[1][0] * 0.55f), int(barkC[1][1] * 0.55f), int(barkC[1][2] * 0.55f), kDgWood);
    const float trunkR = std::max(1.8f, float(H) * 0.032f);
    const float la = r.r(0.0f, 6.28f), lean = r.r(0.0f, 0.06f);
    // the snapped top: the bole ends thick, and a jagged spike stands off it
    const std::vector<DgV3> bole = swBole(g, r, {0.0f, 0.0f, 0.0f}, {std::cos(la) * lean, std::sin(la) * lean, 1.0f},
                                          float(H) - 2.0f, trunkR, std::max(0.9f, trunkR * 0.55f), K, seed ^ 0x5A6u);
    auto axis = [&](float z) { return swAtZ(bole, z); };
    for (int k = 0; k < 3; ++k) {
        const float a = r.r(0.0f, 6.28f), off = trunkR * 0.35f;
        const DgV3 p = axis(float(H) - 2.0f) + DgV3{std::cos(a) * off, std::sin(a) * off, 0.0f};
        dgCapsule(g, p, p + DgV3{r.r(-0.6f, 0.6f), r.r(-0.6f, 0.6f), r.r(2.0f, 6.0f)}, 0.8f, 0.5f, bark);
    }
    // broken limb stubs up the upper bole
    std::vector<DgV3> stubs;
    const int n = r.i(2, 6);
    for (int k = 0; k < n; ++k) {
        const float z = float(H) * r.r(0.45f, 0.9f), a = r.r(0.0f, 6.28f), len = r.r(3.0f, float(H) * 0.12f + 4.0f);
        const DgV3 p = axis(z), q = p + DgV3{std::cos(a) * len, std::sin(a) * len, r.r(-1.0f, 3.0f)};
        swBent(g, r, p, q, std::max(0.7f, trunkR * 0.3f), 0.5f, K, seed ^ uint32_t(k * 71));
        stubs.push_back(q);
    }
    swButtress(g, r, trunkR, float(dgVox(2.0f + hM * 0.05f)), trunkR * 2.4f, K, seed ^ 0xB77u, true);
    if (variant) swMoss(g, r, stubs, 0.7f, std::max(10.0f, float(H) * 0.1f), m0, m1, m2);
    return dgFinish(g);
}

inline VoxModel swGrow(const SwSlot &s, uint32_t seed) {
    switch (s.species) {
        case kSwSnag: return swSnag(s.heightM, s.variant, seed);
        case kSwPalmetto: return swPalmetto(s.heightM, s.variant, seed);
        case kSwButtonbush: return swButtonbush(s.heightM, s.variant, seed);
        case kSwCypress: return swCypress(s.heightM, s.variant, seed);
        default: return swTree(s.species, s.heightM, s.variant, seed);
    }
}
inline uint32_t swSlotSeed(uint32_t seed, int set, int k) {
    return dgHash(seed ^ uint32_t(set) * 0x61C88647u ^ uint32_t(k) * 0x85EBCA6Bu);
}

}  // namespace swampgen

}  // namespace v2
