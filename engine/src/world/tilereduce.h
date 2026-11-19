// ---------------------------------------------------------------------------
// tilereduce.h -- ONE SAMPLE FROM FOUR, for the ground's pyramid (DemTiles::bake and tools/vbtiles.cpp: the same rule).
//
// (user 2026-11-17, Diablo Dam: "the river is still artifacting. it displays a flat png over it again and again.
//  investigate deeper and fix it" -> "it happens right at the dam")
//
// A coarser level's sample was the plain AVERAGE of its four heights and the cover of its top-left one. Beside a dam --
// a lake at 367 m, the gorge under it at 269 m -- that made "water" samples at every height between the two (the lake's
// cover, the average of lake and dam face), a different set at each level; the far clip levels drew each as a flat sheet
// of water hanging in the air in front of the dam, and the sheets changed as the levels re-centred. A narrow river in a
// gorge the same: its water's cover with the canyon walls' heights averaged in.
//
// Now WATER AND LAND ARE NOT MIXED:
//   * the sample is WATER when three or more of its four are (a strict majority: a river thinner than the sample goes
//     to land at that level rather than widening into a band or breaking into dashes), and its height is the mean of its
//     WATER samples only -- a lake keeps its exact level to its last sample at the dam; if those stand at two levels
//     (over kSplit apart: a lake and the river below it in one sample), the group with MORE samples, the LOWER on a tie
//     (user 2026-11-18, a flat sheet of ground over Gorge Lake at Diablo Lake's height beside the dam: "theres also still
//     the flat png bug at the dam. fix it" -- the higher group won even when it was ONE of the four, so the reservoir's
//     level crept over the lake below one sample further at every coarser level: hundreds of metres of Gorge Lake (and its
//     shore, read from the cover at those points) drawn as a sheet 100 m in the air. A majority cannot creep, and a tie
//     going down sinks an edge of the upper lake at the dam rather than floating the lower one);
//   * otherwise it is LAND: the mean of its land samples, the cover of the first of them.
// Heights in the tiles' units (10 cm). Header-only.
// ---------------------------------------------------------------------------
#pragma once

#include <cstdint>

namespace v2 {

inline bool tileCoverWater(uint8_t c) { return (c >> 4) == 5; }

inline void tileReduce4(const float h[4], const uint8_t c[4], float *oh, uint8_t *oc) {
    constexpr float kSplit = 20.0f;   // 2 m
    int nw = 0;
    for (int q = 0; q < 4; ++q) nw += tileCoverWater(c[q]) ? 1 : 0;
    const bool water = nw >= 3;
    if (nw == 0 || nw == 4 || water) {
        // (all of a kind, or water by majority)
        float lo = 1e30f, hi = -1e30f;
        for (int q = 0; q < 4; ++q)
            if (tileCoverWater(c[q]) == water) lo = h[q] < lo ? h[q] : lo, hi = h[q] > hi ? h[q] : hi;
        const bool split = water && hi - lo > kSplit;
        // (on a split: the side with more samples -- the lower on a tie)
        bool keepHigh = false;
        if (split) {
            int nh = 0, nl = 0;
            for (int q = 0; q < 4; ++q)
                if (tileCoverWater(c[q])) (h[q] >= 0.5f * (lo + hi) ? nh : nl) += 1;
            keepHigh = nh > nl;
        }
        float sum = 0.0f;
        int n = 0;
        bool picked = false;
        for (int q = 0; q < 4; ++q) {
            if (tileCoverWater(c[q]) != water) continue;
            if (split && ((h[q] >= 0.5f * (lo + hi)) != keepHigh)) continue;
            sum += h[q], ++n;
            if (!picked) *oc = c[q], picked = true;
        }
        *oh = sum / float(n);
        return;
    }
    // land, with one or two water samples among the four: theirs are left out
    float sum = 0.0f;
    int n = 0;
    bool picked = false;
    for (int q = 0; q < 4; ++q) {
        if (tileCoverWater(c[q])) continue;
        sum += h[q], ++n;
        if (!picked) *oc = c[q], picked = true;
    }
    *oh = sum / float(n);
}

}  // namespace v2
