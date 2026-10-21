// ===========================================================================
// ai/lifeclock.h -- WHEN THINGS ARE AWAKE
// ===========================================================================
//
// (user 2026-09-30: "how can I make my environments more lively with life?"
//  -> "implement all bullet point 1-6"; this is point 3, "a daily schedule".)
//
// One hour of the day for the whole world (gDayHour, set each frame from the
// day clock in app_frame.inl) and a handful of activity curves, 0..1, that the
// life reads it through. An animal's activity scales how often it stops to
// rest and how long it stands there: a deer walks at dawn and dusk and beds
// down at midday, an alligator basks through the hot hours, a skunk works the
// night. The curves are smooth, so nothing switches on at an hour.
// ---------------------------------------------------------------------------
#pragma once

#include <cmath>

namespace v2 {

inline float gDayHour = 12.0f;   // 0..24, the world's hour -- see the note above

namespace lifeclock {

// a smooth bump centred on `at` hours, `width` hours wide at half height, wrapping midnight
inline float bump(float h, float at, float width) {
    float d = std::fabs(h - at);
    if (d > 12.0f) d = 24.0f - d;
    const float x = d / width;
    return std::exp(-0.693f * x * x * 4.0f);
}
// awake in daylight, drowsy in the dark
inline float diurnal(float h) { return 0.25f + 0.75f * std::fmax(bump(h, 12.5f, 11.0f) - 0.1f, 0.0f) / 0.9f; }
// the reverse
inline float nocturnal(float h) { return 1.15f - diurnal(h); }
// dawn and dusk -- deer, moose, the fox
inline float crepuscular(float h) { return 0.3f + 0.7f * std::fmax(bump(h, 6.5f, 3.0f), bump(h, 19.0f, 3.0f)); }
// the dawn chorus: the birds' loudest hour, a fair day, a quiet night
inline float chorus(float h) { return std::fmax(0.08f, std::fmax(1.0f * bump(h, 6.0f, 3.0f), 0.55f * bump(h, 13.0f, 12.0f))); }
// how much of the night it is, 0 day .. 1 deep night
inline float night(float h) { return std::fmin(1.0f, std::fmax(0.0f, 1.0f - diurnal(h)) / 0.75f); }
// ...AND STRICTLY AFTER DARK (user 2026-10-21: "only have the owl sounds play at night, not during day"): night() above is
// soft -- 0.35 still at 08:30, 0 only near noon -- so an owl hooted through the morning. dark() is 0 from 06:00 to 19:30,
// 1 from 20:30 to 05:00, eased across the hour of dusk and of dawn between
inline float dark(float h) {
    h = std::fmod(std::fmod(h, 24.0f) + 24.0f, 24.0f);
    if (h >= 20.5f || h < 5.0f) return 1.0f;
    if (h >= 19.5f) return h - 19.5f;    // dusk, 19:30 -> 20:30
    if (h < 6.0f) return 6.0f - h;       // dawn, 05:00 -> 06:00
    return 0.0f;
}

}  // namespace lifeclock
}  // namespace v2
