// cavefield_preview.cpp -- the new caves' SHAPES on paper before any of it goes in the game (user 2026-10-28: "go ahead
// and start step 1"). Draws src/world/cavefield.h's field under a made-up hillside -- rolling hills, one long cliff for
// the entrances -- and measures it:
//   <out>_sections.ppm   three side cuts 600 m long, the ground to 90 m under it, every cave kind its own colour
//   <out>_plans.ppm      four cuts level with the ground at 10, 25, 45 and 70 m down (600 x 600 m each)
//   <out>_xray.ppm       1.2 km square from above: how much air under each column, coloured by its main kind; the
//                        places a cave comes out of the ground white
//   stdout               carved share by kind, vertical runs (p99 and max), mouths, the largest connected piece's share,
//                        and the time to make one streaming block (32 x 32 columns of 10 cm, the band's 90 m)
//
// Build (MSYS g++):  g++ -O2 -std=c++17 -I../src cavefield_preview.cpp -o cavefield_preview.exe
// Run:               cavefield_preview.exe <out-prefix> [seed] [knob=value ...]   (knobs: the Tune names below)
#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <vector>

#include "world/cavefield.h"

using namespace v2::cavefield;

// THE MADE-UP GROUND: hills 70 m high a few hundred metres across, and a cliff 45 m high running north-south near x 60
// (wavering), the steep faces the entrances want
static FastNoiseLite gHills, gCliff;
static float groundAt(float x, float z) {
    const float hills = 1900.0f + 35.0f * gHills.GetNoise(x, z);
    const float edge = x - 60.0f - 30.0f * gCliff.GetNoise(z * 0.5f, 0.0f);
    return hills + 22.0f * std::tanh(edge / 6.0f);
}
static float groundSlope(float x, float z, float *slopeDeg) {
    const float e = 1.0f, g = groundAt(x, z);
    const float gx = (groundAt(x + e, z) - groundAt(x - e, z)) / (2 * e), gz = (groundAt(x, z + e) - groundAt(x, z - e)) / (2 * e);
    *slopeDeg = std::atan(std::sqrt(gx * gx + gz * gz)) * 57.29578f;
    return g;
}

struct Img {
    int w, h;
    std::vector<uint8_t> px;
    Img(int W, int H) : w(W), h(H), px(size_t(W) * H * 3, 0) {}
    void set(int x, int y, const uint8_t *c) {
        if (x < 0 || y < 0 || x >= w || y >= h) return;
        std::memcpy(&px[(size_t(y) * w + x) * 3], c, 3);
    }
    void save(const std::string &path) const {
        FILE *f = std::fopen(path.c_str(), "wb");
        if (!f) return;
        std::fprintf(f, "P6\n%d %d\n255\n", w, h);
        std::fwrite(px.data(), 1, px.size(), f);
        std::fclose(f);
    }
};

static const uint8_t kKindRgb[kKinds][3] = {
    {0, 0, 0}, {236, 150, 56}, {64, 200, 236}, {222, 92, 222}, {232, 220, 72}, {236, 64, 56}};
static const char *kKindName[kKinds] = {"rock", "cheese (caverns)", "spaghetti (tunnels)", "noodles", "long tunnels", "ravines"};

static void rockRgb(float depth, uint8_t *c) {
    const float t = std::clamp(depth / 90.0f, 0.0f, 1.0f);
    const uint8_t v = uint8_t(120 - 60 * t);
    c[0] = v, c[1] = v, c[2] = uint8_t(v + 6);
}

static bool knob(Tune &T, const char *kv) {
    const char *eq = std::strchr(kv, '=');
    if (!eq) return false;
    const std::string k(kv, eq);
    const float v = float(std::atof(eq + 1));
    struct { const char *n; float *p; } m[] = {
        {"coverM", &T.coverM}, {"taperM", &T.taperM}, {"maxDepthM", &T.maxDepthM}, {"cheeseF", &T.cheeseF},
        {"cheeseYF", &T.cheeseYF}, {"cheeseLo", &T.cheeseLo}, {"cheeseHi", &T.cheeseHi}, {"pillarT", &T.pillarT},
        {"spagF", &T.spagF}, {"spagR0", &T.spagR0}, {"spagR1", &T.spagR1}, {"noodleF", &T.noodleF},
        {"noodleR", &T.noodleR}, {"warpM", &T.warpM}, {"longW", &T.longW}, {"ravineOn", &T.ravineOn},
        {"entranceT", &T.entranceT}, {"regionF", &T.regionF}};
    for (auto &e : m)
        if (k == e.n) return *e.p = v, true;
    return false;
}

int main(int argc, char **argv) {
    if (argc < 2) {
        std::printf("cavefield_preview <out-prefix> [seed] [knob=value ...]\n");
        return 1;
    }
    const std::string out = argv[1];
    uint32_t seed = 9;
    Tune T;
    for (int i = 2; i < argc; ++i) {
        if (std::strchr(argv[i], '=')) {
            if (!knob(T, argv[i])) std::printf("unknown knob %s\n", argv[i]);
        } else {
            seed = uint32_t(std::strtoul(argv[i], nullptr, 10));
        }
    }
    gHills.SetSeed(int(seed) + 101), gHills.SetFrequency(1.0f / 350.0f);
    gHills.SetFractalType(FastNoiseLite::FractalType_FBm), gHills.SetFractalOctaves(4);
    gCliff.SetSeed(int(seed) + 102), gCliff.SetFrequency(1.0f / 200.0f);
    const Field F(seed, T);
    auto colAt = [&](float x, float z) {
        float s = 0.0f;
        const float g = groundSlope(x, z, &s);
        return F.column(x, z, g, s);
    };

    // -- THE SIDE CUTS: x -300..300 at 0.25 m a pixel, 15 m over the highest ground to 95 m under the lowest
    {
        const float px = 0.25f, x0 = -300.0f;
        const int W = 2400;
        float gLo = 1e9f, gHi = -1e9f;
        const float zs[3] = {0.0f, 140.0f, 280.0f};
        for (float z : zs)
            for (int a = 0; a < W; ++a) {
                const float g = groundAt(x0 + a * px, z);
                gLo = std::min(gLo, g), gHi = std::max(gHi, g);
            }
        const float yTop = gHi + 15.0f, yBot = gLo - 95.0f;
        const int H = int((yTop - yBot) / px), gap = 12;
        Img im(W, 3 * H + 2 * gap);
        for (int s = 0; s < 3; ++s)
            for (int a = 0; a < W; ++a) {
                const float x = x0 + a * px;
                const Column c = colAt(x, zs[s]);
                for (int b = 0; b < H; ++b) {
                    const float y = yTop - (b + 0.5f) * px;
                    uint8_t rgb[3];
                    if (y > c.ground) {
                        rgb[0] = 150, rgb[1] = 196, rgb[2] = 236;
                    } else {
                        const Sample sm = F.at(c, x, y, zs[s]);
                        if (sm.d < 0.0f) std::memcpy(rgb, kKindRgb[sm.kind], 3);
                        else if (c.ground - y < 0.4f) rgb[0] = 70, rgb[1] = 140, rgb[2] = 50;
                        else rockRgb(c.ground - y, rgb);
                    }
                    im.set(a, s * (H + gap) + b, rgb);
                }
            }
        im.save(out + "_sections.ppm");
        std::printf("sections: 3 cuts at z 0 / 140 / 280 m, x -300..300 m, %.0f m tall each (1 px = 25 cm)\n", yTop - yBot);
    }

    // -- THE LEVEL CUTS: 10, 25, 45, 70 m under the ground, 600 m square at 0.75 m a pixel
    {
        const float px = 0.75f, x0 = -300.0f, z0 = -300.0f;
        const int N = 800, gap = 12;
        const float depths[4] = {10.0f, 25.0f, 45.0f, 70.0f};
        Img im(2 * N + gap, 2 * N + gap);
        for (int q = 0; q < 4; ++q) {
            const int ox = (q % 2) * (N + gap), oy = (q / 2) * (N + gap);
            for (int b = 0; b < N; ++b)
                for (int a = 0; a < N; ++a) {
                    const float x = x0 + (a + 0.5f) * px, z = z0 + (b + 0.5f) * px;
                    const Column c = colAt(x, z);
                    const Sample sm = F.at(c, x, c.ground - depths[q], z);
                    uint8_t rgb[3];
                    if (sm.d < 0.0f) std::memcpy(rgb, kKindRgb[sm.kind], 3);
                    else rockRgb(depths[q], rgb);
                    im.set(ox + a, oy + b, rgb);
                }
        }
        im.save(out + "_plans.ppm");
        std::printf("plans: level with the ground at 10 / 25 (top) and 45 / 70 m (bottom) down, 600 m square each\n");
    }

    // -- THE X-RAY: 1.2 km square at 1 m a pixel, the air under each column every 0.5 m
    {
        const int N = 1200;
        const float x0 = -600.0f, z0 = -600.0f;
        Img im(N, N);
        long mouths = 0;
        for (int b = 0; b < N; ++b)
            for (int a = 0; a < N; ++a) {
                const float x = x0 + a + 0.5f, z = z0 + b + 0.5f;
                const Column c = colAt(x, z);
                int count[kKinds] = {};
                int air = 0;
                bool mouth = false;
                for (float dpt = 0.25f; dpt < 95.0f; dpt += 0.5f) {
                    const Sample sm = F.at(c, x, c.ground - dpt, z);
                    if (sm.d < 0.0f) {
                        ++air, ++count[sm.kind];
                        if (dpt < 0.5f) mouth = true;
                    }
                }
                // the ground's hillshade under it, faint
                const float gx = groundAt(x + 1, z) - groundAt(x - 1, z), gz = groundAt(x, z + 1) - groundAt(x, z - 1);
                const float shade = std::clamp(0.55f + 0.08f * (-gx - gz), 0.2f, 0.9f);
                uint8_t rgb[3] = {uint8_t(40 * shade), uint8_t(46 * shade), uint8_t(40 * shade)};
                if (air > 0) {
                    int best = 1;
                    for (int k = 2; k < kKinds; ++k)
                        if (count[k] > count[best]) best = k;
                    const float t = std::clamp(0.35f + float(air) * 0.5f / 25.0f, 0.35f, 1.0f);   // (25 m of air: full)
                    for (int ch = 0; ch < 3; ++ch) rgb[ch] = uint8_t(kKindRgb[best][ch] * t);
                }
                if (mouth) rgb[0] = rgb[1] = rgb[2] = 255, ++mouths;
                im.set(a, b, rgb);
            }
        im.save(out + "_xray.ppm");
        std::printf("x-ray: 1.2 km square from above; %ld columns (1 m) where a cave meets the ground (white)\n", mouths);
    }

    // -- THE MEASURES: a 160 m square at 0.5 m (the lattice every metre), the ground down to 90 m under the lowest of it
    {
        const float vox = 0.5f;
        const int nx = 320, nz = 320;
        const double xb = -80.0, zb = -80.0;
        float gLo = 1e9f, gHi = -1e9f;
        for (int b = 0; b < nz; b += 4)
            for (int a = 0; a < nx; a += 4) {
                const float g = groundAt(float(xb + a * vox), float(zb + b * vox));
                gLo = std::min(gLo, g), gHi = std::max(gHi, g);
            }
        const double yb = double(gLo) - 92.0;
        const int ny = int((gHi + 1.0f - float(yb)) / vox);
        std::vector<uint8_t> k(size_t(nx) * nz * ny);
        const auto t0 = std::chrono::steady_clock::now();
        fillBlock(F, [&](float x, float z, float *s) { return groundSlope(x, z, s); }, xb, zb, nx, nz, yb, ny, vox, 2, k.data());
        const double fillMs = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count();
        long under = 0, air = 0, byKind[kKinds] = {};
        std::vector<int> runs;
        long mouths = 0;
        std::vector<float> gTop(size_t(nx) * nz);
        for (int b = 0; b < nz; ++b)
            for (int a = 0; a < nx; ++a) gTop[size_t(b) * nx + a] = groundAt(float(xb + a * vox), float(zb + b * vox));
        auto idx = [&](int x, int y, int z) { return size_t(x) + size_t(z) * nx + size_t(y) * nx * nz; };
        for (int b = 0; b < nz; ++b)
            for (int a = 0; a < nx; ++a) {
                const float g = gTop[size_t(b) * nx + a];
                int run = 0;
                bool topAir = false;
                for (int y = ny - 1; y >= 0; --y) {
                    const float yy = float(yb + (y + 0.5) * vox);
                    if (yy > g) continue;
                    ++under;
                    const uint8_t v = k[idx(a, y, b)];
                    if (v != kRock) {
                        ++air, ++byKind[v], ++run;
                        if (g - yy < vox) topAir = true;
                    } else if (run) {
                        runs.push_back(run), run = 0;
                    }
                }
                if (run) runs.push_back(run);
                mouths += topAir;
            }
        std::sort(runs.begin(), runs.end());
        const float p99 = runs.empty() ? 0.0f : runs[std::min(runs.size() - 1, size_t(0.99 * double(runs.size())))] * vox;
        const float mx = runs.empty() ? 0.0f : runs.back() * vox;
        // the largest connected piece (6 ways), of the air under the ground
        std::vector<int> comp(k.size(), 0);
        std::vector<size_t> st;
        long biggest = 0, pieces = 0;
        for (size_t s0 = 0; s0 < k.size(); ++s0) {
            if (k[s0] == kRock || comp[s0]) continue;
            const int y0 = int(s0 / (size_t(nx) * nz)), z0i = int(s0 / nx % nz), x0i = int(s0 % nx);
            if (float(yb + (y0 + 0.5) * vox) > gTop[size_t(z0i) * nx + x0i]) continue;
            ++pieces;
            long n = 0;
            comp[s0] = int(pieces), st.push_back(s0);
            while (!st.empty()) {
                const size_t q = st.back();
                st.pop_back();
                ++n;
                const int y = int(q / (size_t(nx) * nz)), z = int(q / nx % nz), x = int(q % nx);
                const int nb[6][3] = {{x + 1, y, z}, {x - 1, y, z}, {x, y + 1, z}, {x, y - 1, z}, {x, y, z + 1}, {x, y, z - 1}};
                for (const auto &p : nb) {
                    if (p[0] < 0 || p[1] < 0 || p[2] < 0 || p[0] >= nx || p[1] >= ny || p[2] >= nz) continue;
                    const size_t r = idx(p[0], p[1], p[2]);
                    if (k[r] == kRock || comp[r]) continue;
                    if (float(yb + (p[1] + 0.5) * vox) > gTop[size_t(p[2]) * nx + p[0]]) continue;
                    comp[r] = int(pieces), st.push_back(r);
                }
            }
            biggest = std::max(biggest, n);
        }
        std::printf("\nmeasures, 160 m square round the cliff, 0.5 m voxels (%.1f s to fill):\n", fillMs / 1000.0);
        std::printf("  carved %.2f%% of the rock under the ground\n", 100.0 * double(air) / double(std::max(1L, under)));
        for (int i = 1; i < kKinds; ++i)
            std::printf("    %-22s %5.1f%% of the air\n", kKindName[i], 100.0 * double(byKind[i]) / double(std::max(1L, air)));
        std::printf("  vertical air runs: p99 %.1f m, max %.1f m\n", p99, mx);
        std::printf("  columns where a cave meets the ground: %ld of %d (%.3f%%)\n", mouths, nx * nz, 100.0 * double(mouths) / double(nx * nz));
        std::printf("  air pieces %ld, the largest %.1f%% of all the air\n", pieces, 100.0 * double(biggest) / double(std::max(1L, air)));
    }

    // -- STREAMING COST: one block of 32 x 32 columns at 10 cm, 90 m of band (900 voxels), the lattice every 4 voxels
    //    -- and how many voxels the lattice gets wrong against sampling every voxel
    {
        const float vox = 0.1f;
        const int nx = 32, nz = 32, ny = 900;
        std::vector<uint8_t> a(size_t(nx) * nz * ny), b(a.size());
        double ms4 = 0.0;
        long wrong = 0, airN = 0;
        const int blocks = 24;
        for (int q = 0; q < blocks; ++q) {
            const double x0 = -200.0 + 17.3 * q, z0 = -150.0 + 11.1 * q;
            const double y0 = double(groundAt(float(x0), float(z0))) - 88.0;
            auto gfn = [&](float x, float z, float *s) { return groundSlope(x, z, s); };
            const auto t0 = std::chrono::steady_clock::now();
            fillBlock(F, gfn, x0, z0, nx, nz, y0, ny, vox, 4, a.data());
            ms4 += std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count();
            if (q < 4) {
                fillBlock(F, gfn, x0, z0, nx, nz, y0, ny, vox, 1, b.data());
                for (size_t i = 0; i < a.size(); ++i) {
                    wrong += (a[i] == kRock) != (b[i] == kRock);
                    airN += b[i] != kRock;
                }
            }
        }
        std::printf("\nstreaming block (3.2 x 3.2 m, 90 m band, 10 cm voxels): %.1f ms on one core (lattice every 40 cm)\n", ms4 / blocks);
        std::printf("  the lattice vs every voxel: %.2f%% of voxels differ (air/rock), against %.2f%% air\n",
                    100.0 * double(wrong) / double(4 * a.size()), 100.0 * double(airN) / double(4 * a.size()));
    }
    return 0;
}
