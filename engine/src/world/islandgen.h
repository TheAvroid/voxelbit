#pragma once
// ---------------------------------------------------------------------------
// islandgen.h -- THE TROPICS' BROADLEAF TREES, GROWN BY pgTree.
//
// (user 2026-10-01, at Kualoa, windward Oahu: "I want the highest quality
// procedurally generated assets in hawaii".) The palms and hala are palmgen.h's.
// These are the other trees the lidar finds -- in the valleys, on the Ko'olau's
// slopes, behind the beach -- on pinegen's oak crown, every difference a branch
// on the kind (CTAHR / Bishop Museum / NTBG notes):
//   * KUKUI (Aleurites moluccanus) -- the candlenut, Hawaii's state tree: 10-20 m,
//     PALE silvery-green crowns that streak every gulch of the Ko'olau.
//   * HAU (Hibiscus tiliaceus) -- the stream banks and the shore: 4-10 m, low,
//     sprawling and tangled, big dark glossy heart leaves.
//   * MONKEYPOD (Samanea saman) -- the ranch's pastures and the parks: 15-25 m,
//     a vast flat-topped umbrella twice as wide as it is tall.
//   * IRONWOOD (Casuarina equisetifolia) -- the shore's windbreaks: 15-30 m,
//     open, weeping grey-green "needles".
//   * 'OHI'A LEHUA (Metrosideros polymorpha) -- the native forest of the upper
//     slopes: 5-20 m, gnarled, small grey-green leaves.
// pinegen kinds 16..20.
// ---------------------------------------------------------------------------
#include <algorithm>
#include <array>
#include <cmath>
#include <string>
#include <vector>

#include "world/pinegen.h"

namespace v2 {
namespace islandgen {
using namespace ::v2::pinegen;

enum Kind : int { kKukui = 0, kHau, kMonkeypod, kIronwood, kOhia, kKindCount };
inline int pgKindOf(int k) { return kPgKukui + std::clamp(k, 0, int(kKindCount) - 1); }
inline const char *kindName(int k) { return pgKindName(pgKindOf(k)); }

struct Spec {
    int kind;
    float hM;
    float wr, asp;   // crown box width over height, y over x
    int form;
    uint32_t tr;
    const char *what;
};

inline constexpr std::array<Spec, 28> kSpecs{{
    // -- kukui: 0..6 ---------------------------------------------------------------------
    {kKukui, 5.0f, 0.9f, 0.9f, kPgOpen, kPgDense, "young kukui in a gulch"},
    {kKukui, 8.0f, 1.0f, 0.85f, kPgDome, 0, "kukui, a pale rounded crown"},
    {kKukui, 11.0f, 1.0f, 0.9f, kPgOpen, kPgFork, "forked kukui"},
    {kKukui, 13.5f, 1.05f, 0.85f, kPgUmbrella, kPgLean, "kukui leaning out over the stream"},
    {kKukui, 16.0f, 0.95f, 0.9f, kPgOpen, kPgDense, "tall kukui, a full silver crown"},
    {kKukui, 18.5f, 0.9f, 0.9f, kPgSparse, kPgDeadLimb, "old kukui, a dead limb"},
    {kKukui, 21.0f, 0.85f, 0.85f, kPgOpen, kPgTwin, "twin kukui, the tallest in the valley"},
    // -- hau: 7..11 ------------------------------------------------------------------------
    {kHau, 2.5f, 1.4f, 0.8f, kPgFull, kPgMulti | kPgDense, "hau thicket, a mound of tangled stems"},
    {kHau, 4.0f, 1.4f, 0.75f, kPgDome, kPgMulti | kPgLean, "hau sprawling over the bank"},
    {kHau, 5.5f, 1.3f, 0.85f, kPgDome, kPgTwin | kPgTwist, "twisted twin hau"},
    {kHau, 7.0f, 1.25f, 0.9f, kPgUmbrella, kPgMulti | kPgDense, "old hau, a dark arbour"},
    {kHau, 9.0f, 1.2f, 0.85f, kPgOpen, kPgMulti | kPgLean, "big hau leaning over the shore"},
    // -- monkeypod: 12..16 -----------------------------------------------------------------
    {kMonkeypod, 7.0f, 1.4f, 0.9f, kPgDome, kPgDense, "young monkeypod, already spreading"},
    {kMonkeypod, 11.0f, 1.5f, 0.9f, kPgDome, kPgFork, "monkeypod in the pasture"},
    {kMonkeypod, 15.0f, 1.55f, 0.95f, kPgDome, kPgDense, "great monkeypod, an umbrella"},
    {kMonkeypod, 19.0f, 1.6f, 0.9f, kPgDome, kPgDeadLimb, "old monkeypod, massive limbs"},
    {kMonkeypod, 23.0f, 1.5f, 0.95f, kPgDome, kPgFork, "the ranch's giant monkeypod"},
    // -- ironwood: 17..22 ------------------------------------------------------------------
    {kIronwood, 6.0f, 0.6f, 0.9f, kPgOpen, kPgThin, "young ironwood"},
    {kIronwood, 10.0f, 0.55f, 0.9f, kPgOpen, kPgLean, "ironwood leaning from the trade wind"},
    {kIronwood, 14.0f, 0.55f, 0.85f, kPgSparse, kPgThin, "open ironwood, weeping"},
    {kIronwood, 18.0f, 0.5f, 0.9f, kPgOpen, kPgDense, "tall ironwood in the windbreak"},
    {kIronwood, 22.0f, 0.5f, 0.9f, kPgSparse, kPgSnags | kPgDeadLimb, "old ironwood, dead limbs"},
    {kIronwood, 26.0f, 0.45f, 0.9f, kPgOpen, kPgTwin, "the tallest ironwood on the point"},
    // -- 'ohi'a lehua: 23..27 --------------------------------------------------------------
    {kOhia, 3.5f, 1.0f, 0.8f, kPgDome, kPgTwist | kPgDense, "'ohi'a shrub on the ridge"},
    {kOhia, 6.0f, 0.95f, 0.85f, kPgOpen, kPgTwist | kPgLean, "gnarled 'ohi'a"},
    {kOhia, 9.0f, 0.9f, 0.8f, kPgOpen, kPgMulti | kPgTwist, "many-stemmed 'ohi'a"},
    {kOhia, 13.0f, 0.85f, 0.85f, kPgSparse, kPgTwist | kPgDeadLimb, "old 'ohi'a, twisted"},
    {kOhia, 17.0f, 0.8f, 0.9f, kPgOpen, kPgDense, "tall 'ohi'a in the cloud forest"},
}};
inline constexpr int kCount = int(kSpecs.size());

inline PgSlotSpec pgSpecOf(int i) {
    const Spec &s = kSpecs[size_t(i)];
    return PgSlotSpec{pgKindOf(s.kind), s.hM, s.wr, s.asp, s.form, s.tr, s.what};
}
inline PgSlot pgSlotOf(int i) {
    const Spec &s = kSpecs[size_t(i)];
    const int k = pgKindOf(s.kind);
    const float age = std::clamp(s.hM / pgMatureM(k), 1.0f, 1.8f);
    const int sz = int(s.hM * 10.0f + 0.5f);
    const float w = std::max(15.0f, float(sz) * s.wr);
    return PgSlot{int(w) | 1, std::max(15, int(w * s.asp)) | 1, sz, k, age, 1.0f};
}
inline int kindOf(int i) { return kSpecs[size_t(i)].kind; }
inline float heightM(int i) { return kSpecs[size_t(i)].hM; }

// The slot of `kind` nearest `hM`, jittered by `u` so close slots trade places.
inline int nearest(int kind, float hM, float u) {
    int best = -1;
    float bd = 1e30f;
    for (int i = 0; i < kCount; ++i) {
        if (kindOf(i) != kind) continue;
        const float d = std::fabs(heightM(i) - hM) * (1.0f + 0.3f * std::fabs(std::sin(float(i) * 12.9898f + u * 78.233f)));
        if (d < bd) bd = d, best = i;
    }
    return best;
}

inline VoxModel grow(uint32_t seed, int i) {
    return pgTreeFrom(pgHash(seed ^ uint32_t(i + 1) * 0x85EBCA6Bu), pgSpecOf(i), pgSlotOf(i), false);
}

}  // namespace islandgen
}  // namespace v2
