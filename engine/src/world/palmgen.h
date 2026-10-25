// ---------------------------------------------------------------------------
// palmgen.h -- THE TROPICS' PALMS (AND HALA), GROWN FROM A SEED.
//
// (user 2026-10-01: "I need highly detailed palm trees just like the pine
//  trees were"; then, of Sanibel's, at Kualoa: "redo the palm trees" -- with
//  photographs of Kualoa Regional Park's beach and a windward tide pool.)
//
// What grows on windward Oahu's shore and in its valleys, and what each has to
// read as at ten centimetres a voxel (Bishop Museum / CTAHR / NTBG notes):
//
//   COCONUT PALM   Cocos nucifera, the Polynesian canoe plant. 8-25 m; a grey,
//                  weathered trunk 30-40 cm through on a SWOLLEN FOOT, ringed
//                  with leaf scars a hand apart, thinner under the crown, nearly
//                  always LEANING seaward on a long curve. The crown is WIDE: 25-
//                  35 pinnate fronds 4.5-6 m long, the young ones up at 60
//                  degrees, the old ARCHING OVER and down past the horizontal,
//                  the leaflets (to a metre) HANGING from the rachis in a curtain
//                  -- the feathered silhouette of every Kualoa photograph. Nuts in
//                  green-to-tan clusters at the frond bases, yellowing old
//                  fronds below, a dead brown one or two hanging.
//   LOULU          Pritchardia, Hawaii's only native palms. 4-12 m, a smooth
//                  grey trunk, a DENSE ROUND crown of big stiff palmate fans
//                  1-1.5 m across, glossy above, paler and silvery beneath, the
//                  segment tips drooping; long stalks of black fruit hang below.
//                  On the Ko'olau's wet cliffs and in old gardens.
//   ROYAL PALM     Roystonea regia, planted along Oahu's drives. 15-25 m, a
//                  SMOOTH CONCRETE-GREY trunk that swells in the middle, topped
//                  by a glossy green CROWNSHAFT 1.5-2 m tall; 15 arching
//                  plumose fronds 3-4 m, leaflets in several ranks.
//   HALA           Pandanus tectorius -- not a palm, but the shore's other
//                  silhouette. 3-9 m, BRANCHING candelabra-fashion, every branch
//                  ending in a spiral TUFT of long strap leaves (1-1.5 m) that
//                  arch and droop; stout PROP ROOTS from the lower trunk; a big
//                  pineapple-like fruit (orange to yellow-green) under some
//                  tufts; dead leaves hang brown under the living.
//
// THE SLOTS are hand-assigned ARCHETYPES, pinegen's rule: a species, a height
// and the traits that happened to this tree -- no two the same.
//
// desertgen.h's grid and contract (z = 0 wood only, nothing floats, centred
// odd crop, WOOD / LEAVES / ACCENT palette). Every leaf colour is GREEN-
// DOMINANT and every wood colour is not, so a felled palm's collider is its
// trunk. Header-only, stdlib only, deterministic in the seed.
// ---------------------------------------------------------------------------
#pragma once

#include "world/desertgen.h"
#include "core/gensplit.h"   // V2_GEN_DECL_ONLY / V2_GEN_INLINE -- the generators' own translation unit

namespace v2 {
namespace palmgen {

using namespace desertgen;

enum PmSpecies : int { kCoconut = 0, kLoulu, kRoyal, kHala, kPmSpeciesCount };

enum : uint32_t {
    kPmLean = 1u << 0,        // the whole trunk leans (toward the sea), curving back up at the top
    kPmCurve = 1u << 1,       // an S: out, back and out again
    kPmKink = 1u << 2,        // a sharp bend partway up: an old storm laid it over and it grew back up
    kPmSkirt = 1u << 3,       // dead fronds / leaves hanging under the crown
    kPmNuts = 1u << 4,        // nuts / fruit (coconut clusters, loulu's black fruit, hala's pineapple)
    kPmFlower = 1u << 5,      // flower spikes between the frond bases
    kPmWindswept = 1u << 6,   // the crown thrown to the lee: the windward fronds short and raised
    kPmSparse = 1u << 7,      // a storm-thinned crown, ragged leaflets
    kPmBranchy = 1u << 8,     // hala: a second level of branching
    kPmRoots = 1u << 9,       // hala: a full skirt of prop roots
    kPmSnag = 1u << 10,       // dead: no crown
    kPmBroken = 1u << 11,     // the top snapped (a snag's jagged end)
    kPmJuvenile = 1u << 12,   // no trunk yet: the fronds come straight from the ground
    kPmTwin = 1u << 13,       // two stems from one root
    kPmDense = 1u << 14,      // a full crown, every frond kept
    kPmYellow = 1u << 15,     // coconut: a yellowing lower crown (drought, the salt wind)
};

struct PmSlot {
    int species;
    float hM;        // height to the top of the crown, metres
    float leanDeg;   // how far the trunk leans from upright at its foot
    uint32_t tr;
    const char *what;
};

// THE SLOTS. 0-23 coconuts (the beach is theirs), then loulu, royal, hala, and the snags last.
inline constexpr PmSlot kSlots[] = {
    // -- coconut palm: 0..23 -----------------------------------------------------------
    {kCoconut, 1.8f, 0.0f, kPmJuvenile, "a sprouted nut: fronds from the sand"},
    {kCoconut, 3.8f, 8.0f, kPmJuvenile | kPmDense, "young coconut, no trunk yet, a full fountain of fronds"},
    {kCoconut, 6.5f, 14.0f, kPmLean | kPmDense, "young coconut, a short leaning trunk"},
    {kCoconut, 8.0f, 20.0f, kPmLean | kPmNuts, "coconut leaning seaward, first nuts"},
    {kCoconut, 9.5f, 6.0f, kPmNuts | kPmFlower | kPmDense, "straight coconut heavy with nuts"},
    {kCoconut, 10.5f, 26.0f, kPmLean | kPmSkirt, "coconut leaning hard over the sand, a dead frond hanging"},
    {kCoconut, 11.5f, 16.0f, kPmCurve | kPmNuts | kPmYellow, "S-curved coconut, its lower fronds yellowing"},
    {kCoconut, 12.5f, 22.0f, kPmLean | kPmNuts | kPmFlower, "classic beach coconut, leaning and curving up"},
    {kCoconut, 13.0f, 10.0f, kPmWindswept | kPmSkirt, "trade-wind coconut, the crown thrown to the lee"},
    {kCoconut, 13.5f, 30.0f, kPmLean | kPmKink, "coconut laid over by a storm, grown back upright"},
    {kCoconut, 14.5f, 12.0f, kPmNuts | kPmDense | kPmYellow, "tall coconut, a heavy crown"},
    {kCoconut, 15.0f, 20.0f, kPmCurve | kPmSparse, "salt-thinned S-curved coconut"},
    {kCoconut, 16.0f, 18.0f, kPmLean | kPmNuts | kPmFlower, "tall leaning coconut in flower"},
    {kCoconut, 16.5f, 6.0f, kPmSparse | kPmWindswept, "tall straight coconut, a ragged crown"},
    {kCoconut, 17.5f, 26.0f, kPmLean | kPmCurve | kPmNuts, "long curving coconut over the water"},
    {kCoconut, 18.5f, 14.0f, kPmKink | kPmSkirt | kPmYellow, "old coconut with a storm kink"},
    {kCoconut, 19.5f, 10.0f, kPmNuts | kPmDense, "old coconut, a dense crown"},
    {kCoconut, 20.5f, 22.0f, kPmLean | kPmSparse | kPmSkirt, "old leaning coconut, thin crown, hanging fronds"},
    {kCoconut, 21.5f, 8.0f, kPmCurve | kPmFlower, "tall old coconut, a gentle S"},
    {kCoconut, 22.5f, 16.0f, kPmLean | kPmNuts | kPmYellow, "the tallest coconut on the beach"},
    {kCoconut, 12.0f, 34.0f, kPmLean | kPmDense, "coconut lying out over the sand, almost level at the foot"},
    {kCoconut, 7.0f, 4.0f, kPmTwin | kPmNuts, "two coconuts from one nut"},
    {kCoconut, 17.0f, 32.0f, kPmLean | kPmWindswept | kPmNuts, "wind-bent coconut on the point"},
    {kCoconut, 24.0f, 12.0f, kPmCurve | kPmSkirt | kPmNuts, "a veteran, taller than the ironwoods"},
    // -- loulu: 24..30 ---------------------------------------------------------------------
    {kLoulu, 1.4f, 0.0f, kPmJuvenile, "loulu seedling, a tuft of fans"},
    {kLoulu, 3.5f, 3.0f, kPmDense, "young loulu"},
    {kLoulu, 5.5f, 6.0f, kPmNuts, "loulu hung with black fruit"},
    {kLoulu, 7.0f, 4.0f, kPmSkirt | kPmDense, "loulu, a skirt of dead fans"},
    {kLoulu, 8.5f, 9.0f, kPmLean | kPmNuts, "loulu leaning off a cliff ledge"},
    {kLoulu, 10.0f, 5.0f, kPmDense | kPmFlower, "tall loulu in flower"},
    {kLoulu, 12.0f, 7.0f, kPmCurve | kPmNuts, "old loulu, a tall grey column"},
    // -- royal palm: 31..35 ----------------------------------------------------------------
    {kRoyal, 6.0f, 0.0f, kPmDense, "young royal palm, the crownshaft already green"},
    {kRoyal, 12.0f, 2.0f, kPmFlower, "royal palm in flower"},
    {kRoyal, 16.0f, 3.0f, kPmDense, "royal palm, a full crown"},
    {kRoyal, 20.0f, 4.0f, kPmNuts, "tall royal palm"},
    {kRoyal, 24.0f, 2.0f, kPmSkirt, "old royal palm, one frond hanging"},
    // -- hala: 36..44 ----------------------------------------------------------------------
    {kHala, 1.6f, 0.0f, kPmJuvenile, "young hala, one tuft on prop roots"},
    {kHala, 3.0f, 6.0f, kPmRoots, "young hala, its first fork"},
    {kHala, 4.5f, 10.0f, kPmNuts, "hala with a ripe fruit"},
    {kHala, 5.5f, 4.0f, kPmBranchy | kPmRoots, "branching hala on stilt roots"},
    {kHala, 6.0f, 14.0f, kPmLean | kPmSkirt, "hala leaning over the water, dead leaves hanging"},
    {kHala, 7.0f, 6.0f, kPmBranchy | kPmNuts | kPmDense, "candelabra hala in fruit"},
    {kHala, 8.0f, 8.0f, kPmBranchy | kPmRoots | kPmSkirt, "old hala, a dome of tufts"},
    {kHala, 9.0f, 12.0f, kPmBranchy | kPmLean | kPmNuts, "the big hala at the point"},
    {kHala, 4.0f, 18.0f, kPmLean | kPmRoots | kPmSparse, "salt-pruned hala on the rocks"},
    // -- snags: 45..47 -------------------------------------------------------------------------
    {kCoconut, 9.0f, 18.0f, kPmSnag | kPmBroken | kPmLean, "coconut snapped by a storm"},
    {kCoconut, 14.0f, 8.0f, kPmSnag, "headless coconut trunk"},
    {kLoulu, 6.0f, 5.0f, kPmSnag | kPmBroken, "dead loulu, broken"},
};
inline constexpr int kCount = int(sizeof(kSlots) / sizeof(kSlots[0]));
inline constexpr int kLive = 45;   // [0, kLive) live, [kLive, kCount) snags
inline bool isSnag(int i) { return i >= kLive; }

inline const char *speciesName(int s) {
    switch (s) {
        case kCoconut: return "coconut palm";
        case kLoulu: return "loulu";
        case kRoyal: return "royal palm";
        default: return "hala";
    }
}

// -- per species: the measured sizes ---------------------------------------------------
struct PmSp {
    float trunkR, footR, footH;   // trunk radius, the swollen foot's radius and height, metres
    float ringM;                  // leaf-scar spacing up the trunk
    int leavesA, leavesB;         // fronds / fans / strap leaves in a crown or tuft
    float frondM;                 // pinnate frond length, fan petiole, or strap leaf length
    float leafletM;               // the longest leaflet, or the fan's radius
};
inline PmSp pmSp(int s) {
    switch (s) {
        case kCoconut: return {0.17f, 0.34f, 1.0f, 0.09f, 26, 34, 5.4f, 1.0f};
        case kLoulu: return {0.15f, 0.20f, 0.5f, 0.05f, 22, 30, 1.25f, 0.85f};
        case kRoyal: return {0.24f, 0.32f, 0.8f, 0.30f, 14, 18, 3.8f, 0.9f};
        default: return {0.12f, 0.15f, 0.3f, 0.06f, 34, 48, 1.4f, 0.0f};    // hala
    }
}

struct PmCols {
    uint8_t bark0, bark1, bark2, scar, fiber, fiber2, dead0, dead1;
    uint8_t leaf0, leaf1, leaf2, leaf3, rachis, under, tipBurn, yellow;
    uint8_t nut0, nut1, nut2, flower, shaft, root;
};

// The trunk's centre line: base at the origin, height Ht (voxels), u in 0..1.
struct PmTrunk {
    float Ht = 0.0f;
    DgV3 dir{1, 0, 0};       // the lean's azimuth, horizontal
    DgV3 side{0, 1, 0};
    float leanVox = 0.0f;    // the lean's horizontal reach at the top
    float curveAmp = 0.0f;   // the S's sideways amplitude
    float kinkU = -1.0f, kinkVox = 0.0f;
    DgV3 at(float u) const {
        u = std::clamp(u, 0.0f, 1.0f);
        // leaning from the foot, curving back up toward the crown: steep near the
        // ground, upright at the top (1 - (1-u)^2)
        float lean = leanVox * (1.0f - (1.0f - u) * (1.0f - u));
        // A STORM KINK: laid over hard below the kink, grown straight back up from it
        if (kinkU > 0.0f) lean = leanVox * std::min(u, kinkU) + kinkVox * std::max(0.0f, u - kinkU);
        DgV3 p = dir * lean;
        if (curveAmp != 0.0f) p = p + side * (curveAmp * std::sin(u * 2.0f * kDgPi)) + dir * (0.5f * curveAmp * std::sin(u * kDgPi));
        p.z = u * Ht;
        return p;
    }
    DgV3 tangent(float u) const {
        const float e = 0.01f;
        return dgNorm(at(std::min(1.0f, u + e)) - at(std::max(0.0f, u - e)));
    }
};

inline DgV3 pmRot(DgV3 v, DgV3 axis, float a) {   // Rodrigues
    axis = dgNorm(axis);
    const float c = std::cos(a), s = std::sin(a);
    return v * c + dgCross(axis, v) * s + axis * (dgDot(axis, v) * (1.0f - c));
}

// A voxel line, one voxel thick, a..b.
inline void pmLine(DgGrid &g, DgV3 a, DgV3 b, uint8_t col) {
    const DgV3 d = b - a;
    const float m = std::max({std::fabs(d.x), std::fabs(d.y), std::fabs(d.z)});
    const int n = std::max(1, int(std::ceil(m * 1.5f)));
    for (int i = 0; i <= n; ++i) {
        const DgV3 p = a + d * (float(i) / float(n));
        g.putM(p.x, p.y, p.z, col);
    }
}

// ONE PINNATE FROND (coconut, royal palm). The rachis from `base` along `dir0`
// ARCHES under its own weight -- little near the base, most in its outer half,
// more for an older frond (`droop`) -- and the leaflets come off both sides,
// held up a little at their base and then HANGING (`hang`): a coconut's long
// leaflets curtain down from the rachis, which is the feathered silhouette;
// `plume` (royal palm) sets them in two ranks, up and down, so the frond reads
// as a plume rather than a comb. `age` 0 the spear .. 1 the oldest live frond;
// `dead`: brown, hanging, limp; `yellow`: an old frond going over.
inline void pmFrond(DgGrid &g, const PmCols &c, DgV3 base, DgV3 dir0, float L, float leafletL, float droop, float hang,
                    float age, bool dead, bool yellow, bool ragged, bool plume, uint32_t seed) {
    DgRng r(seed);
    const DgV3 down{0, 0, -1};
    DgV3 p = base, dir = dgNorm(dir0);
    const int n = std::max(4, int(L));
    const bool spear = age < 0.05f;   // the newest: a folded spear, no open leaflets
    for (int i = 0; i < n; ++i) {
        const float t = float(i) / float(n);
        const DgV3 q = p + dir;
        // the rachis: thick at the base (a hand), thin at the tip
        const float rr = std::max(0.5f, 1.2f * (1.0f - t) + 0.45f * t);
        const uint8_t rc = dead ? (r.u() < 0.5f ? c.dead0 : c.dead1) : yellow ? c.yellow : c.rachis;
        dgCapsule(g, p, q, rr, rr * 0.95f, rc);
        // the leaflets, from 10% of the way out
        if (t > 0.10f && !spear) {
            const float shape = std::sin(kDgPi * std::pow((t - 0.10f) / 0.90f, 0.7f));   // longest a third out
            const float ll = leafletL * (0.30f + 0.70f * shape) * r.r(0.85f, 1.1f);
            DgV3 side = dgCross(dir, DgV3{0, 0, 1});
            if (dgLen(side) < 0.2f) side = dgCross(dir, DgV3{1, 0, 0});
            side = dgNorm(side);
            const DgV3 nrm = dgNorm(dgCross(side, dir));   // the frond's own up
            for (int sgn = -1; sgn <= 1; sgn += 2) {
                for (int rank = 0; rank < (plume ? 2 : 1); ++rank) {
                    // THE COMB: at 10 cm the leaflets (5 cm apart in life) would fuse
                    // into a sheet, so every other one, the gaps ragged
                    if (((i + (sgn > 0 ? 0 : 1) + rank) & 1) != 0) continue;
                    if (r.u() < (ragged ? 0.40f : 0.06f)) continue;
                    // held up off the rachis in a shallow V (a plume's two ranks
                    // either side of it), swept forward
                    const float lift = dead ? -0.7f : plume ? (rank ? 0.55f : -0.35f) : 0.25f - 0.35f * age;
                    DgV3 ld = dgNorm(side * float(sgn) + dir * 0.40f + nrm * lift);
                    DgV3 lp = q;
                    const int ln = std::max(1, int(ll));
                    for (int k = 0; k < ln; ++k) {
                        const float lt = float(k) / float(ln);
                        // ...and then hanging: more along the leaflet, more on the old
                        ld = dgNorm(ld + down * ((dead ? 0.25f : 0.02f) + hang * (0.03f + 0.04f * age + 0.10f * lt)));
                        const DgV3 np = lp + ld;
                        uint8_t lc;
                        if (dead) lc = (k & 1) ? c.dead0 : c.dead1;
                        else if (yellow) lc = (lt > 0.7f && (k & 1)) ? c.tipBurn : c.yellow;
                        else if (lt > 0.85f && dgHashF3(int(np.x * 3), int(np.y * 3), int(np.z * 3), seed) < 0.22f) lc = c.tipBurn;
                        else {
                            // dark toward the rachis and on the old fronds, yellow-green at the tips and on the young
                            const float b = 0.50f * lt + 0.50f * (1.0f - age) + r.r(-0.12f, 0.12f);
                            lc = b < 0.35f ? c.leaf0 : b < 0.6f ? c.leaf1 : b < 0.85f ? c.leaf2 : c.leaf3;
                        }
                        pmLine(g, lp, np, lc);
                        lp = np;
                    }
                }
            }
        }
        // the arch: weight on the rachis, growing toward the tip
        dir = dgNorm(dir + down * (droop * (0.12f + 1.4f * t * t) / float(n) * 3.0f));
        p = q;
    }
}

// ONE FAN (loulu): the petiole from `base` along `dir0`, then the blade --
// `rays` segments radiating over `spreadRad` around the petiole's line, solid to
// `solidF` of the radius, split into separate drooping segments beyond it, the
// pleats alternately up and down. The silvery underside shows where the blade
// turns over and on the drooping tips.
inline void pmFan(DgGrid &g, const PmCols &c, DgV3 base, DgV3 dir0, float petiole, float R, float spreadRad, int rays,
                  float solidF, bool dead, uint32_t seed) {
    DgRng r(seed);
    const DgV3 down{0, 0, -1};
    DgV3 p = base, dir = dgNorm(dir0);
    const int pn = std::max(2, int(petiole));
    for (int i = 0; i < pn; ++i) {
        const DgV3 q = p + dir;
        dgCapsule(g, p, q, 0.6f, 0.55f, dead ? c.dead0 : c.rachis);
        dir = dgNorm(dir + down * (dead ? 0.15f : 0.025f));
        p = q;
    }
    const DgV3 hastula = p;
    DgV3 side = dgCross(dir, DgV3{0, 0, 1});
    if (dgLen(side) < 0.2f) side = dgCross(dir, DgV3{1, 0, 0});
    side = dgNorm(side);
    const DgV3 normal = dgNorm(dgCross(side, dir));   // the blade's face, upward-ish
    const int dense = std::max(rays, int(spreadRad * R * 0.95f));
    for (int k = 0; k <= dense; ++k) {
        const float f = float(k) / float(dense);
        const float phi = (f - 0.5f) * spreadRad;
        const bool segment = (k % std::max(1, dense / std::max(1, rays))) == 0;
        DgV3 rd = dgNorm(dir * std::cos(phi) + side * std::sin(phi));
        rd = dgNorm(rd + normal * ((k & 1) ? 0.09f : -0.09f));   // the pleats
        // a loulu's fan is cupped: the sides curve up a little, the whole droops at the rim
        rd = dgNorm(rd + normal * (0.18f * std::fabs(std::sin(phi))));
        const float len = R * (segment ? r.r(0.95f, 1.08f) : solidF);
        DgV3 sp = hastula;
        const int sn = std::max(1, int(len));
        for (int s = 0; s < sn; ++s) {
            const float st = float(s) / float(sn);
            if (st > solidF) rd = dgNorm(rd + down * (dead ? 0.35f : 0.20f));
            const DgV3 np = sp + rd;
            uint8_t col;
            if (dead) col = ((k + s) & 1) ? c.dead0 : c.dead1;
            else if (dgDot(rd, normal) < -0.3f || (st > solidF && (k % 3) == 0)) col = c.under;
            else {
                const float b = 0.55f * st + r.r(-0.15f, 0.15f);
                col = b < 0.3f ? c.leaf0 : b < 0.55f ? c.leaf1 : b < 0.8f ? c.leaf2 : c.leaf3;
            }
            pmLine(g, sp, np, col);
            sp = np;
        }
    }
}

// ONE HALA TUFT: `n` strap leaves in a tight three-ranked spiral at `at`, each a
// line arching out from `up` and drooping to its tip, keeled (a lighter midrib
// voxel every other step), the outer ones lower and older; dead ones hang
// brown under it.
inline void pmTuft(DgGrid &g, const PmCols &c, DgV3 at, DgV3 up, int n, float L, bool skirt, bool sparse, uint32_t seed) {
    DgRng r(seed);
    const DgV3 down{0, 0, -1};
    up = dgNorm(up);
    const DgV3 ref = std::fabs(up.z) < 0.9f ? DgV3{0, 0, 1} : DgV3{1, 0, 0};
    const DgV3 e1 = dgNorm(dgCross(up, ref)), e2 = dgNorm(dgCross(up, e1));
    // the tuft's base: a short knob of leaf bases
    dgCapsule(g, at - up * 1.5f, at + up * 1.0f, 1.3f, 1.0f, c.fiber);
    for (int k = 0; k < n; ++k) {
        if (sparse && r.u() < 0.3f) continue;
        const float age = float(k) / float(std::max(1, n - 1));   // 0 the centre, 1 the outermost
        const float az = float(k) * 2.0944f + float(k / 3) * 0.37f + r.r(-0.15f, 0.15f);   // three ranks, twisting
        const DgV3 radial = e1 * std::cos(az) + e2 * std::sin(az);
        float el = 1.35f - 1.25f * age + r.r(-0.1f, 0.1f);
        DgV3 d = dgNorm(radial * std::cos(el) + up * std::sin(el));
        DgV3 p = at + up * (0.8f - 1.2f * age);
        const int ln = std::max(3, int(L * r.r(0.8f, 1.1f) * (0.65f + 0.35f * age)));
        for (int s = 0; s < ln; ++s) {
            const float st = float(s) / float(ln);
            d = dgNorm(d + down * (0.015f + 0.09f * st * (0.5f + age)));
            const DgV3 np = p + d;
            const float b = 0.45f * (1.0f - age) + 0.35f * st + r.r(-0.12f, 0.12f);
            uint8_t col = b < 0.3f ? c.leaf0 : b < 0.55f ? c.leaf1 : b < 0.8f ? c.leaf2 : c.leaf3;
            if (st > 0.92f && r.u() < 0.08f) col = c.tipBurn;
            pmLine(g, p, np, col);
            if (st < 0.7f) {   // a strap, not a thread: two voxels wide to two-thirds out
                const DgV3 w = dgNorm(dgCross(d, radial)) * 0.9f;
                pmLine(g, p + w, np + w, col);
            }
            p = np;
        }
    }
    const int nd = skirt ? r.i(4, 7) : r.i(0, 1);
    for (int k = 0; k < nd; ++k) {
        const float az = r.r(0.0f, 2.0f * kDgPi);
        const DgV3 radial = e1 * std::cos(az) + e2 * std::sin(az);
        DgV3 p = at - up * r.r(0.5f, 2.0f) + radial * 1.2f;
        DgV3 d = dgNorm(radial * 0.5f - up * 0.85f);
        const int ln = int(L * r.r(0.6f, 0.9f));
        for (int s = 0; s < ln; ++s) {
            const DgV3 np = p + d;
            pmLine(g, p, np, (s & 1) ? c.dead0 : c.dead1);
            d = dgNorm(d + DgV3{r.r(-0.1f, 0.1f), r.r(-0.1f, 0.1f), -0.05f});
            p = np;
        }
    }
}

inline VoxModel pmGrow(const PmSlot &s, uint32_t seed) {
    DgRng r(seed);
    const PmSp sp = pmSp(s.species);
    const bool coco = s.species == kCoconut, loulu = s.species == kLoulu, royal = s.species == kRoyal,
               hala = s.species == kHala;
    auto has = [&](uint32_t b) { return (s.tr & b) != 0u; };
    const bool juvenile = has(kPmJuvenile), snag = has(kPmSnag);
    const float H = float(dgVox(s.hM));
    // the frond / leaf length: a coconut's fronds are full length by 8 m of trunk
    const float frondVox = float(dgVox(sp.frondM)) *
                           (juvenile ? std::clamp(s.hM / 3.5f, 0.45f, 0.9f)
                            : hala   ? std::clamp(s.hM / 6.0f, 0.8f, 1.1f)
                                     : std::clamp(s.hM / 10.0f, 0.75f, 1.08f));
    // the crown's own rise above the crown point
    const float crownRise = juvenile ? H * 0.85f
                            : coco    ? frondVox * 0.30f
                            : royal   ? frondVox * 0.55f + float(dgVox(1.8f))   // the crownshaft under it
                            : loulu   ? (frondVox + float(dgVox(sp.leafletM))) * 0.75f
                                      : frondVox * 0.6f;                         // hala: its tufts
    const float Ht = snag ? H : std::max(juvenile ? 1.0f : 6.0f, H - crownRise);
    const float reach = coco || royal ? frondVox + float(dgVox(sp.leafletM)) : loulu ? frondVox + float(dgVox(sp.leafletM)) * 1.2f
                                                                              : frondVox * 1.2f + H * 0.45f;
    const float leanVox = (has(kPmLean) || has(kPmKink) || s.leanDeg > 0.0f) ? Ht * std::tan(s.leanDeg * kDgPi / 180.0f) : 0.0f;
    const int halfW = int(reach + std::fabs(leanVox) * 1.2f + Ht * 0.25f + 10.0f);
    DgGrid g(halfW, int(H + reach * 0.5f + 10.0f));

    // -- the palette -------------------------------------------------------------------
    PmCols c{};
    if (coco) {
        // a weathered grey trunk (Kualoa's are pale grey-tan, darker at the scars)
        c.bark0 = g.pal.add(140, 132, 120, kDgWood), c.bark1 = g.pal.add(118, 110, 100, kDgWood);
        c.bark2 = g.pal.add(164, 156, 144, kDgWood), c.scar = g.pal.add(92, 84, 76, kDgWood);
        c.fiber = g.pal.add(130, 100, 66, kDgWood), c.fiber2 = g.pal.add(100, 76, 52, kDgWood);
        c.dead0 = g.pal.add(158, 122, 78, kDgWood), c.dead1 = g.pal.add(126, 96, 62, kDgWood);
        c.leaf0 = g.pal.add(44, 84, 34, kDgLeaf), c.leaf1 = g.pal.add(62, 106, 40, kDgLeaf);
        c.leaf2 = g.pal.add(88, 130, 48, kDgLeaf), c.leaf3 = g.pal.add(118, 150, 60, kDgLeaf);
        c.rachis = g.pal.add(146, 164, 86, kDgLeaf), c.under = c.leaf2, c.tipBurn = g.pal.add(178, 150, 90, kDgAccent);
        c.yellow = g.pal.add(186, 196, 92, kDgLeaf);
        c.nut0 = g.pal.add(96, 128, 44, kDgAccent), c.nut1 = g.pal.add(176, 150, 56, kDgAccent);
        c.nut2 = g.pal.add(140, 96, 54, kDgAccent), c.flower = g.pal.add(222, 196, 96, kDgAccent);
        c.shaft = c.rachis, c.root = c.fiber;
    } else if (loulu) {
        c.bark0 = g.pal.add(134, 126, 118, kDgWood), c.bark1 = g.pal.add(112, 104, 98, kDgWood);
        c.bark2 = g.pal.add(156, 148, 138, kDgWood), c.scar = g.pal.add(94, 86, 80, kDgWood);
        c.fiber = g.pal.add(120, 96, 70, kDgWood), c.fiber2 = g.pal.add(96, 76, 56, kDgWood);
        c.dead0 = g.pal.add(164, 140, 100, kDgWood), c.dead1 = g.pal.add(136, 112, 80, kDgWood);
        c.leaf0 = g.pal.add(40, 82, 44, kDgLeaf), c.leaf1 = g.pal.add(54, 100, 54, kDgLeaf);
        c.leaf2 = g.pal.add(70, 118, 64, kDgLeaf), c.leaf3 = g.pal.add(90, 134, 76, kDgLeaf);
        c.rachis = g.pal.add(112, 136, 98, kDgLeaf), c.under = g.pal.add(126, 158, 118, kDgLeaf);
        c.tipBurn = c.dead0, c.yellow = c.leaf3;
        c.nut0 = g.pal.add(42, 32, 30, kDgAccent), c.nut1 = c.nut0, c.nut2 = g.pal.add(70, 56, 40, kDgAccent);
        c.flower = g.pal.add(214, 190, 120, kDgAccent), c.shaft = c.rachis, c.root = c.fiber;
    } else if (royal) {
        // smooth, pale concrete-grey; the crownshaft a glossy bright green
        c.bark0 = g.pal.add(174, 166, 158, kDgWood), c.bark1 = g.pal.add(156, 148, 140, kDgWood);
        c.bark2 = g.pal.add(190, 182, 172, kDgWood), c.scar = g.pal.add(136, 128, 120, kDgWood);
        c.fiber = g.pal.add(120, 100, 76, kDgWood), c.fiber2 = c.fiber;
        c.dead0 = g.pal.add(160, 130, 86, kDgWood), c.dead1 = g.pal.add(132, 104, 70, kDgWood);
        c.leaf0 = g.pal.add(46, 90, 38, kDgLeaf), c.leaf1 = g.pal.add(64, 112, 44, kDgLeaf);
        c.leaf2 = g.pal.add(86, 132, 52, kDgLeaf), c.leaf3 = g.pal.add(110, 150, 64, kDgLeaf);
        c.rachis = g.pal.add(130, 156, 80, kDgLeaf), c.under = c.leaf2, c.tipBurn = g.pal.add(170, 148, 92, kDgAccent);
        c.yellow = c.leaf3, c.shaft = g.pal.add(84, 140, 56, kDgLeaf);
        c.nut0 = g.pal.add(120, 60, 50, kDgAccent), c.nut1 = c.nut0, c.nut2 = g.pal.add(60, 40, 44, kDgAccent);
        c.flower = g.pal.add(232, 222, 180, kDgAccent), c.root = c.fiber;
    } else {   // hala
        c.bark0 = g.pal.add(132, 112, 90, kDgWood), c.bark1 = g.pal.add(110, 92, 74, kDgWood);
        c.bark2 = g.pal.add(150, 132, 108, kDgWood), c.scar = g.pal.add(90, 76, 62, kDgWood);
        c.fiber = g.pal.add(118, 96, 70, kDgWood), c.fiber2 = c.fiber;
        c.dead0 = g.pal.add(168, 136, 92, kDgWood), c.dead1 = g.pal.add(140, 110, 74, kDgWood);
        c.leaf0 = g.pal.add(38, 78, 40, kDgLeaf), c.leaf1 = g.pal.add(52, 96, 46, kDgLeaf);
        c.leaf2 = g.pal.add(70, 114, 54, kDgLeaf), c.leaf3 = g.pal.add(94, 132, 66, kDgLeaf);
        c.rachis = c.leaf2, c.under = c.leaf2, c.tipBurn = g.pal.add(170, 140, 90, kDgAccent), c.yellow = c.leaf3;
        c.nut0 = g.pal.add(224, 132, 40, kDgAccent), c.nut1 = g.pal.add(200, 176, 60, kDgAccent);
        c.nut2 = g.pal.add(230, 96, 38, kDgAccent), c.flower = g.pal.add(232, 222, 190, kDgAccent);
        c.shaft = c.leaf1, c.root = g.pal.add(156, 132, 100, kDgWood);
    }

    // -- the stems ------------------------------------------------------------------------
    const float az0 = r.r(0.0f, 2.0f * kDgPi);
    const int stems = has(kPmTwin) ? 2 : 1;
    struct Crown { DgV3 at, up; float scale; };
    std::vector<Crown> crowns;
    auto trunkCol = [&](float ringVox, float s0, float segL, DgV3 a, DgV3 b, uint32_t ts) {
        return [&, ringVox, s0, segL, a, b, ts](int x, int y, int z, float t, float) -> uint8_t {
            const float sv = s0 + t * segL;
            const float th = std::atan2(float(y) + 0.5f - g.cy - (a.y + (b.y - a.y) * t), float(x) + 0.5f - g.cx - (a.x + (b.x - a.x) * t));
            if (snag) return dgHashF3(x, y, z, ts) < 0.3f ? c.bark1 : c.bark2;
            if (royal) {   // smooth: faint rings, a fine vertical grain
                const float ph = sv / ringVox;
                if (ph - std::floor(ph) < 0.08f) return c.scar;
                return dgHashF3(x, y, z, ts) < 0.25f ? c.bark1 : (dgHashF3(x, y, z, ts ^ 9u) < 0.3f ? c.bark2 : c.bark0);
            }
            const float ph = sv / ringVox + 0.15f * dgNoise(th * 2.0f, sv * 0.1f, 0.0f, ts);
            const float fr = ph - std::floor(ph);
            if (fr < 0.18f) return c.scar;                              // the leaf-scar ring
            const float n2 = dgNoise(th * 3.0f, sv * 0.05f, 1.0f, ts);  // vertical weathering streaks
            return n2 > 0.35f ? c.bark2 : n2 < -0.3f ? c.bark1 : c.bark0;
        };
    };
    for (int st = 0; st < stems; ++st) {
        PmTrunk T;
        const float az = az0 + (st ? kDgPi * 0.6f + r.r(-0.4f, 0.4f) : 0.0f);
        T.dir = {std::cos(az), std::sin(az), 0.0f};
        T.side = {-std::sin(az), std::cos(az), 0.0f};
        T.Ht = Ht * (st ? r.r(0.7f, 0.85f) : 1.0f);
        T.leanVox = (stems > 1 ? std::max(leanVox, T.Ht * 0.18f) : leanVox) * (st ? 0.9f : 1.0f);
        if (has(kPmCurve)) T.curveAmp = T.Ht * r.r(0.05f, 0.08f);
        if (has(kPmKink)) {
            T.kinkU = r.r(0.25f, 0.45f);
            T.kinkVox = leanVox * r.r(0.05f, 0.15f);
        }
        if (juvenile) {
            // the nut, or the buried stem, so it stands
            dgCapsule(g, {0, 0, 0}, {0, 0, 3.0f}, float(dgVox(sp.footR)) * 0.8f, float(dgVox(sp.footR)) * 0.6f, c.fiber);
            crowns.push_back({DgV3{0, 0, 2.5f}, DgV3{0, 0, 1}, 1.0f});
            continue;
        }
        const int n = std::max(2, int(T.Ht));
        float sArc = 0.0f;
        const float ringVox = std::max(1.0f, sp.ringM * 10.0f);
        const float hTop = hala ? 0.55f : 1.0f;   // hala: the trunk forks a little over half way
        for (int i = 0; i < n; ++i) {
            const float u0 = float(i) / float(n), u1 = float(i + 1) / float(n);
            if (u0 >= hTop && !snag) break;
            const DgV3 a = T.at(u0), b = T.at(u1);
            const float foot = float(dgVox(sp.footR)), trunk = std::max(0.6f, sp.trunkR * 10.0f);
            const float fh = float(dgVox(sp.footH));
            auto rad = [&](float u, float z) {
                float rr = trunk + (foot - trunk) * std::exp(-z / std::max(1.0f, fh * 0.6f));
                if (coco) rr *= 1.0f - 0.22f * u * u;                                  // thinner under the crown
                if (royal) rr *= 1.0f + 0.28f * std::exp(-((u - 0.45f) * (u - 0.45f)) / 0.06f);   // the swell
                return rr;
            };
            const float ra = rad(u0, a.z), rb = rad(u1, b.z);
            const float segL = dgLen(b - a);
            dgCapsule(g, a, b, ra, rb, trunkCol(ringVox, sArc, segL, a, b, seed ^ 0x7A2Bu));
            // a coconut's rings stand proud: a thin collar every ring
            if (coco && !snag) {
                const float r0 = std::floor(sArc / ringVox), r1 = std::floor((sArc + segL) / ringVox);
                if (r1 > r0) {
                    const DgV3 m = a + (b - a) * 0.5f;
                    dgCapsule(g, m, m + (b - a) * 0.3f, std::max(ra, rb) + 0.35f, std::max(ra, rb) + 0.3f, c.scar);
                }
            }
            sArc += segL;
        }
        if (snag) {
            if (has(kPmBroken)) {   // a jagged top, a few splinters
                const DgV3 top = T.at(1.0f);
                for (int k = 0; k < 5; ++k) {
                    const float a2 = r.r(0.0f, 2.0f * kDgPi);
                    const DgV3 sp2 = top + DgV3{std::cos(a2) * 0.8f, std::sin(a2) * 0.8f, 0.0f};
                    dgCapsule(g, sp2, sp2 + DgV3{r.r(-0.6f, 0.6f), r.r(-0.6f, 0.6f), r.r(2.0f, 6.0f)}, 0.6f, 0.55f, c.bark2);
                }
            }
            continue;
        }
        if (royal) {
            // THE CROWNSHAFT: a smooth glossy green column, a little wider than the trunk's top
            const DgV3 top = T.at(1.0f), up = T.tangent(1.0f);
            const float cs = float(dgVox(1.8f)) * std::clamp(s.hM / 16.0f, 0.6f, 1.0f);
            dgCapsule(g, top, top + up * cs, sp.trunkR * 10.0f * 1.05f, sp.trunkR * 10.0f * 0.95f, c.shaft);
            crowns.push_back({top + up * cs, up, st ? 0.8f : 1.0f});
        } else if (hala) {
            // THE CANDELABRA: the trunk forks into 2-4 limbs that rise and spread, and
            // every limb forks again, two or three levels on an old tree, into a
            // DOME of tufts about as wide as the tree is tall; every tip a tuft
            const DgV3 fork = T.at(hTop);
            const int depth = s.hM < 2.5f ? 0 : s.hM < 4.5f ? 1 : has(kPmBranchy) ? 3 : 2;
            const float crownH = H - fork.z - frondVox * 0.5f;
            struct Limb { DgV3 a, d; float len, rad; int level; };
            std::vector<Limb> limbs;
            const int nl = depth == 0 ? 1 : has(kPmBranchy) ? r.i(3, 4) : r.i(2, 3);
            for (int k = 0; k < nl; ++k) {
                const float la = az0 + float(k) * (2.0f * kDgPi / float(nl)) + r.r(-0.4f, 0.4f);
                const float out = depth == 0 ? 0.1f : r.r(0.7f, 1.1f);
                const DgV3 d = dgNorm(DgV3{std::cos(la), std::sin(la), 0.0f} * out + DgV3{0, 0, 1});
                limbs.push_back({fork, d, std::max(3.0f, crownH / float(depth + 1) * r.r(0.9f, 1.2f)), sp.trunkR * 10.0f * 0.85f, 0});
            }
            for (size_t k = 0; k < limbs.size(); ++k) {
                const Limb L = limbs[k];
                DgV3 p = L.a, d = L.d;
                const int segs = std::max(2, int(L.len / 3.0f));
                for (int q = 0; q < segs; ++q) {
                    const DgV3 np = p + d * (L.len / float(segs));
                    dgCapsule(g, p, np, L.rad, L.rad * 0.9f, c.bark0);
                    d = dgNorm(d + DgV3{0, 0, 0.10f});   // each limb turns up toward its tuft
                    p = np;
                }
                if (L.level < depth) {
                    const int nf = r.u() < 0.35f ? 3 : 2;
                    for (int f = 0; f < nf; ++f) {
                        const float la = std::atan2(d.y, d.x) + (float(f) - 0.5f * float(nf - 1)) * 0.9f + r.r(-0.25f, 0.25f);
                        const DgV3 nd = dgNorm(DgV3{std::cos(la), std::sin(la), 0.0f} * r.r(0.7f, 1.0f) + DgV3{0, 0, 1});
                        limbs.push_back({p, nd, L.len * r.r(0.7f, 0.9f), std::max(0.8f, L.rad * 0.78f), L.level + 1});
                    }
                } else {
                    crowns.push_back({p, dgNorm(d + DgV3{0, 0, 1.2f}), 1.0f});
                }
            }
            // PROP ROOTS: stout, straight, from the lower trunk out and down into the ground
            const int nr = has(kPmRoots) ? r.i(7, 12) : r.i(3, 6);
            for (int k = 0; k < nr; ++k) {
                const float ra2 = r.r(0.0f, 2.0f * kDgPi);
                const float hz = r.r(0.12f, has(kPmRoots) ? 0.45f : 0.3f) * T.Ht;
                const DgV3 from = T.at(hz / std::max(1.0f, T.Ht));
                const float out = hz * r.r(0.5f, 0.9f) + 3.0f;
                const DgV3 to{from.x + std::cos(ra2) * out, from.y + std::sin(ra2) * out, 0.0f};
                dgCapsule(g, from, to, 0.9f, 1.1f, c.root);
            }
        } else {
            crowns.push_back({T.at(1.0f), T.tangent(1.0f), st ? 0.85f : 1.0f});
        }
    }
    if (hala && juvenile) {   // a juvenile hala already stands on a few short prop roots
        for (int k = 0; k < 4; ++k) {
            const float a2 = az0 + float(k) * 1.5708f;
            dgCapsule(g, {0, 0, 4.0f}, {std::cos(a2) * 4.0f, std::sin(a2) * 4.0f, 0.0f}, 0.7f, 0.8f, c.root);
        }
    }

    // -- the crowns -------------------------------------------------------------------------
    const float golden = 2.39996323f;   // 137.5 degrees: the phyllotaxis every palm grows by
    const float trunkR = std::max(1.0f, sp.trunkR * 10.0f);
    for (const Crown &cw : crowns) {
        DgV3 up = dgNorm(cw.up);
        DgV3 ref = std::fabs(up.z) < 0.9f ? DgV3{0, 0, 1} : DgV3{1, 0, 0};
        DgV3 e1 = dgNorm(dgCross(up, ref)), e2 = dgNorm(dgCross(up, e1));
        if (hala) {
            int nl = r.i(sp.leavesA, sp.leavesB);
            if (juvenile) nl = std::max(14, nl * 2 / 3);
            pmTuft(g, c, cw.at, up, nl, frondVox * cw.scale, has(kPmSkirt), has(kPmSparse), dgHash(seed ^ uint32_t(cw.at.z * 7.0f + cw.at.x * 131.0f)));
            continue;
        }
        int nLeaves = r.i(sp.leavesA, sp.leavesB);
        if (has(kPmSparse)) nLeaves = int(float(nLeaves) * 0.6f);
        if (has(kPmDense)) nLeaves += 4;
        if (juvenile) nLeaves = std::max(6, int(float(nLeaves) * 0.45f));
        const float windAz = az0 + kDgPi;
        // the leaf-base knob: a coconut's fibrous burlap, a loulu's sheaths
        if (!juvenile && !royal) {
            const float kn = coco ? 6.0f : 4.0f;
            dgCapsule(g, cw.at - up * kn, cw.at + up * 2.0f, trunkR + (coco ? 1.6f : 1.0f), trunkR + 0.9f,
                      [&](int x, int y, int z, float, float) -> uint8_t { return dgHashF3(x, y, z, seed ^ 0xF1Bu) < 0.6f ? c.fiber : c.fiber2; });
        }
        for (int k = 0; k < nLeaves; ++k) {
            const float age = float(k) / float(std::max(1, nLeaves - 1));   // 0 the spear, 1 the oldest
            const float az = float(k) * golden + r.r(-0.15f, 0.15f);
            // the first direction's elevation above the crown's plane: a coconut's young
            // fronds up at ~60 degrees, the oldest leaving the crown a little BELOW level
            float el = coco ? (1.05f - 1.45f * age) : royal ? (1.15f - 1.35f * age) : (1.20f - 1.55f * age);
            el += r.r(-0.12f, 0.12f);
            if (juvenile) el = 1.40f - 0.95f * age;
            float lenScale = cw.scale * r.r(0.9f, 1.07f) * (age < 0.06f ? 0.7f : 1.0f);
            if (has(kPmWindswept)) {
                const float wa = std::cos(az - windAz + az0);
                lenScale *= 1.0f + 0.22f * wa;
                el += 0.30f * (-wa);
            }
            const DgV3 radial = e1 * std::cos(az) + e2 * std::sin(az);
            const DgV3 dir0 = dgNorm(radial * std::cos(el) + up * std::sin(el));
            const DgV3 base = cw.at + up * (coco ? 1.5f - age * 3.5f : 1.0f - age * 2.0f) + radial * (trunkR * 0.7f);
            const uint32_t ls = dgHash(seed ^ uint32_t(k + 1) * 0x9E3779B1u);
            if (coco || royal) {
                // the lowest fronds of a yellowing crown go over first
                const bool yel = coco && has(kPmYellow) && age > 0.82f && r.u() < 0.7f;
                pmFrond(g, c, base, dir0, frondVox * lenScale * (age < 0.06f ? 0.65f : 1.0f), float(dgVox(sp.leafletM)) * cw.scale,
                        coco ? 0.32f + 0.85f * age : 0.40f + 0.8f * age, coco ? 0.9f : 0.55f, age, false, yel, has(kPmSparse), royal, ls);
            } else {
                const float R = float(dgVox(sp.leafletM)) * lenScale;
                pmFan(g, c, base, dir0, frondVox * lenScale, R, 3.7f, 34, 0.5f, false, ls);
            }
        }
        // the dead: one or two hanging against any old trunk, a skirt of them on some
        const int nDead = has(kPmSkirt) ? r.i(3, 6) : (juvenile ? 0 : r.i(0, 2));
        for (int k = 0; k < nDead; ++k) {
            const float az = r.r(0.0f, 2.0f * kDgPi);
            const DgV3 radial = e1 * std::cos(az) + e2 * std::sin(az);
            const DgV3 dir0 = dgNorm(radial * 0.25f - up * 0.97f);
            const DgV3 base = cw.at - up * r.r(1.0f, 4.0f) + radial * (trunkR + 1.0f);
            const uint32_t ls = dgHash(seed ^ uint32_t(k + 101) * 0x85EBCA6Bu);
            if (coco || royal)
                pmFrond(g, c, base, dir0, frondVox * r.r(0.6f, 0.85f), float(dgVox(sp.leafletM)) * 0.6f, 0.3f, 1.0f, 1.0f, true, false, true,
                        false, ls);
            else
                pmFan(g, c, base, dir0, frondVox * r.r(0.5f, 0.8f), float(dgVox(sp.leafletM)) * 0.8f, 2.6f, 10, 0.5f, true, ls);
        }
        // nuts / fruit
        if (has(kPmNuts)) {
            const int nCl = coco ? r.i(3, 5) : loulu ? r.i(2, 4) : r.i(1, 2);
            for (int q = 0; q < nCl; ++q) {
                const float az = r.r(0.0f, 2.0f * kDgPi);
                const DgV3 radial = e1 * std::cos(az) + e2 * std::sin(az);
                if (coco) {   // a bunch at the frond bases, nuts of one age
                    const DgV3 cc = cw.at - up * r.r(1.0f, 3.0f) + radial * (trunkR + 2.2f);
                    const uint8_t nc = q % 3 == 0 ? c.nut0 : q % 3 == 1 ? c.nut1 : c.nut2;
                    dgCapsule(g, cw.at - up * 0.5f + radial * trunkR, cc, 0.55f, 0.55f, c.fiber2);
                    const int nn = r.i(4, 9);
                    for (int m = 0; m < nn; ++m) {
                        const DgV3 np = cc + DgV3{r.r(-1.8f, 1.8f), r.r(-1.8f, 1.8f), r.r(-2.0f, 0.5f)} + radial * 0.5f;
                        dgCapsule(g, np, np + DgV3{0, 0, 0.3f}, 1.35f, 1.35f, nc);   // a nut, 25-30 cm
                        pmLine(g, np, cc, c.fiber2);
                    }
                } else if (loulu) {   // a long arching stalk out past the fans, black fruit hanging along it
                    DgV3 p = cw.at - up * 1.0f + radial * trunkR, d = dgNorm(radial + up * 0.2f);
                    const int len = int(frondVox * r.r(0.9f, 1.3f));
                    for (int m = 0; m < len; ++m) {
                        const DgV3 np = p + d;
                        pmLine(g, p, np, c.fiber2);
                        if (m > len / 3 && (m % 2) == 0) {
                            const DgV3 fp = np + DgV3{r.r(-1.0f, 1.0f), r.r(-1.0f, 1.0f), -r.r(0.5f, 1.5f)};
                            dgCapsule(g, fp, fp, 0.6f, 0.6f, r.u() < 0.8f ? c.nut0 : c.nut2);
                        }
                        d = dgNorm(d + DgV3{0, 0, -0.08f});
                        p = np;
                    }
                } else if (royal) {   // a branched spray of small red-purple fruit under the crownshaft
                    const DgV3 b0 = cw.at - up * float(dgVox(1.6f)) + radial * (trunkR + 0.5f);
                    for (int m = 0; m < 8; ++m) {
                        const DgV3 tip = b0 + radial * r.r(2.0f, 6.0f) + DgV3{r.r(-2.0f, 2.0f), r.r(-2.0f, 2.0f), -r.r(2.0f, 6.0f)};
                        pmLine(g, b0, tip, c.fiber);
                        g.putM(tip.x, tip.y, tip.z, m & 1 ? c.nut0 : c.nut2);
                    }
                }
            }
        }
        // flower spikes: branched, pale yellow (coconut) or cream (loulu, royal)
        if (has(kPmFlower)) {
            const int nf = r.i(2, 4);
            for (int q = 0; q < nf; ++q) {
                const float az = r.r(0.0f, 2.0f * kDgPi);
                const DgV3 radial = e1 * std::cos(az) + e2 * std::sin(az);
                const DgV3 b0 = cw.at - up * (royal ? float(dgVox(1.4f)) : 0.5f) + radial * (trunkR + 0.5f);
                const DgV3 b1 = b0 + radial * (coco ? 6.0f : 4.0f) - up * (coco || royal ? 1.0f : -2.0f);
                pmLine(g, b0, b1, c.flower);
                for (int m = 0; m < 6; ++m) {
                    const float t = 0.3f + 0.7f * float(m) / 6.0f;
                    const DgV3 bp = b0 + (b1 - b0) * t;
                    pmLine(g, bp, bp + DgV3{r.r(-1.5f, 1.5f), r.r(-1.5f, 1.5f), -r.r(1.0f, 2.5f)}, c.flower);
                }
            }
        }
    }
    // hala fruit: a big pineapple-like globe hanging under one or two tufts
    if (hala && has(kPmNuts) && !crowns.empty()) {
        const int nfr = std::min(int(crowns.size()), r.i(1, 2));
        for (int q = 0; q < nfr; ++q) {
            const Crown &cw = crowns[size_t(r.i(0, int(crowns.size()) - 1))];
            const DgV3 fp = cw.at - DgV3{0, 0, 3.5f} + DgV3{r.r(-1.0f, 1.0f), r.r(-1.0f, 1.0f), 0.0f};
            pmLine(g, cw.at, fp, c.fiber);
            const uint8_t k0 = q ? c.nut1 : c.nut0;
            dgCapsule(g, fp - DgV3{0, 0, 1.0f}, fp + DgV3{0, 0, 0.5f}, 2.0f, 1.8f, [&](int x, int y, int z, float, float) -> uint8_t {
                return dgHashF3(x, y, z, seed ^ 0xF4u) < 0.3f ? c.nut2 : k0;   // the keys, some riper
            });
        }
    }
    return dgFinish(g);
}

inline uint32_t slotSeed(uint32_t seed, int k) { return dgHash(seed ^ uint32_t(k + 1) * 0x27d4eb2du); }
#if V2_GEN_DECL_ONLY
VoxModel grow(uint32_t seed, int k);   // defined in platform/gen.cpp -- see core/gensplit.h
#else
V2_GEN_INLINE VoxModel grow(uint32_t seed, int k) { return pmGrow(kSlots[k], slotSeed(seed, k)); }
#endif

// The scatter's pick: the live slot of `species` nearest `hM`, jittered by `u`.
inline int nearest(int species, float hM, float u) {
    int best = -1;
    float bd = 1e30f;
    for (int i = 0; i < kLive; ++i) {
        if (kSlots[i].species != species) continue;
        const float d = std::fabs(kSlots[i].hM - hM) * (1.0f + 0.3f * std::fabs(std::sin(float(i) * 12.9898f + u * 78.233f)));
        if (d < bd) bd = d, best = i;
    }
    return best;
}

}  // namespace palmgen
}  // namespace v2
