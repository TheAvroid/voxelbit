// ---------------------------------------------------------------------------
// mammalgen.h -- THE PINE WOOD'S DEER AND THE BLACK BEAR, GROWN FROM CODE,
// EACH WITH A REPERTOIRE RATHER THAN A WALK.
//
// (user 2026-09-28: "procedurally generate me a deer in the pine forest. also
//  procedurally generate me a bear in the pine forest. make sure the heights
//  are correct and that it is animated correctly. give it different animation
//  cycles like standing, walking, running, drinking water, eating grass, etc.
//  make the life dynamic." ... "put the bear inside the oak forest as well.")
//
// MEASURED (Wikipedia, fetched 2026-09-28):
//   MULE DEER (Odocoileus hemionus, the Sierra's deer): 0.80-1.06 m at the
//     shoulder, 1.2-2.1 m nose to tail. The buck here is 1.00 m at the
//     withers and 1.85 m long, head carried ~1.45 m, ears to ~1.55 m, the
//     antlers to ~1.95 m; the doe is the same animal at 0.90. What makes it a
//     MULE deer and not a whitetail: the huge mule ears, the white rump patch,
//     the short white rope tail with a BLACK TIP, the dark forehead over a pale
//     muzzle, and the buck's antlers FORKING TWICE (a fork on a fork) instead
//     of tines rising off one beam. And it flees by STOTTING -- all four feet
//     leave the ground together, a stiff-legged bounce -- which is the run.
//   AMERICAN BLACK BEAR (Ursus americanus): 0.63-1.04 m at the shoulder, 1.2-
//     1.9 m head and body. This one is 0.88 m at the shoulder and 1.65 m long,
//     ~1.9 m reared up. What makes it a black bear and not a grizzly: NO
//     shoulder hump (the rump is as high as the shoulders), a straight face
//     with a tan muzzle, tall ears. It is PLANTIGRADE behind -- the heel is on
//     the ground -- so the hind knee points forward and the foot is long.
//
// HOW IT IS MADE: the camel's method (ai/camelgen.h), generalised. A POSE is a
// body transform (pitch about a pivot, a translation), four foot targets, and a
// head placed relative to the neck with its own pitch and yaw. The pose is
// drawn as a signed-distance field -- chest, barrel, rump, thighs, neck, skull,
// snout, ears, legs as two-bone IK chains to their feet -- joined with a smooth
// minimum, then each voxel coloured by the part that owns it. Thin parts (the
// cannon bones, the tail, every antler tine) are also RASTERISED as lines, so a
// leg one voxel wide is never broken by where the grid happens to fall.
//
// THE CLIPS (MarchClip): walk, run, idle (stand and look about), graze (head
// down, cropping), drink (head down and forward, lapping), alert. For the deer
// the alert is the freeze -- head up, ears forward, a stamp of a forefoot -- and
// for the bear it is REARING UP onto its hind legs to look and smell. Every clip
// of one species is drawn in the SAME grid, so the anchor never jumps when the
// behaviour changes. Nose at y = 0 end, z up, feet on z = 0 -- every marcher's
// convention. Loaded through Bunnies::loadStrip's generated hook.
// ---------------------------------------------------------------------------
#pragma once

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <string>

#include "ai/camelgen.h"
#include "voxel/vox.h"

namespace v2 {

// The behaviours a generated marcher can be drawn doing. kClipWalk is the
// strip every marcher has (MarchSpec::frames); the rest exist only for a
// species that ships them -- see mammalgen::clipSpec.
enum MarchClip : int { kClipWalk = 0, kClipRun, kClipIdle, kClipGraze, kClipDrink, kClipAlert, kClipCount };

namespace mammalgen {

using camelgen::CV;
using camelgen::cdot;
using camelgen::chash;
using camelgen::clen;
using camelgen::ik;
using camelgen::sdCapsule;
using camelgen::sdEllipsoid;
using camelgen::smin;

enum Species : int { kDoe = 0, kBuck, kBear, kCub, kSpeciesCount };

// -- TWICE THE SIZE (user 2026-09-28: "make the bear 2x bigger. porportionally.
//    the current bear can serve as the baby." / "make the deer 2x larger") ---
//
// SIZE IS RESOLUTION HERE. Every body is modelled in its own metres, and the
// render's voxel is 0.1 m / size -- so a size-2 animal is the same shape grown
// on a grid twice as fine, which the world then draws at 10 cm a voxel: twice
// as big, exactly proportional, and with twice the detail rather than voxels
// twice as coarse. The cub is the old bear, at size 1.
inline float sizeOf(Species sp) { return sp == kCub ? 1.0f : 2.0f; }

// How long a clip is, how fast it plays, and where it loops back to. A clip
// that loops from 0 is a cycle; one that loops from later (the alert) plays
// its opening once and then holds by cycling its tail.
struct ClipSpec {
    int frames = 0;
    float fps = 0.0f;
    int loopFrom = 0;
    // A RISE / HOLD / DOWN clip (the baked bear's rear-up): the frame held
    // while it stands, and where the way back down begins. -1: not one.
    int hold = -1, down = -1;
};

inline ClipSpec clipSpecAtSize1(Species sp, int clip) {
    const bool bear = sp == kBear || sp == kCub;
    switch (clip) {
        case kClipWalk:  return bear ? ClipSpec{16, 14.0f, 0} : ClipSpec{16, 16.0f, 0};
        case kClipRun:   return bear ? ClipSpec{12, 30.0f, 0} : ClipSpec{12, 24.0f, 0};
        case kClipIdle:  return ClipSpec{16, 5.0f, 0};
        case kClipGraze: return bear ? ClipSpec{12, 6.0f, 0} : ClipSpec{12, 7.0f, 0};
        case kClipDrink: return ClipSpec{12, 7.0f, 0};
        case kClipAlert: return bear ? ClipSpec{12, 8.0f, 8} : ClipSpec{8, 10.0f, 4};
        default:         return ClipSpec{};
    }
}

inline ClipSpec clipSpec(Species sp, int clip) {
    ClipSpec c = clipSpecAtSize1(sp, clip);
    // A BIGGER ANIMAL STEPS SLOWER: at twice the size the same gait runs at
    // 1/sqrt(2) the rate (dynamic similarity -- the Froude number that makes an
    // elephant's walk and a dog's the same walk), and covers sqrt(2) the ground
    // per second. MarchSpec's speeds are set to match -- see the deer rows.
    c.fps /= std::sqrt(sizeOf(sp));
    return c;
}


inline constexpr float kPi = 3.14159265f;
inline float smooth01(float t) {
    t = std::clamp(t, 0.0f, 1.0f);
    return t * t * (3.0f - 2.0f * t);
}

// An ellipsoid along three orthonormal axes -- the ears, which lean.
inline float sdOriented(CV p, CV c, CV a, CV b, CV n, float ra, float rb, float rn) {
    const CV d = p - c;
    const CV q{cdot(d, a) / ra, cdot(d, b) / rb, cdot(d, n) / rn};
    return (clen(q) - 1.0f) * std::min(ra, std::min(rb, rn));
}

// One foot over a stride: STANCE first (planted, sliding back under the body
// by L over `duty` of the cycle), then SWING (lifted and carried forward). dy
// is along the body, +y toward the tail; the stance slide is what makes the
// foot grip the ground at the speed the marcher table moves the body.
inline void gaitFoot(float t, float duty, float L, float lift, float *dy, float *dz) {
    t -= std::floor(t);
    if (t < duty) {
        *dy = -0.5f * L + L * (t / duty);
        *dz = 0.0f;
    } else {
        const float u = (t - duty) / (1.0f - duty);
        *dy = 0.5f * L - L * smooth01(u);
        *dz = lift * std::sin(u * kPi);
    }
}

// -- A POSE ------------------------------------------------------------------
// Body-local coordinates are the species' standing reference: x across (0 on
// the midline), y along the body from the nose end, z up from the ground.
struct Pose {
    float pitch = 0.0f;      // the body, nose-up positive, about `pivot`
    CV pivot{0.0f, 1.0f, 0.6f};
    CV off{0.0f, 0.0f, 0.0f};   // after the pitch: bob, sway, the bound's heave
    CV foot[4];              // LF, RF, LH, RH -- grid metres, x on the midline
    float shift[4] = {0, 0, 0, 0};   // the shoulder/hip rides with its foot
    CV head{0.0f, 0.0f, 0.0f};  // the skull's centre, body-local
    float hPitch = 0.0f, hYaw = 0.0f;   // relative to the body
    float neckDrop = 0.0f;   // the neck's root lowers to graze
    float tail = 0.0f;       // 0 hanging .. 1 raised
    float earBack = 0.0f;    // 0 up and out .. 1 laid back
    float crouch = 0.0f;     // front paws dangling (the bear, reared) 0..1
};

// -- THE SPECIES' STANDING BODY ------------------------------------------------
struct Body {
    int SX, SY, SZ;
    float sc;                 // the doe is the buck at 0.9
    // body masses
    CV chest, chestR, barrel, barrelR, rump, rumpR;
    CV thigh, thighR;         // x is the side offset
    CV shoulder;              // top of the foreleg's bulk, x side offset
    // legs: top joint (x side offset), standing foot, bone lengths, radii
    CV topF, footF, topH, footH;
    float l1F, l2F, l1H, l2H;
    float rUpF, rLoF, rUpH, rLoH;
    float shiftF, shiftH;     // how far the top rides with the foot
    bool bearLegs;            // elbow back / knee forward, plantigrade
    // neck and head
    CV neckBase, head;
    float neckR0, neckR1;
    CV skullR;
    float snoutLen, snoutR0, snoutR1;
    CV tailBase;
    float tailLen;
};

inline Body bodyOf(Species sp) {
    Body b{};
    if (sp == kBear || sp == kCub) {
        b.SX = 11, b.SY = 19, b.SZ = 21;
        b.sc = 1.0f;
        b.chest = {0.0f, 0.66f, 0.60f}, b.chestR = {0.27f, 0.28f, 0.27f};
        b.barrel = {0.0f, 1.02f, 0.58f}, b.barrelR = {0.29f, 0.38f, 0.27f};
        b.rump = {0.0f, 1.40f, 0.62f}, b.rumpR = {0.26f, 0.25f, 0.27f};
        b.thigh = {0.15f, 1.40f, 0.50f}, b.thighR = {0.12f, 0.19f, 0.20f};
        b.shoulder = {0.16f, 0.64f, 0.70f};
        b.topF = {0.17f, 0.66f, 0.58f}, b.footF = {0.17f, 0.60f, 0.10f};
        b.topH = {0.17f, 1.42f, 0.56f}, b.footH = {0.17f, 1.47f, 0.08f};
        b.l1F = 0.26f, b.l2F = 0.30f, b.l1H = 0.27f, b.l2H = 0.29f;
        b.rUpF = 0.13f, b.rLoF = 0.10f, b.rUpH = 0.15f, b.rLoH = 0.10f;
        b.shiftF = 0.35f, b.shiftH = 0.30f;
        b.bearLegs = true;
        b.neckBase = {0.0f, 0.52f, 0.74f}, b.head = {0.0f, 0.30f, 0.66f};
        b.neckR0 = 0.20f, b.neckR1 = 0.15f;
        b.skullR = {0.13f, 0.14f, 0.12f};
        b.snoutLen = 0.22f, b.snoutR0 = 0.085f, b.snoutR1 = 0.06f;
        b.tailBase = {0.0f, 1.64f, 0.76f}, b.tailLen = 0.08f;
        return b;
    }
    b.SX = 11, b.SY = 20, b.SZ = 25;
    b.sc = sp == kDoe ? 0.9f : 1.0f;
    b.chest = {0.0f, 0.74f, 0.77f}, b.chestR = {0.17f, 0.25f, 0.23f};
    b.barrel = {0.0f, 1.06f, 0.79f}, b.barrelR = {0.19f, 0.40f, 0.21f};
    b.rump = {0.0f, 1.42f, 0.81f}, b.rumpR = {0.16f, 0.22f, 0.18f};
    b.thigh = {0.09f, 1.40f, 0.72f}, b.thighR = {0.08f, 0.16f, 0.18f};
    b.shoulder = {0.10f, 0.68f, 0.86f};
    b.topF = {0.10f, 0.70f, 0.56f}, b.footF = {0.10f, 0.68f, 0.04f};
    b.topH = {0.10f, 1.40f, 0.64f}, b.footH = {0.10f, 1.48f, 0.04f};
    b.l1F = 0.27f, b.l2F = 0.29f, b.l1H = 0.30f, b.l2H = 0.40f;
    b.rUpF = 0.075f, b.rLoF = 0.05f, b.rUpH = 0.085f, b.rLoH = 0.05f;
    b.shiftF = 0.45f, b.shiftH = 0.35f;
    b.bearLegs = false;
    b.neckBase = {0.0f, 0.58f, 0.92f}, b.head = {0.0f, 0.30f, 1.30f};
    b.neckR0 = 0.13f, b.neckR1 = 0.09f;
    b.skullR = {0.085f, 0.13f, 0.10f};
    b.snoutLen = 0.20f, b.snoutR0 = 0.07f, b.snoutR1 = 0.055f;
    b.tailBase = {0.0f, 1.62f, 0.92f}, b.tailLen = 0.20f;
    return b;
}

// The body's walking height scale about its middle: the doe is the buck at 0.9,
// shrunk toward the centre of the grid so both stand on the same anchor.
inline constexpr float kMidY = 0.95f;
inline CV scaled(const Body &b, CV p) { return {p.x * b.sc, kMidY + (p.y - kMidY) * b.sc, p.z * b.sc}; }

// ---------------------------------------------------------------------------
// THE POSES: one function per species, (clip, frame) -> Pose.
// ---------------------------------------------------------------------------
inline void standFeet(const Body &b, Pose *p) {
    p->foot[0] = {-b.footF.x, b.footF.y, b.footF.z};
    p->foot[1] = {b.footF.x, b.footF.y, b.footF.z};
    p->foot[2] = {-b.footH.x, b.footH.y, b.footH.z};
    p->foot[3] = {b.footH.x, b.footH.y, b.footH.z};
}

inline Pose deerPose(const Body &b, int clip, int f) {
    Pose p;
    p.pivot = {0.0f, 1.40f, 0.64f};
    p.head = b.head;
    standFeet(b, &p);
    const ClipSpec cs = clipSpec(kBuck, clip);
    const float t = float(f) / float(std::max(1, cs.frames));
    const float ph = 2.0f * kPi * t;
    switch (clip) {
        case kClipWalk: {
            // LATERAL SEQUENCE: left hind, left fore, right hind, right fore,
            // a quarter apart. 16 frames at 16 fps is a 1.0 s stride; at the
            // table's 1.05 m/s the planted foot slides 0.65 m -- no skating.
            const float off[4] = {0.25f, 0.75f, 0.0f, 0.5f};
            for (int k = 0; k < 4; ++k) {
                float dy = 0.0f, dz = 0.0f;
                gaitFoot(t + off[k], 0.62f, 0.64f, k < 2 ? 0.13f : 0.11f, &dy, &dz);
                p.foot[k].y += dy, p.foot[k].z += dz;
                p.shift[k] = dy * (k < 2 ? b.shiftF : b.shiftH);
            }
            p.off = {0.012f * std::sin(ph), 0.0f, 0.012f * std::cos(2.0f * ph)};
            p.head = b.head + CV{0.0f, -0.02f * std::cos(2.0f * ph), -0.02f * std::cos(2.0f * ph)};
            p.hPitch = -0.05f;
            p.tail = 0.1f;
            break;
        }
        case kClipRun: {
            // THE STOT: all four together, a fifth of the cycle on the ground
            // and the rest in the air. 12 frames at 24 fps is 0.5 s a bound;
            // at 6.5 m/s that is 3.25 m, of which the 0.65 m stance slide is
            // the fifth the feet are down for.
            const float duty = 0.2f;
            const float off[4] = {0.04f, 0.04f, 0.0f, 0.0f};
            float heave = 0.0f, pitch = 0.0f;
            {
                const float tt = t - std::floor(t);
                if (tt < duty) {
                    heave = -0.06f * std::sin(kPi * tt / duty);
                } else {
                    const float u = (tt - duty) / (1.0f - duty);
                    heave = 0.34f * std::sin(kPi * u);
                    pitch = 0.12f * std::cos(kPi * u);
                }
            }
            for (int k = 0; k < 4; ++k) {
                float dy = 0.0f, dz = 0.0f;
                gaitFoot(t + off[k], duty, 0.64f, 0.0f, &dy, &dz);
                const float tt = t + off[k] - std::floor(t + off[k]);
                const float air = tt < duty ? 0.0f : std::sin(kPi * (tt - duty) / (1.0f - duty));
                p.foot[k].y += dy;
                p.foot[k].z += std::max(0.0f, heave) * (tt < duty ? 0.0f : 1.0f) + 0.10f * air;
                p.shift[k] = dy * (k < 2 ? b.shiftF : b.shiftH);
            }
            p.off = {0.0f, 0.0f, heave};
            p.pitch = pitch;
            p.head = b.head + CV{0.0f, 0.02f, 0.04f};
            p.hPitch = 0.05f;
            p.tail = 0.7f;
            p.earBack = 0.6f;
            break;
        }
        case kClipIdle: {
            // STANDING, LOOKING ABOUT: the head turns one way, holds, turns the
            // other; an ear flicks, the tail twitches, the weight shifts.
            p.hYaw = 0.55f * std::clamp(1.6f * std::sin(ph), -1.0f, 1.0f);
            p.hPitch = 0.05f + 0.04f * std::sin(2.0f * ph);
            p.earBack = (f == 6 || f == 7) ? 0.8f : (f == 13 ? 0.4f : 0.0f);
            p.tail = (f == 10 || f == 11) ? 0.6f : 0.05f;
            p.off = {0.012f * std::sin(ph), 0.0f, 0.0f};
            break;
        }
        case kClipGraze: {
            // HEAD DOWN, CROPPING: the neck's root lowers, the body tips a
            // little onto the forehand, one forefoot is set ahead, and the
            // muzzle nibbles along the ground -- with a lift of the head to tear
            // a mouthful off at the middle of the cycle.
            p.pitch = -0.05f;
            p.neckDrop = 0.10f;
            const float tear = (f >= 6 && f <= 7) ? 0.05f : 0.0f;
            p.head = {0.02f * std::sin(ph), 0.30f, 0.24f + 0.025f * std::sin(2.0f * ph) + tear};
            p.hPitch = -1.30f;
            p.hYaw = 0.15f * std::sin(ph);
            p.foot[0].y -= 0.10f;
            p.shift[0] = -0.10f * b.shiftF;
            p.earBack = (f == 3) ? 0.5f : 0.1f;
            p.tail = (f == 9) ? 0.5f : 0.05f;
            break;
        }
        case kClipDrink: {
            // HEAD DOWN AND FORWARD TO THE WATER, forefeet splayed, lapping.
            p.pitch = -0.07f;
            p.neckDrop = 0.12f;
            p.head = {0.0f, 0.18f + 0.01f * std::sin(2.0f * ph), 0.20f + 0.015f * std::sin(2.0f * ph)};
            p.hPitch = -1.00f;
            p.foot[0].y -= 0.12f, p.foot[0].x -= 0.04f;
            p.foot[1].y -= 0.05f, p.foot[1].x += 0.04f;
            p.shift[0] = -0.12f * b.shiftF, p.shift[1] = -0.05f * b.shiftF;
            p.earBack = 0.2f + ((f == 8) ? 0.4f : 0.0f);
            p.tail = 0.05f;
            break;
        }
        case kClipAlert: {
            // THE FREEZE: the head comes up high, the ears swing forward, a
            // forefoot stamps; then it holds, ears twitching, watching you.
            const float up = smooth01(float(f) / 3.0f);
            p.head = b.head + CV{0.0f, 0.06f * up, 0.12f * up};
            p.hPitch = 0.10f * up;
            p.earBack = -0.3f * up + ((f == 6) ? 0.4f : 0.0f);
            p.tail = 0.5f * up;
            if (f == 2) p.foot[0].z += 0.10f, p.foot[0].y -= 0.03f;
            if (f >= 4) p.hYaw = 0.05f * std::sin(float(f - 4) * kPi * 0.5f);
            break;
        }
        default: break;
    }
    return p;
}

inline Pose bearPose(const Body &b, int clip, int f) {
    Pose p;
    p.pivot = {0.0f, 1.42f, 0.56f};
    p.head = b.head;
    p.hPitch = -0.12f;
    standFeet(b, &p);
    const ClipSpec cs = clipSpec(kBear, clip);
    const float t = float(f) / float(std::max(1, cs.frames));
    const float ph = 2.0f * kPi * t;
    switch (clip) {
        case kClipWalk: {
            // THE BEAR'S AMBLE: lateral sequence, a heavy roll from side to
            // side, the head carried low and swinging. 16 frames at 14 fps is
            // 1.14 s a stride; at 0.9 m/s the planted paw slides 0.67 m.
            const float off[4] = {0.25f, 0.75f, 0.0f, 0.5f};
            for (int k = 0; k < 4; ++k) {
                float dy = 0.0f, dz = 0.0f;
                gaitFoot(t + off[k], 0.65f, 0.66f, k < 2 ? 0.12f : 0.10f, &dy, &dz);
                p.foot[k].y += dy, p.foot[k].z += dz;
                p.shift[k] = dy * (k < 2 ? b.shiftF : b.shiftH);
            }
            p.off = {0.025f * std::sin(ph), 0.0f, 0.012f * std::cos(2.0f * ph)};
            p.head = b.head + CV{0.0f, 0.0f, -0.02f * std::cos(2.0f * ph)};
            p.hYaw = 0.08f * std::sin(ph);
            p.hPitch = -0.18f;
            break;
        }
        case kClipRun: {
            // THE GALLOP: hind pair then fore pair, a quarter of the cycle on
            // each foot, the spine rocking. 12 frames at 30 fps is 0.4 s a
            // stride; at 6.5 m/s the planted paw slides 0.65 m.
            const float off[4] = {0.45f, 0.53f, 0.0f, 0.08f};
            for (int k = 0; k < 4; ++k) {
                float dy = 0.0f, dz = 0.0f;
                gaitFoot(t + off[k], 0.25f, 0.64f, k < 2 ? 0.20f : 0.18f, &dy, &dz);
                p.foot[k].y += dy, p.foot[k].z += dz;
                p.shift[k] = dy * (k < 2 ? b.shiftF : b.shiftH);
            }
            p.pitch = 0.09f * std::sin(ph);
            p.pivot = {0.0f, 1.02f, 0.58f};
            p.off = {0.0f, 0.0f, 0.06f + 0.05f * std::sin(2.0f * ph + 0.3f)};
            p.head = b.head + CV{0.0f, -0.02f, 0.03f * std::sin(ph)};
            p.hPitch = -0.05f;
            p.earBack = 0.7f;
            break;
        }
        case kClipIdle: {
            // STANDING, NOSE WORKING: the head swings low from side to side,
            // lifting now and then to test the air.
            p.hYaw = 0.40f * std::sin(ph);
            p.hPitch = -0.10f + 0.14f * std::sin(2.0f * ph);
            p.head = b.head + CV{0.0f, 0.0f, 0.03f * std::sin(2.0f * ph)};
            p.off = {0.015f * std::sin(ph), 0.0f, 0.0f};
            break;
        }
        case kClipGraze: {
            // NOSING THE GROUND: grass, clover, whatever is down there.
            p.pitch = -0.04f;
            p.neckDrop = 0.06f;
            p.head = {0.03f * std::sin(ph), 0.24f, 0.20f + 0.03f * std::sin(2.0f * ph)};
            p.hPitch = -0.95f;
            p.hYaw = 0.22f * std::sin(ph);
            p.foot[1].y -= 0.08f;
            p.shift[1] = -0.08f * b.shiftF;
            break;
        }
        case kClipDrink: {
            p.pitch = -0.06f;
            p.neckDrop = 0.08f;
            p.head = {0.0f, 0.14f + 0.01f * std::sin(2.0f * ph), 0.14f + 0.02f * std::sin(2.0f * ph)};
            p.hPitch = -0.80f;
            p.foot[0].y -= 0.10f, p.foot[0].x -= 0.04f;
            p.foot[1].y -= 0.06f, p.foot[1].x += 0.04f;
            p.shift[0] = -0.10f * b.shiftF, p.shift[1] = -0.06f * b.shiftF;
            break;
        }
        case kClipAlert: {
            // REARING UP: the body pitches back onto the hind legs about the
            // hips, the forepaws come off the ground and hang in front of the
            // chest, and the head levels to look -- then it holds there,
            // swinging its nose to take the wind.
            const float r = smooth01(float(f) / 7.0f);
            p.pitch = 1.25f * r;
            p.crouch = r;
            p.hPitch = -0.12f - 1.0f * r + 0.25f * r;   // counter the body: face level, a little up
            if (f >= 8) {
                const float w = float(f - 8) * kPi * 0.5f;
                p.hPitch += 0.10f * std::sin(w);
                p.hYaw = 0.18f * std::sin(w + 0.7f);
            }
            break;
        }
        default: break;
    }
    return p;
}

// ---------------------------------------------------------------------------
// THE RENDER: a pose into a voxel model.
// ---------------------------------------------------------------------------
enum Part : int {
    kPBody, kPNeck, kPHead, kPSnout, kPEar, kPUpLeg, kPLoLeg, kPFoot, kPTail, kPThigh, kPParts
};

inline VoxModel render(Species sp, const Pose &ps) {
    const Body b = bodyOf(sp);
    const bool bear = sp == kBear || sp == kCub;
    // the voxel, in the body's own metres -- see sizeOf
    const float size = sizeOf(sp);
    const float V = 0.1f / size;
    const int SX = int(float(b.SX) * size + 0.5f), SY = int(float(b.SY) * size + 0.5f),
              SZ = int(float(b.SZ) * size + 0.5f);
    const float cx = float(SX) * 0.5f * V;
    const float y0 = bear ? 0.02f : 0.08f;   // the grid's front margin
    const float ca = std::cos(ps.pitch), sa = std::sin(ps.pitch);

    // body-local -> grid: scale (the doe), pitch about the pivot, translate
    auto Bp = [&](CV l) {
        const CV s = scaled(b, l);
        const CV pv = scaled(b, ps.pivot);
        const CV r = s - pv;
        const CV q{r.x, r.y * ca + r.z * sa, r.z * ca - r.y * sa};
        return CV{cx + pv.x + q.x + ps.off.x, y0 + pv.y + q.y + ps.off.y, pv.z + q.z + ps.off.z};
    };
    auto Bd = [&](CV d) { return CV{d.x, d.y * ca + d.z * sa, d.z * ca - d.y * sa}; };
    // ...and back, for colouring by where on the body a voxel is
    auto Binv = [&](CV g) {
        const CV pv = scaled(b, ps.pivot);
        const CV q{g.x - cx - pv.x - ps.off.x, g.y - y0 - pv.y - ps.off.y, g.z - pv.z - ps.off.z};
        const CV r{q.x, q.y * ca - q.z * sa, q.z * ca + q.y * sa};
        const CV s = r + pv;
        return CV{s.x / b.sc, kMidY + (s.y - kMidY) / b.sc, s.z / b.sc};
    };
    auto G = [&](CV l) { const CV s = scaled(b, l); return CV{cx + s.x, y0 + s.y, s.z}; };   // ground-fixed

    // -- THE LEGS -----------------------------------------------------------
    struct Leg { CV top, knee, foot; float l1, l2, r1, r2; bool front; };
    Leg legs[4];
    for (int k = 0; k < 4; ++k) {
        const bool front = k < 2;
        const float side = (k % 2 == 0) ? -1.0f : 1.0f;
        Leg &L = legs[k];
        L.front = front;
        const CV top = front ? b.topF : b.topH;
        L.top = Bp({side * top.x, top.y + ps.shift[k], top.z});
        L.l1 = (front ? b.l1F : b.l1H) * b.sc;
        L.l2 = (front ? b.l2F : b.l2H) * b.sc;
        L.r1 = (front ? b.rUpF : b.rUpH) * b.sc;
        L.r2 = (front ? b.rLoF : b.rLoH) * b.sc;
        CV ft = G(ps.foot[k]);
        if (front && ps.crouch > 0.0f) {
            // the reared bear's forepaws hang in front of its chest
            const CV hang = L.top + CV{0.0f, -0.14f, -0.40f};
            ft = ft * (1.0f - ps.crouch) + hang * ps.crouch;
        }
        L.foot = ft;
        // Which way the middle joint points: a deer's carpus and a bear's
        // knee FORWARD, a deer's hock and a bear's elbow BACK.
        const bool fwd = b.bearLegs ? !front : front;
        L.knee = ik(L.top, L.foot, L.l1, L.l2, CV{0.0f, fwd ? -1.0f : 1.0f, 0.0f});
    }

    // -- THE HEAD'S FRAME ---------------------------------------------------
    const CV nbL = b.neckBase + CV{0.0f, 0.0f, -ps.neckDrop};
    // the head swings about the neck's root when it turns
    CV hl = ps.head;
    {
        // about the vertical through the root; +yaw swings the nose toward +x
        const float cy = std::cos(ps.hYaw), sy = std::sin(ps.hYaw);
        const CV r = hl - nbL;
        hl = nbL + CV{r.x * cy - r.y * sy, r.x * sy + r.y * cy, r.z};
    }
    const CV H = Bp(hl);
    const float hp = ps.pitch + ps.hPitch, hy = ps.hYaw;
    const CV fw{std::cos(hp) * std::sin(hy), -std::cos(hp) * std::cos(hy), std::sin(hp)};
    const CV up{-std::sin(hp) * std::sin(hy), std::sin(hp) * std::cos(hy), std::cos(hp)};
    const CV sd{std::cos(hy), std::sin(hy), 0.0f};
    auto HL = [&](float lx, float ly, float lz) { return H + sd * (lx * b.sc) + fw * (ly * b.sc) + up * (lz * b.sc); };
    const CV NB = Bp(nbL);
    const CV poll = HL(0.0f, -0.08f, 0.02f);
    const CV snout0 = HL(0.0f, 0.05f, -0.01f), snout1 = HL(0.0f, b.snoutLen, bear ? -0.03f : -0.045f);

    // the ears: base, and the direction each leans
    CV earBase[2], earTip[2];
    for (int e = 0; e < 2; ++e) {
        const float s = e == 0 ? -1.0f : 1.0f;
        if (bear) {
            earBase[e] = HL(s * 0.085f, -0.05f, 0.10f);
            earTip[e] = HL(s * 0.10f, -0.07f - 0.04f * ps.earBack, 0.16f);
        } else {
            // MULE ears: big, out and up, laid back when it runs
            earBase[e] = HL(s * 0.05f, -0.07f, 0.07f);
            const float bk = std::clamp(ps.earBack, -0.4f, 1.0f);
            earTip[e] = HL(s * (0.14f - 0.03f * bk), -0.05f - 0.14f * bk, 0.12f - 0.05f * bk);
        }
    }

    // -- THE PALETTE --------------------------------------------------------
    VoxModel m;
    m.sx = SX, m.sy = SY, m.sz = SZ;
    m.m.assign(size_t(SX) * SY * SZ, 0);
    int np = 0;
    auto add = [&](int r, int g, int bl) {
        m.pal[size_t(np)] = {uint8_t(r), uint8_t(g), uint8_t(bl), 255};
        return uint8_t(++np);
    };
    uint8_t coat[3], back[2], pale[2], white, dark, muzzle, nose, eye, earC, earRim, hoof, legC, antler, antlerTip;
    if (bear) {
        coat[0] = add(34, 31, 30), coat[1] = add(26, 24, 24), coat[2] = add(42, 37, 34);
        back[0] = add(30, 27, 26), back[1] = add(22, 20, 20);
        pale[0] = add(38, 34, 32), pale[1] = pale[0];
        white = coat[1];
        dark = add(16, 15, 15);
        muzzle = add(148, 116, 82);
        nose = add(14, 12, 12);
        eye = add(56, 36, 22);
        earC = coat[0], earRim = coat[1];
        hoof = dark, legC = coat[1];
        antler = antlerTip = coat[0];
    } else {
        coat[0] = add(142, 118, 92), coat[1] = add(130, 107, 83), coat[2] = add(118, 97, 76);
        back[0] = add(110, 91, 72), back[1] = add(100, 83, 66);
        pale[0] = add(212, 202, 184), pale[1] = add(196, 186, 168);
        white = add(234, 230, 220);
        dark = add(30, 25, 22);
        muzzle = add(222, 216, 204);
        nose = add(26, 22, 20);
        eye = add(18, 15, 13);
        earC = add(134, 118, 100), earRim = add(70, 60, 52);
        hoof = add(44, 38, 34);
        legC = add(156, 128, 98);
        antler = add(176, 154, 118), antlerTip = add(216, 202, 172);
    }
    const uint8_t forehead = bear ? coat[1] : add(92, 76, 62);

    auto neckD = [&](CV p) {
        // a gentle arc from the withers to the poll, tapering
        const CV mid = (NB + poll) * 0.5f + CV{0.0f, 0.0f, bear ? 0.02f : 0.05f};
        float best = 1e9f;
        CV prev = NB;
        for (int i = 1; i <= 8; ++i) {
            const float t = float(i) / 8.0f;
            const CV c = NB * ((1 - t) * (1 - t)) + mid * (2 * (1 - t) * t) + poll * (t * t);
            const float t0 = float(i - 1) / 8.0f;
            const float r0 = (b.neckR0 + (b.neckR1 - b.neckR0) * t0) * b.sc;
            const float r1 = (b.neckR0 + (b.neckR1 - b.neckR0) * t) * b.sc;
            best = std::min(best, sdCapsule(p, prev, c, r0, r1));
            prev = c;
        }
        return best;
    };
    const float rs = b.sc;
    const CV tail0 = Bp(b.tailBase);
    const CV tailDir = Bd(CV{0.0f, 0.25f + 0.55f * ps.tail, -1.0f + 1.1f * ps.tail});
    const float tdl = clen(tailDir);
    const CV tail1 = tail0 + tailDir * (b.tailLen * b.sc / std::max(1e-3f, tdl));

    for (int z = 0; z < SZ; ++z)
        for (int y = 0; y < SY; ++y)
            for (int x = 0; x < SX; ++x) {
                const CV p{(float(x) + 0.5f) * V, (float(y) + 0.5f) * V, (float(z) + 0.5f) * V};
                float dB = sdEllipsoid(p, Bp(b.chest), b.chestR * rs);
                dB = smin(dB, sdEllipsoid(p, Bp(b.barrel), b.barrelR * rs), 0.10f);
                dB = smin(dB, sdEllipsoid(p, Bp(b.rump), b.rumpR * rs), 0.10f);
                float dT = 1e9f;
                for (int s = -1; s <= 1; s += 2) {
                    dT = std::min(dT, sdEllipsoid(p, Bp({s * b.thigh.x, b.thigh.y, b.thigh.z}), b.thighR * rs));
                    dT = std::min(dT, sdCapsule(p, Bp({s * b.shoulder.x, b.shoulder.y, b.shoulder.z}),
                                               legs[s < 0 ? 0 : 1].top, b.rUpF * 1.3f * rs, b.rUpF * rs));
                }
                const float dN = neckD(p);
                const float dH = sdEllipsoid(p, H, b.skullR * rs);
                const float dS = sdCapsule(p, snout0, snout1, b.snoutR0 * rs, b.snoutR1 * rs);
                float dE = 1e9f;
                for (int e = 0; e < 2; ++e) {
                    if (bear) {
                        dE = std::min(dE, clen(p - (earBase[e] + earTip[e]) * 0.5f) - 0.055f);
                    } else {
                        const CV ax = earTip[e] - earBase[e];
                        const float al = clen(ax);
                        const CV a = ax * (1.0f / std::max(1e-3f, al));
                        const CV n = fw;   // the ear's flat faces forward
                        CV bb{a.y * n.z - a.z * n.y, a.z * n.x - a.x * n.z, a.x * n.y - a.y * n.x};
                        const float bl = clen(bb);
                        bb = bl > 1e-4f ? bb * (1.0f / bl) : CV{0.0f, 0.0f, 1.0f};
                        dE = std::min(dE, sdOriented(p, earBase[e] + ax * 0.5f, a, bb, n, 0.5f * al + 0.03f,
                                                     0.075f * rs, 0.05f));
                    }
                }
                float dUp = 1e9f, dLo = 1e9f, dF = 1e9f;
                for (const Leg &L : legs) {
                    dUp = std::min(dUp, sdCapsule(p, L.top, L.knee, L.r1, L.r2 * 1.15f));
                    dLo = std::min(dLo, sdCapsule(p, L.knee, L.foot, L.r2, L.r2 * (bear ? 0.95f : 0.85f)));
                    if (bear) {
                        // the paw: a pad forward of the wrist, a long sole behind
                        const CV c = L.front ? L.foot + CV{0.0f, -0.05f, -0.05f} : L.foot + CV{0.0f, -0.09f, -0.03f};
                        const CV r = L.front ? CV{0.08f, 0.11f, 0.05f} : CV{0.08f, 0.14f, 0.05f};
                        dF = std::min(dF, sdEllipsoid(p, c, r));
                    }
                }
                const float dTail = sdCapsule(p, tail0, tail1, (bear ? 0.06f : 0.04f) * rs, 0.035f * rs);

                float d = smin(dB, dT, 0.08f);
                d = smin(d, dN, bear ? 0.10f : 0.06f);
                d = smin(d, dH, 0.05f);
                d = smin(d, dS, 0.04f);
                d = std::min(d, dE);
                d = smin(d, dUp, 0.06f);
                d = smin(d, dLo, 0.02f);
                d = std::min(d, dF);
                d = smin(d, dTail, 0.02f);
                if (d > 0.0f) continue;

                const float own[kPParts] = {dB, dN, dH, dS, dE, dUp, dLo, dF, dTail, dT};
                int part = 0;
                for (int k = 1; k < kPParts; ++k)
                    if (own[k] < own[part]) part = k;
                const float h = chash(x, y, z, bear ? 0xBEA2u : 0xDEE7u);
                const int tone = h < 0.45f ? 0 : (h < 0.8f ? 1 : 2);
                uint8_t c = coat[tone];
                const CV l = Binv(p);   // where on the standing body this is
                switch (part) {
                    case kPBody: case kPThigh: {
                        const float topZ = bear ? 0.80f : 0.94f, bellyZ = bear ? 0.38f : 0.62f;
                        if (l.z > topZ) c = back[tone == 2 ? 1 : 0];
                        else if (l.z < bellyZ && std::fabs(l.x) < (bear ? 0.2f : 0.12f)) c = pale[h < 0.6f ? 0 : 1];
                        if (!bear && l.y > 1.50f && l.z > 0.64f && std::fabs(l.x) < 0.13f) c = white;   // the rump patch
                        break;
                    }
                    case kPNeck: {
                        // the white throat patch, just under the jaw
                        const CV thr = HL(0.0f, -0.04f, -0.09f);
                        if (!bear && clen(p - thr) < 0.12f * rs) c = white;
                        else if (!bear && l.z > 0.0f && cdot(p - NB, up) > 0.04f) c = back[0];
                        break;
                    }
                    case kPHead: {
                        const CV r = p - H;
                        const float ly = cdot(r, fw), lz = cdot(r, up);
                        if (!bear && lz > 0.02f && ly > -0.04f) c = forehead;
                        break;
                    }
                    case kPSnout: {
                        const CV r = p - H;
                        const float ly = cdot(r, fw) / rs;
                        c = muzzle;
                        if (ly > b.snoutLen - 0.035f) c = nose;
                        else if (!bear && ly < 0.10f && cdot(r, up) > 0.0f) c = forehead;
                        break;
                    }
                    case kPEar: c = bear ? coat[1] : earC; break;
                    case kPUpLeg: if (!bear && l.z < 0.5f) c = legC; break;
                    case kPLoLeg: c = legC; break;
                    case kPFoot: c = dark; break;
                    case kPTail: {
                        c = bear ? coat[1] : white;
                        if (!bear && clen(p - tail1) < 0.07f * rs) c = dark;   // the black tip
                        break;
                    }
                    default: break;
                }
                m.m[size_t(x) + size_t(y) * SX + size_t(z) * SX * SY] = c;
            }

    // -- THE THIN PARTS, RASTERISED -------------------------------------------
    auto put = [&](CV p, uint8_t c, bool over) {
        const int x = int(std::floor(p.x / V)), y = int(std::floor(p.y / V)), z = int(std::floor(p.z / V));
        if (x < 0 || y < 0 || z < 0 || x >= SX || y >= SY || z >= SZ) return;
        uint8_t &v = m.m[size_t(x) + size_t(y) * SX + size_t(z) * SX * SY];
        if (over || !v) v = c;
    };
    auto line = [&](CV a, CV bb, uint8_t c, bool over) {
        const float len = clen(bb - a);
        const int n = std::max(2, int(len / 0.02f) + 1);
        for (int i = 0; i <= n; ++i) put(a + (bb - a) * (float(i) / float(n)), c, over);
    };
    for (const Leg &L : legs) {
        line(L.knee, L.foot, legC, false);
        line(L.top, L.knee, bear ? coat[1] : coat[0], false);
        if (!bear) {
            // the cloven hoof, dark, and the dewclaw line just above it
            const CV d = L.foot - L.knee;
            const CV u = d * (1.0f / std::max(1e-3f, clen(d)));
            line(L.foot - u * 0.07f, L.foot, hoof, true);
        }
    }
    if (!bear) {
        line(tail0, tail1, white, false);
        put(tail1, dark, true);
        // the ears' dark rims, at the tips
        for (int e = 0; e < 2; ++e) put(earTip[e] + (earTip[e] - earBase[e]) * 0.1f, earRim, false);
    }
    // the eyes, a dark voxel either side, set into the skull's surface
    for (int e = 0; e < 2; ++e) {
        const float s = e == 0 ? -1.0f : 1.0f;
        put(HL(s * (b.skullR.x + 0.01f), bear ? 0.07f : 0.03f, bear ? 0.04f : 0.03f), eye, true);
    }
    put(HL(0.0f, b.snoutLen - 0.01f, bear ? -0.03f : -0.045f), nose, true);

    // -- THE BUCK'S ANTLERS: a fork on a fork, each side -----------------------
    if (sp == kBuck) {
        struct Seg { float a[3], b[3]; bool tip; };
        // head-local (out, forward, up); mirrored for the left side
        static const Seg kAnt[] = {
            {{0.04f, -0.02f, 0.07f}, {0.14f, -0.07f, 0.20f}, false},   // burr to the first bend
            {{0.14f, -0.07f, 0.20f}, {0.23f, -0.04f, 0.34f}, false},   // the main beam
            {{0.12f, -0.06f, 0.18f}, {0.10f, 0.04f, 0.24f}, true},     // the brow tine
            {{0.23f, -0.04f, 0.34f}, {0.28f, -0.09f, 0.45f}, false},   // the rear fork
            {{0.28f, -0.09f, 0.45f}, {0.27f, -0.13f, 0.56f}, true},
            {{0.28f, -0.09f, 0.45f}, {0.33f, -0.04f, 0.55f}, true},
            {{0.23f, -0.04f, 0.34f}, {0.24f, 0.07f, 0.44f}, false},    // the front fork
            {{0.24f, 0.07f, 0.44f}, {0.21f, 0.10f, 0.55f}, true},
            {{0.24f, 0.07f, 0.44f}, {0.29f, 0.15f, 0.51f}, true},
        };
        for (const Seg &sg : kAnt)
            for (int e = 0; e < 2; ++e) {
                const float s = e == 0 ? -1.0f : 1.0f;
                const CV a = HL(s * sg.a[0], sg.a[1], sg.a[2]);
                const CV bb = HL(s * sg.b[0], sg.b[1], sg.b[2]);
                line(a, bb, antler, false);
                if (sg.tip) put(bb, antlerTip, true);
            }
    }
    return m;
}

inline VoxModel frame(Species sp, int clip, int f) {
    const Body b = bodyOf(sp);
    const Pose p = (sp == kBear || sp == kCub) ? bearPose(b, clip, f) : deerPose(b, clip, f);
    return render(sp, p);
}

// "gen_deer" / "gen_buck" / "gen_bear" -> the species, or -1.
inline int speciesOfDir(const std::string &dir) {
    const size_t cut = dir.find_last_of("/\\");
    const std::string leaf = cut == std::string::npos ? dir : dir.substr(cut + 1);
    if (leaf == "gen_deer") return kDoe;
    if (leaf == "gen_buck") return kBuck;
    if (leaf == "gen_bear") return kBear;
    if (leaf == "gen_bearcub") return kCub;
    return -1;
}

// The hook Bunnies::loadStrip asks for the WALK strip.
inline bool walkFrameFor(const std::string &dir, int f, VoxModel *out) {
    const int s = speciesOfDir(dir);
    if (s < 0) return false;
    *out = frame(Species(s), kClipWalk, f);
    return true;
}

}  // namespace mammalgen
}  // namespace v2
