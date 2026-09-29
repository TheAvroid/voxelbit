// ---------------------------------------------------------------------------
// camelgen.h -- THE DESERT'S CAMEL, GROWN FROM CODE AND WALKING.
//
// (user 2026-09-28: "procedurally generate me a camel in the desert, make sure
//  its the right height. and I can /tp to it. make it animated of course.
//  state of the art quality.")
//
// A DROMEDARY, measured (adult, the references agree within a few cm):
//   shoulder 1.85 m   hump top 2.15-2.2 m   head carried ~2.3 m
//   nose to tail ~3.2 m   belly ~1.1 m off the ground   barrel ~0.7 m wide
// At 10 cm a voxel that is a 26 x 34 x 11 grid -- tall enough that the parts
// can be MODELLED rather than stacked, so the body is a signed-distance field:
// barrel, chest, rump, hump, neck, head, ears and the legs' bones, each an
// ellipsoid or a tapered capsule, joined with a SMOOTH MINIMUM so a shoulder
// flows into its neck and a thigh into its flank instead of meeting it as two
// shapes. Each voxel takes the colour of the part that owns it, shaded:
//   * a warm sand coat, darker and ruddier along the back and hump, paler on
//     the belly and inner legs, a fine two-tone fur dither over all of it
//   * the calloused KNEES and the chest pad darker, the broad FOOT PADS dark
//   * a darker muzzle, the eye a dark voxel set in the head, the tail's tuft
//
// THE WALK IS A PACE -- a camel moves BOTH LEGS OF ONE SIDE TOGETHER, which is
// the thing that makes it read as a camel at a glance. Sixteen frames, one
// stride, the left pair half a cycle from the right:
//   * a foot PLANTS and slides back under the body for half the cycle (stance),
//     then LIFTS and swings forward (swing) -- so it grips the ground rather
//     than skating: 0.4 m of stance travel per half cycle is 1.2 m/s at the
//     marcher table's 12 fps, the dromedary's walk
//   * each leg is TWO BONES solved by IK to that foot: the front joint (the
//     carpus, the "knee") points FORWARD, the hind hock points BACK
//   * the body sways to the side of the planted pair and bobs twice a stride;
//     the long neck pumps the head forward and down with each step; the tail
//     swings
//
// Nose at y = 0 (every marcher's art faces that way), z up, feet on z = 0.
// Loaded through Bunnies::loadStrip's generated-strip hook, dir "gen_camel".
// ---------------------------------------------------------------------------
#pragma once

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <string>

#include "voxel/vox.h"

namespace v2 {
namespace camelgen {

inline constexpr int kCamelFrames = 16;

struct CV {
    float x, y, z;
};
inline CV operator+(CV a, CV b) { return {a.x + b.x, a.y + b.y, a.z + b.z}; }
inline CV operator-(CV a, CV b) { return {a.x - b.x, a.y - b.y, a.z - b.z}; }
inline CV operator*(CV a, float s) { return {a.x * s, a.y * s, a.z * s}; }
inline float cdot(CV a, CV b) { return a.x * b.x + a.y * b.y + a.z * b.z; }
inline float clen(CV a) { return std::sqrt(cdot(a, a)); }

// -- the distance functions (metres) ------------------------------------------
inline float sdEllipsoid(CV p, CV c, CV r) {
    const CV q{(p.x - c.x) / r.x, (p.y - c.y) / r.y, (p.z - c.z) / r.z};
    const float k0 = clen(q);
    return (k0 - 1.0f) * std::min(r.x, std::min(r.y, r.z));
}
inline float sdCapsule(CV p, CV a, CV b, float ra, float rb) {
    const CV ab = b - a;
    const float t = std::clamp(cdot(p - a, ab) / std::max(1e-6f, cdot(ab, ab)), 0.0f, 1.0f);
    return clen(p - (a + ab * t)) - (ra + (rb - ra) * t);
}
inline float smin(float a, float b, float k) {
    const float h = std::clamp(0.5f + 0.5f * (b - a) / k, 0.0f, 1.0f);
    return b + (a - b) * h - k * h * (1.0f - h);
}
inline float chash(int x, int y, int z, uint32_t s) {
    uint32_t h = uint32_t(x) * 0x8DA6B343u ^ uint32_t(y) * 0xD8163841u ^ uint32_t(z) * 0xCB1AB31Fu ^ s;
    h ^= h >> 13, h *= 0x5bd1e995u, h ^= h >> 15;
    return float(h & 0xFFFFFF) / float(0x1000000);
}

// Two-bone IK: the joint between `hip` and `foot`, bones l1 and l2, bending
// toward `bend` (a unit vector in the leg's plane).
inline CV ik(CV hip, CV foot, float l1, float l2, CV bend) {
    const CV d = foot - hip;
    const float L = std::clamp(clen(d), 1e-3f, l1 + l2 - 1e-3f);
    const CV u = d * (1.0f / std::max(1e-3f, clen(d)));
    const float a = (l1 * l1 - l2 * l2 + L * L) / (2.0f * L);   // along the hip->foot line
    const float h = std::sqrt(std::max(0.0f, l1 * l1 - a * a));
    // the bend direction, made perpendicular to the leg line
    CV n = bend - u * cdot(bend, u);
    const float nl = clen(n);
    n = nl > 1e-4f ? n * (1.0f / nl) : CV{0.0f, -1.0f, 0.0f};
    return hip + u * a + n * h;
}

// The parts, for colour.
enum Part : int { kBody, kHump, kNeck, kHead, kMuzzle, kEar, kUpperLeg, kLowerLeg, kKnee, kFoot, kTail, kTuft, kPad };

// -- TWICE THE SIZE (user 2026-09-28: "double the size of the camel") --------
// The body below is modelled in its own metres; the voxel is 0.1 m / this, so
// the camel is grown on a grid twice as fine and drawn at the world's 10 cm --
// twice as big, the same shape, twice the detail. See mammalgen::sizeOf.
inline constexpr float kCamelSize = 2.0f;

inline VoxModel camelFrame(int f) {
    constexpr float V = 0.1f / kCamelSize;   // metres per voxel, in the camel's own metres
    constexpr int SX = int(13 * kCamelSize), SY = int(35 * kCamelSize), SZ = int(26 * kCamelSize);
    const float cx = float(SX) * 0.5f * V;   // the body's midline, in metres
    const float ph = 6.2831853f * float(f) / float(kCamelFrames);

    // -- THE BODY'S MOTION over the stride ---------------------------------
    const float bob = 0.03f * std::cos(2.0f * ph);          // up at each mid-stance
    const float sway = 0.025f * std::sin(ph);               // toward the planted side
    const float headPump = std::sin(2.0f * ph);             // the neck works with each step

    auto B = [&](float x, float y, float z) { return CV{cx + x + sway, y, z + bob}; };

    // -- THE LEGS: a pace, left pair at phase 0, right pair at pi ----------
    struct Leg {
        CV hip, knee, foot;
        float l1, l2;
    };
    auto footAt = [&](float y0, float side, float lph) {
        const float A = 0.20f;   // half the stance travel: 0.4 m a half cycle
        float fy, lift;
        const float p = std::fmod(lph + 6.2831853f, 6.2831853f);
        if (p < 3.14159265f) {   // stance: planted, sliding back under the body
            const float t = p / 3.14159265f;
            fy = y0 - A + 2.0f * A * t;
            lift = 0.0f;
        } else {                 // swing: lifted and carried forward
            const float t = (p - 3.14159265f) / 3.14159265f;
            const float e = t * t * (3.0f - 2.0f * t);
            fy = y0 + A - 2.0f * A * e;
            lift = std::sin(t * 3.14159265f) * 0.16f;
        }
        return CV{cx + side * 0.19f, fy, 0.07f + lift};
    };
    Leg legs[4];
    const float side[4] = {-1.0f, 1.0f, -1.0f, 1.0f};         // left, right
    const bool front[4] = {true, true, false, false};
    for (int k = 0; k < 4; ++k) {
        const float lph = ph + (side[k] > 0.0f ? 3.14159265f : 0.0f);
        Leg &L = legs[k];
        if (front[k]) {
            L.hip = B(side[k] * 0.17f, 1.12f, 1.38f);
            L.foot = footAt(1.10f, side[k], lph);
            L.l1 = 0.72f, L.l2 = 0.62f;
            L.knee = ik(L.hip, L.foot, L.l1, L.l2, CV{0.0f, -1.0f, 0.0f});   // the carpus points forward
        } else {
            L.hip = B(side[k] * 0.17f, 2.30f, 1.42f);
            L.foot = footAt(2.34f, side[k], lph);
            L.l1 = 0.74f, L.l2 = 0.66f;
            L.knee = ik(L.hip, L.foot, L.l1, L.l2, CV{0.0f, 1.0f, 0.0f});    // the hock points back
        }
    }

    // -- THE NECK AND HEAD: a U, the head carried high, pumping with the step
    const CV withers = B(0.0f, 1.10f, 1.72f);
    const CV throat = B(0.0f, 0.62f + 0.03f * headPump, 1.34f - 0.02f * headPump);
    const CV poll = B(0.0f, 0.36f + 0.04f * headPump, 2.18f - 0.03f * headPump);   // head carried over the hump
    const CV headC = poll + CV{0.0f, -0.12f, 0.02f};
    const CV snout = headC + CV{0.0f, -0.26f, -0.07f};

    // -- EVALUATE: the smooth union, and who owns each voxel ---------------
    VoxModel m;
    m.sx = SX, m.sy = SY, m.sz = SZ;
    m.m.assign(size_t(SX) * SY * SZ, 0);
    int np = 0;
    auto add = [&](int r, int g, int b) {
        m.pal[size_t(np)] = {uint8_t(r), uint8_t(g), uint8_t(b), 255};
        return uint8_t(++np);
    };
    // the coat, in three tones each (a fur dither), light to dark
    const uint8_t coat[3] = {add(206, 168, 118), add(192, 152, 104), add(178, 138, 92)};
    const uint8_t back[3] = {add(176, 132, 86), add(162, 120, 78), add(148, 108, 70)};
    const uint8_t belly[2] = {add(222, 190, 144), add(210, 176, 130)};
    const uint8_t callus = add(118, 92, 66), pad = add(84, 68, 54), muzzle = add(150, 114, 80);
    const uint8_t eye = add(28, 22, 18), tuft = add(112, 82, 56), inner = add(168, 128, 96);

    auto neckD = [&](CV p) {   // a quadratic curve withers -> throat -> poll, tapering
        float best = 1e9f;
        CV prev = withers;
        for (int i = 1; i <= 10; ++i) {
            const float t = float(i) / 10.0f;
            const CV c = withers * ((1 - t) * (1 - t)) + throat * (2 * (1 - t) * t) + poll * (t * t);
            const float t0 = float(i - 1) / 10.0f;
            best = std::min(best, sdCapsule(p, prev, c, 0.23f - 0.10f * t0, 0.23f - 0.10f * t));
            prev = c;
        }
        return best;
    };

    for (int z = 0; z < SZ; ++z)
        for (int y = 0; y < SY; ++y)
            for (int x = 0; x < SX; ++x) {
                const CV p{(float(x) + 0.5f) * V, (float(y) + 0.5f) * V, (float(z) + 0.5f) * V};
                // the trunk: chest, barrel, rump -- one smooth mass
                float dB = sdEllipsoid(p, B(0.0f, 1.25f, 1.46f), {0.33f, 0.40f, 0.40f});
                dB = smin(dB, sdEllipsoid(p, B(0.0f, 1.78f, 1.44f), {0.35f, 0.62f, 0.35f}), 0.14f);
                dB = smin(dB, sdEllipsoid(p, B(0.0f, 2.32f, 1.50f), {0.31f, 0.36f, 0.35f}), 0.14f);
                const float dHump = sdEllipsoid(p, B(0.0f, 1.80f, 1.86f), {0.26f, 0.42f, 0.32f});
                const float dNeck = neckD(p);
                const float dHead = smin(sdEllipsoid(p, headC, {0.13f, 0.21f, 0.14f}),
                                         sdCapsule(p, headC, snout, 0.115f, 0.09f), 0.06f);
                const float dEar = std::min(sdCapsule(p, headC + CV{-0.07f, 0.10f, 0.10f}, headC + CV{-0.09f, 0.13f, 0.18f}, 0.03f, 0.02f),
                                            sdCapsule(p, headC + CV{0.07f, 0.10f, 0.10f}, headC + CV{0.09f, 0.13f, 0.18f}, 0.03f, 0.02f));
                // the legs: thigh bulk into the body, two bones, a knot at the joint, a pad
                float dUp = 1e9f, dLo = 1e9f, dKnee = 1e9f, dFoot = 1e9f;
                for (const Leg &L : legs) {
                    dUp = std::min(dUp, sdCapsule(p, L.hip, L.knee, 0.13f, 0.065f));
                    dLo = std::min(dLo, sdCapsule(p, L.knee, L.foot, 0.055f, 0.05f));
                    dKnee = std::min(dKnee, clen(p - L.knee) - 0.075f);
                    dFoot = std::min(dFoot, sdEllipsoid(p, L.foot + CV{0.0f, -0.03f, -0.02f}, {0.10f, 0.12f, 0.06f}));
                }
                // the tail: hangs from the rump, swinging, with a dark tuft
                const CV tail0 = B(0.0f, 2.62f, 1.62f), tail1 = B(0.06f * std::sin(ph), 2.72f, 1.05f);
                const float dTail = sdCapsule(p, tail0, tail1, 0.04f, 0.03f);
                const float dTuft = sdEllipsoid(p, tail1 + CV{0.0f, 0.0f, -0.06f}, {0.05f, 0.05f, 0.09f});

                // the union, smooth where flesh meets flesh
                float d = smin(dB, dHump, 0.16f);
                d = smin(d, dNeck, 0.12f);
                d = smin(d, dHead, 0.05f);
                d = std::min(d, dEar);
                d = smin(d, dUp, 0.10f);
                d = smin(d, dLo, 0.03f);
                d = std::min(d, std::min(dKnee, dFoot));
                d = smin(d, dTail, 0.03f);
                d = std::min(d, dTuft);
                if (d > 0.0f) continue;

                // WHO OWNS IT: the nearest part's surface
                const float own[] = {dB, dHump, dNeck, dHead, 1e9f, dEar, dUp, dLo, dKnee, dFoot, dTail, dTuft};
                int part = 0;
                for (int k = 1; k < 12; ++k)
                    if (own[k] < own[part]) part = k;
                const float h = chash(x, y, z, 0xCA3Eu);
                const int tone = h < 0.45f ? 0 : (h < 0.8f ? 1 : 2);
                uint8_t c = coat[tone];
                const float zr = p.z / 2.3f;
                switch (part) {
                    case kHump: c = back[tone]; break;
                    case kBody:
                        if (p.z > 1.62f + bob) c = back[tone];                          // the saddle of the back
                        else if (p.z < 1.18f + bob) c = belly[h < 0.6f ? 0 : 1];       // the paler belly
                        if (p.z < 1.12f + bob && std::fabs(p.y - 1.30f) < 0.12f) c = callus;   // the chest pad
                        break;
                    case kNeck: c = zr > 0.72f ? coat[tone] : (tone == 2 ? coat[1] : coat[tone]); break;
                    case kHead: {
                        const float fwd = cdot(p - headC, snout - headC) / std::max(1e-3f, cdot(snout - headC, snout - headC));
                        c = fwd > 0.75f ? muzzle : coat[tone];
                        // THE EYE: a dark voxel either side, set back on the head
                        const CV e0 = headC + CV{-0.10f, -0.04f, 0.05f}, e1 = headC + CV{0.10f, -0.04f, 0.05f};
                        if (clen(p - e0) < 0.055f || clen(p - e1) < 0.055f) c = eye;
                        break;
                    }
                    case kEar: c = inner; break;
                    case kUpperLeg: c = p.z > 1.0f ? coat[tone] : belly[h < 0.5f ? 0 : 1]; break;
                    case kLowerLeg: c = belly[h < 0.5f ? 0 : 1]; break;
                    case kKnee: c = callus; break;
                    case kFoot: c = pad; break;
                    case kTail: c = back[tone]; break;
                    case kTuft: c = tuft; break;
                    default: break;
                }
                m.m[size_t(x) + size_t(y) * SX + size_t(z) * SX * SY] = c;
            }
    return m;
}

// The hook Bunnies::loadStrip asks: true, with `out` filled, for dir "gen_camel".
inline bool camelFrameFor(const std::string &dir, int f, VoxModel *out) {
    const size_t cut = dir.find_last_of("/\\");
    const std::string leaf = cut == std::string::npos ? dir : dir.substr(cut + 1);
    if (leaf != "gen_camel") return false;
    *out = camelFrame(f);
    return true;
}

}  // namespace camelgen
}  // namespace v2
