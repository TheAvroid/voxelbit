#pragma once
// ---------------------------------------------------------------------------
// birchgen.h -- the birch wood's forty-eight trees, GROWN BY pgTree.
//
// (user 2026-09-27: "rebuild the birch trees inside pgTree".)
//
// There is no birch grower any more. This file is the birch wood's ARCHETYPE
// TABLE -- forty-eight paper birches and aspens, each a form and the traits
// that happened to it, pitched to the measured heights -- and a loop that
// hands each one to pinegen's pgTreeFrom, the same function that grows every
// pine. Everything a birch does differently is a `broad` branch inside it:
//
//   * SPECIES DATA: pgSp(kPgBirch / kPgQAspen) -- scaffold limb spacing,
//     pitch, arch, the hang of the twigs, leaf-spray size, crown base from
//     the measured crown ratios (birch 0.44, aspen 0.39).
//   * TRUNK: the Minnesota FIA height-diameter fit (pgDbhM).
//   * CROWN WIDTH: Bechtold 2003's stand-grown / FVS open-grown equations
//     (pgCrownWidthM) set the slot's box, and pgTree's width promise fills it.
//   * LEAVES: a small porous leaf spray wherever a pine would grow a needle
//     tuft -- twig ends, limb tips, the clumps, the leader.
//   * CLUMPS: a broadleaf's limbs end in space-colonisation clumps (pgTree's
//     `pad`) -- the lumpy, sky-pierced crown of a birch.
//   * BARK: the originals' chalk and cream with lenticel dashes, shed-branch
//     eyes, a dark old foot, the aspen's black scars, a chaga conk.
//   * COLOURS: the hand-made birches' eight, exactly (the palette is full).
//
// Stems (lean, pistol butt, twist, fork, twin, clump, snapped and dead tops),
// whorls, limb curves, twigs, the crown cap that forbids flat tops, the slot
// width promise and "nothing but the bole below half a metre" are the pines'
// own code, so every fix to one is a fix to both.
//
// The heights are the lidar's (MN_RainyLake_2020 over the Boundary Waters,
// lpc2trees): p10 7.6, p50 12.5, p90 18.5, p99 23.5 m (508,941 crowns) -- AS
// A MATURE STAND, x 1.45 (user 2026-09-27: "go ahead and mature the birch
// stand"; ChunkMesher::kMatureBirch), capped at 30 m. A measured tree takes
// the model NEAREST its scaled height (ChunkMesher::birchNearest), so the
// adults are spread the way the trees are -- most 12-25 m, a few to 30.
// tests/birchset_probe.cpp draws all 48.
// ---------------------------------------------------------------------------
#include <algorithm>
#include <array>
#include <cmath>
#include <string>
#include <vector>

#include "world/pinegen.h"

namespace v2 {
namespace birchgen {
using namespace ::v2::pinegen;

enum Kind : int { kPaper = 0, kAspen = 1 };

struct Spec {
    int kind;        // kPaper / kAspen
    float hM;        // height, metres
    float cwf;       // crown width over the MEASURED width for its height (Bechtold 2003) -- 1 = the equation
    float asp;       // y width over x (a lean / one side is laid along x)
    int form;        // PgForm: the crown envelope
    uint32_t tr;     // pinegen's traits
    const char *what;
};
struct Slot : Spec {
    float age;       // < 1 young (a fraction of the species' mature height), >= 1 adult
};

// FORTY-EIGHT, and every one its own tree. 0-5 young, 6-29 paper birch,
// 30-47 aspen. No two adults share a form + trait set.
inline constexpr int kCount = 48;
inline constexpr int kYoung = 6;
inline constexpr std::array<Spec, kCount> kSpecs{{
    // -- the young --------------------------------------------------------------
    {kPaper, 5.1f, 1.10f, 0.95f, kPgSpire, kPgDense, "birch seedling, leafy to the ground"},
    {kAspen, 7.2f, 1.00f, 0.9f, kPgSpire, 0, "aspen sucker"},
    {kPaper, 8.7f, 1.00f, 0.8f, kPgSpire, kPgLean, "sapling leaning for the light"},
    {kAspen, 10.2f, 0.90f, 0.9f, kPgColumn, kPgThin, "thin aspen pole"},
    {kPaper, 10.9f, 1.20f, 0.9f, kPgOpen, kPgTwin, "young two-stem sprout clump"},
    {kAspen, 9.4f, 1.00f, 0.95f, kPgSpire, 0, "young aspen, conical crown"},
    // -- paper birch --------------------------------------------------------------
    {kPaper, 18.1f, 1.00f, 0.95f, kPgOpen, 0, "textbook open-grown paper birch"},
    {kPaper, 19.6f, 1.10f, 0.85f, kPgOpen, kPgFork, "forked leader"},
    {kPaper, 21.0f, 1.10f, 0.95f, kPgOpen, kPgDroop, "pendulous twigs, a weeping curtain"},
    {kPaper, 15.9f, 1.10f, 0.7f, kPgOpen, kPgOneSide | kPgLean, "edge tree leaning to the light"},
    {kPaper, 23.9f, 1.10f, 0.95f, kPgOpen, kPgDense, "full, dense crown"},
    {kPaper, 17.4f, 0.90f, 0.9f, kPgHigh, kPgGappy, "stand-grown pole, small high crown"},
    {kPaper, 27.6f, 1.21f, 0.9f, kPgDome, kPgDroop | kPgDense, "broad weeping dome"},
    {kPaper, 28.5f, 1.00f, 0.95f, kPgHigh, 0, "tall clean bole, tufted top"},
    {kPaper, 13.0f, 1.10f, 0.95f, kPgFull, kPgDense, "meadow birch, crown near the ground"},
    {kPaper, 29.5f, 1.00f, 0.9f, kPgSparse, kPgSnags | kPgOldFoot, "old birch, dead limbs through the crown"},
    {kPaper, 20.6f, 1.00f, 0.9f, kPgOpen, kPgBroken | kPgOldFoot, "snow-broken top, crown of new leaders"},
    {kPaper, 29.0f, 1.10f, 0.85f, kPgOpen, kPgFork | kPgSnags | kPgOldFoot, "old forked veteran"},
    {kPaper, 15.2f, 1.00f, 0.9f, kPgOpen, kPgTwist, "sinuous stem"},
    {kPaper, 16.7f, 1.00f, 0.8f, kPgOpen, kPgPistol, "curved butt, swept up from a slope"},
    {kPaper, 25.4f, 1.00f, 0.9f, kPgOpen, kPgSpike | kPgConk, "dead top, black conk on the stem"},
    {kPaper, 12.3f, 1.15f, 0.9f, kPgDome, kPgStunted | kPgOldFoot, "short thick shore birch"},
    {kPaper, 14.8f, 1.20f, 0.85f, kPgOpen, kPgTwin, "two stems from one root"},
    {kPaper, 18.8f, 1.35f, 0.9f, kPgOpen, kPgMulti, "three-stem clump from a stump sprout"},
    {kPaper, 22.5f, 1.49f, 0.9f, kPgDome, kPgMulti | kPgDroop, "clump, weeping"},
    {kPaper, 13.8f, 1.32f, 0.7f, kPgOpen, kPgTwin | kPgLean | kPgOneSide, "twin leaning out over water"},
    {kPaper, 26.8f, 1.35f, 0.9f, kPgOpen, kPgMulti | kPgDeadStem | kPgOldFoot, "old clump, one stem dead"},
    {kPaper, 21.5f, 0.90f, 0.9f, kPgOpen, kPgThin, "thin crown, sky through it"},
    {kPaper, 30.0f, 1.00f, 0.9f, kPgHigh, kPgSnags, "tall stand birch, shaded-out lower limbs"},
    {kPaper, 23.2f, 1.10f, 0.8f, kPgDome, kPgLean | kPgDense, "leaning full dome"},
    // -- quaking aspen: tall, straight, the crown high and narrow ----------------
    {kAspen, 17.4f, 1.00f, 0.95f, kPgColumn, 0, "narrow aspen"},
    {kAspen, 18.8f, 0.90f, 0.9f, kPgColumn, kPgThin, "aspen, sparse top"},
    {kAspen, 21.8f, 1.10f, 0.95f, kPgOpen, kPgDense, "aspen, full rounded crown"},
    {kAspen, 29.0f, 1.00f, 0.95f, kPgHigh, 0, "tall aspen, tuft of a crown"},
    {kAspen, 15.2f, 1.00f, 0.8f, kPgColumn, kPgLean, "leaning aspen"},
    {kAspen, 16.7f, 1.10f, 0.7f, kPgOpen, kPgOneSide, "aspen at a gap"},
    {kAspen, 30.0f, 1.00f, 0.9f, kPgOpen, kPgSnags | kPgScar | kPgOldFoot, "old aspen, dead limbs, black scars"},
    {kAspen, 23.9f, 1.00f, 0.9f, kPgColumn, kPgBroken | kPgScar, "old aspen, snapped leader"},
    {kAspen, 19.6f, 1.00f, 0.9f, kPgHigh, kPgScar, "elk-scarred bole"},
    {kAspen, 12.3f, 1.15f, 0.9f, kPgDome, kPgStunted, "short broad open-grown aspen"},
    {kAspen, 26.8f, 1.10f, 0.85f, kPgColumn, kPgFork, "forked aspen"},
    {kAspen, 14.5f, 1.00f, 0.9f, kPgHigh, kPgTwist, "crooked aspen"},
    {kAspen, 21.0f, 1.10f, 0.95f, kPgColumn, kPgDense, "dense column"},
    {kAspen, 18.1f, 1.00f, 0.9f, kPgOpen, kPgSpike | kPgScar, "dead top over a live crown"},
    {kAspen, 13.0f, 1.00f, 0.8f, kPgOpen, kPgPistol | kPgLean, "snow-bent aspen on a slope"},
    {kAspen, 25.4f, 1.20f, 0.85f, kPgOpen, kPgTwin, "twin aspen"},
    {kAspen, 28.3f, 0.90f, 0.9f, kPgHigh, kPgSnags | kPgThin, "old stand aspen, thin crown"},
    {kAspen, 22.5f, 0.90f, 0.9f, kPgColumn, kPgGappy, "aspen with gaps between its tiers"},
}};

inline int pgKindOf(int kind) { return kind == kAspen ? kPgQAspen : kPgBirch; }
// Open-grown: the forms that grow where a crown has room all round.
inline bool openGrown(int form) { return form == kPgFull || form == kPgDome; }

inline std::array<Slot, kCount> makeSlots() {
    std::array<Slot, kCount> out{};
    for (int i = 0; i < kCount; ++i) {
        const Spec &s = kSpecs[size_t(i)];
        const float a = s.hM / pgMatureM(pgKindOf(s.kind));
        Slot &o = out[size_t(i)];
        static_cast<Spec &>(o) = s;
        o.age = i < kYoung ? std::clamp(a, 0.1f, 0.9f)
                           : std::clamp(a, 1.0f, 1.8f) + ((s.tr & (kPgOldFoot | kPgStunted)) ? 0.5f : 0.0f);
    }
    return out;
}
inline const std::array<Slot, kCount> kSlots = makeSlots();

// THE SLOT pgTree GROWS IN: its box is the measured crown width (x the
// archetype's factor; a lean or one-sided crown is laid along x and gets
// room for it), the height to the voxel.
// GROWN AT TWICE THE MEASURED SIZE (user 2026-09-27: "double the height of
// the oak and birch trees"): height and crown box both, so every proportion
// holds; pgTreeFrom takes the DBH from the measured height and doubles it too.
// The scatter still matches a lidar tree to a slot by the MEASURED height
// (kSlots, heightM) -- the wood keeps the measured stand's mix of sizes, every
// tree in it twice as big.
inline constexpr float kGrow = 2.0f;

inline PgSlotSpec pgSpecOf(int i) {
    const Slot &s = kSlots[size_t(i)];
    const float wM = s.cwf * pgCrownWidthM(pgKindOf(s.kind), s.hM, openGrown(s.form)) *
                     ((s.tr & kPgLean) ? 1.25f : 1.0f);
    return PgSlotSpec{pgKindOf(s.kind), s.hM * kGrow, wM / s.hM, s.asp, s.form, s.tr, s.what};
}
inline PgSlot pgSlotOf(int i) {
    const Slot &s = kSlots[size_t(i)];
    const PgSlotSpec sp = pgSpecOf(i);
    const int sz = int(sp.hM * 10.0f + 0.5f);
    const float w = std::max(15.0f, float(sz) * sp.wr);
    return PgSlot{int(w) | 1, std::max(15, int(w * sp.asp)) | 1, sz, sp.kind, s.age, kGrow};
}

// One tree. `slot` indexes kSlots.
inline VoxModel growBirch(uint32_t seed, int slot) {
    return pgTreeFrom(pgHash(seed ^ uint32_t(slot + 1) * 0x9E3779B9u), pgSpecOf(slot), pgSlotOf(slot), slot < kYoung);
}

inline std::vector<VoxModel> generateBirchSet(uint32_t seed) {
    std::vector<VoxModel> out;
    out.reserve(kCount);
    for (int i = 0; i < kCount; ++i) out.push_back(growBirch(seed, i));
    return out;
}

// The engine contract, with the originals' colour split: their chalk white is
// "neither leaf nor bark" by pinegen's margin rule, and the engine has always
// drawn it as bark.
inline bool birchGenSelfCheck(const VoxModel &m, std::string *why) {
    auto fail = [&](const std::string &s) { if (why) *why = s; return false; };
    if (m.sx < 1 || m.sy < 1 || m.sz < 1) return fail("empty dimensions");
    if ((m.sx & 1) == 0 || (m.sy & 1) == 0) return fail("crop is not symmetric (even width)");
    const size_t sxy = size_t(m.sx) * m.sy, n = sxy * m.sz;
    if (m.m.size() != n) return fail("grid size mismatch");
    auto leafy = [&](uint8_t c) { const auto &p = m.pal[size_t(c - 1)]; return p[1] >= std::max(p[0], p[2]) + 8; };
    size_t base = 0;
    double sx0 = 0, sy0 = 0;
    for (int y = 0; y < m.sy; ++y)
        for (int x = 0; x < m.sx; ++x) {
            const uint8_t c = m.m[size_t(x) + size_t(y) * m.sx];
            if (!c) continue;
            if (leafy(c)) return fail("leaf voxel on the z=0 layer");
            sx0 += x, sy0 += y, ++base;
        }
    if (!base) return fail("z=0 layer is empty");
    sx0 /= double(base), sy0 /= double(base);
    if (std::fabs(sx0 - (m.sx - 1) * 0.5) > std::max(1.0, 0.1 * m.sx) ||
        std::fabs(sy0 - (m.sy - 1) * 0.5) > std::max(1.0, 0.1 * m.sy))
        return fail("trunk base is off the x/y centre");
    if (why) why->clear();
    return true;
}

}  // namespace birchgen
}  // namespace v2
