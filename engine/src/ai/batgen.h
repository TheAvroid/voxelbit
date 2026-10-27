#pragma once
// ---------------------------------------------------------------------------
// batgen.h -- THE CAVE'S BATS, GROWN (user 2026-10-26: "add ... mice and bats to the insides of caves. let the bats stick
// to cielings and hang upside down"). One bat hanging from a ceiling by its feet, head down, wings wrapped round it --
// at 10 cm voxels (the rule: a small animal is grown BIGGER, not finer -- the mouse is 1.35 m nose to tail), 0.9 x 0.8 x
// 1.4 m. Two frames: 0 wrapped, 1 the wings eased open (the shiver ForestApp::tickCaveLife plays now and then). And
// batFly, the same bat on the wing.
// MagicaVoxel's order (x, y = depth, z = UP); the feet at the top row, the face to +y.
// ---------------------------------------------------------------------------
#include <cmath>

#include "voxel/vox.h"

namespace v2 {
namespace batgen {

enum : uint8_t { kFur = 1, kFurLight, kMembrane, kBone, kEye, kEarIn, kClaw, kNose };

inline VoxModel batHang(int frame) {
    constexpr int X = 9, Y = 8, Z = 14;
    VoxModel m;
    m.sx = X, m.sy = Y, m.sz = Z;
    m.m.assign(size_t(X) * Y * Z, 0);
    static const uint8_t pal[][3] = {{104, 74, 52}, {150, 112, 80}, {62, 46, 40}, {88, 66, 54},
                                     {8, 8, 8},     {122, 82, 74}, {28, 24, 22}, {54, 36, 34}};
    for (size_t i = 0; i < sizeof(pal) / sizeof(pal[0]); ++i) m.pal[i] = {pal[i][0], pal[i][1], pal[i][2], 255};
    auto put = [&](int x, int y, int z, uint8_t c) {
        if (x >= 0 && y >= 0 && z >= 0 && x < X && y < Y && z < Z) m.m[size_t(x) + size_t(y) * X + size_t(z) * X * Y] = c;
    };
    auto inside = [](float px, float py, float pz, float cx, float cy, float cz, float rx, float ry, float rz) {
        const float a = (px - cx) / rx, b = (py - cy) / ry, c = (pz - cz) / rz;
        return a * a + b * b + c * c <= 1.0f;
    };
    const bool open = frame == 1;
    const float cx = 4.5f;
    for (int z = 0; z < Z; ++z)
        for (int y = 0; y < Y; ++y)
            for (int x = 0; x < X; ++x) {
                const float px = x + 0.5f, py = y + 0.5f, pz = z + 0.5f;
                uint8_t c = 0;
                // THE WINGS, wrapped: a shell round the body, open down the front a little (the belly between the wing
                // edges), the forearms' bone along its lower rim -- eased wider apart on the shiver frame
                const float wr = open ? 3.4f : 2.9f, gap = open ? 1.6f : 0.9f;
                if (pz > 3.5f && pz < 11.6f && inside(px, py, pz, cx, 3.8f, 7.6f, wr, 2.6f, 4.2f) &&
                    !inside(px, py, pz, cx, 3.8f, 7.6f, wr - 1.0f, 1.6f, 3.2f) && !(std::fabs(px - cx) < gap && py > 5.0f))
                    c = pz < 4.6f ? kBone : kMembrane;
                // THE BODY: a furred barrel, the belly paler
                if (inside(px, py, pz, cx, 4.0f, 8.0f, 1.9f, 1.7f, 3.2f)) c = py > 4.9f ? kFurLight : kFur;
                // THE HEAD under it, the snout forward and a little down, the ears hanging below
                if (inside(px, py, pz, cx, 4.3f, 3.2f, 1.6f, 1.5f, 1.5f)) c = py > 5.0f ? kFurLight : kFur;
                if (inside(px, py, pz, cx, 5.6f, 2.6f, 0.8f, 0.9f, 0.7f)) c = kNose;
                for (int s = -1; s <= 1; s += 2)
                    if (inside(px, py, pz, cx + 1.1f * s, 4.0f, 1.0f, 0.6f, 0.5f, 1.0f)) c = py > 4.2f ? kEarIn : kMembrane;
                if (c) put(x, y, z, c);
            }
    // THE EYES, black (every life's -- see all-life-has-black-eyes), on the face either side of the snout
    put(3, 5, 3, kEye), put(5, 5, 3, kEye);
    // THE FEET up into the rock, and the thumbs' claws at the wings' front
    for (int z = 11; z < Z; ++z) put(3, 4, z, kClaw), put(5, 4, z, kClaw);
    put(2, 6, 4, kClaw), put(6, 6, 4, kClaw);
    return m;
}

// THE BAT IN FLIGHT (user 2026-10-26: "have the bats fly around as well"): the same bat, its wings out -- 2.3 m tip to tip
// at the hanging one's scale, the membrane one voxel thick between the arm's bone along its front and the scalloped
// trailing edge, two finger bones through it, the tail's membrane between the feet. Three frames of the beat: 0 the wings
// up, 1 level, 2 down (ForestApp::tickCaveLife plays 0 1 2 1). Every marcher's order: the nose at y = 0, z up.
inline VoxModel batFly(int frame) {
    constexpr int X = 23, Y = 11, Z = 13;
    VoxModel m;
    m.sx = X, m.sy = Y, m.sz = Z;
    m.m.assign(size_t(X) * Y * Z, 0);
    static const uint8_t pal[][3] = {{104, 74, 52}, {150, 112, 80}, {62, 46, 40}, {88, 66, 54},
                                     {8, 8, 8},     {122, 82, 74}, {28, 24, 22}, {54, 36, 34}};
    for (size_t i = 0; i < sizeof(pal) / sizeof(pal[0]); ++i) m.pal[i] = {pal[i][0], pal[i][1], pal[i][2], 255};
    auto put = [&](int x, int y, int z, uint8_t c) {
        if (x >= 0 && y >= 0 && z >= 0 && x < X && y < Y && z < Z) m.m[size_t(x) + size_t(y) * X + size_t(z) * X * Y] = c;
    };
    auto inside = [](float px, float py, float pz, float cx, float cy, float cz, float rx, float ry, float rz) {
        const float a = (px - cx) / rx, b = (py - cy) / ry, c = (pz - cz) / rz;
        return a * a + b * b + c * c <= 1.0f;
    };
    const float cx = 11.5f, cz = 6.5f;
    const float slope = frame == 0 ? 0.45f : frame == 2 ? -0.42f : 0.05f;
    // THE WINGS: out from the body's sides, rising (or falling) with the beat
    for (int x = 0; x < X; ++x) {
        const float t = std::fabs(x + 0.5f - cx);
        if (t < 1.2f) continue;
        const float y0 = 2.6f + 0.12f * t, y1 = 8.0f - 0.32f * t - 0.8f * std::fabs(std::sin(t * 0.9f));
        const int z = int(std::floor(cz + slope * (t - 1.2f)));
        const bool finger = std::fabs(t - 5.0f) < 0.5f || std::fabs(t - 8.5f) < 0.5f;
        const int ya = int(std::floor(y0));
        for (int y = ya; y == ya || y + 0.5f <= y1; ++y) put(x, y, z, y == ya || finger ? kBone : kMembrane);
    }
    for (int z = 0; z < Z; ++z)
        for (int y = 0; y < Y; ++y)
            for (int x = 0; x < X; ++x) {
                const float px = x + 0.5f, py = y + 0.5f, pz = z + 0.5f;
                uint8_t c = 0;
                // THE TAIL'S MEMBRANE between the legs
                if (std::fabs(px - cx) < 1.6f && py > 7.5f && py < 9.6f && z == int(cz)) c = kMembrane;
                // THE BODY: a furred barrel, the belly paler
                if (inside(px, py, pz, cx, 5.2f, cz, 1.8f, 3.4f, 1.6f)) c = pz < cz - 0.4f ? kFurLight : kFur;
                // THE HEAD at its front, the snout, the ears up
                if (inside(px, py, pz, cx, 1.6f, cz + 0.3f, 1.5f, 1.5f, 1.4f)) c = pz < cz - 0.3f ? kFurLight : kFur;
                if (inside(px, py, pz, cx, 0.4f, cz, 0.8f, 0.7f, 0.6f)) c = kNose;
                for (int s = -1; s <= 1; s += 2)
                    if (inside(px, py, pz, cx + 1.0f * s, 1.8f, cz + 1.9f, 0.5f, 0.5f, 1.0f)) c = py < 1.6f ? kEarIn : kMembrane;
                if (c) put(x, y, z, c);
            }
    // THE EYES, black, on the face either side of the snout; the feet's claws at the back
    put(10, 1, 7, kEye), put(12, 1, 7, kEye);
    put(10, 10, int(cz), kClaw), put(12, 10, int(cz), kClaw);
    return m;
}

}   // namespace batgen
}   // namespace v2
