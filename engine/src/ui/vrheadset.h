#pragma once
// ---------------------------------------------------------------------------
// vrheadset.h -- THE VR HEADSET ON THE DECK (vr.bat, --deck-vr).
//
// (user 2026-11-05: "design a headset and put it inside the voxelbit lighting engine? this isnt made of voxels though.
//  the headset. give me a vr.bat file that opens up the asset editor but in cinema mode and centered on the headset.
//  make it levitate off the ground.")
//
// THE FIRST THING IN THIS ENGINE THAT IS NOT VOXELS. Every other mesh here is voxel faces, and a face's normal is one
// of six axes (faceNormal in the shaders) -- so a smooth mesh needs its normals carried somewhere. They go in the tri
// pool, right after each triangle's packed word: every real triangle is followed by SEVEN zero-area ones (all three
// corners on one point, which no ray can hit), and the seven words those own hold the three vertex normals
// (octahedral, 16 bits a component) and the face normal (8 bits a component). The packed word says so with strand code
// kSmoothStrand -- a strand is only ever read for the grass families -- and its face direction is the face normal's
// main axis, so every pass that does not know about this (the probes, the shadow tests) still shades it sensibly.
// shaders/TraceRadiance.slang smoothTriNormals reads them back.
//
// THE DESIGN is "Halo" from the web mockups of the same day: a raked wrap-around visor in gloss white plastic, a
// titanium bezel, a piano-black front with an LED line and four cameras, a rubber face cushion, one unbroken ring band
// with a run of discrete LEDs down its outside, a rubber cradle pad, three status LEDs at the back and a knurled
// titanium crown. Built at its real size, ~20 cm across.
//
// Authored in decimetres with y up and the visor facing +z (the mockups' units), scaled to metres at the end.
// ---------------------------------------------------------------------------
#include "world/voxelworld.h"   // VoxMesh, packTri, VOXEL_M

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <functional>
#include <vector>

namespace v2::vr {

// the base model's palette entries (1-based), one per surface
// (kLamp: the showcase's overhead light -- vr.bat 2026-11-06, see buildLamp)
// (2026-11-06, "the headset design doesnt match the one in the webgpu version. make it match": the page's materials --
//  kTitan is the page's BEZEL now, a warm white (the bezel and the crown), kRubber its dark fabric, kLed the LEFT ear
//  ring's red and kLime the right's; and the studio round it, buildStudio: kSoft its soft boxes, kDome the room, kFloor
//  and kSoil the page's floor and the soil disc under the trees)
enum Surface : int { kWhite = 1, kBlack, kRubber, kTitan, kLens, kLed, kLamp, kLime, kSoft, kDome, kFloor, kSoil, kCapRed, kCapLime,
                     kSky1, kSky2, kSky3, kStrap, kSurfaceCount = kStrap };   // (kStrap: the back strap -- its weave, 11-06)   // (kCapRed, kCapLime: the Corne's keycaps; kSky*: buildCove)
// their authored colours -- odd values on purpose, so an exact match in the shared palette is only ever ours
inline const std::array<std::array<uint8_t, 4>, kSurfaceCount> kSurfaceRgb = {{
    {236, 237, 234, 255},   // gloss white plastic (the page's shell, 0xf0f0ec)
    {7, 8, 10, 255},        // piano black (the page's glass)
    {14, 15, 19, 255},      // the face fabric (the page's 0x0e0f12)
    {219, 220, 213, 255},   // the bezel and the crown (the page's 0xdcdcd6)
    {4, 5, 9, 255},         // camera glass (no cameras since 11-05)
    {254, 42, 31, 255},     // the LEFT ear ring, red (the page's 0xff2a1f -- back from white, user 2026-11-06)
    {255, 243, 227, 255},   // the lamp's warm white
    {140, 254, 27, 255},    // the right ear ring, lime (the page's 0x8cff1a)
    {250, 248, 243, 255},   // the studio's soft boxes
    // (an off-white, not a white -- 2026-11-06, the sunlit room: "theres way too much exposer". Sun let into a closed room
    //  of a 0.85 white comes back ~1 / (1 - 0.85) = 6.7 times over and washes every colour out; at ~0.6 it is 2.5)
    {178, 194, 214, 255},   // the floor: THE SKY'S PALE BLUE-GREY (user 2026-11-06: "maybe make the floor match the color of the sky more" -- was off-white 206,206,201; it fades into the horizon at its edge, Trace.cs.slang floorFade)
    {18, 19, 22, 255},      // the floor (the page's 0x121316)
    {240, 238, 234, 255},   // the podiums -- WHITE (2026-11-06: "make the scene white instead of tan"; was pale wood)
    {216, 38, 42, 255},     // the Corne's left keycaps (the mockup's #d8262a)
    {143, 224, 26, 255},    // ...and its right (#8fe01a)
    // THE SKY (user 2026-11-06: "make the sky blue"): the cove's walls and dome in three bands -- pale at the horizon,
    // a clear blue above it, deeper overhead
    {17, 23, 31, 255},      // kSky1: the sky's surface -- DARK, so the sun hardly adds to it; its colour is its glow
    {146, 188, 231, 255},   // (kSky2, kSky3: the bands of before, unused)
    {105, 158, 224, 255},
    {234, 235, 231, 255},   // kStrap: the back strap's white (its own entry, so the shader weaves it and not the shell)
}};
// ...and how each one reflects (roughness, F0)
inline const float kSurfaceRough[kSurfaceCount] = {0.2f, 0.035f, 0.92f, 0.3f, 0.02f, 0.3f, 0.5f, 0.3f, 0.9f, 0.9f, 0.85f, 0.55f, 0.45f, 0.45f,
                                                   1.0f, 0.95f, 0.95f, 0.7f};
inline const float kSurfaceSpec[kSurfaceCount] = {0.05f, 0.06f, 0.02f, 0.05f, 0.08f, 0.04f, 0.02f, 0.04f, 0.02f, 0.02f, 0.03f, 0.02f, 0.04f, 0.04f,
                                                  0.01f, 0.02f, 0.02f, 0.02f};

constexpr uint8_t kSmoothStrand = 31;   // must match TraceRadiance.slang
constexpr int kWordsPerTri = 8;         // the packed word + 7 of normals (see the note above)
constexpr float kFloatM = 1.3f;         // how high over the deck it hangs

struct Built {
    VoxMesh mesh;
    int sx = 0, sy = 0, sz = 0;   // its box, in voxels
    size_t realTris = 0;
    Vec3 origin{0.0f, 0.0f, 0.0f};   // where the authored (0, 0, 0) landed in the box, in metres
    // the ear rings' lights (buildHeadset): points round each ring, in the box (metres) -- 0 the left (red), 1 the right
    std::vector<Vec3> ringPts[2];
    // ...and each ring's middle and its two in-plane axes, in the AUTHORED units (the light's chase round it --
    // Trace.cs.slang ringChase reads the hit in the same frame, through the panel's origin and scale)
    Vec3 ringC[2], ringEx[2], ringEy[2];
};

namespace detail {

inline float sgnPow(float v, float p) { return std::copysign(std::pow(std::fabs(v), p), v); }

// one part: an indexed mesh and the surface it is made of
struct Part {
    std::vector<Vec3> p;
    std::vector<uint32_t> idx;
    int surface = kWhite;
};

// (THE NOSE NOTCH BACK, in every part the visor body shapes -- user 2026-11-06: "make the front glass match the nose indent
//  of the eye cushion": the shell, the front glass and the face panel lifted alike at the bottom middle, 0.11 up, ~0.10
//  either side; was 0, the page's, 11-05)
// (...SMOOTHER, user the same day: "make the curve around the nose smoother on the cushion and on the green/red fabric": the
//  bell 0.10 -> 0.15 wide -- gentler sides, a rounder top, the same 0.11 lift)
constexpr float kRBend = 1.2f, kNoseH = 0.11f, kNoseW = 0.15f, kWarp = 0.25f, kRake = 0.05f;
inline Vec3 bendP(Vec3 v, float R) {
    const float th = v.x / R, r = R + v.z;
    return Vec3(r * std::sin(th), v.y, r * std::cos(th) - R);
}
// the visor body: a nose notch under its middle, a rake (top forward), a vertical curve and the wrap round the face
inline std::function<Vec3(Vec3)> body(float bRef) {
    return [bRef](Vec3 v) {
        // (THE NOSE LIFT FULL ACROSS THE BOTTOM BAND -- user 2026-11-06: "the nose cushion should be the same width all the
        //  rest of the cushion": the lift went as (y / b)^2, so the cushion's outer edge rose twice its inner edge's and the
        //  band thickened round the nose. Now it is whole below 0.6 b and fades out by 0.25 b up: the cushion's two edges,
        //  the shell's rim and the pane's foot all rise alike, so every band keeps its width round the arch)
        if (v.y < 0.0f) {
            float w = std::clamp((-v.y - 0.25f * bRef) / (0.35f * bRef), 0.0f, 1.0f);
            w = w * w * (3.0f - 2.0f * w);
            v.y += kNoseH * w * std::exp(-(v.x * v.x) / (kNoseW * kNoseW));
        }
        v.z += kRake * (v.y / 0.33f);
        v.z -= kWarp * v.y * v.y;
        return bendP(v, kRBend);
    };
}

// a closed squircle slab with rounded edges, built as inset rings so it is dense everywhere and bends smoothly
inline Part pillow(float a, float b, float n, float zf, float zb, float e, int surface,
                   const std::function<Vec3(Vec3)> &deform, int N = 160, int K = 10, int E = 8) {
    Part pt;
    pt.surface = surface;
    // (the SHORTER half-size: inset by the longer one, a slab deeper than wide -- the Corne's columns -- turned its inner
    //  rings inside out and threw a spike, user 2026-11-06: "theres a pointy artifact on the keyboard")
    const float d0 = std::min(a, b) - 0.003f;
    std::vector<std::pair<float, float>> prof;
    for (int k = 0; k <= K; ++k) prof.push_back({d0 - (d0 - e) * float(k) / float(K), zf});
    for (int i = 1; i <= E; ++i) {
        const float al = float(i) / float(E) * 1.5707963f;
        prof.push_back({e - e * std::sin(al), zf - e + e * std::cos(al)});
    }
    const float s0 = zf - e, s1 = zb + e;
    for (int i = 1; i < 3; ++i) prof.push_back({0.0f, s0 + (s1 - s0) * float(i) / 3.0f});
    for (int i = 0; i <= E; ++i) {
        const float al = 1.5707963f + float(i) / float(E) * 1.5707963f;
        prof.push_back({e - e * std::sin(al), zb + e + e * std::cos(al)});
    }
    for (int k = 1; k <= K; ++k) prof.push_back({e + (d0 - e) * float(k) / float(K), zb});
    for (const auto &[d, z] : prof)
        for (int j = 0; j < N; ++j) {
            const float ph = 6.2831853f * float(j) / float(N);
            pt.p.push_back(deform(Vec3((a - d) * sgnPow(std::cos(ph), 2.0f / n), (b - d) * sgnPow(std::sin(ph), 2.0f / n), z)));
        }
    const uint32_t R = uint32_t(prof.size()), NN = uint32_t(N);
    for (uint32_t r = 0; r + 1 < R; ++r)
        for (uint32_t j = 0; j < NN; ++j) {
            const uint32_t A = r * NN + j, B = r * NN + (j + 1) % NN, C = (r + 1) * NN + j, D = (r + 1) * NN + (j + 1) % NN;
            pt.idx.insert(pt.idx.end(), {A, C, B, B, C, D});
        }
    const uint32_t cf = uint32_t(pt.p.size());
    pt.p.push_back(deform(Vec3(0.0f, 0.0f, zf)));
    const uint32_t cb = uint32_t(pt.p.size());
    pt.p.push_back(deform(Vec3(0.0f, 0.0f, zb)));
    const uint32_t last = (R - 1) * NN;
    // THE CAPS ARE A STRIP ACROSS THE INNERMOST RING, not a fan from its middle (user 2026-11-06: "remove the crease in
    // the middle of the visor"): on a slab wider than tall that ring is a line ((a - b) long, 6 mm tall), and a fan's
    // triangles ran from the middle out to its ends -- long flat chords across the visor's bend, a crease. Ring point j
    // and N - j share an x (above and below), so the strip's quads are one step wide. (cf, cb stay, unused.)
    (void)cf, (void)cb;
    for (uint32_t j = 0; j < NN / 2; ++j) {
        const uint32_t t0 = j, t1 = j + 1, b0 = (NN - j) % NN, b1 = NN - j - 1;
        pt.idx.insert(pt.idx.end(), {b0, t0, t1, b0, t1, b1});
        pt.idx.insert(pt.idx.end(), {last + b0, last + t1, last + t0, last + b0, last + b1, last + t1});
    }
    return pt;
}

// A RING CUSHION (user 2026-11-06: "create hole cut outs in the cushions. cut outs for the ears and eyes"): pillow()'s
// superellipse slab, a, b its outer half-sizes and n its squareness, with a hole through it -- its wall w wide (inset w
// from the outline all round), zf to zb deep, every edge, outer and inner, rounded by e (<= w / 2 and the depth's half).
// The section is a closed loop, walked as pillow()'s is -- the front from the hole out, down the outside, the back in,
// up the inside -- so the faces turn out the way the slab's do.
inline Part ringPillow(float a, float b, float n, float w, float zf, float zb, float e, int surface,
                       const std::function<Vec3(Vec3)> &deform, int N = 160, int E = 8, int K = 6) {
    Part pt;
    pt.surface = surface;
    std::vector<std::pair<float, float>> prof;   // (d: in from the outline; z)
    auto arc = [&](float cd, float cz, float a0, float a1) {   // a quarter round, centre (cd, cz), from a0 to a1 (rad)
        for (int i = 0; i <= E; ++i) {
            const float al = a0 + (a1 - a0) * float(i) / float(E);
            prof.push_back({cd + e * std::cos(al), cz + e * std::sin(al)});
        }
    };
    auto line = [&](float d0, float z0, float d1, float z1) {   // the straight between two arcs (its ends theirs)
        for (int k = 1; k < K; ++k) {
            const float t = float(k) / float(K);
            prof.push_back({d0 + (d1 - d0) * t, z0 + (z1 - z0) * t});
        }
    };
    const float pi = 3.14159265f, hp = 1.5707963f;
    // the front, from the hole's edge out to the outline
    line(w - e, zf, e, zf);
    arc(e, zf - e, hp, pi);               // round the outer front edge
    line(0.0f, zf - e, 0.0f, zb + e);    // down the outside
    arc(e, zb + e, pi, pi + hp);          // round the outer back edge
    line(e, zb, w - e, zb);              // the back, in to the hole
    arc(w - e, zb + e, -hp, 0.0f);        // round the inner back edge
    line(w, zb + e, w, zf - e);          // up the inside of the hole
    arc(w - e, zf - e, 0.0f, hp);         // round the inner front edge (back to the front's start)
    for (const auto &[d, z] : prof)
        for (int j = 0; j < N; ++j) {
            const float ph = 6.2831853f * float(j) / float(N);
            pt.p.push_back(deform(Vec3((a - d) * sgnPow(std::cos(ph), 2.0f / n), (b - d) * sgnPow(std::sin(ph), 2.0f / n), z)));
        }
    const uint32_t Rr = uint32_t(prof.size()), NN = uint32_t(N);
    for (uint32_t r = 0; r < Rr; ++r) {   // (closed: the last ring joins the first)
        const uint32_t r1 = (r + 1) % Rr;
        for (uint32_t j = 0; j < NN; ++j) {
            const uint32_t A = r * NN + j, B = r * NN + (j + 1) % NN, C = r1 * NN + j, D = r1 * NN + (j + 1) % NN;
            pt.idx.insert(pt.idx.end(), {A, C, B, B, C, D});
        }
    }
    return pt;
}

// an arc-length parameterised Catmull-Rom curve
struct Curve {
    std::vector<Vec3> pts;
    std::vector<float> L;
    explicit Curve(const std::vector<Vec3> &ctl) {
        std::vector<Vec3> P;
        P.push_back(ctl.front());
        P.insert(P.end(), ctl.begin(), ctl.end());
        P.push_back(ctl.back());
        const int segs = int(ctl.size()) - 1, samp = 3000;
        for (int i = 0; i <= samp; ++i) {
            const float uu = float(i) / float(samp) * float(segs);
            const int k = std::min(int(uu), segs - 1);
            const float t = uu - float(k), t2 = t * t, t3 = t2 * t;
            const Vec3 p0 = P[size_t(k)], p1 = P[size_t(k) + 1], p2 = P[size_t(k) + 2], p3 = P[size_t(k) + 3];
            pts.push_back(0.5f * ((2.0f * p1) + (p2 - p0) * t + (2.0f * p0 - 5.0f * p1 + 4.0f * p2 - p3) * t2 +
                                  (3.0f * p1 - p0 - 3.0f * p2 + p3) * t3));
        }
        L.push_back(0.0f);
        for (size_t i = 1; i < pts.size(); ++i) L.push_back(L.back() + length(pts[i] - pts[i - 1]));
    }
    Vec3 at(float s) const {
        const float target = std::clamp(s, 0.0f, 1.0f) * L.back();
        const size_t hi = size_t(std::lower_bound(L.begin(), L.end(), target) - L.begin());
        if (hi == 0) return pts.front();
        if (hi >= L.size()) return pts.back();
        const size_t lo = hi - 1;
        const float f = (target - L[lo]) / std::max(1e-9f, L[hi] - L[lo]);
        return lerp(pts[lo], pts[hi], f);
    }
    Vec3 tan(float s) const { return normalize(at(std::min(1.0f, s + 1e-3f)) - at(std::max(0.0f, s - 1e-3f))); }
    void frame(float s, Vec3 *P, Vec3 *T, Vec3 *side, Vec3 *u2) const {
        *P = at(s);
        *T = tan(s);
        *side = normalize(cross(*T, Vec3(0.0f, 1.0f, 0.0f)));
        *u2 = normalize(cross(*side, *T));
    }
};

// a band along a curve, squircle cross-section (half thickness w, half height h * taper(t)), capped ends.
// `side` points inward on a loop run left-to-right round the back of the head, so outward is -side.
inline Part sweep(const Curve &c, float w, float h, float n, int S, int M, int surface, float t0 = 0.0f, float t1 = 1.0f,
                  const std::function<float(float)> &taper = nullptr,
                  const std::function<Vec3(float, Vec3, Vec3)> &offset = nullptr) {
    Part pt;
    pt.surface = surface;
    std::vector<Vec3> centre;
    for (int i = 0; i <= S; ++i) {
        const float t = t0 + (t1 - t0) * float(i) / float(S);
        Vec3 P, T, side, u2;
        c.frame(t, &P, &T, &side, &u2);
        if (offset) P += offset(t, side, u2);
        centre.push_back(P);
        const float hh = h * (taper ? taper(t) : 1.0f);
        for (int j = 0; j < M; ++j) {
            const float ph = 6.2831853f * float(j) / float(M);
            pt.p.push_back(P + side * (w * sgnPow(std::cos(ph), 2.0f / n)) + u2 * (hh * sgnPow(std::sin(ph), 2.0f / n)));
        }
    }
    const uint32_t MM = uint32_t(M);
    for (uint32_t i = 0; i < uint32_t(S); ++i)
        for (uint32_t j = 0; j < MM; ++j) {
            const uint32_t A = i * MM + j, B = i * MM + (j + 1) % MM, C = (i + 1) * MM + j, D = (i + 1) * MM + (j + 1) % MM;
            pt.idx.insert(pt.idx.end(), {A, C, B, B, C, D});
        }
    const uint32_t c0 = uint32_t(pt.p.size());
    pt.p.push_back(centre.front());
    const uint32_t c1 = uint32_t(pt.p.size());
    pt.p.push_back(centre.back());
    const uint32_t last = uint32_t(S) * MM;
    for (uint32_t j = 0; j < MM; ++j) {
        pt.idx.insert(pt.idx.end(), {c0, j, (j + 1) % MM});
        pt.idx.insert(pt.idx.end(), {c1, last + (j + 1) % MM, last + j});
    }
    return pt;
}

// a short cylinder (axis = local z) with flat caps of their own, or a torus round the same axis, placed with a basis
inline Part disc(float r, float h, int seg, int surface, Vec3 o, Vec3 ex, Vec3 ey, Vec3 ez, int knurl = 0) {
    Part pt;
    pt.surface = surface;
    auto put = [&](float x, float y, float z) { pt.p.push_back(o + ex * x + ey * y + ez * z); };
    auto ring = [&](float z) {
        const uint32_t s = uint32_t(pt.p.size());
        for (int i = 0; i < seg; ++i) {
            const float a = 6.2831853f * float(i) / float(seg), rr = r * (1.0f + (knurl ? 0.035f * std::cos(a * float(knurl)) : 0.0f));
            put(rr * std::cos(a), rr * std::sin(a), z);
        }
        return s;
    };
    const uint32_t S0 = ring(-0.5f * h), S1 = ring(0.5f * h), n = uint32_t(seg);
    for (uint32_t i = 0; i < n; ++i) {
        const uint32_t j = (i + 1) % n;
        pt.idx.insert(pt.idx.end(), {S0 + i, S0 + j, S1 + j, S0 + i, S1 + j, S1 + i});
    }
    const uint32_t C0 = ring(-0.5f * h), C1 = ring(0.5f * h), m0 = uint32_t(pt.p.size());
    put(0.0f, 0.0f, -0.5f * h);
    put(0.0f, 0.0f, 0.5f * h);
    for (uint32_t i = 0; i < n; ++i) {
        const uint32_t j = (i + 1) % n;
        pt.idx.insert(pt.idx.end(), {m0, C0 + j, C0 + i});
        pt.idx.insert(pt.idx.end(), {m0 + 1, C1 + i, C1 + j});
    }
    return pt;
}
inline Part torus(float R, float r, int S, int M, int surface, Vec3 o, Vec3 ex, Vec3 ey, Vec3 ez) {
    Part pt;
    pt.surface = surface;
    for (int i = 0; i < S; ++i)
        for (int j = 0; j < M; ++j) {
            const float a = 6.2831853f * float(i) / float(S), b = 6.2831853f * float(j) / float(M);
            const float x = (R + r * std::cos(b)) * std::cos(a), y = (R + r * std::cos(b)) * std::sin(a), z = r * std::sin(b);
            pt.p.push_back(o + ex * x + ey * y + ez * z);
        }
    const uint32_t SS = uint32_t(S), MM = uint32_t(M);
    for (uint32_t i = 0; i < SS; ++i)
        for (uint32_t j = 0; j < MM; ++j) {
            const uint32_t A = i * MM + j, B = i * MM + (j + 1) % MM, C = ((i + 1) % SS) * MM + j, D = ((i + 1) % SS) * MM + (j + 1) % MM;
            pt.idx.insert(pt.idx.end(), {A, C, B, B, C, D});
        }
    return pt;
}
inline Part sphere(float r, Vec3 o, int surface, int W = 16, int H = 10) {
    Part pt;
    pt.surface = surface;
    for (int i = 0; i <= H; ++i)
        for (int j = 0; j < W; ++j) {
            const float th = 3.14159265f * float(i) / float(H), ph = 6.2831853f * float(j) / float(W);
            pt.p.push_back(o + Vec3(r * std::sin(th) * std::cos(ph), r * std::cos(th), r * std::sin(th) * std::sin(ph)));
        }
    const uint32_t WW = uint32_t(W);
    for (uint32_t i = 0; i < uint32_t(H); ++i)
        for (uint32_t j = 0; j < WW; ++j) {
            const uint32_t A = i * WW + j, B = i * WW + (j + 1) % WW, C = (i + 1) * WW + j, D = (i + 1) * WW + (j + 1) % WW;
            pt.idx.insert(pt.idx.end(), {A, B, C, B, D, C});
        }
    return pt;
}

// THE STUDIO'S ROOM: a sphere's top seen from INSIDE (its triangles wound inward -- the side the camera is on), centred
// on `o`, from the top down to `belowM` under its middle
inline Part domeIn(float r, Vec3 o, float belowM, int surface, int W = 192, int H = 56) {
    Part pt;
    pt.surface = surface;
    const float th1 = 1.5707963f + std::asin(std::min(0.9f, belowM / r));
    for (int i = 0; i <= H; ++i)
        for (int j = 0; j < W; ++j) {
            const float th = th1 * float(i) / float(H), ph = 6.2831853f * float(j) / float(W);
            pt.p.push_back(o + Vec3(r * std::sin(th) * std::cos(ph), r * std::cos(th), r * std::sin(th) * std::sin(ph)));
        }
    const uint32_t WW = uint32_t(W);
    for (uint32_t i = 0; i < uint32_t(H); ++i)
        for (uint32_t j = 0; j < WW; ++j) {
            const uint32_t A = i * WW + j, B = i * WW + (j + 1) % WW, C = (i + 1) * WW + j, D = (i + 1) * WW + (j + 1) % WW;
            pt.idx.insert(pt.idx.end(), {A, C, B, B, C, D});   // (sphere()'s winding turned round)
        }
    return pt;
}

// the octahedral encodings the shader decodes (snorm16 / snorm8 per component)
inline void octEncode(Vec3 n, float *u, float *v) {
    const float s = std::fabs(n.x) + std::fabs(n.y) + std::fabs(n.z);
    float x = n.x / s, y = n.y / s;
    if (n.z < 0.0f) {
        const float ox = (1.0f - std::fabs(y)) * (x >= 0.0f ? 1.0f : -1.0f);
        const float oy = (1.0f - std::fabs(x)) * (y >= 0.0f ? 1.0f : -1.0f);
        x = ox, y = oy;
    }
    *u = x, *v = y;
}
inline uint16_t snorm16(float f) { return uint16_t(int16_t(std::lround(std::clamp(f, -1.0f, 1.0f) * 32767.0f))); }
inline uint8_t snorm8(float f) { return uint8_t(int8_t(std::lround(std::clamp(f, -1.0f, 1.0f) * 127.0f))); }
// the face direction the rest of the engine reads: 0 +Y, 1 -Y, 2 +X, 3 -X, 4 +Z, 5 -Z
inline uint8_t mainAxis(Vec3 n) {
    const float ax = std::fabs(n.x), ay = std::fabs(n.y), az = std::fabs(n.z);
    if (ay >= ax && ay >= az) return n.y >= 0.0f ? 0 : 1;
    if (ax >= az) return n.x >= 0.0f ? 2 : 3;
    return n.z >= 0.0f ? 4 : 5;
}

}   // namespace detail

// THE PARTS, BAKED: scaled to metres (`scale` a unit), into the model's box (centred in it -- the box's middle is what
// the cinema rig frames), and out as smooth triangles with their normals in the tri pool (see the note above)
inline Built bake(std::vector<detail::Part> &parts, float scale, const std::array<uint8_t, kSurfaceCount + 1> &ids);

// THE HEADSET -- THE PAGE'S (user 2026-11-06: "the headset design doesnt match the one in the webgpu version. make it
// match"): halo-pt.html's buildHeadset part for part -- the rounder visor (FN 2.6) with no nose notch, its thinner
// shell, a white bezel, the black glass, the dark fabric, no cameras, the ring stopping at round ear cups (a gloss cup, a
// fabric cushion and a lit ring round its face: red on the left, lime on the right), and the crown.
// `ids[s]` is the material byte for surface s (the base model's World::flyerEntryId). `size` scales it (1: its real
// ~20 cm; the showcase, vr.bat 2026-11-06, builds it many times that to stand among the game's trees).
inline Built buildHeadset(const std::array<uint8_t, kSurfaceCount + 1> &ids, float size = 1.0f) {
    using namespace detail;
    std::vector<Part> parts;
    // (the visor 18% narrower -- user 2026-11-06: "make the headset shorter on the ends. the visor is too wide as a whole":
    //  FA 1.0 -> 0.82; the face cushion and the arms' first points in to match; Trace.cs.slang panelGlow spreads the
    //  picture back over it)
    // (...and 18% less tall -- user 2026-11-06: "make the front of the visor even thinner": FB 0.33 -> 0.27, the
    //  face cushion with it; panelGlow fits the picture to it)
    // (...and narrower again -- user 2026-11-06: "I want you to make the visor less wide still": FA 0.82 -> 0.70, the
    //  cushion and the arms' first points in with it)
    // (...and down to the FACE CUSHION -- user 2026-11-06: "make the visor match the size of the cushion roughly. make it a
    //  bit wider though like it is now around it": FA 0.70 -> 0.56, the cushion's 0.50 plus a rim; FB 0.27 keeps the
    //  rim it already had over the cushion's 0.235. Trace.cs.slang panelGlow q.x / 0.56 with it; the arms start inside)
    const float FA = 0.56f, FB = 0.27f, FN = 2.6f;
    // (THE VISOR IN THE HALVES' COLOURS too -- user 2026-11-06: "make the visor match as well. keep the screen and cushion
    //  alone": its shell and the rim round the screen on kStrap, the byte the shader colours -- red left, lime right,
    //  blended across its middle, in pixels; the screen (kBlack) and the face cushion (kRubber) as they were)
    // (THE FRONT THINNER, ONE LAYER -- user 2026-11-06: "make the front ... thinner" / "maybe one layer not 2": the shell
    //  0.11 -> 0.08 deep (its back -0.065 -> -0.035), and the rim that stood inside it, a second band round the screen,
    //  gone; the screen in front as it was)
    parts.push_back(pillow(FA, FB, FN, 0.045f, -0.035f, 0.04f, kStrap, body(FB)));
    parts.push_back(pillow(FA - 0.035f, FB - 0.035f, FN, 0.105f, 0.01f, 0.047f, kBlack, body(FB - 0.035f)));
    // (the face cushion pulled in from the shell's ends -- 0.93 -> 0.84 -- user 2026-11-06: "theres a black artifact on
    //  the earmuffs": its dark end stood out past the white where the arm leaves the visor, a black notch beside the cup)
    // (...AND THE FACE CUSHION THINNER -- user 2026-11-06: "make the cushon thinner on the visor": 0.11 -> 0.06 deep, from
    //  the shell's new back at -0.035)
    // (THE EYES CUT OUT -- user 2026-11-06: "create hole cut outs in the cushions. cut outs for the ears and eyes": the face
    //  cushion a GASKET now -- a ring 0.07 wide round the same 0.50 x 0.235 outline -- and a nose bridge down its middle,
    //  so two openings, one an eye; in each a dark lens on the shell's back, where the eye looks in)
    // (...ONE OPENING, user the same hour: "remove the center cushrion peice. isntead of eye cut outs. cut out the whole
    //  peice as single visor": no nose bridge -- the gasket round one opening, and in it one dark glass the opening's
    //  size, the visor seen from inside)
    // (THE FACE, AS A REAL ONE IS -- user 2026-11-06, with a photo of one: "actually design the entrance like this for the eye
    //  whole ... keep the glass playing the game though in the eye holes": a SOLID knit panel across the visor's back, its
    //  bottom edge lifted at the middle into the nose's arch; two rounded-square EYECUPS standing out of it toward the eyes,
    //  dark rims round recessed lenses -- each lens the visor's glass (kBlack), so panelGlow plays the game in it, the
    //  whole picture in each eye (kEyeX/Y/A/B: Trace.cs.slang panelGlow knows them); two small nose pads at the arch)
    // (...AND BACK TO ONE OPENING -- user 2026-11-06: "remove the eye holes. go back to the single visor for the vision": the
    //  face cushion the gasket round one opening, and in it one pane of the visor's glass the opening's size, the game on
    //  it (Trace.cs.slang panelGlow: the picture's clean middle at its own aspect, mirrored as seen from inside; lensMatte:
    //  no reflections over it). The nose's arch stays -- the visor body's own (kNoseH), shell, front glass and all.)
    {
        const auto bd = body(0.235f);
        parts.push_back(ringPillow(0.50f, 0.235f, 2.4f, 0.07f, -0.035f, -0.095f, 0.03f, kRubber, bd));
        // (the pane shaped by the CUSHION'S body, bd -- user 2026-11-06: "fix this section where the nose guard is. the cushion
        //  is not covering the material": with its own body(0.18) its nose arch lifted 0.11 at its 0.18 bottom, to -0.07, while
        //  the gasket's opening edge, by bd, sat at -0.11 -- the shell's coloured back showed between. By bd the pane's bottom
        //  lifts to -0.115, just under the gasket's edge)
        parts.push_back(pillow(0.445f, 0.18f, 2.4f, -0.033f, -0.041f, 0.004f, kBlack, bd, 128, 4, 4));   // (the inner pane)
    }

    // the ring's line: a visor side, round the back of the head, the other side (only its two arms are built)
    // (its sides 13% in -- user 2026-11-06: "bring in the earmuffs too to match the headset width": the ear cups sit on
    //  it at z -1, so they come in with it; the strap and the crown follow it too)
    // (THE BACK IN -- user 2026-11-06: "bring the strap on the back inwards more. a persons head is not that big usually":
    //  the back of the loop 2.13 -> 1.90 deep and its sides tighter; the ear cups, at z -1, stay)
    // (THE EAR CUPS IN -- user 2026-11-06: "bring in the headphones in more. push them inwards. no ones head is that big":
    //  the ears' points 0.82 -> 0.68 across, the curve either side with them)
    // (ITS ENDS ON THE VISOR'S: the visor wraps round kRBend, so FA 0.70's ends sit at about (+-0.66, -0.21) -- the arms
    //  start just inside them, at (+-0.61, -0.21); from the old (0.58, -0.30) they hung loose behind it -- user 2026-11-06:
    //  "this part is disconnected")
    // (AN AVERAGE HEAD -- user 2026-11-06: "make the dimensions of the headset match the dimensions of the average person.
    //  the earmuffs need to scoot closer to the visor"; authored units are decimetres: bitragion breadth ~14.3 cm, so the
    //  ear pads' faces 14.4 cm apart (the band at the ears +-0.805, a pad 0.085 inside it -- was 11.3 cm, a squeeze); the
    //  ears ~7 cm behind the face (z -0.88, was -1.0); the strap round an 18 cm deep (eye level), 15.5 cm wide head.
    //  ...AND OUT OF THE VISOR, user the same hour: "fix the gap here between the visor and the band": its ends start
    //  INSIDE the visor shell, 1.5 cm in from its wrapped end (arc 0.55 of the shell's 0.70 at its mid depth), so the band
    //  grows out of it; it was hung behind the end, a gap between)
    // (THE EAR CUPS CLOSER TOGETHER -- user 2026-11-06: "bring the earmuffs in more closer together": the band at the ears
    //  +-0.805 -> +-0.70 (pad faces ~12.3 cm apart, a headphone's clamp), its sides either side in with it; the visor ends
    //  and the back of the strap stay)
    // (the visor FA 0.56 since the same hour: the ends move in to stay inside its shell -- arc 0.42 of its 0.56 at mid
    //  depth = (+-0.41, -0.08); the next point in a little, (+-0.655 -> +-0.62, -0.45), so the arm flares out smoothly)
    // (THE HEAD NARROWER, the visor as it is -- user 2026-11-06: "amke the head narrow ... the visor is fine": the loop's
    //  sides ~14% in -- the ears +-0.70 -> +-0.60, the rest with them; its start inside the visor and its depth kept)
    // (...AND THE WHOLE LOOP CLOSER TO THE VISOR -- user 2026-11-06: "bring the entire strap in more closer to the visor.
    //  along with the earmuffs": the ears z -0.88 -> -0.72, the back -1.96 -> -1.70, every point between with them)
    // (...THE BACK SHORTER -- user 2026-11-06: "bring the back strap in more. make it shorter": the back -1.70 -> -1.45 and
    //  its shoulders with it; the ears, at -0.72, stay)
    // (ITS ENDS OUT AT THE CUSHION'S -- user 2026-11-06: "theres a black artifact right here ... right at the edge of the visor
    //  and the band": the face cushion reaches 0.50 along the visor and the band left its back at 0.41, so the cushion's dark
    //  end showed in the corner between them. Now the band starts at arc 0.50, mid-depth of the shell (still inside it --
    //  the shell is 0.16 tall there, the band 0.15), over the cushion's end)
    const Curve band({Vec3(-0.49f, 0.0f, -0.10f), Vec3(-0.57f, 0.01f, -0.38f), Vec3(-0.60f, 0.02f, -0.72f), Vec3(-0.57f, 0.03f, -1.00f),
                      Vec3(-0.43f, 0.04f, -1.29f), Vec3(0.0f, 0.05f, -1.45f), Vec3(0.43f, 0.04f, -1.29f), Vec3(0.57f, 0.03f, -1.00f),
                      Vec3(0.60f, 0.02f, -0.72f), Vec3(0.57f, 0.01f, -0.38f), Vec3(0.49f, 0.0f, -0.10f)});
    const float BW = 0.032f, BH = 0.062f;
    const auto taper = [](float t) {
        return 1.0f + 1.05f * std::exp(-std::pow(t / 0.09f, 2.0f)) + 1.05f * std::exp(-std::pow((1.0f - t) / 0.09f, 2.0f)) +
               0.6f * std::exp(-std::pow((t - 0.5f) / 0.11f, 2.0f));
    };
    // THE EAR CUPS sit where the ring passes the ears: on each side, the point of it nearest z = kEarZ (-0.88 since
    // 2026-11-06, the average head: was -1)
    constexpr float kEarZ = -0.72f;   // (-0.88 -> -0.72: the loop closer to the visor, 2026-11-06)
    auto earAt = [&](float sgn) {
        float bestT = 0.0f, bestD = 1e9f;
        for (float t = 0.02f; t <= 0.98f; t += 0.004f) {
            const Vec3 P = band.at(t);
            if ((sgn < 0.0f) != (P.x < 0.0f)) continue;
            if (std::fabs(P.z - kEarZ) < bestD) bestD = std::fabs(P.z - kEarZ), bestT = t;
        }
        return bestT;
    };
    const float earL = earAt(-1.0f), earR = earAt(1.0f);
    // EACH ARM runs from the visor into its ear cup and stops inside it -- THE BACK STRAP'S OWN BAND since 2026-11-06 (user:
    // "make the band between the visor and the headphones are the same thing as the back band"): the wide woven strap,
    // its section and its weave (kStrap -- headsetTexture; the logo only round the back), was the white tube BW x BH
    {
        const float kArmW = 0.014f, kArmH = 0.15f;   // (= the strap's kStrapW, kStrapH below)
        parts.push_back(sweep(band, kArmW, kArmH, 8.0f, 90, 28, kStrap, 0.0f, earL + 0.01f));
        parts.push_back(sweep(band, kArmW, kArmH, 8.0f, 90, 28, kStrap, earR - 0.01f, 1.0f));
        (void)BW, (void)BH, (void)taper;
    }
    std::vector<Vec3> ringAt[2];   // (authored units: the rings' lights -- Built::ringPts)
    Vec3 ringC[2], ringEx[2], ringEy[2];
    for (const float te : {earL, earR}) {
        Vec3 P, T, side, u2;
        band.frame(te, &P, &T, &side, &u2);
        const Vec3 ez = side * -1.0f;   // (side points in, toward the head: the cup faces out)
        const Vec3 up(0.0f, 1.0f, 0.0f);
        const Vec3 ey = normalize(up - ez * dot(up, ez));
        const Vec3 ex = cross(ey, ez);
        const auto at = [P, ex, ey, ez](Vec3 q) { return P + ex * q.x + ey * q.y + ez * q.z; };
        // (kStrap since 2026-11-06 -- the half colours: the shader's red / lime pixels reach the strap's byte, and the
        //  shell's white one never did; headsetTexture knows a cup from the strap by its ring)
        parts.push_back(pillow(0.2875f, 0.2875f, 2.0f, 0.085f, -0.04f, 0.05f, kStrap, at, 96, 8, 8));
        // (THE EAR CUT OUT -- user 2026-11-06, "cut outs for the ears": the pad a RING, as a real one is, a 0.13 wall round a
        //  0.12 hole; in the hole the speaker's cloth, a dark disc on the cup's back)
        parts.push_back(ringPillow(0.25f, 0.25f, 2.0f, 0.13f, -0.025f, -0.085f, 0.03f, kRubber, at, 96));   // (the pad 0.085 in: 14.4 cm apart -- the average head)
        parts.push_back(disc(0.125f, 0.004f, 64, kRubber, at(Vec3(0.0f, 0.0f, -0.043f)), ex, ey, ez));   // (the speaker cloth)
        parts.push_back(torus(0.206f, 0.0105f, 96, 10, P.x < 0.0f ? kLime : kLed, P + ez * 0.087f, ex, ey, ez));   // (lime left, red right -- swapped 2026-11-06)
        {
            const int s = P.x < 0.0f ? 0 : 1;
            ringC[s] = P + ez * 0.087f, ringEx[s] = ex, ringEy[s] = ey;
        }
        // ...AND ITS LIGHT (user 2026-11-06: "I dont think the leds are emmitting any light"): points round the ring, a
        // little out from it, that the showcase hangs bulbs on (publishVrSpot)
        for (int k = 0; k < 6; ++k) {
            const float a = 6.2831853f * (float(k) + 0.5f) / 6.0f;
            ringAt[P.x < 0.0f ? 0 : 1].push_back(P + ez * 0.11f + (ex * std::cos(a) + ey * std::sin(a)) * 0.206f);
        }
    }
    // THE STRAP ROUND THE BACK (user 2026-11-06: "can you put a headband on the back of the headset that connects to the
    // earmuffs that look like this" -- a ski goggle's strap): a wide flat band of black fabric from inside one ear cup,
    // round the back of the head on the ring's own line, into the other -- a rounded rectangle in section, kStrapW thick
    // and kStrapH tall -- and a glossy black clip on it where it leaves each cup, as the goggle's adjusters
    {
        const float kStrapW = 0.014f, kStrapH = 0.15f;
        // (WHITE since 2026-11-06 -- user: "make the band in the back white on the headset": the shell's gloss white;
        //  the clips stay glossy black)
        // (THE WIDE WOVEN STRAP AGAIN -- user 2026-11-06: "bring back the strap as it was on the back that was wider",
        //  after a while as the arms' thin tube; the black clips stay off -- "remove these black peices")
        parts.push_back(sweep(band, kStrapW, kStrapH, 8.0f, 180, 28, kStrap, earL, earR));   // (kStrap: woven -- headsetTexture)
    }
    // (NO CROWN since 2026-11-06 -- user: "there seems to be a cylinder button here" ... "remove it": the little dial on
    //  top of the right arm by the visor is gone)

    // (V2_VR_SKIP="i,j,..": leave those parts out -- a test switch, for finding which part a stray shape belongs to)
    if (const char *sk = std::getenv("V2_VR_SKIP")) {
        std::vector<bool> drop(parts.size(), false);
        for (const char *q = sk; *q;) {
            const int i = std::atoi(q);
            if (i >= 0 && i < int(drop.size())) drop[size_t(i)] = true;
            while (*q && *q != ',') ++q;
            if (*q == ',') ++q;
        }
        std::vector<Part> kept;
        for (size_t i = 0; i < parts.size(); ++i)
            if (!drop[i]) kept.push_back(std::move(parts[i]));
        parts.swap(kept);
    }
    Built out = bake(parts, 0.1f * size, ids);   // (decimetres -> metres, times the size)
    for (int s = 0; s < 2; ++s)
        for (const Vec3 &q : ringAt[s]) out.ringPts[s].push_back(q * (0.1f * size) + out.origin);
    for (int s = 0; s < 2; ++s) out.ringC[s] = ringC[s], out.ringEx[s] = ringEx[s], out.ringEy[s] = ringEy[s];
    return out;
}

// THE SHOWCASE'S PLINTH (vr.bat, user 2026-11-06: "set it up exactly like the current webgpu scene" -- its "solid white
// ... smooth circle ... deeper" platform): a round slab with softly rounded edges, `radiusM` across and `heightM`
// deep, its top flat, in the headset's white. In metres, laid flat (the pillow's thickness made the height).
// (laid flat by a TURN, (x, y, z) -> (x, z, -y): a swap of y and z mirrors it, and every triangle faced inward -- black)
inline Built buildPlinth(const std::array<uint8_t, kSurfaceCount + 1> &ids, float radiusM, float heightM) {
    using namespace detail;
    std::vector<Part> parts;
    const float e = std::min(0.09f, 0.3f * heightM);
    parts.push_back(pillow(radiusM, radiusM, 2.0f, heightM, 0.0f, e, kWhite, [](Vec3 v) { return Vec3(v.x, v.z, -v.y); }, 256, 12, 8));
    return bake(parts, 1.0f, ids);
}

// ...AND ITS LAMP: the light straight above (the page's spotlight), a thin round disc of the glowing kLamp surface
inline Built buildLamp(const std::array<uint8_t, kSurfaceCount + 1> &ids, float radiusM) {
    using namespace detail;
    std::vector<Part> parts;
    parts.push_back(pillow(radiusM, radiusM, 2.0f, 0.06f, 0.0f, 0.025f, kLamp, [](Vec3 v) { return Vec3(v.x, v.z, -v.y); }, 96, 6, 4));
    return bake(parts, 1.0f, ids);
}

// THE SHOWCASE'S ROOM -- A SEAMLESS PEACH COVE (user 2026-11-06: "redesign the showcase room to look like this", a
// product shot: a warm peach backdrop that curves up from the floor with no line where they meet, pale wooden podiums,
// green sprigs). One surface of revolution round the deck's middle (the authored origin), seen from inside: the floor
// out to `floorR`, a quarter-circle fillet of `filletR` up into the wall, the wall up to `wallH`, and a dome over it.
// The floor's top stands just over the deck's (1.2 cm), so the deck's own dark top never shows.
inline Built buildCove(const std::array<uint8_t, kSurfaceCount + 1> &ids, float floorR, float filletR, float wallH) {
    using namespace detail;
    std::vector<std::pair<float, float>> prof;   // (radius, height), from the middle out and up
    const float y0 = 0.012f, R = floorR + filletR;
    for (int i = 0; i <= 24; ++i) prof.push_back({floorR * float(i) / 24.0f, y0});
    for (int i = 1; i <= 24; ++i) {
        const float a = 1.5707963f * float(i) / 24.0f;
        prof.push_back({floorR + filletR * std::sin(a), y0 + filletR * (1.0f - std::cos(a))});
    }
    const float wall0 = y0 + filletR;
    for (int i = 1; i <= 12; ++i) prof.push_back({R, wall0 + (wallH - wall0) * float(i) / 12.0f});
    for (int i = 1; i <= 32; ++i) {
        const float a = 1.5707963f * float(i) / 32.0f;
        prof.push_back({R * std::cos(a), wallH + R * std::sin(a)});
    }
    // ONE PART A BAND (each the whole ring of points, its own rows' triangles): the floor and the fillet the room's
    // off-white (kDome); from the fillet's top the SKY (user 2026-11-06: "make the sky blue") -- kSky1 to the wall's top,
    // kSky2 the dome's lower half, kSky3 its crown
    const int W = 256;
    std::vector<Vec3> ringPts;
    for (const auto &[r, y] : prof)
        for (int j = 0; j < W; ++j) {
            const float ph = 6.2831853f * float(j) / float(W);
            ringPts.push_back(Vec3(r * std::cos(ph), y, r * std::sin(ph)));
        }
    const uint32_t WW = uint32_t(W), rows = uint32_t(prof.size());
    const uint32_t kFloorRows = 25 + 24, kWallRows = kFloorRows + 12, kDomeHalf = kWallRows + 16;   // (the profile's runs above)
    auto band = [&](int surface, uint32_t k0, uint32_t k1) {
        Part pt;
        pt.surface = surface;
        pt.p = ringPts;
        for (uint32_t k = k0; k < k1 && k + 1 < rows; ++k)
            for (uint32_t j = 0; j < WW; ++j) {
                const uint32_t A = k * WW + j, B = k * WW + (j + 1) % WW, C = (k + 1) * WW + j, D = (k + 1) * WW + (j + 1) % WW;
                pt.idx.insert(pt.idx.end(), {A, B, C, B, D, C});   // (up on the floor, inward on the wall and the dome)
            }
        return pt;
    };
    std::vector<Part> parts;
    // (...SINCE THE SKY GLOWS, 2026-11-06: the flat floor alone is ground; the fillet, the wall and the dome are ONE sky
    //  surface, its colour the shader's gradient -- Trace.cs.slang skyGlow. kWallRows / kDomeHalf kept for the bands.)
    (void)kWallRows, (void)kDomeHalf;
    parts.push_back(band(kDome, 0, 24));
    parts.push_back(band(kSky1, 24, rows));
    return bake(parts, 1.0f, ids);
}

// THE CORNE KEYBOARD (user 2026-11-06: "can you put the corne keyboard on the second highest pillar" -- "the same corne
// keyboard that we designed in the webgpu"): the page's buildKeyboard of 11-05, ported -- 42 keys, split, column-
// staggered, 3x6 + 3 thumbs a half at 19.05 mm, a black case (the union of every key's plate, the Pro Micro's bay and
// the bridge to the thumbs), the switches between the caps, squircle keycaps with a rounded top and a shallow dish, red
// on the left half and lime on the right, and the Pro Micro on top. Built `widthM` across both halves, x right, y up,
// z toward the typist, its middle at the authored origin and its case's bottom on y 0. Every triangle is turned to face
// out of its own piece (the right half is the left mirrored, which turns windings inside out).
inline Built buildKeyboard(const std::array<uint8_t, kSurfaceCount + 1> &ids, float widthM) {
    using namespace detail;
    struct Key { float x, z, w, rot; };
    const float U = 19.05f, STAG[6] = {0.0f, 0.0f, 0.25f, 0.375f, 0.25f, 0.125f};
    // FIVE COLUMNS A HALF, NOT SIX (user 2026-11-06: "make the corne keyboard 5 rows wide instead of 6"): the 36-key
    // Corne -- the outer pinky column (c 0) left off, kC0 on
    constexpr int kC0 = 1, kMain = (6 - kC0) * 3;
    std::vector<Key> keys;
    for (int c = kC0; c < 6; ++c)
        for (int r = 0; r < 3; ++r) keys.push_back({(float(c) + 0.5f) * U, (float(r) - STAG[c]) * U, 1.0f, 0.0f});
    // NO THUMB ROW (user 2026-11-06: "remove the bottom row on the corne keyboard for the thumb") -- kThumbs off; the
    // three were at (3.95, 3.05), (5.05, 3.18, turned -0.2), (6.32, 3.48, 1.5 wide, turned -0.5) pitches
    constexpr bool kThumbs = false;
    if (kThumbs) {
        keys.push_back({3.95f * U, 3.05f * U, 1.0f, 0.0f});
        keys.push_back({5.05f * U, 3.18f * U, 1.0f, -0.2f});
        keys.push_back({6.32f * U, 3.48f * U, 1.5f, -0.5f});
    }
    // THE CASE, FLUSH WITH THE KEYCAPS AND ROUNDED (user 2026-11-06: "make the base of the case of the corne keyboard
    // flush with the keycaps. also make the edges rounder"): one rounded slab a COLUMN (its three keys, staggered as
    // the column is) and one a thumb key, each the keys' own pitch plus kLap -- so neighbours overlap past each other's
    // rounding and the outline stands only ~1.9 mm past the caps -- and the bridge under the thumbs; no Pro Micro bay
    // (it stood out past the keys)
    struct Plate { float x, z, w, d, rot; };
    const float kLap = 2.4f, kCaseR = 1.6f;   // (mm: the overlap, and the slabs' edge rounding)
    std::vector<Plate> plates;
    for (int c = kC0; c < 6; ++c) plates.push_back({(float(c) + 0.5f) * U, (1.0f - STAG[c]) * U, U + kLap, 3.0f * U + kLap, 0.0f});
    for (size_t t = kMain; t < keys.size(); ++t) plates.push_back({keys[t].x, keys[t].z, keys[t].w * U + kLap, U + kLap, keys[t].rot});
    if (kThumbs) plates.push_back({5.0f * U, 2.45f * U, 3.0f * U, 0.9f * U, 0.0f});   // (the bridge under the thumbs)
    float minX = 1e9f, maxX = -1e9f, minZ = 1e9f, maxZ = -1e9f;
    for (const Plate &p : plates) {
        const float c = std::cos(p.rot), s = std::sin(p.rot);
        for (const auto &[a, b] : std::vector<std::pair<float, float>>{{-1, -1}, {1, -1}, {1, 1}, {-1, 1}}) {
            const float lx = a * p.w * 0.5f, lz = b * p.d * 0.5f, x = p.x + lx * c + lz * s, z = p.z - lx * s + lz * c;
            minX = std::min(minX, x), maxX = std::max(maxX, x), minZ = std::min(minZ, z), maxZ = std::max(maxZ, z);
        }
    }
    const float GAP = 26.0f, mm = widthM / (2.0f * (maxX - minX) + GAP);   // (metres a millimetre)
    std::vector<Part> parts;
    auto partOf = [&](int surface) -> Part & {
        for (Part &p : parts)
            if (p.surface == surface) return p;
        parts.push_back(Part{});
        parts.back().surface = surface;
        return parts.back();
    };
    // a triangle, turned to face away from `ctr` (the middle of the piece it belongs to)
    auto tri = [](Part &pt, uint32_t a, uint32_t b, uint32_t c, Vec3 ctr) {
        const Vec3 n = cross(pt.p[b] - pt.p[a], pt.p[c] - pt.p[a]);
        const Vec3 mid = (pt.p[a] + pt.p[b] + pt.p[c]) * (1.0f / 3.0f);
        if (dot(n, mid - ctr) < 0.0f) std::swap(b, c);
        pt.idx.insert(pt.idx.end(), {a, b, c});
    };
    for (const float side : {-1.0f, 1.0f}) {
        auto T = [&](float x, float y, float z) {
            return Vec3(side < 0.0f ? (x - maxX - GAP * 0.5f) * mm : (maxX + GAP * 0.5f - x) * mm, y * mm,
                        (z - 0.5f * (minZ + maxZ)) * mm);
        };
        // a box: its own four corners a face (crisp edges), no bottom
        auto box = [&](int surface, float cx, float cz, float w, float d, float y0, float y1, float rot) {
            Part &pt = partOf(surface);
            const float c = std::cos(rot), s = std::sin(rot), hx = w * 0.5f, hz = d * 0.5f;
            auto P = [&](float lx, float y, float lz) { return T(cx + lx * c + lz * s, y, cz - lx * s + lz * c); };
            const Vec3 ctr = T(cx, 0.5f * (y0 + y1), cz);
            const float f[5][4][3] = {{{-hx, y1, -hz}, {hx, y1, -hz}, {hx, y1, hz}, {-hx, y1, hz}},
                                      {{-hx, y0, hz}, {-hx, y1, hz}, {hx, y1, hz}, {hx, y0, hz}},
                                      {{hx, y0, -hz}, {hx, y1, -hz}, {-hx, y1, -hz}, {-hx, y0, -hz}},
                                      {{hx, y0, hz}, {hx, y1, hz}, {hx, y1, -hz}, {hx, y0, -hz}},
                                      {{-hx, y0, -hz}, {-hx, y1, -hz}, {-hx, y1, hz}, {-hx, y0, hz}}};
            for (const auto &q : f) {
                const uint32_t i0 = uint32_t(pt.p.size());
                for (int v = 0; v < 4; ++v) pt.p.push_back(P(q[v][0], q[v][1], q[v][2]));
                tri(pt, i0, i0 + 1, i0 + 2, ctr);
                tri(pt, i0, i0 + 2, i0 + 3, ctr);
            }
        };
        // the case's slabs: rounded rectangles (a squircle footprint, n 10) with rounded top and bottom edges (the
        // headset's own pillow), every triangle turned out of its slab
        for (const Plate &p : plates) {
            const float c = std::cos(p.rot), sn = std::sin(p.rot);
            Part slab = pillow(0.5f * p.w, 0.5f * p.d, 10.0f, 9.2f, 0.0f, kCaseR, kBlack,
                               [&](Vec3 v) { return T(p.x + v.x * c + v.y * sn, v.z, p.z - v.x * sn + v.y * c); }, 96, 6, 6);
            Part &pt = partOf(kBlack);
            const uint32_t off = uint32_t(pt.p.size());
            pt.p.insert(pt.p.end(), slab.p.begin(), slab.p.end());
            const Vec3 ctr = T(p.x, 4.6f, p.z);
            for (size_t q = 0; q + 2 < slab.idx.size(); q += 3) tri(pt, off + slab.idx[q], off + slab.idx[q + 1], off + slab.idx[q + 2], ctr);
        }
        const int cap = side < 0.0f ? kCapRed : kCapLime;
        for (const Key &k : keys) {
            box(kRubber, k.x, k.z, 14.5f, 14.5f, 9.2f, 12.4f, k.rot);   // the switch housing, seen between the caps
            Part &pt = partOf(cap);
            const float hw = (k.w * U - 1.3f) * 0.5f - 0.2f, hd = (U - 1.3f) * 0.5f - 0.2f, n = 7.0f, y0 = 11.8f, Hh = 9.2f;
            const int N = 28;
            const float prof[8][2] = {{1.0f, 0.0f}, {1.0f, 5.6f}, {0.99f, 7.0f}, {0.965f, 8.1f}, {0.92f, 8.85f}, {0.85f, 9.2f}, {0.6f, 9.05f}, {0.3f, 8.95f}};
            const float c = std::cos(k.rot), s = std::sin(k.rot);
            const uint32_t base = uint32_t(pt.p.size());
            const Vec3 ctr = T(k.x, y0 + 4.0f, k.z);
            for (const auto &pr : prof) {
                const float t = pr[0] * (1.0f - 0.08f * pr[1] / Hh);
                for (int j = 0; j < N; ++j) {
                    const float ph = 6.2831853f * float(j) / float(N);
                    const float lx = hw * t * sgnPow(std::cos(ph), 2.0f / n), lz = hd * t * sgnPow(std::sin(ph), 2.0f / n);
                    pt.p.push_back(T(k.x + lx * c + lz * s, y0 + pr[1], k.z - lx * s + lz * c));
                }
            }
            const uint32_t RR = 8, NN = uint32_t(N);
            for (uint32_t r = 0; r + 1 < RR; ++r)
                for (uint32_t j = 0; j < NN; ++j) {
                    const uint32_t A = base + r * NN + j, B = base + r * NN + (j + 1) % NN, C = base + (r + 1) * NN + j,
                                   D = base + (r + 1) * NN + (j + 1) % NN;
                    tri(pt, A, C, B, ctr);
                    tri(pt, B, C, D, ctr);
                }
            const uint32_t mid = uint32_t(pt.p.size()), last = base + (RR - 1) * NN;
            pt.p.push_back(T(k.x, y0 + 8.9f, k.z));
            for (uint32_t j = 0; j < NN; ++j) tri(pt, mid, last + (j + 1) % NN, last + j, ctr);
        }
        // AN ANALOG STICK ON THE LEFT HALF (user 2026-11-06: "can you invent a analog stick on the left corne
        // keyboard"): where the thumb rests now the thumb row is gone -- under the inner columns, toward the typist. A
        // round pod grows the case out to carry it; on the pod a dark gimbal collar, a short shaft, and a soft-touch
        // cap with a ring of the left half's red round its waist. The cap's top sits a little under the keycaps'.
        if (side < 0.0f) {
            const float sx = 4.7f * U, sz = 3.05f * U, podR = 0.9f * U;   // (mm, the half's own frame)
            // into its surface's part -- every triangle turned out of `ctr` when `fix` (a convex piece through T's swap of
            // y and z, which turns windings inside out); a ring keeps its builder's own (its inside faces its middle)
            auto add = [&](Part src, Vec3 ctr, bool fix = true) {
                Part &pt = partOf(src.surface);
                const uint32_t off = uint32_t(pt.p.size());
                pt.p.insert(pt.p.end(), src.p.begin(), src.p.end());
                for (size_t q = 0; q + 2 < src.idx.size(); q += 3) {
                    if (fix) tri(pt, off + src.idx[q], off + src.idx[q + 1], off + src.idx[q + 2], ctr);
                    else pt.idx.insert(pt.idx.end(), {off + src.idx[q], off + src.idx[q + 1], off + src.idx[q + 2]});
                }
            };
            auto round = [&](float r, float y0, float y1, float e, int surface) {   // a round slab, rounded edges
                add(pillow(r, r, 2.0f, y1, y0, e, surface, [&](Vec3 v) { return T(sx + v.x, v.z, sz + v.y); }, 96, 6, 6),
                    T(sx, 0.5f * (y0 + y1), sz));
            };
            round(podR, 0.0f, 9.2f, kCaseR, kBlack);   // the pod, the case's own height
            // ANGLED FOR THE THUMB, AS AN AZERON'S IS (user 2026-11-06: "the analog stick needs to be angled properly for
            // the thumb. look to the azeron keyboard"): the stick does not stand straight up off the pod -- it rides a
            // rounded turret that leans kStickTilt toward where the thumb comes from (in toward the other half, and toward
            // the typist), so the thumb lies on the cap's face instead of pressing down on top of it. Everything above the
            // pod is built along that leaning axis (mm, the half's frame: x in, y up, z toward the typist).
            const float kStickTilt = 35.0f * 3.14159265f / 180.0f;
            const Vec3 lean = normalize(Vec3(0.8f, 0.0f, 0.6f));
            const Vec3 ax = normalize(Vec3(0.0f, std::cos(kStickTilt), 0.0f) + lean * std::sin(kStickTilt));
            const Vec3 ex = normalize(cross(ax, Vec3(0.0f, 0.0f, 1.0f))), ey = cross(ax, ex);   // (ex x ey = ax)
            const Vec3 B0(sx, 6.0f, sz);    // the turret's foot, sunk in the pod
            const float kTurret = 13.0f;    // its length up the axis
            const Vec3 top = B0 + ax * kTurret;
            auto P = [&](Vec3 q) { return T(q.x, q.y, q.z); };
            // a round slab ON THE AXIS: radius r, from `a` to `b` mm up it from `base`
            auto roundAx = [&](Vec3 base, float r, float a, float b, float e, int surface) {
                add(pillow(r, r, 2.0f, b, a, e, surface, [&](Vec3 v) { return P(base + ex * v.x + ey * v.y + ax * v.z); }, 96, 6, 6),
                    P(base + ax * (0.5f * (a + b))));
            };
            roundAx(B0, 9.5f, 0.0f, kTurret, 2.0f, kBlack);    // the turret
            roundAx(top, 10.5f, -0.2f, 2.2f, 0.8f, kRubber);   // the gimbal collar
            {   // the shaft
                const Vec3 o = P(top + ax * 4.4f);
                add(disc(2.4f * mm, 4.8f * mm, 32, kBlack, o, ex, ey, ax), o);
            }
            roundAx(top, 9.5f, 6.4f, 10.6f, 1.9f, kRubber);   // the cap
            {   // ...and its red ring
                const Vec3 o = P(top + ax * 8.4f);
                add(torus(9.55f * mm, 0.75f * mm, 64, 10, kCapRed, o, ex, ey, ax), o, false);
            }
        }
    }
    return bake(parts, 1.0f, ids);
}

// THE SHOWCASE'S SHELL (2026-11-06, the red / lime studio): a closed ball round everything, worn SHADOW-ONLY
// (World::shadowOnlySlot, kMaskShadow) -- no camera or bounce ray meets it, but the sun's and the moon's shadow rays do,
// so neither reaches inside: the studio's own lights are the only light there is
inline Built buildShell(const std::array<uint8_t, kSurfaceCount + 1> &ids, float radiusM) {
    using namespace detail;
    std::vector<Part> parts;
    parts.push_back(sphere(radiusM, Vec3(0.0f, 0.0f, 0.0f), kDome, 48, 24));
    return bake(parts, 1.0f, ids);
}

inline Built bake(std::vector<detail::Part> &parts, float scale, const std::array<uint8_t, kSurfaceCount + 1> &ids) {
    using namespace detail;
    // -- to metres, into the model's box, and out as smooth triangles ----------------------------------------------
    const float kScale = scale;
    Vec3 lo(1e9f, 1e9f, 1e9f), hi(-1e9f, -1e9f, -1e9f);
    for (Part &pt : parts)
        for (Vec3 &p : pt.p) {
            p = p * kScale;
            lo = vmin(lo, p), hi = vmax(hi, p);
        }
    Built out;
    const Vec3 ext = hi - lo;
    out.sx = std::max(1, int(std::ceil(ext.x / VOXEL_M)));
    out.sy = std::max(1, int(std::ceil(ext.y / VOXEL_M)));
    out.sz = std::max(1, int(std::ceil(ext.z / VOXEL_M)));
    // centred in its box, so the box's middle (what the cinema rig frames) is the headset's
    const Vec3 shift = Vec3(0.5f * (float(out.sx) * VOXEL_M - ext.x), 0.5f * (float(out.sy) * VOXEL_M - ext.y),
                            0.5f * (float(out.sz) * VOXEL_M - ext.z)) - lo;
    out.origin = shift;
    VoxMesh &m = out.mesh;
    for (const Part &pt : parts) {
        const uint32_t base = uint32_t(m.position.size());
        std::vector<Vec3> vn(pt.p.size(), Vec3(0.0f, 0.0f, 0.0f));
        for (size_t i = 0; i + 2 < pt.idx.size(); i += 3) {
            const Vec3 a = pt.p[pt.idx[i]], b = pt.p[pt.idx[i + 1]], c = pt.p[pt.idx[i + 2]];
            const Vec3 fn = cross(b - a, c - a);   // area-weighted
            vn[pt.idx[i]] += fn, vn[pt.idx[i + 1]] += fn, vn[pt.idx[i + 2]] += fn;
        }
        for (const Vec3 &p : pt.p) m.position.push_back(p + shift);
        const uint8_t mtl = ids[size_t(pt.surface)];
        for (size_t i = 0; i + 2 < pt.idx.size(); i += 3) {
            const uint32_t ia = pt.idx[i], ib = pt.idx[i + 1], ic = pt.idx[i + 2];
            const Vec3 a = pt.p[ia], b = pt.p[ib], c = pt.p[ic];
            const Vec3 fc = cross(b - a, c - a);
            if (lengthSq(fc) < 1e-20f) continue;   // (a pillow's cap meets its thin inner ring edge-on: nothing to draw)
            const Vec3 fn = normalize(fc);
            m.index.insert(m.index.end(), {base + ia, base + ib, base + ic});
            m.tri.push_back(packTri(mtl, mainAxis(fn), kSmoothStrand));
            for (const uint32_t v : {ia, ib, ic}) {
                const Vec3 n = lengthSq(vn[v]) > 1e-24f ? normalize(vn[v]) : fn;
                float u, w;
                octEncode(n, &u, &w);
                m.tri.push_back(snorm16(u));
                m.tri.push_back(snorm16(w));
            }
            float u, w;
            octEncode(fn, &u, &w);
            m.tri.push_back(uint16_t(snorm8(u)) | uint16_t(uint16_t(snorm8(w)) << 8));
            // ...and the seven that own those words: zero area, all three corners on this triangle's first
            for (int k = 1; k < kWordsPerTri; ++k) m.index.insert(m.index.end(), {base + ia, base + ia, base + ia});
            ++out.realTris;
        }
    }
    return out;
}

}   // namespace v2::vr
