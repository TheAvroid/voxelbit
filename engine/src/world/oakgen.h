#pragma once
// ---------------------------------------------------------------------------
// oakgen.h -- THE APPALACHIAN OAK WOOD: forty-four trees, GROWN BY pgTree.
//
// (user 2026-09-27: "completely redo the oak biome. it looks terrible. I want
// you to recreate the Appalachian Oak Forests.") The place is Hazel Creek on
// the north shore of Fontana Lake, Great Smoky Mountains National Park, North
// Carolina: LANDFIRE maps the window 51% Southern Appalachian Oak Forest and
// 29% Southern and Central Appalachian Cove Forest, 13% water, nothing
// developed. It replaces the Wisconsin oak savanna (Kettle Moraine, then
// Pachaug), whose open-grown bur-oak veterans and wolf trees were never an
// Appalachian shape.
//
// THE TREES (NatureServe CES202.886 and the cove forest; FEIS; Silvics):
//   * chestnut oak (Quercus montana) -- the ridge oak, dark V-furrowed bark,
//     often two or three stems from one stump (the chestnut-blight and logging
//     era's sprout stands);
//   * northern red oak, white oak, scarlet oak (drawn as black oak);
//   * pignut / mockernut hickory;
//   * TULIP POPLAR (Liriodendron) -- the cove giant, 35-48 m of clean
//     straight bole, the brightest canopy on the mountain;
//   * red maple, blackgum and sourwood in the mid-canopy.
// FOREST-GROWN, ALL OF THEM: tall straight boles and crowns high in the
// canopy, not the savanna's broad heads. Heights are a mature Smokies stand:
// oaks 22-35 m, tulip poplar 34-48 m, the old-growth giants given DBHs.
//
// Everything else is pinegen's pgTreeFrom, as before -- see the `oak` branches
// there; kPgBurOak is CHESTNUT OAK now, kPgTulip is new.
//
// THE SLOTS (tests/oakgen_probe.cpp prints and draws them all):
//   0-5 young, 6-11 white oak, 12-18 chestnut oak, 19-25 red oak, 26-30
//   scarlet / black oak, 31-34 hickory, 35-39 tulip poplar, 40-43 red maple,
//   blackgum, sourwood. The scatter's six classes are the vegetation map's
//   (oak[] in forest.vbveg): tulip poplar is in the sixth, "other hardwood",
//   with the maples -- the height pick takes it where a measured tree is tall.
// ---------------------------------------------------------------------------
#include <algorithm>
#include <array>
#include <atomic>
#include <cmath>
#include <string>
#include <thread>
#include <vector>

#include "world/pinegen.h"

namespace v2 {
namespace oakgen {
using namespace ::v2::pinegen;

// kBur is CHESTNUT OAK now (the name kept so the six classes keep their
// numbers); kTulip is a seventh KIND but in the sixth CLASS -- see classOf.
enum Kind : int { kWhite = 0, kBur = 1, kRed = 2, kBlack = 3, kHickory = 4, kHardwood = 5, kTulip = 6 };
inline constexpr int kChestnut = kBur;
inline constexpr int kKindCount = 7;
inline constexpr int kClassCount = 6;   // the vegetation map's oak[] and OakClasses
inline int classOf(int kind) { return kind == kTulip ? kHardwood : kind; }
inline const char *kindName(int k) {
    switch (k) {
        case kWhite: return "white oak";
        case kBur: return "chestnut oak";
        case kRed: return "northern red oak";
        case kBlack: return "scarlet oak";
        case kHickory: return "pignut hickory";
        case kTulip: return "tulip poplar";
        default: return "red maple / blackgum / sourwood";
    }
}
inline int pgKindOf(int kind) { return kind == kTulip ? kPgTulip : kPgWhiteOak + std::clamp(kind, 0, int(kHardwood)); }

struct Spec {
    int kind;        // Kind
    float hM;        // height, metres
    float dbhCm;     // measured DBH of an open-grown veteran; 0 = the FVS height-diameter fit
    float cwf;       // crown width over the MEASURED width (FVS LS) -- 1 = the equation
    float asp;       // y width over x (a lean / one-sided crown / low limb is laid along x)
    int form;        // PgForm: kPgOpen stand oak, kPgHigh suppressed, kPgDome / kPgUmbrella /
                     // kPgFull open-grown, kPgSparse veteran, kPgColumn hickory, kPgSpire sapling
    uint32_t tr;     // pinegen's traits (kPgDeadLimb, kPgLowLimb are the oaks' own)
    const char *what;
};
struct Slot : Spec {
    float age;       // < 1 young (a fraction of the species' mature height); >= 1 adult: DBH over the fit
};

// Open-grown: the forms that grew with room all round.
inline bool openGrown(int form) { return form == kPgFull || form == kPgDome || form == kPgUmbrella; }

inline constexpr int kCount = 44;
inline constexpr int kYoung = 6;
inline constexpr std::array<Spec, kCount> kSpecs{{
    // -- the young ------------------------------------------------------------------
    {kBur, 6.0f, 0.0f, 1.1f, 0.9f, kPgSpire, kPgDense, "chestnut oak sapling on a dry ridge"},
    {kRed, 8.5f, 0.0f, 1.0f, 0.85f, kPgSpire, kPgLean, "red oak pole reaching for a gap"},
    {kHardwood, 7.0f, 0.0f, 1.0f, 0.9f, kPgSpire, 0, "red maple sapling, the understory's commonest tree"},
    {kTulip, 11.0f, 0.0f, 0.9f, 0.9f, kPgColumn, 0, "tulip poplar pole racing up a gap"},
    {kHickory, 7.5f, 0.0f, 0.9f, 0.9f, kPgColumn, kPgThin, "hickory pole in the shade"},
    {kBlack, 6.5f, 0.0f, 1.1f, 0.9f, kPgSpire, kPgTwist, "crooked scarlet oak sapling"},
    // -- white oak: 6..11 -------------------------------------------------------------
    {kWhite, 27.0f, 0.0f, 1.0f, 0.95f, kPgOpen, 0, "stand white oak, clear bole, round crown"},
    {kWhite, 30.0f, 0.0f, 0.85f, 0.9f, kPgHigh, 0, "tall white oak, crown high in the canopy"},
    {kWhite, 28.0f, 0.0f, 1.05f, 0.85f, kPgOpen, kPgFork, "forked white oak"},
    {kWhite, 25.0f, 0.0f, 1.0f, 0.9f, kPgOpen, kPgDeadLimb, "white oak with a dead scaffold limb"},
    {kWhite, 32.0f, 100.0f, 1.0f, 0.9f, kPgSparse, kPgSnags, "old-growth white oak, dead limbs through the crown"},
    {kWhite, 23.0f, 0.0f, 1.0f, 0.75f, kPgOpen, kPgLean | kPgOneSide, "white oak leaning off a steep slope"},
    // -- chestnut oak: 12..18 ---------------------------------------------------------
    {kBur, 23.0f, 0.0f, 1.0f, 0.9f, kPgOpen, 0, "chestnut oak on a dry ridge, irregular crown"},
    {kBur, 21.0f, 0.0f, 1.2f, 0.85f, kPgOpen, kPgTwin, "twin chestnut oak from an old stump"},
    {kBur, 24.0f, 0.0f, 1.3f, 0.9f, kPgOpen, kPgMulti, "three-stem chestnut oak sprout clump"},
    {kBur, 18.0f, 0.0f, 1.1f, 0.85f, kPgOpen, kPgTwist | kPgGappy, "gnarled chestnut oak on a rock outcrop"},
    {kBur, 27.0f, 0.0f, 0.85f, 0.9f, kPgHigh, 0, "tall chestnut oak, clean bole"},
    {kBur, 22.0f, 0.0f, 1.0f, 0.75f, kPgOpen, kPgLean | kPgOneSide, "chestnut oak leaning over the slope"},
    {kBur, 25.0f, 0.0f, 1.0f, 0.9f, kPgSparse, kPgDeadLimb | kPgSnags, "old chestnut oak, dead limbs"},
    // -- northern red oak: 19..25 -----------------------------------------------------
    {kRed, 30.0f, 0.0f, 1.0f, 0.95f, kPgOpen, 0, "straight northern red oak"},
    {kRed, 33.0f, 0.0f, 0.85f, 0.9f, kPgHigh, 0, "tall clean-boled red oak"},
    {kRed, 28.0f, 0.0f, 1.1f, 0.85f, kPgOpen, kPgFork | kPgDense, "forked red oak, dense crown"},
    {kRed, 36.0f, 115.0f, 1.0f, 0.9f, kPgSparse, kPgDeadLimb | kPgSnags, "old-growth red oak, a metre through"},
    {kRed, 26.0f, 0.0f, 1.1f, 0.75f, kPgOpen, kPgOneSide, "red oak at a gap"},
    {kRed, 24.0f, 0.0f, 1.0f, 0.9f, kPgOpen, kPgBroken, "storm-broken red oak, new leaders"},
    {kRed, 29.0f, 0.0f, 1.2f, 0.9f, kPgOpen, kPgTwin, "twin red oak"},
    // -- scarlet oak (black oak's bark and leaves): 26..30 -----------------------------
    {kBlack, 24.0f, 0.0f, 1.0f, 0.9f, kPgOpen, 0, "scarlet oak, open irregular crown"},
    {kBlack, 22.0f, 0.0f, 0.9f, 0.85f, kPgOpen, kPgThin | kPgGappy, "thin-crowned scarlet oak on a dry slope"},
    {kBlack, 26.0f, 0.0f, 1.2f, 0.85f, kPgOpen, kPgTwin, "twin scarlet oak"},
    {kBlack, 21.0f, 0.0f, 1.0f, 0.9f, kPgOpen, kPgSpike, "scarlet oak, dead top"},
    {kBlack, 23.0f, 0.0f, 1.0f, 0.75f, kPgOpen, kPgLean, "leaning scarlet oak"},
    // -- hickory: 31..34 ----------------------------------------------------------------
    {kHickory, 27.0f, 0.0f, 1.0f, 0.95f, kPgColumn, 0, "pignut hickory, tall and narrow"},
    {kHickory, 25.0f, 0.0f, 0.85f, 0.9f, kPgHigh, 0, "stand hickory, crown high"},
    {kHickory, 23.0f, 0.0f, 1.1f, 0.85f, kPgColumn, kPgFork, "forked mockernut hickory"},
    {kHickory, 29.0f, 0.0f, 1.0f, 0.9f, kPgColumn, kPgSnags, "tall hickory, dead lower limbs"},
    // -- tulip poplar: 35..39 -----------------------------------------------------------
    {kTulip, 38.0f, 0.0f, 0.9f, 0.9f, kPgHigh, 0, "tulip poplar, clean bole half its height"},
    {kTulip, 42.0f, 0.0f, 0.85f, 0.9f, kPgHigh, kPgSnags, "tall cove tulip poplar"},
    {kTulip, 45.0f, 0.0f, 0.8f, 0.9f, kPgColumn, 0, "column of a tulip poplar in a cove"},
    {kTulip, 34.0f, 0.0f, 1.0f, 0.9f, kPgOpen, kPgDense, "tulip poplar, full bright crown"},
    {kTulip, 48.0f, 150.0f, 0.9f, 0.9f, kPgSparse, kPgDeadLimb, "old-growth tulip poplar, the cove giant"},
    // -- red maple, blackgum, sourwood: 40..43 --------------------------------------------
    {kHardwood, 21.0f, 0.0f, 1.0f, 0.9f, kPgOpen, 0, "red maple, round mid-canopy crown"},
    {kHardwood, 19.0f, 0.0f, 1.2f, 0.85f, kPgOpen, kPgTwin, "red maple, twin stems from a sprout"},
    {kHardwood, 23.0f, 0.0f, 0.9f, 0.9f, kPgColumn, kPgLean, "blackgum, a narrow crown leaning to the light"},
    {kHardwood, 15.0f, 0.0f, 1.0f, 0.8f, kPgOpen, kPgThin | kPgLean, "sourwood bent under the canopy"},
}};

// The trunk: the measured DBH for a veteran; for the rest the FVS fit, x 1.2
// for an adult -- the fit is the mean of every FIA tree of that height,
// suppressed ones included, and the wood's mature canopy trees are the
// dominants and codominants, stouter for their height (and wider-crowned:
// the crown width follows the DBH).
inline constexpr float kDominant = 1.2f;
inline float dbhM(const Spec &s) {
    if (s.dbhCm > 0.0f) return s.dbhCm * 0.01f;
    const float fit = pgDbhM(pgKindOf(s.kind), s.hM);
    return s.hM >= 14.0f ? fit * kDominant : fit;
}

inline std::array<Slot, kCount> makeSlots() {
    std::array<Slot, kCount> out{};
    for (int i = 0; i < kCount; ++i) {
        const Spec &s = kSpecs[size_t(i)];
        const int k = pgKindOf(s.kind);
        Slot &o = out[size_t(i)];
        static_cast<Spec &>(o) = s;
        o.age = i < kYoung ? std::clamp(s.hM / pgMatureM(k), 0.1f, 0.9f)
                           : std::clamp(dbhM(s) / pgDbhM(k, s.hM), 1.0f, 3.5f);
    }
    return out;
}
inline const std::array<Slot, kCount> kSlots = makeSlots();

// THE SLOT pgTree GROWS IN: its box is the measured crown width for the
// tree's DBH (open-grown or stand, FVS LS) x the archetype's factor, with room
// for a lean; the height to the voxel. A sapling's crown is the stand
// equation's at its own small DBH.
inline float crownWidthM(int i) {
    const Slot &s = kSlots[size_t(i)];
    return s.cwf * pgOakCrownWidthM(pgKindOf(s.kind), dbhM(s), openGrown(s.form)) *
           ((s.tr & kPgLean) ? 1.25f : 1.0f);
}
// GROWN AT TWICE THE MEASURED SIZE (user 2026-09-27: "double the height of
// the oak and birch trees"): height and crown box both, so every proportion
// holds; pgTreeFrom takes the DBH from the measured height and doubles it too.
// The scatter still matches a lidar tree to a slot by the MEASURED height
// (kSlots, heightM) -- the wood keeps the measured stand's mix of sizes, every
// tree in it twice as big.
// REAL HEIGHTS for the Appalachian wood (user 2026-09-27, asked when the oak
// wood became the Smokies: "Real heights") -- the 2x of the savanna oaks would
// have stood tulip poplars 96 m tall. The birches' and pines' factors are theirs.
inline constexpr float kGrow = 1.0f;

inline PgSlotSpec pgSpecOf(int i) {
    const Slot &s = kSlots[size_t(i)];
    return PgSlotSpec{pgKindOf(s.kind), s.hM * kGrow, crownWidthM(i) / s.hM, s.asp, s.form, s.tr, s.what};
}
inline PgSlot pgSlotOf(int i) {
    const Slot &s = kSlots[size_t(i)];
    const PgSlotSpec sp = pgSpecOf(i);
    const int sz = int(sp.hM * 10.0f + 0.5f);
    const float w = std::max(15.0f, float(sz) * sp.wr);
    return PgSlot{int(w) | 1, std::max(15, int(w * sp.asp)) | 1, sz, sp.kind, s.age, kGrow};
}

// For the scatter: which slots are young, and each slot's species, so a
// measured tree takes the slot of its species nearest its height.
inline bool isYoung(int i) { return i < kYoung; }
inline int kindOf(int i) { return classOf(kSlots[size_t(i)].kind); }   // the scatter's class, 0..5
inline float heightM(int i) { return kSlots[size_t(i)].hM; }
// The adult slot of `kind` nearest `hM` (a young slot below the species'
// shortest adult if `allowYoung`); -1 if the kind has none.
inline int nearest(int kind, float hM, bool allowYoung = true) {
    int best = -1;
    float bd = 1e30f;
    for (int i = 0; i < kCount; ++i) {
        if (kSlots[size_t(i)].kind != kind || (!allowYoung && isYoung(i))) continue;
        const float d = std::fabs(kSlots[size_t(i)].hM - hM);
        if (d < bd) bd = d, best = i;
    }
    return best;
}

// One tree. `slot` indexes kSlots.
inline VoxModel growOak(uint32_t seed, int slot) {
    return pgTreeFrom(pgHash(seed ^ uint32_t(slot + 1) * 0x85EBCA6Bu), pgSpecOf(slot), pgSlotOf(slot), slot < kYoung);
}

// All forty-four, in slot order, on every hardware thread (each tree its own
// seed and grid, so the set is as deterministic as single-threaded).
inline std::vector<VoxModel> generateOakSet(uint32_t seed) {
    std::vector<VoxModel> out(static_cast<size_t>(kCount));
    std::atomic<int> next{0};
    auto work = [&] {
        for (int i = next++; i < kCount; i = next++) out[size_t(i)] = growOak(seed, i);
    };
    const unsigned nt = std::max(1u, std::min(16u, std::thread::hardware_concurrency()));
    std::vector<std::thread> pool;
    for (unsigned t = 1; t < nt; ++t) pool.emplace_back(work);
    work();
    for (std::thread &t : pool) t.join();
    return out;
}

// The engine contract is pinegen's own (pineGenSelfCheck): one component from
// z=0, bark-only centred z=0, odd widths, every colour clearly bark or
// clearly leaf, <= 12 colours.
inline bool oakGenSelfCheck(const VoxModel &m, std::string *why) { return pineGenSelfCheck(m, why); }

}  // namespace oakgen
}  // namespace v2
