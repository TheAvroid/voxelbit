// ---------------------------------------------------------------------------
// froggen.h -- THE SWAMP'S FROG, GROWN FROM CODE.
//
// (user 2026-09-30: "create me a procedurally generated frog located in the
//  swamp. the frog should only be in the swamp.")
//
// WHICH FROG: THE RED-EYED TREE FROG, Agalychnis callidryas (user 2026-09-30:
// "I want the green frog instead with the red eyes"). It was first the bronze
// frog Congaree's own inventory lists; the user chose this one over it, knowing
// it is a Central American rainforest frog. Lime-green back, big RED eyes with
// black pupils bulging out at the sides, BLUE flanks barred with pale yellow,
// blue on the hidden faces of the thighs, a cream belly, ORANGE toes. Real size
// 5-7 cm; like the wood's hand-made frog (frog.vox) it is drawn at the life
// scale here, ~0.7 m, or it would be one voxel.
//
// THE SAME CONVENTIONS AS frog.vox, so Critters drives it with the frog's own
// sim -- the hop bake (kFrogHopBake: the rise and the leap are MOTION, applied
// by the sim), the ribbet, the tongue, the rotate: head toward -y, feet on
// z = 0, nine voxels across. Three strips: kFgHopFrames (17, the bake's src
// order), kFgRibbetFrames (14) and kFgTongueFrames (24).
//
// ONE GRID FOR EVERY FRAME. Critters::place centres each frame's BOX on the
// animal, so a pose whose box grew (a leg kicked back, a tongue out) would slide
// the whole frog. Every frame here is kFgW x kFgL x kFgH with the body at one
// fixed place in it: room ahead of the snout for the tongue, room behind for
// the kick. Only the pose moves.
//
// THE POSE IS A HANDFUL OF NUMBERS -- crouch, leg extension, pitch, the front
// legs' reach, the throat, the tongue -- and every frame is the same body and
// the same legs drawn at those numbers: ellipsoids for the body and head,
// capsules for the leg bones, all sampled at voxel centres.
// ---------------------------------------------------------------------------
#pragma once

#include <algorithm>
#include <cmath>
#include <cstdint>

#include "voxel/vox.h"

namespace v2 {
namespace froggen {

inline constexpr int kFgW = 9, kFgL = 13, kFgH = 7;
inline constexpr int kFgHopFrames = 17, kFgRibbetFrames = 14, kFgTongueFrames = 24;
// where the snout sits in the grid (the tongue's room is ahead of it) and the midline
inline constexpr float kFgSnoutY = 3.0f, kFgMidX = 4.5f;

struct FgPose {
    float crouch = 0.0f;   // 0 sitting up .. 1 pressed down, about to go
    float ext = 0.0f;      // hind legs: 0 folded at the sides .. 1 straight out behind
    float pitch = 0.0f;    // radians, nose up positive, about the hips
    float lift = 0.0f;     // voxels the body rides above its sitting height
    float reach = 0.0f;    // front legs: 0 under the chest .. 1 thrown forward to land
    float sac = 0.0f;      // the throat, swelling for a call
    float tongue = 0.0f;   // voxels of tongue out past the snout
    float gape = 0.0f;     // the mouth open
};

inline float fgHash(int x, int y, int z, uint32_t s) {
    uint32_t h = uint32_t(x) * 0x8DA6B343u ^ uint32_t(y) * 0xD8163841u ^ uint32_t(z) * 0xCB1AB31Fu ^ s;
    h ^= h >> 13, h *= 0x5bd1e995u, h ^= h >> 15;
    return float(h & 0xFFFFFF) / float(0x1000000);
}

struct FgV { float x, y, z; };
inline FgV fgAdd(FgV a, FgV b) { return {a.x + b.x, a.y + b.y, a.z + b.z}; }
inline FgV fgLerp(FgV a, FgV b, float t) { return {a.x + (b.x - a.x) * t, a.y + (b.y - a.y) * t, a.z + (b.z - a.z) * t}; }

// distance from p to the segment ab
inline float fgSeg(FgV p, FgV a, FgV b) {
    const float bx = b.x - a.x, by = b.y - a.y, bz = b.z - a.z;
    const float px = p.x - a.x, py = p.y - a.y, pz = p.z - a.z;
    const float l2 = bx * bx + by * by + bz * bz;
    const float t = l2 > 1e-6f ? std::clamp((px * bx + py * by + pz * bz) / l2, 0.0f, 1.0f) : 0.0f;
    const float dx = px - bx * t, dy = py - by * t, dz = pz - bz * t;
    return std::sqrt(dx * dx + dy * dy + dz * dz);
}

enum FgPart : uint8_t { kFgNone = 0, kFgBack, kFgRidge, kFgSide, kFgBelly, kFgLip, kFgEar, kFgEye, kFgPupil,
                        kFgThigh, kFgBand, kFgFoot, kFgSac, kFgTongue, kFgMouth, kFgBar, kFgParts };

// THE COLOURS, red-eyed tree frog: index = FgPart; 0 unused
inline constexpr uint8_t kFgPal[kFgParts][3] = {
    {0, 0, 0},
    {96, 186, 52},    // back: lime green
    {118, 200, 66},   // the back's lighter shoulders (no ridges on this frog)
    {38, 84, 176},    // flanks: blue
    {236, 230, 204},  // belly: cream
    {88, 172, 48},    // the lip and the sides of the head, a shade deeper
    {82, 160, 46},    // the faint tympanum
    {212, 28, 30},    // eye: the red iris
    {18, 14, 14},     // pupil
    {92, 180, 50},    // legs, green on top
    {46, 96, 188},    // ...blue on the hidden faces of the thighs
    {238, 124, 30},   // toes: orange
    {232, 226, 190},  // the throat, swollen
    {214, 110, 118},  // tongue
    {60, 30, 30},     // inside the open mouth
    {232, 222, 120},  // the pale yellow bars down the blue flanks
};

// ---------------------------------------------------------------------------
// ONE POSE -> ONE VOXMODEL. Everything is laid out in the grid's own voxel
// units: x across (midline kFgMidX), y from snout (kFgSnoutY) to tail, z up.
// ---------------------------------------------------------------------------
inline VoxModel fgBuild(const FgPose &p, uint32_t seed) {
    VoxModel m;
    m.sx = kFgW, m.sy = kFgL, m.sz = kFgH;
    m.m.assign(size_t(kFgW) * kFgL * kFgH, 0);
    for (int i = 1; i < kFgParts; ++i) m.pal[size_t(i - 1)] = {kFgPal[i][0], kFgPal[i][1], kFgPal[i][2], 255};

    // the body pivots about the hips, which ride on the crouch and the lift
    const float sit = 1.35f - 0.45f * p.crouch + p.lift;
    const FgV hip{kFgMidX, kFgSnoutY + 5.6f, sit - 0.1f};
    const float cp = std::cos(p.pitch), sp = std::sin(p.pitch);
    // a body-frame point (dy < 0 is ahead of the hips) into the grid, pitched:
    // nose up raises the -y end
    auto bodyP = [&](float x, float dy, float dz) -> FgV {
        return {x, hip.y + dy * cp + dz * sp, hip.z + dz * cp - dy * sp};
    };
    const FgV eyeL = bodyP(kFgMidX - 1.15f, -4.9f, 1.75f), eyeR = bodyP(kFgMidX + 1.15f, -4.9f, 1.75f);
    const FgV earL = bodyP(kFgMidX - 1.55f, -3.95f, 0.95f), earR = bodyP(kFgMidX + 1.55f, -3.95f, 0.95f);
    const FgV snout = bodyP(kFgMidX, -5.9f, 0.55f);

    // -- THE LEGS: hip -> knee -> ankle -> toes, folded or thrown back --------
    struct Leg { FgV a, b, c, d; };
    Leg hind[2], fore[2];
    for (int s = 0; s < 2; ++s) {
        const float side = s == 0 ? -1.0f : 1.0f;
        const FgV h0 = bodyP(kFgMidX + side * 1.25f, -0.2f, 0.1f);
        // folded: knee forward and out at the flank, ankle back by the hip, toes out
        const FgV kF{kFgMidX + side * 3.4f, hip.y - 1.9f, 0.75f + 0.2f * p.lift};
        const FgV aF{kFgMidX + side * 2.6f, hip.y + 0.7f, 0.45f + 0.2f * p.lift};
        const FgV tF{kFgMidX + side * 3.7f, hip.y - 0.4f, 0.3f};
        // thrown back: the whole leg a straight push out behind and down
        const FgV kE{kFgMidX + side * 1.9f, hip.y + 2.3f, std::max(0.4f, hip.z - 1.0f)};
        const FgV aE{kFgMidX + side * 1.9f, hip.y + 4.2f, std::max(0.35f, hip.z - 1.6f)};
        const FgV tE{kFgMidX + side * 2.3f, hip.y + 5.6f, std::max(0.3f, hip.z - 2.0f)};
        hind[s] = {h0, fgLerp(kF, kE, p.ext), fgLerp(aF, aE, p.ext), fgLerp(tF, tE, p.ext)};
        const FgV sh = bodyP(kFgMidX + side * 1.1f, -3.7f, -0.1f);
        const FgV wF{kFgMidX + side * 1.6f, sh.y - 0.2f, 0.35f};
        const FgV wR{kFgMidX + side * 1.4f, sh.y - 1.4f, std::max(0.3f, sh.z - 0.9f)};
        const FgV fF{kFgMidX + side * 2.2f, sh.y - 0.6f, 0.3f};
        const FgV fR{kFgMidX + side * 1.8f, sh.y - 2.2f, std::max(0.3f, sh.z - 1.2f)};
        fore[s] = {sh, fgLerp(wF, wR, p.reach), fgLerp(wF, wR, p.reach), fgLerp(fF, fR, p.reach)};
    }

    auto set = [&](int x, int y, int z, uint8_t part) {
        if (x < 0 || y < 0 || z < 0 || x >= kFgW || y >= kFgL || z >= kFgH) return;
        m.m[size_t(x) + size_t(y) * kFgW + size_t(z) * kFgW * kFgL] = part;
    };
    auto get = [&](int x, int y, int z) -> uint8_t {
        if (x < 0 || y < 0 || z < 0 || x >= kFgW || y >= kFgL || z >= kFgH) return 0;
        return m.m[size_t(x) + size_t(y) * kFgW + size_t(z) * kFgW * kFgL];
    };

    for (int z = 0; z < kFgH; ++z)
        for (int y = 0; y < kFgL; ++y)
            for (int x = 0; x < kFgW; ++x) {
                const FgV c{float(x) + 0.5f, float(y) + 0.5f, float(z) + 0.5f};
                // back into the body's own frame, for the ellipsoids
                const float ry = (c.y - hip.y) * cp - (c.z - hip.z) * sp;
                const float rz = (c.z - hip.z) * cp + (c.y - hip.y) * sp;
                const float rx = c.x - kFgMidX;
                uint8_t part = kFgNone;
                // the trunk: a squat pear, wider at the hips
                {
                    const float dy = ry + 2.7f, dz = rz - 0.55f;
                    const float wx = 1.95f + 0.25f * std::clamp(-dy / 2.5f, -1.0f, 1.0f) * -1.0f;
                    const float e = (rx * rx) / (wx * wx) + (dy * dy) / (2.75f * 2.75f) + (dz * dz) / (1.15f * 1.15f);
                    if (e <= 1.0f) part = dz > 0.35f ? kFgBack : (dz < -0.45f ? kFgBelly : kFgSide);
                }
                // the head: broad and flat, the snout rounded
                {
                    const float dy = ry + 4.75f, dz = rz - 0.75f;
                    const float e = (rx * rx) / (1.7f * 1.7f) + (dy * dy) / (1.45f * 1.45f) + (dz * dz) / (0.95f * 0.95f);
                    if (e <= 1.0f) {
                        part = dz > 0.25f ? kFgBack : (dz < -0.5f ? kFgBelly : kFgSide);
                        // THE GREEN LIP: the head's lower sides and front, above the jaw line
                        if (dz <= 0.25f && dz >= -0.55f && (std::fabs(rx) > 0.9f || dy < -0.6f)) part = kFgLip;
                    }
                }
                // the dorsolateral ridges: a raised pale seam each side of the back
                // (no dorsolateral ridges on the red-eyed tree frog: its back is smooth
                // green, lighter only toward the shoulders)
                if (part == kFgBack && ry > -4.2f && ry < -3.0f && std::fabs(rx) > 0.9f) part = kFgRidge;
                // the throat, swollen for a call: a pale bulge under the chin
                if (p.sac > 0.02f) {
                    const float dy = ry + 4.7f, dz = rz + 0.35f;
                    const float r = 0.6f + 0.9f * p.sac;
                    if ((rx * rx) / (r * r * 1.3f) + (dy * dy) / (r * r) + (dz * dz) / (r * r * 0.6f) <= 1.0f)
                        part = kFgSac;
                }
                // legs: capsules on the bones
                for (int s = 0; s < 2 && part == kFgNone; ++s) {
                    const Leg &L = hind[s];
                    const float d1 = fgSeg(c, L.a, L.b), d2 = fgSeg(c, L.b, L.c), d3 = fgSeg(c, L.c, L.d);
                    if (d1 <= 0.85f || d2 <= 0.7f) {
                        // green on the top of the leg, blue on its hidden faces
                        const float mid = 0.5f * (L.a.z + L.c.z);
                        part = c.z < mid - 0.15f ? kFgBand : kFgThigh;
                    } else if (d3 <= 0.65f) {
                        part = kFgFoot;
                    }
                    const Leg &F = fore[s];
                    if (part == kFgNone) {
                        if (fgSeg(c, F.a, F.b) <= 0.6f) part = kFgThigh;
                        else if (fgSeg(c, F.c, F.d) <= 0.55f) part = kFgFoot;
                    }
                }
                // THE BARS: pale yellow stripes down the blue flank, every third row
                if (part == kFgSide && ry > -4.3f && (int(std::floor(c.y + 0.5f * c.z)) % 3) == 0) part = kFgBar;
                (void)seed;
                if (part != kFgNone) set(x, y, z, part);
            }

    // -- THE FACE, stamped on the surface ----------------------------------
    auto stampTop = [&](const FgV &at, uint8_t part) {
        // the highest voxel of the head column at `at`, raised one: an eye bulges
        const int x = int(std::floor(at.x)), y = int(std::floor(at.y));
        int z = kFgH - 1;
        while (z > 0 && get(x, y, z) == kFgNone) --z;
        set(x, y, std::min(kFgH - 1, z + 1), part);
        return std::min(kFgH - 1, z + 1);
    };
    for (const FgV &e : {eyeL, eyeR}) {
        // the bulge is the gold iris; the pupil is the head's surface voxel just
        // ahead of it and one down -- frog.vox's own way (a black voxel under
        // the lid, facing forward), never a block stood on top of the head
        const int ez = stampTop(e, kFgEye);
        const int ex = int(std::floor(e.x)), ey = int(std::floor(e.y)) - 1;
        if (ez >= 1 && get(ex, ey, ez - 1) != kFgNone) set(ex, ey, ez - 1, kFgPupil);
        else set(ex, ey + 1, ez - 1, kFgPupil);
        // ...AND BULGING OUT AT THE SIDE: the red-eye's eyes are most of its
        // head from the side, so the voxel outboard of the bump is red too
        const int out = e.x < kFgMidX ? ex - 1 : ex + 1;
        set(out, ey + 1, ez - 1, kFgEye);
        set(out, ey + 1, ez, kFgEye);
    }
    for (const FgV &t : {earL, earR}) {
        // the tympanum: the outermost voxel of the head's side at that height
        const int y = int(std::floor(t.y)), z = int(std::floor(t.z));
        const bool left = t.x < kFgMidX;
        int x = left ? 0 : kFgW - 1;
        while (x >= 0 && x < kFgW && get(x, y, z) == kFgNone) x += left ? 1 : -1;
        if (x >= 0 && x < kFgW) set(x, y, z, kFgEar);
    }
    // the mouth open, and the tongue out of it along -y
    if (p.gape > 0.02f || p.tongue > 0.02f) {
        const int sx0 = int(std::floor(snout.x)), sy = int(std::floor(snout.y)), sz = int(std::floor(snout.z));
        set(sx0, sy, sz, kFgMouth);
        set(sx0 - 1, sy, sz, kFgMouth);
        const int n = int(std::lround(p.tongue));
        for (int k = 1; k <= n; ++k) set(sx0, sy - k, sz, kFgTongue);
        if (n >= 2) set(sx0 - 1, sy - n, sz, kFgTongue);   // the sticky pad at the tip
    }
    return m;
}

// ---------------------------------------------------------------------------
// THE THREE STRIPS
// ---------------------------------------------------------------------------
// THE HOP, frame for frame against kFrogHopBake: 0-2 sitting, 3 the crouch, 4-8
// the push (the bake lifts it 2..5 voxels), 9-10 coming down front feet first,
// 11-16 landed and settling while the bake creeps it forward.
inline FgPose fgHopPose(int f) {
    static const float T[kFgHopFrames][5] = {
        // crouch, ext, pitch(deg), reach, lift
        {0.0f, 0.0f, 0.0f, 0.0f, 0.0f},   {0.0f, 0.0f, 0.0f, 0.0f, 0.0f},   {0.3f, 0.0f, -3.0f, 0.0f, 0.0f},
        {1.0f, 0.0f, -6.0f, 0.0f, 0.0f},  {0.6f, 0.45f, 18.0f, 0.2f, 0.3f}, {0.2f, 0.85f, 28.0f, 0.3f, 0.6f},
        {0.0f, 1.0f, 22.0f, 0.4f, 0.8f},  {0.0f, 1.0f, 12.0f, 0.6f, 0.8f},  {0.0f, 0.85f, 0.0f, 0.9f, 0.6f},
        {0.0f, 0.6f, -16.0f, 1.0f, 0.3f}, {0.2f, 0.4f, -10.0f, 1.0f, 0.0f}, {0.6f, 0.2f, -5.0f, 0.6f, 0.0f},
        {0.8f, 0.1f, -2.0f, 0.3f, 0.0f},  {0.6f, 0.0f, 0.0f, 0.1f, 0.0f},   {0.4f, 0.0f, 0.0f, 0.0f, 0.0f},
        {0.2f, 0.0f, 0.0f, 0.0f, 0.0f},   {0.0f, 0.0f, 0.0f, 0.0f, 0.0f},
    };
    const float *r = T[std::clamp(f, 0, kFgHopFrames - 1)];
    FgPose p;
    p.crouch = r[0], p.ext = r[1], p.pitch = r[2] * 0.0174533f, p.reach = r[3], p.lift = r[4];
    return p;
}
// THE CALL: the throat fills twice, the body lifts a little on the breath
inline FgPose fgRibbetPose(int f) {
    static const float S[kFgRibbetFrames] = {0.0f, 0.25f, 0.6f, 0.9f, 1.0f, 1.0f, 0.7f,
                                             0.35f, 0.7f, 1.0f, 1.0f, 0.6f, 0.25f, 0.0f};
    FgPose p;
    p.sac = S[std::clamp(f, 0, kFgRibbetFrames - 1)];
    p.pitch = 0.07f * p.sac;
    return p;
}
// THE TONGUE: a quick shot out (three voxels) and back, the head dipping to it
inline FgPose fgTonguePose(int f) {
    f = std::clamp(f, 0, kFgTongueFrames - 1);
    FgPose p;
    const float out = f < 4 ? 0.0f : f < 8 ? float(f - 3) / 4.0f : f < 14 ? 1.0f : f < 20 ? float(20 - f) / 6.0f : 0.0f;
    p.tongue = 3.0f * out;
    p.gape = (f >= 3 && f <= 20) ? 1.0f : 0.0f;
    p.pitch = -0.12f * out;
    p.crouch = 0.25f * out;
    return p;
}

enum FgCycle { kFgCycHop = 0, kFgCycRibbet, kFgCycTongue };
inline int fgFrames(int cycle) {
    return cycle == kFgCycHop ? kFgHopFrames : cycle == kFgCycRibbet ? kFgRibbetFrames : kFgTongueFrames;
}
inline VoxModel frogFrame(int cycle, int f) {
    const FgPose p = cycle == kFgCycHop ? fgHopPose(f) : cycle == kFgCycRibbet ? fgRibbetPose(f) : fgTonguePose(f);
    // one seed for every frame: the belly's mottle does not crawl
    return fgBuild(p, 0xB120F0u);
}

}  // namespace froggen
}  // namespace v2
