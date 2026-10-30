// ---------------------------------------------------------------------------
// cavefield.h -- THE CAVES, TAKE 2: ONE FIELD UNDER THE WHOLE MAP (user 2026-10-28: "lets restart the cave system and
// implement a cave system similar to minecrafts ... You can keep some of the design though like vines with glowberries,
// life and amathyst as well as ore.... but the shapes are different" -- and "when I teleport to a cave, it takes a second
// to generate ... can we make it generate like everything else?").
//
// WHAT IT IS: a density at any point under the ground, from the world's seed and the ground's height alone -- no sites,
// no bake, no hand-laid front -- so any piece of it can be made on its own, in any order, and comes out the same every
// time (the streaming the second request needs: a block a time round the player, nearest first). Negative is air.
//
// THE SHAPES, Minecraft 1.18's kinds (its recipe is public as data; this is our own code on FastNoiseLite):
//   * CHEESE -- caverns: where a squat 3D noise dips under a threshold, with PILLARS left standing in them (a noise fast
//     across, slow up and down). How much of it there is goes by a regional noise: cavern country and places with none.
//   * SPAGHETTI -- tunnels: where TWO decorrelated 3D noises are both near zero. Each one's near-zero set is a sheet, two
//     sheets cross in a LINE -- a tunnel that winds, forks where the sheets fold and runs for hundreds of metres. The
//     frequency is the SAME up and down as across: squashed, the sheets go vertical and cross in PRISMS, columns hollowed
//     end to end, or lie flat and cross in slabs (both hit before -- see the memory v2-voxel-volume-and-caves).
//   * NOODLES -- the same, thinner and twistier, only in their own regions.
//   * LONG TUNNELS -- a 2D ridge across the map at a depth that wanders: the long near-level galleries.
//   * RAVINES -- rare long cracks from the surface down 20-45 m, wide at the top and closing at the bottom.
// Every kind tapers out under a few metres of cover (no flat-cut ceilings) and fades out at the bottom of the band --
// except at an ENTRANCE: where an entrance noise is up AND the ground is steep, the cover goes to nothing and whatever
// runs there breaks out of the hillside (a tunnel's mouth, a cavern's arch in a cliff); a ravine is an entrance of its
// own. Flat ground is never holed except by a ravine (user 2026-10-26: "a hole in the ground above the cave which should
// not be there").
//
// WHAT IT NEEDS OF THE WORLD: the ground's height and slope at a column (the caller's). Nothing of the engine.
// ---------------------------------------------------------------------------
#pragma once

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <vector>

#include "core/FastNoiseLite.h"

namespace v2 {
namespace cavefield {

enum Kind : uint8_t { kRock = 0, kCheese, kSpaghetti, kNoodle, kLong, kRavine, kKinds };

// THE KNOBS, metres where they are lengths. The preview tool (engine/tools/cavefield_preview.cpp) sweeps these.
struct Tune {
    float coverM = 5.0f;         // rock over any cave but at an entrance
    float taperM = 7.0f;         // ...and the depth over which a cave grows from nothing under it
    float maxDepthM = 80.0f;     // the band's bottom, under the ground
    float fadeM = 10.0f;         // ...and the depth over which caves fade out above it
    float cheeseDeep = 0.12f;    // the caverns' threshold raised this much by 60 m down: bigger the deeper
    float regionF = 1.0f / 700.0f;   // the regional noises (how much of each kind)

    float cheeseF = 1.0f / 55.0f;    // caverns: the noise's frequency across ...
    float cheeseYF = 1.0f / 38.0f;   // ...and up and down (a little faster: wider than tall)
    float cheeseLo = -0.80f, cheeseHi = -0.18f;   // its threshold, no caverns .. cavern country
    float pillarF = 1.0f / 10.0f, pillarYF = 1.0f / 40.0f, pillarT = 0.58f;

    float spagF = 1.0f / 60.0f;      // tunnels: both noises' frequency, the same every way
    float spagR0 = 1.5f, spagR1 = 3.0f;      // ...its radius, metres: narrow .. wide (by a slow noise)
    float noodleF = 1.0f / 30.0f, noodleR = 1.25f;
    float warpF = 1.0f / 90.0f, warpM = 7.0f;   // the tunnels' wander

    float longF = 1.0f / 160.0f, longW = 0.045f;   // long tunnels: the ridge across ...
    float longDepth0 = 14.0f, longDepth1 = 60.0f;  // ...at a depth wandering between these
    float longH0 = 1.4f, longH1 = 2.6f;            // ...half height

    float ravineF = 1.0f / 420.0f, ravineOn = 0.80f;   // ravines: the line's noise, and how rare (region over this)
    float ravineW0 = 3.0f, ravineW1 = 9.0f;            // ...width at the top
    float ravineD0 = 20.0f, ravineD1 = 45.0f;          // ...depth

    float entranceF = 1.0f / 160.0f, entranceT = 0.15f;   // entrances: noise over this ...
    float slopeLoDeg = 22.0f, slopeHiDeg = 38.0f;         // ...on ground this steep
};

// A COLUMN'S OWN NUMBERS: everything that does not change up and down it, made once per column
struct Column {
    float ground = 0.0f;      // the ground's height, metres
    float cover = 5.0f;       // rock kept over a cave here (0 at an entrance)
    float open = 0.0f;        // 0..1 how much of an entrance this is
    float cheeseT = -1.0f;    // the caverns' threshold here
    float spagR = 2.0f;       // the tunnels' radius here, metres (0: none)
    float noodle = 0.0f;      // 0..1 noodles here
    float longR = 1.0f;       // the long tunnel: |ridge| / its width (under 1: in it across)
    float longY = 0.0f, longH = 2.0f;   // ...its middle's height and half height
    float ravineDist = 1e9f;  // metres to a ravine's line
    float ravineW = 0.0f, ravineD = 0.0f;   // ...its width at the top and depth (0: none here)
};

struct Sample {
    float d = 1.0f;   // under 0: air
    Kind kind = kRock;
};

inline float smooth01(float a, float b, float x) {
    const float t = std::clamp((x - a) / (b - a), 0.0f, 1.0f);
    return t * t * (3.0f - 2.0f * t);
}

class Field {
public:
    explicit Field(uint32_t seed, const Tune &t = Tune{}) : T(t) {
        auto make = [&](FastNoiseLite &n, uint32_t salt, float f, int oct, FastNoiseLite::NoiseType type) {
            n.SetSeed(int(seed * 2654435761u + salt * 40503u));
            n.SetNoiseType(type);
            n.SetFrequency(f);
            if (oct > 1) n.SetFractalType(FastNoiseLite::FractalType_FBm), n.SetFractalOctaves(oct);
        };
        const auto os2 = FastNoiseLite::NoiseType_OpenSimplex2;
        make(regCheese_, 1, T.regionF, 2, os2);
        make(regSpag_, 2, T.regionF * 1.3f, 2, os2);
        make(regNoodle_, 3, T.regionF * 1.7f, 1, os2);
        make(regRavine_, 4, T.regionF * 0.6f, 1, os2);
        make(cheese_, 10, 1.0f, 2, os2);   // (frequency 1: the coordinates are scaled by hand, across and up apart)
        make(pillar_, 11, 1.0f, 1, os2);
        make(spagA_, 20, T.spagF, 1, os2);
        make(spagB_, 21, T.spagF, 1, os2);
        make(spagWidth_, 22, T.regionF * 4.0f, 1, os2);
        make(noodleA_, 30, T.noodleF, 1, os2);
        make(noodleB_, 31, T.noodleF, 1, os2);
        make(long_, 40, T.longF, 2, os2);
        make(longDepth_, 41, T.longF * 0.7f, 1, os2);
        make(longHeight_, 42, T.longF * 2.0f, 1, os2);
        make(ravine_, 50, T.ravineF, 1, os2);
        make(ravineSize_, 51, T.ravineF * 2.0f, 1, os2);
        make(entrance_, 60, T.entranceF, 2, os2);
        warp_.SetSeed(int(seed * 2654435761u + 70u * 40503u));
        warp_.SetDomainWarpType(FastNoiseLite::DomainWarpType_OpenSimplex2);
        warp_.SetFrequency(T.warpF);
        warp_.SetDomainWarpAmp(T.warpM);
    }

    const Tune &tune() const { return T; }

    // THE COLUMN at (x, z): its ground's height and slope (degrees) are the caller's
    Column column(float x, float z, float groundM, float slopeDeg) const {
        Column c;
        if (!std::isfinite(groundM)) {   // (water: no cave under a lake -- the caller's NaN)
            c.ground = -1e30f, c.cover = 1e30f;
            return c;
        }
        c.ground = groundM;
        auto u01 = [](float n) { return std::clamp(0.5f + 0.5f * n, 0.0f, 1.0f); };
        // the entrance: its noise up, on steep ground
        c.open = smooth01(T.entranceT, T.entranceT + 0.15f, entrance_.GetNoise(x, z)) * smooth01(T.slopeLoDeg, T.slopeHiDeg, slopeDeg);
        c.cover = T.coverM * (1.0f - c.open);
        // how much of each kind, by region
        const float rc = u01(regCheese_.GetNoise(x, z));
        c.cheeseT = T.cheeseLo + (T.cheeseHi - T.cheeseLo) * smooth01(0.35f, 0.85f, rc);
        const float rs = u01(regSpag_.GetNoise(x, z));
        c.spagR = (T.spagR0 + (T.spagR1 - T.spagR0) * u01(spagWidth_.GetNoise(x, z))) * smooth01(0.15f, 0.45f, rs);
        c.noodle = smooth01(0.62f, 0.80f, u01(regNoodle_.GetNoise(x, z)));
        // the long tunnel: how far across its ridge, and at what height
        c.longR = std::fabs(long_.GetNoise(x, z)) / T.longW;
        c.longY = groundM - (T.longDepth0 + (T.longDepth1 - T.longDepth0) * u01(longDepth_.GetNoise(x, z)));
        c.longH = T.longH0 + (T.longH1 - T.longH0) * u01(longHeight_.GetNoise(x, z));
        // the ravine: metres to its line (the noise over its slope -- the line is where it crosses 0), where the region has one
        const float rr = u01(regRavine_.GetNoise(x, z));
        if (rr > T.ravineOn) {
            const float e = 0.5f, n0 = ravine_.GetNoise(x, z);
            const float gx = (ravine_.GetNoise(x + e, z) - ravine_.GetNoise(x - e, z)) / (2.0f * e);
            const float gz = (ravine_.GetNoise(x, z + e) - ravine_.GetNoise(x, z - e)) / (2.0f * e);
            c.ravineDist = std::fabs(n0) / std::max(1e-5f, std::sqrt(gx * gx + gz * gz));
            const float s = u01(ravineSize_.GetNoise(x, z)), on = smooth01(T.ravineOn, T.ravineOn + 0.08f, rr);
            c.ravineW = (T.ravineW0 + (T.ravineW1 - T.ravineW0) * s) * on;
            c.ravineD = (T.ravineD0 + (T.ravineD1 - T.ravineD0) * s) * on;
        }
        return c;
    }

    // THE DENSITY at (x, y, z) in a column made by column()
    Sample at(const Column &c, float x, float y, float z) const {
        Sample s;
        // (a metre over the ground the field goes on as at the ground -- the caller takes the sky out; cut off at the ground,
        //  the lattice's samples over it were rock and the blend between them sealed every mouth under a 20 cm lid)
        if (c.ground - y < -1.0f) return s;
        const float depth = std::max(0.0f, c.ground - y);
        // the RAVINE, first: it has its own depth and breaks out by design
        if (c.ravineD > 0.0f && depth < c.ravineD) {
            const float half = 0.5f * c.ravineW * std::pow(1.0f - depth / c.ravineD, 0.6f);
            if (half > 0.05f) {
                const float d = c.ravineDist / half - 1.0f;
                if (d < s.d) s.d = d, s.kind = kRavine;
            }
        }
        if (depth > T.maxDepthM) return s;
        // THE GATE: nothing in the cover, growing in under it, fading out at the bottom
        // (an ENTRANCE opens the gate to the very top: with only its cover gone, the growing-in under it still began at
        //  the ground and every mouth kept a lid -- 0.9 m of rock over the first one found, 2026-10-28)
        const float gate = std::max(smooth01(c.cover, c.cover + T.taperM * (1.0f - 0.85f * c.open), depth), smooth01(0.4f, 0.9f, c.open)) *
                           (1.0f - smooth01(T.maxDepthM - T.fadeM, T.maxDepthM, depth));
        if (gate <= 0.0f) return s;
        // (added to every kind, each held to -1 at its heart: under the gate's 1 every cave shrinks alike, to nothing at
        //  0 -- unheld, a cavern's deep heart outlasted the push and was cut flat along the cover)
        const float push = 2.2f * (1.0f - gate);
        // CHEESE, its pillars standing in it
        if (c.cheeseT > -0.79f) {
            const float n = cheese_.GetNoise(x * T.cheeseF, y * T.cheeseYF, z * T.cheeseF);
            const float t = c.cheeseT + T.cheeseDeep * smooth01(15.0f, 60.0f, depth);
            float d = std::max(-1.0f, (n - t) / 0.12f);
            const float p = pillar_.GetNoise(x * T.pillarF, y * T.pillarYF, z * T.pillarF);
            d = std::max(d, (p - T.pillarT) / 0.08f);
            d += push;
            if (d < s.d) s.d = d, s.kind = kCheese;
        }
        // the tunnels share one wander
        float wx = x, wy = y, wz = z;
        if (c.spagR > 0.0f || c.noodle > 0.0f) warp_.DomainWarp(wx, wy, wz);
        if (c.spagR > 0.3f) {
            const float d = lineDist(spagA_, spagB_, wx, wy, wz) / c.spagR - 1.0f + push;
            if (d < s.d) s.d = d, s.kind = kSpaghetti;
        }
        if (c.noodle > 0.25f) {
            const float d = lineDist(noodleA_, noodleB_, wx, wy, wz) / (T.noodleR * c.noodle) - 1.0f + push;
            if (d < s.d) s.d = d, s.kind = kNoodle;
        }
        // the LONG TUNNEL: an ellipse across it, its ridge one way and its height the other
        if (c.longR < 1.5f) {
            const float dy = (y - c.longY) / c.longH;
            const float d = std::sqrt(c.longR * c.longR + dy * dy) - 1.0f + push;
            if (d < s.d) s.d = d, s.kind = kLong;
        }
        return s;
    }

private:
    // METRES TO THE LINE TWO NOISES' ZERO SHEETS CROSS IN (the tunnel's middle). A threshold on the noises' values
    // (the first cut) made the bore follow their slopes -- thin where a noise changed fast, star-shaped smears where
    // the two sheets lay nearly together. Each noise over its gradient is the metres to its sheet (signed); from the
    // two and the angle between the sheets, the metres to where they cross -- a round bore of the radius asked, and
    // none where the sheets run parallel (no crossing to speak of)
    static float lineDist(const FastNoiseLite &A, const FastNoiseLite &B, float x, float y, float z) {
        constexpr float e = 0.5f;
        const float a = A.GetNoise(x, y, z), b = B.GetNoise(x, y, z);
        if (std::fabs(a) > 0.35f || std::fabs(b) > 0.35f) return 1e9f;   // (far from either sheet: no need of slopes)
        const float ax = A.GetNoise(x + e, y, z) - a, ay = A.GetNoise(x, y + e, z) - a, az = A.GetNoise(x, y, z + e) - a;
        const float bx = B.GetNoise(x + e, y, z) - b, by = B.GetNoise(x, y + e, z) - b, bz = B.GetNoise(x, y, z + e) - b;
        const float la = std::sqrt(ax * ax + ay * ay + az * az) / e, lb = std::sqrt(bx * bx + by * by + bz * bz) / e;
        if (la < 1e-5f || lb < 1e-5f) return 1e9f;
        const float sa = a / la, sb = b / lb;
        const float cs = (ax * bx + ay * by + az * bz) / (la * lb * e * e);
        const float sin2 = std::max(0.30f, 1.0f - cs * cs);
        return std::sqrt(std::max(0.0f, sa * sa + sb * sb - 2.0f * sa * sb * cs) / sin2);
    }

    Tune T;
    FastNoiseLite regCheese_, regSpag_, regNoodle_, regRavine_;
    FastNoiseLite cheese_, pillar_, spagA_, spagB_, spagWidth_, noodleA_, noodleB_;
    FastNoiseLite long_, longDepth_, longHeight_, ravine_, ravineSize_, entrance_;
    FastNoiseLite warp_;
};

// A BLOCK, VOXEL BY VOXEL: nx x nz columns of `vox` metres from (x0, z0), ny voxels up from y0 -- the field sampled on a
// lattice every `step` voxels and interpolated between (Minecraft's 4 x 8 x 4 cells, ours 4 x 4 x 4 at 10 cm: the field
// is smooth at that scale), each voxel's kind the nearest lattice point's. groundAt(x, z, &slopeDeg) the caller's.
// Out: kind per voxel, x + z*nx + y*nx*nz (kRock = solid, else air).
template <class GroundFn>
void fillBlock(const Field &F, GroundFn groundAt, double x0, double z0, int nx, int nz, double y0, int ny, float vox,
               int step, uint8_t *out) {
    const int lx = nx / step + 2, lz = nz / step + 2, ly = ny / step + 2;
    std::vector<Column> cols(size_t(lx) * size_t(lz));
    for (int b = 0; b < lz; ++b)
        for (int a = 0; a < lx; ++a) {
            const float x = float(x0 + double(a * step) * vox), z = float(z0 + double(b * step) * vox);
            float slope = 0.0f;
            const float g = groundAt(x, z, &slope);
            cols[size_t(b) * lx + a] = F.column(x, z, g, slope);
        }
    std::vector<float> dens(size_t(lx) * size_t(lz) * size_t(ly));
    std::vector<uint8_t> kinds(dens.size());
    for (int c = 0; c < ly; ++c)
        for (int b = 0; b < lz; ++b)
            for (int a = 0; a < lx; ++a) {
                const Column &col = cols[size_t(b) * lx + a];
                const float x = float(x0 + double(a * step) * vox), z = float(z0 + double(b * step) * vox);
                const Sample s = F.at(col, x, float(y0 + double(c * step) * vox), z);
                const size_t q = size_t(a) + size_t(b) * lx + size_t(c) * lx * lz;
                dens[q] = s.d, kinds[q] = s.kind;
            }
    const float inv = 1.0f / float(step);
    for (int y = 0; y < ny; ++y) {
        const int c = y / step;
        const float fy = float(y % step) * inv;
        for (int z = 0; z < nz; ++z) {
            const int b = z / step;
            const float fz = float(z % step) * inv;
            for (int x = 0; x < nx; ++x) {
                const int a = x / step;
                const float fx = float(x % step) * inv;
                auto D = [&](int i, int j, int k) { return dens[size_t(a + i) + size_t(b + j) * lx + size_t(c + k) * lx * lz]; };
                const float d0 = (D(0, 0, 0) * (1 - fx) + D(1, 0, 0) * fx) * (1 - fz) + (D(0, 1, 0) * (1 - fx) + D(1, 1, 0) * fx) * fz;
                const float d1 = (D(0, 0, 1) * (1 - fx) + D(1, 0, 1) * fx) * (1 - fz) + (D(0, 1, 1) * (1 - fx) + D(1, 1, 1) * fx) * fz;
                const float d = d0 * (1 - fy) + d1 * fy;
                uint8_t k = kRock;
                if (d < 0.0f) {
                    k = kinds[size_t(a + (fx > 0.5f)) + size_t(b + (fz > 0.5f)) * lx + size_t(c + (fy > 0.5f)) * lx * lz];
                    if (k == kRock) k = kinds[size_t(a) + size_t(b) * lx + size_t(c) * lx * lz];
                    if (k == kRock) k = kCheese;   // (interpolated air between two kinds' points: call it a cavern)
                }
                out[size_t(x) + size_t(z) * nx + size_t(y) * nx * nz] = k;
            }
        }
    }
}

}   // namespace cavefield
}   // namespace v2
