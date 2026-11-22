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
#include <vector>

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
// afloat (user 2026-11-20: "the turtle seems to just be walking on water... remove the legs when the turtle is on water...
// it should float on water... bob up and down"): the same turtle with its legs drawn in under the shell -- what
// Bunnies::putSkunk draws while it swims (gen_turtle_float, one frame, the head out)
inline VoxModel turtleFrame(int f, bool afloat = false) {
    // THE RED-EARED SLIDER (user 2026-09-30: "improve the model of the turtle.
    // I want the shell to be a light brownish color. I want it to be the turtle
    // with the red color near its eye") -- Trachemys scripta elegans, the
    // slider of every southern slough: a low domed shell of light tan-brown
    // plates with darker seams and a paler rim, a yellow plastron, green skin
    // striped yellow, and the red bar behind each eye it is named for.
    //
    // TEN WIDE (see the note this replaced: on nine the left legs fell off the
    // grid). The midline is the 4|5 boundary and every pair (4,5) (3,6) ...
    // (0,9) is a mirror. Nose at y = 0, plastron on z = 0.
    const int L = 12, W = 10, H = 5;
    RgGrid g(W, L, H);
    const uint8_t shell0 = g.add(156, 124, 80), shell1 = g.add(142, 112, 72), shell2 = g.add(166, 134, 88);
    const uint8_t seam = g.add(98, 74, 46), rim = g.add(184, 154, 100), plastron = g.add(222, 198, 92);
    const uint8_t skin0 = g.add(78, 108, 54), skin1 = g.add(66, 94, 46), stripe = g.add(210, 200, 86);
    const uint8_t red = g.add(204, 44, 30), eye = g.add(22, 20, 16), claw = g.add(46, 40, 30);
    const float ph = 6.2831853f * float(f) / float(kTurtleFrames);
    const float mid = float(W) * 0.5f;   // 5.0: between columns 4 and 5
    auto skin = [&](int x, int y, int z) { return rgHash(x, y, z, 0x7E31u) < 0.6f ? skin0 : skin1; };

    // -- THE CARAPACE: y 3..10, a low dome, the plates outlined in a darker seam
    //    (a spine row down the middle, four costal plates a side), the marginal
    //    plates round the edge paler, and the yellow plastron under it all
    for (int y = 3; y <= 10; ++y) {
        const float t = (float(y) - 6.5f) / 4.0f;                 // -1 front .. +1 back
        const float rx = 3.9f * std::sqrt(std::max(0.0f, 1.0f - t * t * 0.55f));
        const float h = 3.3f * std::sqrt(std::max(0.05f, 1.0f - t * t * 0.75f));
        rgSection(g, y, mid, rx, 0.6f, h, [&](int x, int yy, int z, float dx, float dz) {
            if (dz < -0.5f) { g.put(x, yy, z, plastron); return; }
            const float ex = std::fabs(dx);
            uint8_t c;
            if (ex > 0.82f || (dz < -0.15f && ex > 0.6f) || yy == 3 || yy == 10) c = rim;   // the marginal plates
            else if ((yy == 5 || yy == 8) || (ex > 0.24f && ex < 0.36f)) c = seam;          // the seams
            else { const float hh = rgHash(x, yy, z, 0x7E30u); c = hh < 0.45f ? shell0 : hh < 0.8f ? shell1 : shell2; }
            g.put(x, yy, z, c);
        });
    }
    // -- THE HEAD, out and in on its neck: green, striped yellow down the side
    //    and chin, a dark eye, and the RED behind it
    const float reach = 0.5f + 0.5f * std::sin(ph);
    const int hy = int(std::lround(1.3f - reach * 1.3f));   // 0 out .. 1 drawn back
    for (int y = hy; y <= 3; ++y)
        for (int x = 4; x <= 5; ++x) {
            g.put(x, y, 1, (y == hy + 1) ? stripe : skin(x, y, 1));   // the chin stripe
            g.put(x, y, 2, skin(x, y, 2));
        }
    for (int s = 0; s < 2; ++s) {
        const int xo = s ? 6 : 3;   // the cheeks, mirrored
        g.put(xo, hy, 2, eye);
        g.put(xo, hy, 1, stripe);           // the yellow stripe under the eye
        g.put(xo, hy + 1, 2, red);          // THE RED EAR
        g.put(xo, hy + 1, 1, stripe);
        if (hy + 2 <= 3) g.put(xo, hy + 2, 1, skin(xo, hy + 2, 1));
    }
    // -- FOUR LEGS, MIRRORED, paddling in diagonal pairs: the striped upper leg
    //    under the rim (x 1 | 8), the foot out past it (x 0 | 9) with dark claws
    //    at its tip on the reach
    auto leg = [&](int y0, int side, float phase) {
        const float sv = std::sin(ph + phase);
        const int y = y0 - int(std::lround(sv));
        const int xi = side < 0 ? 1 : W - 2, xo = side < 0 ? 0 : W - 1;
        g.put(xi, y, 0, skin(xi, y, 0));
        g.put(xi, y, 1, stripe);
        g.put(xo, y, 0, skin(xo, y, 0));
        g.put(xo, y + (y0 < 6 ? -1 : 1), 0, sv > 0.3f ? claw : skin(xo, y, 0));
    };
    if (!afloat) {
        leg(4, -1, 0.0f);
        leg(4, 1, 3.14159f);
        leg(9, -1, 3.14159f);
        leg(9, 1, 0.0f);
    }
    // -- THE TAIL, a short point out from under the back of the shell
    g.put(4, 11, 1, skin(4, 11, 1));
    g.put(5, 11, 1, skin(5, 11, 1));
    return g.m;
}

// ===================== THE SNAKES ===========================================
//
// (user 2026-09-30: "I want you to procedurally generate the cobra snake and
//  the grass snake.")
//
// ONE BODY, SWEPT ALONG A CURVE. A snake is a tube: a centreline from the snout
// back to the tail tip, a radius along it (the head a little broader than the
// neck, the middle thickest, the tail tapering to a point), and every voxel
// within that radius of the line is snake. The SLITHER is the line itself -- a
// sideways S whose waves run back down the body as the frames go, which is how
// lateral undulation looks from above -- so the twelve frames are one wave
// travelling one wavelength. The marcher sim moves the animal; the strip only
// has to make the body flow.
//
//   GRASS SNAKE   Natrix natrix, what the hand-made model was: olive-green back
//       with dark bars down the flanks, a pale chequered belly, and the one
//       thing everybody knows it by -- the YELLOW COLLAR behind the head with a
//       black crescent after it. ~1.7 m at the life scale, a voxel or two thick,
//       its tongue flicking out on two of the twelve frames.
//   COBRA         the desert's hooded snake, as the hand-made one was: sandy tan
//       with brown mottling, the front third REARED -- head up at ~0.75 m, the
//       HOOD spread flat behind it (dark throat bands on its face) -- and the
//       rest of the body lying in S-coils on the sand. The raised part sways a
//       little and the tongue flicks; the hood breathes wider and narrower.
//
// Nose at y = 0, belly on z = 0, like every marcher strip (see the top).
inline constexpr int kSnakeFrames = 12;

struct SnPt { float x, y, z, r; };

// Sweep spheres of radius r along the points, painting each voxel once with
// paint(x, y, z, s, up) -- s the arc position 0 (snout) .. 1 (tail tip) of the
// nearest point, up how far above that point's centre the voxel is (-1..1).
template <class Paint>
inline void snSweep(RgGrid &g, const std::vector<SnPt> &pts, Paint paint) {
    const int n = int(pts.size());
    for (int z = 0; z < g.m.sz; ++z)
        for (int y = 0; y < g.m.sy; ++y)
            for (int x = 0; x < g.m.sx; ++x) {
                const float px = float(x) + 0.5f, py = float(y) + 0.5f, pz = float(z) + 0.5f;
                int best = -1;
                float bd = 1e9f;
                for (int i = 0; i < n; ++i) {
                    const SnPt &q = pts[size_t(i)];
                    const float dx = px - q.x, dy = py - q.y, dz = pz - q.z;
                    const float d = std::sqrt(dx * dx + dy * dy + dz * dz) - q.r;
                    if (d < bd) bd = d, best = i;
                }
                if (best < 0 || bd > 0.0f) continue;
                const SnPt &q = pts[size_t(best)];
                paint(x, y, z, float(best) / float(std::max(1, n - 1)), (pz - q.z) / std::max(0.5f, q.r));
            }
}

// THE FORKED TONGUE, OUT PAST THE SNOUT (user 2026-11-21: "the tongue still doesnt come out of the snakes... implement
// this feature across all 3 snakes"): the grass snake's and the cobra's were painted ON the snout's own front cell (the
// nose is at y = 0, the grid's first row -- there was no row ahead of it to flick into), and the cottonmouth had none.
// Now every snake's frames carry kSnTongueRoom rows of room ahead of the nose, and the tongue flicks out into them --
// a cell, then the whole forked length (the stem and the two tips either side), then a cell, three frames in six; empty
// the rest. A bright red so it reads at a distance on sand, grass or mud.
// ...FIVE VOXELS OUT (user 2026-11-21: "can you make the snakes tongue come out 5 voxels instead of 2"): four of stem and
// the fork's two tips at the end; out 2, all 5, back to 3, three frames in six
inline constexpr int kSnTongueRoom = 5;
inline int snTongueOut(int k) {   // cells out on step k of the six
    k = ((k % 6) + 6) % 6;
    return k == 1 ? 2 : k == 2 ? kSnTongueRoom : k == 3 ? 3 : 0;
}
// `a` the snake as drawn (nose on y = 0), (hx, hz) the snout's column and height, `k` the flick's step
inline VoxModel snWithTongue(const VoxModel &a, int k, int hx, int hz, uint8_t tongue) {
    const int R = kSnTongueRoom;
    VoxModel m;
    m.sx = a.sx, m.sy = a.sy + R, m.sz = a.sz, m.pal = a.pal;
    m.m.assign(size_t(m.sx) * size_t(m.sy) * size_t(m.sz), 0);
    for (int z = 0; z < a.sz; ++z)
        for (int y = 0; y < a.sy; ++y)
            for (int x = 0; x < a.sx; ++x) m.m[size_t(x) + size_t(y + R) * m.sx + size_t(z) * m.sx * m.sy] = a.at(x, y, z);
    auto put = [&](int x, int y, int z) {
        if (x < 0 || y < 0 || z < 0 || x >= m.sx || y >= m.sy || z >= m.sz) return;
        m.m[size_t(x) + size_t(y) * m.sx + size_t(z) * m.sx * m.sy] = tongue;
    };
    const int out = snTongueOut(k);
    for (int i = 1; i <= out && i < R; ++i) put(hx, R - i, hz);   // the stem, out of the mouth
    if (out >= R) put(hx - 1, 0, hz), put(hx + 1, 0, hz);   // all the way out: the fork's two tips
    return m;
}

inline VoxModel grassSnakeFrame(int f) {
    const int L = 17, W = 5, H = 3;
    RgGrid g(W, L, H);
    const uint8_t olive0 = g.add(108, 118, 70), olive1 = g.add(96, 106, 64), bar = g.add(52, 56, 36);
    const uint8_t belly0 = g.add(206, 206, 190), belly1 = g.add(70, 72, 64), collar = g.add(236, 206, 64);
    const uint8_t crescent = g.add(26, 26, 22), eye = g.add(18, 16, 14), tongue = g.add(200, 36, 48);
    const float ph = 6.2831853f * float(f) / float(kSnakeFrames);
    const float mid = float(W) * 0.5f;
    // the centreline: the S grows from nothing at the head to its full swing mid-body
    std::vector<SnPt> pts;
    const float len = 16.2f;
    for (float a = 0.0f; a <= len; a += 0.25f) {
        const float t = a / len;
        const float amp = 1.3f * std::min(1.0f, t * 2.2f) * (1.0f - 0.35f * t);
        const float r = t < 0.07f ? 0.95f : t < 0.12f ? 0.72f : 0.62f + 0.36f * std::sin(std::min(1.0f, t * 1.15f) * 3.14159f) * (1.0f - t);
        pts.push_back({mid + amp * std::sin(ph - a * 0.62f), 0.55f + a, t < 0.08f ? 0.95f : 0.62f, std::max(0.35f, r)});
    }
    snSweep(g, pts, [&](int x, int y, int z, float s, float up) {
        uint8_t c = rgHash(x, y, z, 0x5A7u) < 0.6f ? olive0 : olive1;
        if (up < -0.3f) c = ((x + y) & 1) ? belly0 : belly1;               // the chequered belly
        else if (s > 0.13f && s < 0.9f && (y % 3) == 0 && z == 0) c = bar;  // dark bars low on the flanks
        if (y == 2 && up >= -0.3f) c = collar;                               // THE YELLOW COLLAR
        if (y == 3 && up >= -0.3f) c = crescent;                             // ...and the black behind it
        g.put(x, y, z, c);
    });
    // the eyes, either side of the head, and the tongue flicking out ahead of the snout (snWithTongue)
    g.put(int(mid) - 1, 0, 1, eye);
    g.put(int(mid) + 1, 0, 1, eye);
    return snWithTongue(g.m, f, int(std::floor(pts[0].x)), 0, tongue);
}

inline VoxModel cobraFrame(int f) {
    const int L = 19, W = 11, H = 9;
    RgGrid g(W, L, H);
    const uint8_t tan0 = g.add(198, 162, 108), tan1 = g.add(182, 146, 94), mottle = g.add(128, 96, 62);
    const uint8_t belly = g.add(226, 206, 160), band = g.add(70, 50, 34), eye = g.add(16, 14, 12);
    const uint8_t tongue = g.add(200, 36, 48);   // (red, 2026-11-21 -- the dark one was lost against its face)
    const float ph = 6.2831853f * float(f) / float(kSnakeFrames);
    const float mid = float(W) * 0.5f;
    const float sway = 0.45f * std::sin(ph);           // the reared part weaving
    const float breathe = 0.5f + 0.5f * std::sin(ph * 2.0f + 1.0f);
    std::vector<SnPt> pts;
    // THE REARED FRONT: head up high, neck curving down and back to the ground
    const SnPt head{mid + sway, 1.2f, 7.4f, 0.95f};
    const SnPt bend{mid + sway * 0.6f, 3.4f, 4.3f, 0.85f};
    const SnPt foot{mid, 6.2f, 0.9f, 0.95f};
    for (float t = 0.0f; t <= 1.0f; t += 0.05f) {   // a quadratic through the bend
        const float u = 1.0f - t;
        pts.push_back({u * u * head.x + 2 * u * t * bend.x + t * t * foot.x,
                       u * u * head.y + 2 * u * t * bend.y + t * t * foot.y,
                       u * u * head.z + 2 * u * t * bend.z + t * t * foot.z, 0.95f - 0.1f * t});
    }
    const size_t reared = pts.size();
    // ...AND THE REST ON THE SAND, in slow S-coils, tapering to the tail
    const float len = 12.2f;
    for (float a = 0.25f; a <= len; a += 0.25f) {
        const float t = a / len;
        pts.push_back({mid + 2.6f * std::sin(ph * 0.5f + a * 0.55f) * std::min(1.0f, a / 2.0f),
                       foot.y + a * 0.97f, 0.9f - 0.2f * t, std::max(0.4f, 1.05f - 0.65f * t)});
    }
    const float n = float(pts.size() - 1);
    snSweep(g, pts, [&](int x, int y, int z, float s, float up) {
        uint8_t c = rgHash(x, y, z, 0xC0Bu) < 0.62f ? tan0 : tan1;
        if (rgHash(x, y, z, 0xC0Cu) < 0.14f) c = mottle;
        if (up < -0.35f && s > float(reared) / n) c = belly;
        (void)s;
        g.put(x, y, z, c);
    });
    // THE HOOD: a flat disc spread either side of the neck, behind the head
    const float hw = 2.4f + 0.8f * breathe;
    for (int z = 3; z <= 7; ++z) {
        const float t = (float(z) - 3.0f) / 4.0f;                   // 0 bottom .. 1 top
        const float half = hw * std::sin((0.15f + 0.85f * t) * 3.14159f * 0.9f);
        const float cx = mid + sway * (0.6f + 0.4f * t);
        const int y = t > 0.6f ? 2 : 3;
        for (int x = int(std::floor(cx - half)); x <= int(std::ceil(cx + half)); ++x) {
            if (x < 0 || x >= W) continue;
            // its face toward you: pale, with two dark throat bands
            g.put(x, y, z, (z == 4 || z == 5) && std::fabs(float(x) + 0.5f - cx) < 1.3f ? band : belly);
            g.put(x, y + 1, z, rgHash(x, y, z, 0xC0Du) < 0.2f ? mottle : tan0);   // and tan behind
        }
    }
    // the eyes and the flicking tongue, out ahead of the reared head (snWithTongue)
    const int hx = int(std::floor(head.x));
    g.put(hx - 1, 0, 7, eye);
    g.put(hx + 1, 0, 7, eye);
    return snWithTongue(g.m, f, hx, 7, tongue);
}

// ===================== THE COTTONMOUTH =========================================
//
// (user 2026-09-30: "add procedural cottonmouth snake" -- Agkistrodon
// piscivorus, the water moccasin of Congaree's sloughs.) The same swept tube as
// the grass snake, made into a pit viper: HEAVY -- thick through the body, a
// broad flat triangular head on a narrow neck, a short tail that tapers fast --
// dark olive-brown with wider black crossbands (faint on an old one), a dark
// belly, a pale lip line under a dark mask through the eye, and the thing it is
// named for: on the threat frames the mouth gapes open and the inside is
// cotton white. It swims and suns at the water's edge.
inline VoxModel cottonmouthFrame(int f) {
    const int L = 16, W = 6, H = 4;
    RgGrid g(W, L, H);
    const uint8_t olive0 = g.add(72, 62, 44), olive1 = g.add(60, 52, 38), band = g.add(30, 27, 22);
    const uint8_t belly0 = g.add(52, 46, 36), belly1 = g.add(88, 80, 60), lip = g.add(206, 192, 156);
    const uint8_t mask = g.add(22, 20, 16), eye = g.add(14, 12, 10), cotton = g.add(244, 242, 234);
    const uint8_t tongueC = g.add(200, 36, 48);
    const float ph = 6.2831853f * float(f) / float(kSnakeFrames);
    const float mid = float(W) * 0.5f;
    const bool gape = (f % 6) == 3 || (f % 6) == 4;   // the threat display, two frames in six
    // THE CENTRELINE: a slower, flatter S than the grass snake's, the head held
    // up a little on the gaping frames
    std::vector<SnPt> pts;
    const float len = 14.8f;
    for (float a = 0.0f; a <= len; a += 0.25f) {
        const float t = a / len;
        const float amp = 1.05f * std::min(1.0f, t * 2.0f) * (1.0f - 0.3f * t);
        // broad head, a pinched neck, the thick body, a short fast taper to the tail
        const float r = t < 0.06f ? 1.15f : t < 0.11f ? 0.78f
                        : t < 0.80f ? 0.92f + 0.30f * std::sin((t - 0.11f) / 0.69f * 3.14159f)
                                    : std::max(0.35f, 0.92f - (t - 0.80f) * 3.0f);
        const float lift = gape ? std::max(0.0f, 1.0f - t * 8.0f) * 0.9f : 0.0f;
        pts.push_back({mid + amp * std::sin(ph - a * 0.55f), 0.6f + a, 1.05f + lift, std::max(0.35f, r)});
    }
    snSweep(g, pts, [&](int x, int y, int z, float s, float up) {
        uint8_t c = rgHash(x, y, z, 0xC077u) < 0.6f ? olive0 : olive1;
        // the crossbands, wide and ragged, every three voxels down the body
        if (s > 0.10f && ((y + (rgHash(0, y, 0, 0xC078u) < 0.3f ? 1 : 0)) % 3) == 0) c = band;
        if (up < -0.35f) c = rgHash(x, y, z, 0xC079u) < 0.7f ? belly0 : belly1;   // the dark mottled belly
        if (s < 0.06f) {
            if (up < -0.1f) c = lip;        // the pale lips under the head
            else if (up < 0.35f) c = mask;  // the dark mask through the eyes
        }
        g.put(x, y, z, c);
    });
    // the eyes, in the mask
    const int hx = int(std::floor(pts[0].x));
    const int hz = int(std::floor(pts[0].z));
    g.put(hx - 1, 1, hz, eye);
    g.put(hx + 1, 1, hz, eye);
    // THE COTTON MOUTH: the jaws open at the snout and the white inside shows
    if (gape) {
        g.put(hx, 0, hz, cotton);
        g.put(hx - 1, 0, hz, cotton);
        g.put(hx, 0, std::max(0, hz - 1), cotton);
        g.put(hx, 1, std::max(0, hz - 1), cotton);
    }
    // ...and its tongue, flicked between the gapes (steps 5, 0, 1 of six: the jaws are open on 3 and 4)
    return snWithTongue(g.m, f + 2, hx, hz, tongueC);
}

// ===================== THE DESERT'S SMALL ONES ===============================
//
// (user 2026-09-30: "procedurall generate the gecko and the scorpion.")
//
// The desert is Organ Pipe Cactus NM (the Sonoran), so the two are its own:
//
//   WESTERN BANDED GECKO  Coleonyx variegatus: soft, pale cream-yellow skin
//       crossed by broad chocolate-brown bands (head, body and a ringed tail),
//       a big head with large dark eyes, slender legs held splayed. It walks
//       with the lizard's sway -- diagonal legs together, the body and tail
//       swinging the other way -- over the row's seven frames.
//   DESERT HAIRY SCORPION  Hadrurus arizonensis, the largest scorpion in North
//       America and an Organ Pipe resident: pale yellow legs, claws and tail,
//       a darker olive-brown back, the thick five-segment tail arched up over
//       the back with the dark-tipped sting pointing forward, claws held out
//       ahead. Eight legs in the alternating-tetrapod gait over four frames.
//
// Both at the life scale the hand-made ones had (7x13x4 and 7x11x6), nose /
// claws at y = 0, feet on z = 0.
inline constexpr int kGeckoFrames = 7, kScorpionFrames = 4;

// `green`: the WOODS' gecko (user 2026-09-30: "make the gecko green outside of
// the desert") -- a bright green day-gecko coat flecked orange-red in place of
// the banded one, same body and walk. The desert keeps the banded gecko.
inline VoxModel geckoFrame(int f, bool green = false) {
    const int L = 13, W = 7, H = 4;
    RgGrid g(W, L, H);
    const uint8_t cream0 = green ? g.add(96, 184, 58) : g.add(232, 206, 150);
    const uint8_t cream1 = green ? g.add(84, 168, 50) : g.add(222, 192, 136);
    const uint8_t band = green ? g.add(214, 82, 40) : g.add(104, 64, 40);
    const uint8_t belly = green ? g.add(214, 226, 150) : g.add(242, 230, 204);
    const uint8_t eye = g.add(28, 22, 18);
    const uint8_t toe = green ? g.add(120, 190, 80) : g.add(214, 180, 130);
    const float ph = 6.2831853f * float(f) / float(kGeckoFrames);
    const float mid = 3.5f;
    auto sway = [&](float y) { return std::sin(ph - y * 0.5f) * (0.15f + 0.07f * y); };
    // the bands: head, shoulders, mid-back, hips, then rings down the tail
    auto banded = [&](int y) { return y == 2 || y == 4 || y == 6 || y == 9 || y == 11; };
    for (int y = 0; y < L; ++y) {
        const float fy = float(y);
        float rx, h, z0 = 0.6f;
        if (fy < 2.6f) rx = 1.25f + 0.25f * fy / 2.6f, h = 1.6f;          // the broad head
        else if (fy < 3.4f) rx = 1.0f, h = 1.3f;                            // the neck
        else if (fy < 8.0f) rx = 1.45f, h = 1.5f;                           // the body
        else rx = std::max(0.5f, 1.2f - (fy - 8.0f) * 0.17f), h = std::max(0.8f, 1.3f - (fy - 8.0f) * 0.1f);   // the tail
        rgSection(g, y, mid + sway(fy), rx, z0, h, [&](int x, int yy, int z, float, float dz) {
            const bool mark = green ? (rgHash(x, yy, z, 0x6EC2u) < 0.12f && yy > 2) : banded(yy);
            uint8_t c = mark ? band : (rgHash(x, yy, z, 0x6EC1u) < 0.6f ? cream0 : cream1);
            if (dz < -0.45f) c = belly;
            g.put(x, yy, z, c);
        });
    }
    // the big eyes, high on the sides of the head
    const int hx = int(std::floor(mid + sway(1.0f)));
    g.put(hx - 1, 1, 1, eye);
    g.put(hx + 1, 1, 1, eye);
    // FOUR LEGS, splayed, diagonal pairs stepping together
    auto leg = [&](float y0, int side, float phase) {
        const float s = std::sin(ph + phase);
        const int y = int(std::lround(y0 - s * 0.9f));
        const int x0 = int(std::floor(mid + sway(y0))) + (side < 0 ? -2 : 1);
        const int xf = x0 + (side < 0 ? -1 : 1);
        g.put(x0, y, 0, cream1);
        g.put(xf, y, 0, toe);
        if (s > 0.6f) g.put(xf, y, 1, toe);   // the foot lifted mid-stride
    };
    leg(3.0f, -1, 0.0f);
    leg(3.0f, 1, 3.14159f);
    leg(7.0f, -1, 3.14159f);
    leg(7.0f, 1, 0.0f);
    return g.m;
}

inline VoxModel scorpionFrame(int f) {
    const int L = 11, W = 7, H = 6;
    RgGrid g(W, L, H);
    // RED (user 2026-09-30: "make the scorpion red"): claws, legs and tail a
    // warm red, the back a deep maroon, the sting near black.
    const uint8_t pale0 = g.add(192, 58, 40), pale1 = g.add(172, 48, 34), back = g.add(118, 30, 24);
    const uint8_t back1 = g.add(100, 24, 20), sting = g.add(34, 18, 14), eye = g.add(16, 10, 8);
    const int ph = f % kScorpionFrames;
    auto pale = [&](int x, int y, int z) { return rgHash(x, y, z, 0x5C0Au) < 0.6f ? pale0 : pale1; };
    // THE BODY: carapace (y 3-4) and the broad back (y 5-7), dark on top, pale beneath
    for (int y = 3; y <= 7; ++y)
        for (int x = 2; x <= 4; ++x) {
            g.put(x, y, 0, pale(x, y, 0));
            g.put(x, y, 1, ((x + y) & 1) ? back : back1);
        }
    g.put(3, 3, 2, eye);            // the median eyes, a dark spot on the carapace (flush, not a block)
    // THE CLAWS: arms from the carapace forward, a two-voxel pincer each side, opening and closing
    const int open = (ph == 1 || ph == 2) ? 1 : 0;
    for (int side = -1; side <= 1; side += 2) {
        const int ax = side < 0 ? 2 : 4;
        const int cx = side < 0 ? 1 : 5;
        g.put(ax, 2, 1, pale(ax, 2, 1));
        g.put(cx, 1, 1, pale(cx, 1, 1));
        g.put(cx, 0, 1, pale(cx, 0, 1));
        g.put(cx - side, 0, 1 + open, pale(cx - side, 0, 1));   // the movable finger
    }
    // THE TAIL: five segments rising from the back, arched over it, the sting forward
    const int tail[6][3] = {{3, 8, 1}, {3, 9, 2}, {3, 9, 3}, {3, 9, 4}, {3, 8, 5}, {3, 7, 5}};
    for (int k = 0; k < 6; ++k) g.put(tail[k][0], tail[k][1], tail[k][2], k < 5 ? pale(3, tail[k][1], tail[k][2]) : sting);
    g.put(3, 6, 4, sting);          // the curved barb, hooked down and forward
    if (ph == 3) g.put(3, 10, 3, pale(3, 10, 3));   // the tail flexing back a little on the step
    // EIGHT LEGS in the alternating tetrapod: L1 R2 L3 R4 together, then the others
    for (int k = 0; k < 4; ++k) {
        const int y = 3 + k;
        for (int side = -1; side <= 1; side += 2) {
            const bool setA = ((k & 1) == 0) == (side < 0);
            const bool up = setA ? (ph < 2) : (ph >= 2);
            const int x1 = side < 0 ? 1 : 5, x2 = side < 0 ? 0 : 6;
            const int reach = up ? (k < 2 ? -1 : 1) : 0;   // the lifted legs swing
            g.put(x1, y, 1, pale(x1, y, 1));
            g.put(x2, std::max(0, std::min(L - 1, y + reach)), up ? 1 : 0, pale(x2, y, 0));
        }
    }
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
    if (leaf == "gen_turtle_float") { *out = turtleFrame(1, /*afloat=*/true); return true; }   // (frame 1: the head out)
    if (leaf == "gen_grasssnake") { *out = grassSnakeFrame(f); return true; }
    if (leaf == "gen_cobra") { *out = cobraFrame(f); return true; }
    if (leaf == "gen_cottonmouth") { *out = cottonmouthFrame(f); return true; }
    if (leaf == "gen_gecko") { *out = geckoFrame(f); return true; }
    if (leaf == "gen_greengecko") { *out = geckoFrame(f, true); return true; }
    if (leaf == "gen_scorpion") { *out = scorpionFrame(f); return true; }
    return false;
}

}  // namespace reptilegen
}  // namespace v2
