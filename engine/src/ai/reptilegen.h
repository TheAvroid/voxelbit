// ---------------------------------------------------------------------------
// reptilegen.h -- THE SWAMP'S TWO BIG REPTILES, GROWN FROM CODE.
//
// (user 2026-09-28: "add the turtle, add the alligator. all of this taking
//  place in the swamp.")
//
// The WIP art under source/wip/life/reptiles was looked at first and is not
// usable: alligator.vox is ten loose 2x3x3 .. 4x6x3 parts (a 3 m animal is
// thirty voxels long here), and turtle.vox is one nine-frame shape labelled
// "RAT". So both are generated, like every tree and plant in the swamp, as
// WALK STRIPS in the marcher table's own format: one VoxModel per frame, the
// NOSE AT y = 0 (every marcher's art points that way -- measured off the
// cobra's raised hood and the skunk's raised tail), z up, feet on z = 0.
//
//   AMERICAN ALLIGATOR  ~3 m. A broad rounded U snout, eye bumps and nostril
//       bosses, a body of paired dorsal scute ridges, a flat-sided tail with the
//       double crest running to its tip, a cream belly, the HIGH WALK: four
//       splayed legs in diagonal pairs while the tail and body S-curve.
//   POND TURTLE  a river cooter / red-eared slider, ~0.6 m at this scale so it
//       reads at all at 10 cm: a domed olive carapace with pale scute seams, a
//       yellow plastron, a striped head, four paddling legs.
//
// Loaded through Bunnies::loadStrip, which asks reptileFrame() before it goes
// to disk for a strip whose directory names one of these (kMarchSpec's dir
// "gen_alligator" / "gen_turtle").
// ---------------------------------------------------------------------------
#pragma once

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <string>

#include "voxel/vox.h"

namespace v2 {
namespace reptilegen {

struct RgGrid {
    VoxModel m;
    int npal = 0;
    RgGrid(int sx, int sy, int sz) {
        m.sx = sx, m.sy = sy, m.sz = sz;
        m.m.assign(size_t(sx) * size_t(sy) * size_t(sz), 0);
    }
    uint8_t add(uint8_t r, uint8_t g, uint8_t b) {
        m.pal[size_t(npal)] = {r, g, b, 255};
        return uint8_t(++npal);
    }
    void put(int x, int y, int z, uint8_t c) {
        if (x < 0 || y < 0 || z < 0 || x >= m.sx || y >= m.sy || z >= m.sz) return;
        m.m[size_t(x) + size_t(y) * size_t(m.sx) + size_t(z) * size_t(m.sx) * size_t(m.sy)] = c;
    }
    uint8_t get(int x, int y, int z) const { return m.at(x, y, z); }
};

inline float rgHash(int x, int y, int z, uint32_t s) {
    uint32_t h = uint32_t(x) * 0x8DA6B343u ^ uint32_t(y) * 0xD8163841u ^ uint32_t(z) * 0xCB1AB31Fu ^ s;
    h ^= h >> 13, h *= 0x5bd1e995u, h ^= h >> 15;
    return float(h & 0xFFFFFF) / float(0x1000000);
}

// A filled ellipse cross-section: every voxel of row y within (cx +- rx) and
// (z0 .. z0 + h) whose normalised distance is inside 1.
template <class Paint>
inline void rgSection(RgGrid &g, int y, float cx, float rx, float z0, float h, Paint paint) {
    if (rx <= 0.0f || h <= 0.0f) return;
    const float cz = z0 + h * 0.5f, rz = h * 0.5f;
    for (int z = int(std::floor(z0)); z <= int(std::ceil(z0 + h)); ++z)
        for (int x = int(std::floor(cx - rx)); x <= int(std::ceil(cx + rx)); ++x) {
            const float dx = (float(x) + 0.5f - cx) / rx, dz = (float(z) + 0.5f - cz) / std::max(0.5f, rz);
            if (dx * dx + dz * dz <= 1.0f) paint(x, y, z, dx, dz);
        }
}

// ===================== THE ALLIGATOR ========================================
inline constexpr int kGatorFrames = 8;
inline VoxModel alligatorFrame(int f) {
    const int L = 31, W = 15, H = 6;
    RgGrid g(W, L, H);
    const uint8_t back0 = g.add(46, 50, 38), back1 = g.add(58, 62, 46), back2 = g.add(36, 40, 30);
    const uint8_t scute = g.add(30, 33, 26), side = g.add(74, 76, 56), belly = g.add(196, 188, 152);
    const uint8_t eye = g.add(176, 164, 62), pupil = g.add(20, 18, 14), tooth = g.add(232, 226, 208);
    const float ph = 6.2831853f * float(f) / float(kGatorFrames);
    const float mid = float(W) * 0.5f;
    // THE S-CURVE: the high walk swings the body and tail side to side, least
    // at the shoulders, most at the tail tip, travelling back along it.
    auto sway = [&](float y) {
        const float t = std::max(0.0f, (y - 9.0f) / float(L - 9));
        return std::sin(ph - y * 0.22f) * (0.4f + 2.6f * t * t);
    };
    auto hide = [&](int x, int y, int z, float dx, float dz) {
        const float h = rgHash(x, y, z, 0xA11u);
        uint8_t c = h < 0.5f ? back0 : (h < 0.8f ? back1 : back2);
        if (dz < -0.35f) c = belly;                      // the cream underside
        else if (std::fabs(dx) > 0.8f && dz < 0.2f && y < 21) c = side;   // the flank, not the tail
        g.put(x, y, z, c);
    };
    for (int y = 0; y < L; ++y) {
        const float fy = float(y);
        const float cx = mid + sway(fy);
        float rx, z0, h;
        if (fy < 7.0f) {            // the snout: broad, flat, a rounded U at the tip
            const float t = fy / 7.0f;
            rx = 3.0f * std::sqrt(0.45f + 0.55f * t);   // BROAD: an alligator's U, not a crocodile's V
            z0 = 1.0f, h = 1.6f + 0.6f * t;
        } else if (fy < 10.5f) {    // the head, rising to the eyes
            rx = 2.9f + (fy - 7.0f) * 0.15f;
            z0 = 1.0f, h = 2.4f + (fy - 7.0f) * 0.12f;
        } else if (fy < 21.0f) {    // neck into body, widest at the middle
            const float t = (fy - 10.5f) / 10.5f;
            rx = 3.1f + 1.3f * std::sin(t * 3.14159f);
            z0 = 0.9f, h = 3.0f + 0.7f * std::sin(t * 3.14159f);
        } else {                    // the tail, flat-sided, tapering to a point
            const float t = (fy - 21.0f) / float(L - 21);
            rx = 2.6f * (1.0f - t) + 0.5f;
            z0 = 1.0f + 0.3f * t, h = 2.8f * (1.0f - t * 0.7f);
        }
        rgSection(g, y, cx, rx, z0, h, hide);
        // THE SCUTES: paired ridges down the back, a double crest on the tail
        const int top = int(z0 + h);
        if (fy >= 11.0f && fy < 21.0f && (y % 2) == 0) {
            for (float off : {-1.6f, -0.5f, 0.5f, 1.6f}) g.put(int(cx + off), y, std::min(H - 1, top), scute);
        } else if (fy >= 21.0f && fy < float(L - 2) && (y % 2) == 1) {
            g.put(int(cx - 0.6f), y, std::min(H - 1, top), scute);
            g.put(int(cx + 0.6f), y, std::min(H - 1, top), scute);
        }
        if (y == 1) {   // the nostril bosses on the tip of the snout
            g.put(int(cx - 0.6f), y, 3, back1);
            g.put(int(cx + 0.6f), y, 3, back1);
        }
        if (y >= 1 && y <= 6 && (y % 2) == 1) {   // the teeth that show along the jawline
            g.put(int(std::floor(cx - rx)), y, 1, tooth);
            g.put(int(std::ceil(cx + rx)) - 1, y, 1, tooth);
        }
        if (y == 8 || y == 9) {   // the raised eyes, yellow with a black slit
            for (float s : {-1.0f, 1.0f}) {
                const int ex = int(cx + s * 1.6f);
                g.put(ex, y, 4, y == 8 ? eye : back0);
                if (y == 8) g.put(ex, y, 5, pupil);
            }
        }
    }
    // THE HIGH WALK: legs in DIAGONAL PAIRS (front-left with hind-right), each
    // reaching forward and back through the cycle, splayed out to the side.
    auto leg = [&](float y0, float sideS, float phase) {
        const float swing = std::sin(ph + phase) * 1.6f;     // + = forward (toward y 0)
        const float lift = std::max(0.0f, std::cos(ph + phase)) * 1.0f;
        const float y = y0 - swing;
        const float bx = mid + sway(y0) + sideS * 3.2f;
        const float fx = bx + sideS * 2.0f;
        for (int k = 0; k <= 3; ++k) {   // a thick limb out and down to the foot, two voxels deep
            const float t = float(k) / 3.0f;
            const int x = int(std::round(bx + (fx - bx) * t)), yy = int(std::round(y0 + (y - y0) * t));
            const int z = int(std::round(1.6f * (1.0f - t) + lift * t));
            for (int d = 0; d <= 1; ++d) {
                g.put(x, yy + d, z, back1);
                g.put(x, yy + d, z + 1, back0);
            }
        }
        for (int d = -1; d <= 1; ++d) g.put(int(std::round(fx + sideS)), int(std::round(y)) + d, int(std::round(lift)), side);   // the splayed toes
    };
    leg(11.0f, -1.0f, 0.0f);
    leg(11.0f, 1.0f, 3.14159f);
    leg(19.0f, -1.0f, 3.14159f);
    leg(19.0f, 1.0f, 0.0f);
    return g.m;
}

// ===================== THE POND TURTLE ======================================
inline constexpr int kTurtleFrames = 6;
inline VoxModel turtleFrame(int f) {
    const int L = 11, W = 9, H = 5;
    RgGrid g(W, L, H);
    const uint8_t shell0 = g.add(66, 72, 44), shell1 = g.add(82, 86, 52), seam = g.add(132, 126, 70);
    const uint8_t plastron = g.add(196, 172, 88), skin = g.add(78, 86, 58), stripe = g.add(188, 176, 72);
    const uint8_t eye = g.add(24, 22, 16);
    const float ph = 6.2831853f * float(f) / float(kTurtleFrames);
    const float mid = float(W) * 0.5f;
    // THE CARAPACE: a dome over y 2..9, scute seams in a grid of pale lines
    for (int y = 2; y <= 9; ++y) {
        const float t = (float(y) - 5.5f) / 4.0f;
        const float rx = 3.6f * std::sqrt(std::max(0.0f, 1.0f - t * t * 0.7f));
        rgSection(g, y, mid, rx, 0.6f, 3.4f * std::sqrt(std::max(0.05f, 1.0f - t * t * 0.8f)),
                  [&](int x, int yy, int z, float dx, float dz) {
                      if (dz < -0.45f) { g.put(x, yy, z, plastron); return; }
                      const bool s = (yy == 4 || yy == 7) || (std::fabs(dx) > 0.3f && std::fabs(dx) < 0.45f);
                      g.put(x, yy, z, s ? seam : (rgHash(x, yy, z, 0x7E2u) < 0.6f ? shell0 : shell1));
                  });
    }
    // THE HEAD, bobbing in and out, with the slider's yellow stripes
    const float reach = 0.5f + 0.5f * std::sin(ph);
    const int hy = int(std::round(1.4f - reach * 1.2f));
    for (int y = hy; y <= 2; ++y)
        for (int x = int(mid) - 1; x <= int(mid); ++x) {
            g.put(x, y, 1, skin);
            g.put(x, y, 2, (y == hy) ? skin : stripe);
        }
    g.put(int(mid) - 2, hy, 2, eye);
    g.put(int(mid) + 1, hy, 2, eye);
    // FOUR LEGS paddling in diagonal pairs, and a stub of tail
    auto leg = [&](int y0, int sideS, float phase) {
        const int sw = int(std::round(std::sin(ph + phase) * 1.0f));
        const int x = int(mid) + sideS * 4 - (sideS < 0 ? 1 : 0);
        g.put(x, y0 - sw, 0, skin);
        g.put(x, y0 - sw, 1, skin);
        g.put(x + sideS, y0 - sw, 0, stripe);
    };
    leg(3, -1, 0.0f);
    leg(3, 1, 3.14159f);
    leg(8, -1, 3.14159f);
    leg(8, 1, 0.0f);
    g.put(int(mid), 10, 1, skin);
    return g.m;
}

// THE HOOK loadStrip asks first: true, with `out` filled, if `dir` names a
// generated strip. By the directory's last component, so the life root it is
// joined to cannot matter.
inline bool reptileFrame(const std::string &dir, int f, VoxModel *out) {
    const size_t cut = dir.find_last_of("/\\");
    const std::string leaf = cut == std::string::npos ? dir : dir.substr(cut + 1);
    if (leaf == "gen_alligator") { *out = alligatorFrame(f); return true; }
    if (leaf == "gen_turtle") { *out = turtleFrame(f); return true; }
    return false;
}

}  // namespace reptilegen
}  // namespace v2
