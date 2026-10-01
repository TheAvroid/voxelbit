// ---------------------------------------------------------------------------
// songgen.h -- THE SONGBIRDS, GROWN FROM CODE.
//
// (user 2026-09-29: "replace all of the song birds with real procedurally
//  generated song birds. for example the cardinal is the red bird. the black
//  bird is the robin. the blue bird can be a blue jay. ... make the cubes 1cm
//  instead of 10cm for testing. also build the 10cm version anyway, but hold
//  it back while testing 1cm.")
//
// FOUR SPECIES, in the slots the hand-made strips had (Birds / BirdFlock load
// by index): 0 blue jay (the blue bird), 1 American robin (the dark one),
// 2 northern cardinal (the red one), 3 pink robin (the blossom's pink one --
// Petroica rodinogaster, a real songbird that is pink).
//   BLUE JAY: blue crest, back, wings and tail; black bars across wings and
//     tail, white wing bar and tail tips; grey-white face and underparts
//     with a black necklace; black bill and legs.
//   AMERICAN ROBIN: blackish head with a broken white eye ring, yellow bill,
//     grey-brown back and wings, brick-orange breast, white under the tail.
//   NORTHERN CARDINAL: red all over, deeper on the wings and back; a tall
//     pointed crest; a black mask round a thick orange-red cone of a bill.
//   PINK ROBIN: sooty grey head, back and wings; a rose-magenta breast and
//     belly; a small black bill.
//
// MODEL METRES, SAMPLED AT ANY VOXEL. The bird is described once, as signed
// distances in its own metres (x across, y along it -- the bill at the small-y
// end, facing -y -- z up, feet on z = 0), and sampled at `vox` metres a cell:
// 0.01 for the 1 cm test build, 0.1 for the 10 cm one. The drawn size is the
// same either way -- ~0.6 m bill to tail, the game's songbird size -- so the
// 1 cm build has a hundred times the cells per face, not a smaller bird. Thin
// parts (bill, legs, toes) are also RASTERISED as lines, so at 10 cm a leg
// one cell wide is never lost to where the grid falls.
//
// THE STRIPS MATCH THE OLD ONES: PERCHED, 11 frames turning a quarter turn
// from facing -y to facing +x over frames 0..5 and holding to 10 (Birds plays
// them with its own quarter-turn index); the whole grid is square and the feet
// at its centre, so the turn is on the spot. FLIGHT, 7 frames of one wing beat
// on a fixed grid (BirdFlock places the grid's corner, so the grid must not
// change size between frames).
// ---------------------------------------------------------------------------
#pragma once

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdlib>

#include "ai/camelgen.h"
#include "voxel/vox.h"

namespace v2 {
namespace songgen {

using camelgen::CV;
using camelgen::cdot;
using camelgen::chash;
using camelgen::clen;
using camelgen::sdCapsule;
using camelgen::sdEllipsoid;
using camelgen::smin;

enum Kind : int { kBlueJay = 0, kRobin, kCardinal, kPinkRobin, kKindCount };
inline constexpr int kPerchFrames = 11, kFlightFrames = 7;

// THE VOXEL, metres: 10 cm, the game's rule (user 2026-09-29, the last word
// of three: "bring back the 10cm song birds"). V2_SONGBIRD_1CM=1 brings back
// the 1 cm build, grid-locked -- see gridLock.
inline float voxelM() {
    static const float v = std::getenv("V2_SONGBIRD_1CM") ? 0.01f : 0.1f;
    return v;
}

// ARE THE SONGBIRDS GROWN AT ALL? Not by default: the user's hand-made birds
// are back (user 2026-09-29: "bring back my song birds. Add the landing
// mechanic to the song birds") -- life/<name>/rotate and /flight, an exception
// to the one-generation rule by the user's word. V2_SONGBIRD_GEN=1 grows these
// again (and V2_SONGBIRD_1CM only means anything with it).
inline bool grown() {
    static const bool v = std::getenv("V2_SONGBIRD_GEN") != nullptr;
    return v;
}

// An ellipsoid along an arbitrary frame: centre c, unit axes a (long), b, n.
inline float sdFrame(CV p, CV c, CV a, CV b, CV n, float ra, float rb, float rn) {
    const CV d = p - c;
    const CV q{cdot(d, a) / ra, cdot(d, b) / rb, cdot(d, n) / rn};
    return (clen(q) - 1.0f) * std::min(ra, std::min(rb, rn));
}
inline CV cnorm(CV v) {
    const float l = clen(v);
    return l > 1e-6f ? v * (1.0f / l) : CV{0.0f, 0.0f, 1.0f};
}
inline CV ccross(CV a, CV b) { return {a.y * b.z - a.z * b.y, a.z * b.x - a.x * b.z, a.x * b.y - a.y * b.x}; }

struct Look {
    uint8_t r[3][3];   // three tones of each: [0] main body, [1] back/wings, [2] breast/belly
};

// The bird at rest, in its own metres (feet at the origin's height, the body
// centre over y = 0.30). `flight` spreads the wings to `flap` (radians, +up)
// and levels the body; perched it sits tilted, head up, tail down.
// `fold` (flight only): the wings folded to the body -- the glide of a songbird's
// bounding flight. `legsDown` (flight only): the feet let down to land.
inline VoxModel bird(Kind k, bool flight, float flap, float yawRad, float vox, bool fold = false,
                     bool legsDown = false) {
    // -- the grid ---------------------------------------------------------
    const float half = flight ? 0.46f : 0.36f;          // x half-width (perched: square, for the turn)
    const float lenY = flight ? 0.70f : 0.72f;
    const float H = flight ? 0.62f : 0.60f;
    const int SX = std::max(3, int(2.0f * half / vox + 0.5f));
    // SQUARE in plan, flight too: a bird re-voxelised at 45 degrees must fit
    // (see gridLock -- the 1 cm build turns by re-sampling, never by rotating)
    (void)lenY;
    const int SY = std::max(3, int(2.0f * half / vox + 0.5f));
    const int SZ = std::max(3, int(H / vox + 0.5f));
    // where the model's own (0, 0.30, 0) -- the feet -- sits in the grid
    const float fx = 0.5f * float(SX) * vox;
    const float fy = 0.5f * float(SY) * vox;
    const float fz = flight ? 0.30f - 0.22f : 0.0f;
    const float ca = std::cos(yawRad), sa = std::sin(yawRad);
    // grid point -> bird point: undo the turn about the feet (facing -y at 0,
    // +x at a quarter turn)
    auto toBird = [&](CV g) {
        const float dx = g.x - fx, dy = g.y - fy;
        return CV{dx * ca + dy * sa, 0.30f + (-dx * sa + dy * ca), g.z - fz};
    };
    auto toGrid = [&](CV b) {
        const float dx = b.x, dy = b.y - 0.30f;
        return CV{fx + dx * ca - dy * sa, fy + dx * sa + dy * ca, b.z + fz};
    };

    // -- the shape --------------------------------------------------------
    const float tilt = flight ? 0.0f : 0.45f;           // body axis up from level, toward the head
    const CV bodyC{0.0f, 0.30f, flight ? 0.22f : 0.20f};
    const CV ax = cnorm(CV{0.0f, -std::cos(tilt), std::sin(tilt)});   // toward the head
    const CV up = cnorm(ccross(CV{1.0f, 0.0f, 0.0f}, ax) * -1.0f);
    const float fat = k == kCardinal ? 1.05f : k == kPinkRobin ? 0.92f : 1.0f;
    const CV headC = bodyC + ax * 0.15f + up * 0.06f;
    const float headR = (k == kPinkRobin ? 0.078f : 0.085f);
    // the bill: along the facing, level
    const CV fwd{0.0f, -1.0f, 0.0f};
    const float billLen = k == kRobin ? 0.085f : k == kCardinal ? 0.06f : k == kBlueJay ? 0.07f : 0.045f;
    const float billR = k == kCardinal ? 0.036f : k == kBlueJay ? 0.026f : k == kRobin ? 0.018f : 0.016f;
    const CV bill0 = headC + fwd * (headR * 0.75f) + CV{0.0f, 0.0f, -0.012f};
    const CV bill1 = bill0 + fwd * billLen + CV{0.0f, 0.0f, -0.012f};
    const bool crest = k == kCardinal || k == kBlueJay;
    const CV crest0 = headC + CV{0.0f, 0.01f, headR * 0.8f};
    const CV crest1 = headC + CV{0.0f, 0.085f, headR * 0.8f + (k == kCardinal ? 0.085f : 0.065f)};
    // the tail: back and down from the rump (perched), straight back (flight)
    const CV rump = bodyC - ax * 0.14f;
    const CV tailDir = flight ? cnorm(CV{0.0f, 1.0f, 0.05f}) : cnorm(CV{0.0f, 0.75f, -0.66f});
    const float tailLen = k == kBlueJay ? 0.26f : k == kRobin ? 0.21f : k == kCardinal ? 0.24f : 0.17f;
    const CV tailC = rump + tailDir * (tailLen * 0.5f);
    const CV tailN = cnorm(ccross(tailDir, CV{1.0f, 0.0f, 0.0f}));
    // wings
    struct Wing { CV c, a, b, n; float ra, rb, rn; };
    Wing wing[2];
    for (int s = 0; s < 2; ++s) {
        const float sx = s ? 1.0f : -1.0f;
        if (flight && !fold) {
            // rooted at the shoulder, spread along x, beaten about the body axis
            const CV root{sx * 0.07f, 0.26f, bodyC.z + 0.03f};
            const CV span = cnorm(CV{sx * std::cos(flap), 0.08f, std::sin(flap)});
            wing[s] = {root + span * 0.19f, span, cnorm(CV{0.0f, 1.0f, 0.0f}), cnorm(ccross(span, CV{0.0f, 1.0f, 0.0f})),
                       0.20f, 0.075f, 0.016f};
        } else {
            // folded along the side, tips over the tail
            const CV c = bodyC + CV{sx * 0.088f * fat, 0.0f, 0.0f} - ax * 0.04f + up * 0.02f;
            wing[s] = {c, ax * -1.0f, up, CV{1.0f, 0.0f, 0.0f}, 0.17f, 0.075f, 0.028f};
        }
    }

    // -- the palette --------------------------------------------------------
    VoxModel m;
    m.sx = SX, m.sy = SY, m.sz = SZ;
    m.m.assign(size_t(SX) * SY * SZ, 0);
    int np = 0;
    auto add = [&](int r, int g, int b) {
        m.pal[size_t(np)] = {uint8_t(r), uint8_t(g), uint8_t(b), 255};
        return uint8_t(++np);
    };
    auto tri = [&](int r, int g, int b, uint8_t *o) {   // three shades, lit to shadowed
        o[0] = add(std::min(255, r * 108 / 100), std::min(255, g * 108 / 100), std::min(255, b * 108 / 100));
        o[1] = add(r, g, b);
        o[2] = add(r * 88 / 100, g * 88 / 100, b * 88 / 100);
    };
    uint8_t main_[3], back[3], belly[3], face[3], bar[3], white[3], billC[3], legC[3], eyeC[3], mask[3], accent[3];
    switch (k) {
        case kBlueJay:
            tri(84, 134, 196, main_); tri(62, 108, 178, back); tri(214, 216, 220, belly);
            tri(226, 228, 230, face); tri(26, 30, 42, bar); tri(242, 244, 246, white);
            tri(30, 30, 34, billC); tri(44, 44, 50, legC); tri(14, 14, 18, eyeC); tri(24, 26, 34, mask);
            tri(96, 150, 214, accent);
            break;
        case kRobin:
            tri(92, 86, 80, main_); tri(96, 88, 80, back); tri(196, 92, 44, belly);
            tri(34, 32, 32, face); tri(56, 52, 50, bar); tri(236, 234, 228, white);
            tri(232, 186, 48, billC); tri(120, 96, 70, legC); tri(12, 12, 12, eyeC); tri(30, 28, 28, mask);
            tri(212, 108, 54, accent);
            break;
        case kCardinal:
            tri(200, 36, 36, main_); tri(160, 32, 34, back); tri(214, 48, 44, belly);
            tri(200, 36, 36, face); tri(140, 28, 30, bar); tri(214, 60, 54, white);
            tri(232, 108, 64, billC); tri(150, 92, 80, legC); tri(12, 10, 10, eyeC); tri(20, 16, 16, mask);
            tri(224, 60, 52, accent);
            break;
        default:   // pink robin
            tri(70, 66, 70, main_); tri(62, 58, 64, back); tri(214, 96, 154, belly);
            tri(66, 62, 66, face); tri(50, 46, 52, bar); tri(206, 204, 208, white);
            tri(22, 20, 22, billC); tri(40, 36, 40, legC); tri(12, 12, 12, eyeC); tri(40, 38, 42, mask);
            tri(226, 112, 168, accent);
            break;
    }

    // -- the fill -----------------------------------------------------------
    const float blend = std::max(0.02f, vox * 1.5f);
    for (int z = 0; z < SZ; ++z)
        for (int y = 0; y < SY; ++y)
            for (int x = 0; x < SX; ++x) {
                const CV g{(float(x) + 0.5f) * vox, (float(y) + 0.5f) * vox, (float(z) + 0.5f) * vox};
                const CV p = toBird(g);
                float dB = sdFrame(p, bodyC, ax, up, CV{1.0f, 0.0f, 0.0f}, 0.19f, 0.12f * fat, 0.105f * fat);
                const float dH = clen(p - headC) - headR;
                dB = smin(dB, dH, 0.05f);
                const float dW = std::min(sdFrame(p, wing[0].c, wing[0].a, wing[0].b, wing[0].n, wing[0].ra, wing[0].rb, wing[0].rn),
                                          sdFrame(p, wing[1].c, wing[1].a, wing[1].b, wing[1].n, wing[1].ra, wing[1].rb, wing[1].rn));
                const float spread = (flight && !fold) ? 1.6f : 1.0f;
                const float dT = sdFrame(p, tailC, tailDir, tailN, CV{1.0f, 0.0f, 0.0f}, tailLen * 0.5f, 0.012f,
                                         0.045f * spread);
                const float dBill = sdCapsule(p, bill0, bill1, billR, std::max(0.004f, billR * 0.15f));
                const float dC = crest ? sdCapsule(p, crest0, crest1, 0.04f, 0.006f) : 1e9f;
                float d = std::min(dB, dW);
                d = smin(d, dT, 0.015f);
                d = std::min(d, dBill);
                if (crest) d = smin(d, dC, 0.02f);   // (smin with a 1e9 sentinel cancels to 0)
                if (d > 0.0f) continue;
                (void)blend;
                // who owns it, and its colour
                const float own[5] = {dB, dW, dT, dBill, dC};
                int part = 0;
                for (int q = 1; q < 5; ++q)
                    if (own[q] < own[part]) part = q;
                const float h = chash(x, y, z, 0x50A6u + uint32_t(k));
                const int t = h < 0.35f ? 0 : h < 0.8f ? 1 : 2;
                uint8_t c = main_[t];
                const CV r = p - bodyC;
                const float along = cdot(r, ax), vert = cdot(r, up);
                const bool isHead = dH < dB + 0.012f && part == 0;
                if (part == 0) {
                    if (isHead) {
                        const CV hr = p - headC;
                        c = face[t];
                        // the eye, and a ring round it for the robin
                        const float ex = std::fabs(hr.x) - headR * 0.78f;
                        const float ed = std::sqrt(ex * ex + (hr.y + headR * 0.35f) * (hr.y + headR * 0.35f) +
                                                   (hr.z - 0.012f) * (hr.z - 0.012f));
                        if (ed < 0.016f) c = eyeC[0];
                        else if (k == kRobin && ed < 0.027f && hr.z > 0.0f) c = white[0];
                        else if (k == kCardinal && hr.y < -headR * 0.35f && hr.z < 0.02f) c = mask[t];   // the mask
                        else if (k == kBlueJay) {
                            if (hr.z > headR * 0.2f && hr.y > -headR * 0.3f) c = main_[t];   // blue crown
                            else if (hr.y < -headR * 0.5f && hr.z < 0.0f) c = mask[t];      // the bridle
                        } else if (k == kRobin && hr.z < -headR * 0.55f) c = white[t];      // the white chin
                    } else {
                        // the body: back above, breast/belly below and in front
                        c = vert > 0.02f ? back[t] : belly[t];
                        if (k == kBlueJay && along > 0.10f && vert < 0.0f && vert > -0.05f) c = mask[t];   // the necklace
                        if (k == kRobin && along < -0.08f && vert < -0.02f) c = white[t];   // white under the tail
                        if (k == kPinkRobin && vert < 0.01f) c = belly[t];
                        if (k == kCardinal && vert > 0.04f) c = back[t];
                    }
                } else if (part == 1) {   // wings
                    c = back[t];
                    if (k == kBlueJay) {
                        const float u = along * 40.0f;   // black bars across the blue
                        if (std::fmod(std::fabs(u), 2.0f) < 0.45f) c = bar[0];
                        if (along < -0.10f && along > -0.14f) c = white[0];   // the white wing bar
                    }
                    if (k == kCardinal) c = bar[t];
                    if (k == kRobin) c = bar[t];
                } else if (part == 2) {   // tail
                    const float tu = cdot(p - rump, tailDir) / tailLen;   // 0 at the rump .. 1 at the tip
                    c = k == kCardinal ? bar[t] : k == kRobin ? mask[t] : back[t];
                    if (k == kBlueJay) {
                        if (std::fmod(tu * 12.0f, 2.0f) < 0.45f) c = bar[0];
                        if (tu > 0.88f) c = white[0];
                    }
                } else if (part == 3) {
                    c = billC[t];
                } else {
                    c = k == kCardinal ? main_[t] : main_[t];   // crest
                }
                m.m[size_t(x) + size_t(y) * SX + size_t(z) * SX * SY] = c;
            }

    // -- the thin parts, rasterised ------------------------------------------
    auto put = [&](CV b, uint8_t c, bool over) {
        const CV g = toGrid(b);
        const int x = int(std::floor(g.x / vox)), y = int(std::floor(g.y / vox)), z = int(std::floor(g.z / vox));
        if (x < 0 || y < 0 || z < 0 || x >= SX || y >= SY || z >= SZ) return;
        uint8_t &v = m.m[size_t(x) + size_t(y) * SX + size_t(z) * SX * SY];
        if (over || !v) v = c;
    };
    auto line = [&](CV a, CV b, uint8_t c, bool over) {
        const int n = std::max(2, int(clen(b - a) / (vox * 0.5f)) + 1);
        for (int i = 0; i <= n; ++i) put(a + (b - a) * (float(i) / float(n)), c, over);
    };
    line(bill0, bill1, billC[1], false);
    // AT 10 cm A SPREAD WING IS THINNER THAN A CELL: drawn as a line root to tip
    if (flight && vox >= 0.05f)
        for (int s = 0; s < 2; ++s) line(wing[s].c - wing[s].a * wing[s].ra, wing[s].c + wing[s].a * wing[s].ra, back[1], false);
    if (!flight || legsDown) {
        for (int s = 0; s < 2; ++s) {
            const float sx = s ? 1.0f : -1.0f;
            const CV hip{sx * 0.035f, 0.31f, 0.11f}, ankle{sx * 0.035f, 0.30f, 0.012f};
            line(hip, ankle, legC[1], false);
            line(ankle, ankle + CV{sx * 0.012f, -0.05f, -0.008f}, legC[1], false);   // front toes
            line(ankle, ankle + CV{0.0f, 0.035f, -0.008f}, legC[1], false);          // the hind toe
            // at 1 cm the leg is a capsule too, not a single line of cells
            if (vox < 0.05f)
                for (int z = 0; z < SZ; ++z)
                    for (int y = 0; y < SY; ++y)
                        for (int x = 0; x < SX; ++x) {
                            const CV p = toBird(CV{(float(x) + 0.5f) * vox, (float(y) + 0.5f) * vox, (float(z) + 0.5f) * vox});
                            if (p.z > 0.13f) continue;
                            if (sdCapsule(p, hip, ankle, 0.011f, 0.008f) < 0.0f)
                                m.m[size_t(x) + size_t(y) * SX + size_t(z) * SX * SY] = legC[1];
                        }
        }
    }
    return m;
}

// Frame f of the perched turn: 0..5 a smooth quarter turn, 6..10 holding.
inline VoxModel perchFrame(Kind k, int f) {
    const float u = std::min(1.0f, float(f) / 5.0f);
    const float s = u * u * (3.0f - 2.0f * u);
    return bird(k, false, 0.0f, 1.5707963f * s, voxelM());
}
// Frame f of the wing beat: down fast, up slower -- at a heading `yawRad`
// turned from facing -y toward +x, RE-SAMPLED at that heading (see gridLock).
inline VoxModel flightFrame(Kind k, int f, float yawRad = 0.0f) {
    static const float kFlap[kFlightFrames] = {1.05f, 0.55f, -0.10f, -0.65f, -0.35f, 0.25f, 0.75f};
    return bird(k, true, kFlap[f % kFlightFrames], yawRad, voxelM());
}

// -- THE 1 cm BIRDS STAY ON THE GRID (user 2026-09-29: "I want all of the
//    voxels that make up the birds stick to the grid AT ALL times. they CAN NOT
//    rotate off the grid. so if the bird turns, every voxels turns on the
//    grid") ---------------------------------------------------------------
// A quarter turn and a translation by whole cells map the grid onto itself;
// nothing else does. So in the 1 cm build a bird is never drawn rotated by
// any other angle: its heading is quantised to 16 (22.5 degrees), the part
// under a quarter turn is BAKED into the voxels (kGridYaws re-sampled models
// per frame), the rest is a quarter turn of the instance, and the position is
// snapped to the 1 cm lattice of the world. No bank, no pitch.
inline bool gridLock() { return grown() && voxelM() < 0.05f; }

// -- THE PERCHED BIRD'S OWN FLIGHT (user 2026-09-29: "program the song birds to
//    be able to land on trees and perch, and perched birds can leave the trees
//    and fly away") --------------------------------------------------------
// Nine poses a species: 0..6 the wing beat, 7 the GLIDE (wings folded -- the
// dip of a songbird's bounding flight), 8 the FLARE (wings high, feet down --
// the last metre of a landing).
inline constexpr int kAirFrames = 9, kAirGlide = 7, kAirFlare = 8;
inline VoxModel airFrame(Kind k, int f, float yawRad = 0.0f) {
    if (f == kAirGlide) return bird(k, true, 0.0f, yawRad, voxelM(), /*fold=*/true);
    if (f == kAirFlare) return bird(k, true, 1.25f, yawRad, voxelM(), false, /*legsDown=*/true);
    return flightFrame(k, f, yawRad);
}
// ---------------------------------------------------------------------------
// THE BALD EAGLE (user 2026-09-30, the birch overhaul: "procedurally generate
// any life that does [naturally go there]") -- the Boundary Waters' raptor.
// Wikipedia: 70-102 cm long, a 1.8-2.3 m wingspan, "mainly brown with a white
// head and tail", the "yellow beak ... large and hooked". This one is modelled
// in its OWN metres (a 2.0 m span) and grown at 5 cm a voxel, so drawn at the
// game's 10 cm it soars at twice life -- the rest of the wood's scale. A SOARING
// bird, not a songbird: the wings are long broad planks, drawn point by point
// (a plank five centimetres thick would fall between voxels as an ellipsoid),
// the primaries splayed at the tips like fingers.
// ONE CYCLE, SIXTEEN FRAMES, AND FRAME 0 IS THE SOAR (user 2026-09-30: "when
// the bald eagle is flying the wings are glitching and unstable. smooth out the
// wings"). It was seven beat frames and a separate soar pose, with nothing
// joining them: every change between soaring and beating jumped the wings to a
// new angle. Now the soar is the rest point of a smooth sine beat -- the wings
// level with a little dihedral -- so starting and stopping a beat is seamless.
// ---------------------------------------------------------------------------
inline constexpr int kEagleFrames = 16, kEagleSoar = 0;
inline float eagleFlapOf(int f) {
    // level plus a little dihedral at rest; a beat of 0.36 rad each way from it
    return 0.08f + 0.36f * std::sin(6.2831853f * float(f % kEagleFrames) / float(kEagleFrames));
}
inline VoxModel eagleFrame(int f) {
    const float flap = eagleFlapOf(f);
    constexpr float vox = 0.05f;
    const float half = 1.08f, lenY = 1.00f, H = 1.90f;
    const int SX = int(2.0f * half / vox + 0.5f), SY = int(lenY / vox + 0.5f), SZ = int(H / vox + 0.5f);
    const float fx = 0.5f * float(SX) * vox, fz = 0.5f * float(SZ) * vox;   // the body's centre height
    auto toGrid = [&](CV b) { return CV{fx + b.x, b.y, fz + b.z}; };       // bird: x across, y nose->tail, z up

    VoxModel m;
    m.sx = SX, m.sy = SY, m.sz = SZ;
    m.m.assign(size_t(SX) * SY * SZ, 0);
    int np = 0;
    auto add = [&](int r, int g, int b) {
        m.pal[size_t(np)] = {uint8_t(r), uint8_t(g), uint8_t(b), 255};
        return uint8_t(++np);
    };
    const uint8_t brown0 = add(74, 50, 34), brown1 = add(62, 42, 28), brown2 = add(88, 60, 40);
    const uint8_t white0 = add(242, 240, 234), white1 = add(228, 226, 220), yellow = add(234, 186, 44);
    const uint8_t eyeC = add(10, 9, 9), tip = add(40, 28, 20);   // black eyes (user 2026-09-30)
    auto put = [&](CV b, uint8_t c, bool over) {
        const CV g = toGrid(b);
        const int x = int(std::floor(g.x / vox)), y = int(std::floor(g.y / vox)), z = int(std::floor(g.z / vox));
        if (x < 0 || y < 0 || z < 0 || x >= SX || y >= SY || z >= SZ) return;
        uint8_t &v = m.m[size_t(x) + size_t(y) * SX + size_t(z) * SX * SY];
        if (over || !v) v = c;
    };
    // -- the body, head and tail, sampled
    const CV bodyC{0.0f, 0.42f, 0.0f}, headC{0.0f, 0.15f, 0.03f};
    const CV tailC{0.0f, 0.76f, -0.01f};
    for (int z = 0; z < SZ; ++z)
        for (int y = 0; y < SY; ++y)
            for (int x = 0; x < SX; ++x) {
                const CV g{(float(x) + 0.5f) * vox, (float(y) + 0.5f) * vox, (float(z) + 0.5f) * vox};
                const CV p{g.x - fx, g.y, g.z - fz};
                if (std::fabs(p.x) > 0.25f) continue;   // the wings are drawn below
                const float dB = sdEllipsoid(p, bodyC, CV{0.11f, 0.27f, 0.10f});
                const float dH = clen(p - headC) - 0.078f;
                const float dT = sdEllipsoid(p, tailC, CV{0.13f, 0.15f, 0.03f});
                const float dBill = sdCapsule(p, CV{0.0f, 0.085f, 0.02f}, CV{0.0f, 0.03f, 0.0f}, 0.032f, 0.014f);
                float d = smin(dB, dH, 0.05f);
                d = std::min(d, dT);
                d = std::min(d, dBill);
                if (d > 0.0f) continue;
                const float h = chash(x, y, z, 0xEA61u);
                uint8_t c = h < 0.4f ? brown0 : h < 0.8f ? brown1 : brown2;
                if (dBill <= std::min(dB, std::min(dH, dT))) c = yellow;
                else if (dH < dB || p.y < 0.24f) c = h < 0.6f ? white0 : white1;   // the white head and neck
                else if (dT < dB) c = h < 0.6f ? white0 : white1;                  // the white tail
                m.m[size_t(x) + size_t(y) * SX + size_t(z) * SX * SY] = c;
            }
    // -- the hooked tip of the bill, the eyes, the yellow feet tucked under the tail
    put(CV{0.0f, 0.060f, -0.020f}, yellow, true);   // the hook, under the bill's end (at 0.028 it floated a cell in front)
    for (int s = -1; s <= 1; s += 2) {
        put(CV{float(s) * 0.072f, 0.13f, 0.045f}, eyeC, true);
        put(CV{float(s) * 0.045f, 0.62f, -0.08f}, yellow, false);
    }
    // -- THE WINGS: a plate from the shoulder, broad at the root and narrowing,
    //    swept back a little, beaten about the body's axis; five fingers at the
    //    tip, spread and curled up.
    //
    //    SAMPLED AT THE VOXEL CENTRES AS A SOLID, NOT DRAWN POINT BY POINT. The
    //    wing was a lattice of points put into cells, one voxel thick: as the
    //    angle changed frame to frame a different staircase of cells lit, holes
    //    opened and closed in it, and from the ground at sixty metres a one-voxel
    //    sheet shimmers under the denoiser. Now each wing is a plate TWO voxels
    //    thick (a 0.06 m half-thickness at 5 cm voxels), and every cell whose
    //    centre is inside it is set -- the same plate at every angle, never a
    //    hole in it. Its colour is sampled the same way, so the pattern holds
    //    still on the wing as it beats instead of crawling.
    struct WingF { CV root, span, chordAx, nrm; };
    WingF wf[2];
    const float L = 0.92f, halfT = 0.06f;
    for (int s = 0; s < 2; ++s) {
        const float sx = s ? 1.0f : -1.0f;
        wf[s].root = CV{sx * 0.09f, 0.36f, 0.03f};
        wf[s].span = cnorm(CV{sx * std::cos(flap), 0.0f, std::sin(flap)});
        wf[s].chordAx = CV{0.0f, 1.0f, 0.0f};
        wf[s].nrm = cnorm(ccross(wf[s].span, wf[s].chordAx));
    }
    for (int z = 0; z < SZ; ++z)
        for (int y = 0; y < SY; ++y)
            for (int x = 0; x < SX; ++x) {
                uint8_t &cell = m.m[size_t(x) + size_t(y) * SX + size_t(z) * SX * SY];
                if (cell) continue;
                const CV p{(float(x) + 0.5f) * vox - fx, (float(y) + 0.5f) * vox, (float(z) + 0.5f) * vox - fz};
                for (int s = 0; s < 2; ++s) {
                    const WingF &w = wf[s];
                    const CV r = p - w.root;
                    const float u = cdot(r, w.span);
                    if (u < -0.02f || u > L + 0.18f) continue;
                    const float t = std::fabs(cdot(r, w.nrm));
                    const float un = std::clamp(u / L, 0.0f, 1.0f);
                    const float v = cdot(r, w.chordAx) - 0.08f * un;   // swept back toward the tip
                    if (u <= L) {
                        const float chord = 0.34f * (1.0f - un) + 0.24f * un;
                        if (t > halfT || std::fabs(v) > 0.5f * chord) continue;
                        // the trailing edge a shade darker; mottled, fixed to the WING
                        const float h = chash(int(u * 25.0f), int((v + 0.3f) * 25.0f), s, 0xEA62u);
                        cell = v > 0.30f * chord ? brown1 : (h < 0.5f ? brown0 : brown2);
                    } else {
                        // THE FINGERS: five primaries splayed across the tip, curling up
                        const float du = u - L;
                        for (int k = 0; k < 5; ++k) {
                            const float fv = -0.12f + 0.06f * float(k) + 0.15f * du * (float(k) - 2.0f) / 2.0f;
                            const float curl = (0.10f + 0.03f * float(k)) * du;
                            if (std::fabs(v - fv) < 0.030f && std::fabs(cdot(r, w.nrm) - curl) < halfT) {
                                cell = tip;
                                break;
                            }
                        }
                    }
                    if (cell) break;
                }
            }
    return m;
}

inline constexpr int kGridYaws = 4;
inline float snapGrid(float v) {
    const float g = voxelM();
    return std::round(v / g) * g;
}

}  // namespace songgen
}  // namespace v2
