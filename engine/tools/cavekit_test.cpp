// cavekit_test.cpp -- the cave kit off the engine (2026-10-28): every piece grown, one site's layout on a made-up hill,
// assembled; a plan picture of the result (air seen from above, by depth) and the numbers.
// Build: g++ -O2 -std=c++17 -I../src cavekit_test.cpp -o cavekit_test.exe   Run: cavekit_test.exe out.ppm [seed]
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <vector>

#include "world/cavekit.h"

namespace v2 {
VoxModel orbWebModel(int *, int *, int *) { return VoxModel{}; }
}
using namespace v2::cave;

int main(int argc, char **argv) {
    if (argc < 2) return 1;
    const int seed = argc > 2 ? std::atoi(argv[2]) : 7;
    uint8_t surface[kSurfaceN][3] = {};
    std::vector<KitPiece> kit(size_t(kKitKinds * kKitBands));
    decltype(v2::VoxModel::pal) pal{};
    const auto t0 = std::chrono::steady_clock::now();
    for (int k = 0; k < kKitKinds; ++k)
        for (int b = 0; b < kKitBands; ++b) {
            KitPiece &P = kit[size_t(kitPieceIndex(k, b))];
            if (!kitBuild(k, b, surface, nullptr, nullptr, &P, &pal)) { std::printf("piece %d %d FAILED\n", k, b); return 1; }
            long air = 0;
            for (uint8_t v : P.vox) air += v == 0;
            // the openings' bore: air at each open side's middle at floor + 1 m
            std::string sides;
            for (int d = 0; d < 4; ++d) {
                const int x = d == 0 ? 0 : d == 2 ? kKitCell - 1 : kKitCell / 2, z = d == 3 ? 0 : d == 1 ? kKitCell - 1 : kKitCell / 2;
                const int fl = kKitFloor + (k == kKitRamp && d == 0 ? kKitStep : 0);
                int a = 0;
                for (int y = fl; y < fl + 20; ++y) a += P.vox[size_t(x) + size_t(z) * kKitCell + size_t(y) * kKitCell * kKitCell] == 0;
                sides += (kitOpen(k) >> d & 1) ? (a >= 18 ? "o" : "X") : (a ? "!" : "-");
            }
            std::printf("%-11s band %d: %ld m3 air, %zu plants, %zu lights, %zu ore, openings W N E S %s\n", kitName(k), b, air / 1000,
                        P.flora.size(), P.lights.size(), P.deposits.size(), sides.c_str());
        }
    std::printf("kit grown in %.1f s\n", std::chrono::duration<double>(std::chrono::steady_clock::now() - t0).count());
    // A HILL: flat to the mouth at x 0, rising 0.9 a metre for 28 m then 0.15 (the way in along +x), datum 0, mouth 100 m
    const float ang = argc > 3 ? float(std::atof(argv[3])) * 3.14159265f / 180.0f : 0.0f;
    const float ux = std::cos(ang), uz = std::sin(ang);
    auto top = [ux, uz](int64_t ci, int64_t cj) {
        const double u = double(ci) * 0.1 * ux + double(cj) * 0.1 * uz;
        return int(1000 + (u < 0 ? 0.0 : u < 28 ? 9.0 * u : 252 + 1.5 * (u - 28)));
    };
    const std::function<int(int64_t, int64_t)> topF = top;
    const std::function<int(int64_t, int64_t)> look = [](int64_t, int64_t) { return 0; };
    KitLayout K;
    if (!kitLayout(seed, 0.0, 0.0, ux, uz, 1000, topF, -1500, -1500, 3000, 3000, &K)) { std::printf("no layout\n"); return 1; }
    std::printf("layout: %zu cells, first cell floor %.1f m under the mouth\n", K.cells.size(), (1000 - K.floor0) * 0.1);
    for (const KitPlace &c : K.cells) std::printf("  cell %d %d level %d: %s band %d rot %d\n", c.cx, c.cz, c.level, kitName(c.kind), c.band, c.rot);
    const Shape ms = kitMouthShape(K, 0.0, 0.0, ux, uz, 1000);
    Out mouth, all;
    if (!build(0.0, 0.0, ux, uz, topF, look, surface, &mouth, ms)) { std::printf("mouth failed\n"); return 1; }
    std::vector<int> tileKit, tileY0;
    kitAssemble(K, kit, mouth, &all, &tileKit, &tileY0, topF);
    int kt = 0;
    for (int t : tileKit) kt += t >= 0;
    std::printf("assembled: %d x %d x %d, %zu plants, %zu lights, %ld coal %ld iron %ld amethyst %ld gold %ld diamonds; %d of %zu tiles the kit's\n",
                all.sx, all.sy, all.sz, all.flora.size(), all.lights.size(), all.coal, all.iron, all.amethyst, all.gold, all.diamonds, kt, tileKit.size());
    // THE WALK'S REACH from 4 m in at the mouth (as /cavereach: step up 0.95 m, drop 3 m, 1.8 m of head): per column the
    // highest floor reached (green) or a floor never reached (red)
    const size_t PL = size_t(all.sx) * all.sz;
    auto solid = [&](int x, int y, int z) { return y < 0 || (y < all.sy && all.walk[size_t(x) + size_t(z) * all.sx + size_t(y) * PL] != 0); };
    auto standable = [&](int x, int y, int z) {
        if (y <= 0 || y + 18 > all.sy || !solid(x, y - 1, z)) return false;
        for (int k = 0; k < 18; ++k) if (solid(x, y + k, z)) return false;
        return true;
    };
    std::vector<uint8_t> reach(size_t(all.sx) * all.sz * all.sy, 0);
    std::vector<std::array<int, 3>> st;
    {
        const int sx0 = int(std::floor(4.0 * ux / 0.1)) - int(all.ci0), sz0 = int(std::floor(4.0 * uz / 0.1)) - int(all.cj0);
        for (int y = all.sy - 19; y > 0; --y) if (standable(sx0, y, sz0)) { st.push_back({sx0, y, sz0}); break; }
        std::printf("reach starts at %d %d %d (%zu)%c", sx0, sz0, st.empty() ? -1 : st[0][1], st.size(), 10);
    }
    for (auto &p : st) reach[size_t(p[0]) + size_t(p[2]) * all.sx + size_t(p[1]) * PL] = 1;
    long nReach = 0;
    while (!st.empty()) {
        const auto p = st.back(); st.pop_back(); ++nReach;
        static const int D4[4][2] = {{1, 0}, {-1, 0}, {0, 1}, {0, -1}};
        for (const auto &d : D4) {
            const int nx = p[0] + d[0], nz = p[2] + d[1];
            if (nx < 0 || nz < 0 || nx >= all.sx || nz >= all.sz) continue;
            for (int ny = p[1] - 30; ny <= p[1] + 9; ++ny) {
                if (ny <= 0 || !standable(nx, ny, nz)) continue;
                bool clear = true;
                for (int h = p[1] + 18; h < ny + 18 && clear; ++h) clear = !solid(p[0], h, p[2]);
                if (!clear) continue;
                uint8_t &r = reach[size_t(nx) + size_t(nz) * all.sx + size_t(ny) * PL];
                if (!r) r = 1, st.push_back({nx, ny, nz});
            }
        }
    }
    std::printf("reached %ld floor cells%c", nReach, 10);
    // the picture: from above, the highest air in each column (inside the model's rock: m == 0 with rock over it)
    const int W = all.sx / 2, H = all.sz / 2;
    std::vector<uint8_t> img(size_t(W) * H * 3, 20);
    const size_t plane = size_t(all.sx) * all.sz;
    for (int z = 0; z < H; ++z)
        for (int x = 0; x < W; ++x) {
            const size_t c = size_t(x * 2) + size_t(z * 2) * all.sx;
            int hiAir = -1;
            bool rockOver = false;
            for (int y = all.sy - 1; y >= 0; --y) {
                if (all.model.m[c + size_t(y) * plane]) rockOver = true;
                else if (rockOver) { hiAir = y; break; }
            }
            uint8_t *p = &img[(size_t(H - 1 - z) * W + x) * 3];
            {   // (the reach: green a reached floor in this column, red one never reached)
                bool any = false, got = false;
                for (int y = 1; y < all.sy - 18; ++y)
                    if (standable(x * 2, y, z * 2) && all.colTop[c] > 0) { any = true; got = got || reach[c + size_t(y) * plane]; }
                (void)any;
                if (got) { p[0] = 60, p[1] = 220, p[2] = 90; continue; }
            }
            if (all.colTop[c] > 0 && hiAir < 0) p[0] = 70, p[1] = 70, p[2] = 74;
            if (hiAir >= 0) {
                const float t = std::min(1.0f, float(all.sy - hiAir) / float(all.sy));
                p[0] = uint8_t(240 - 200 * t), p[1] = uint8_t(220 - 150 * t), p[2] = uint8_t(160 + 80 * t);
            }
        }
    FILE *f = std::fopen(argv[1], "wb");
    std::fprintf(f, "P6\n%d %d\n255\n", W, H);
    std::fwrite(img.data(), 1, img.size(), f);
    std::fclose(f);
    return 0;
}
