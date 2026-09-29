// ---------------------------------------------------------------------------
// oakfloorgen_probe.cpp -- grow the Kettle Moraine oak-wood floor
// (oakfloorgen.h), check each model against shrubgen's contract, and draw them.
// GPU-free.
//
//   g++ -std=c++20 -O2 -Wall -Wextra -Wshadow -I src tests/oakfloorgen_probe.cpp -o build/probe/oakfloorgen_probe.exe
//   ./build/probe/oakfloorgen_probe.exe <out dir> [seeds]
//
// Writes oak_<row>.ppm contact sheets (side view, depth-shaded, lit from above)
// and checks the contract over `seeds` seeds (default 21). Exit code is the
// number of failures.
// ---------------------------------------------------------------------------
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <string>

#include "world/shrubgen.h"
#include "world/borealgen.h"
#include "world/oakfloorgen.h"

using namespace v2;

namespace {

struct Img {
    int w, h;
    std::vector<uint8_t> p;
    Img(int W, int H) : w(W), h(H), p(size_t(W) * size_t(H) * 3, 0) {
        for (int y = 0; y < H; ++y)
            for (int x = 0; x < W; ++x) set(x, y, 150 + 60 * y / H, 185 + 45 * y / H, 235);
    }
    void set(int x, int y, int r, int g, int b) {
        if (x < 0 || y < 0 || x >= w || y >= h) return;
        const size_t o = (size_t(y) * size_t(w) + size_t(x)) * 3;
        p[o] = uint8_t(std::clamp(r, 0, 255)), p[o + 1] = uint8_t(std::clamp(g, 0, 255)), p[o + 2] = uint8_t(std::clamp(b, 0, 255));
    }
    void save(const std::string &path) const {
        FILE *f = std::fopen(path.c_str(), "wb");
        if (!f) return;
        std::fprintf(f, "P6 %d %d 255\n", w, h);
        std::fwrite(p.data(), 1, p.size(), f);
        std::fclose(f);
    }
};

// A 3/4 view: oblique, from the front-left and a little above. Painter's order
// back to front, each voxel a small cube (top face lighter, side darker).
void render(Img &im, const VoxModel &m, int ox, int ground, int S) {
    const int dy = std::max(1, S / 2);   // how far one step in depth shifts up/right
    for (int y = m.sy - 1; y >= 0; --y)
        for (int z = 0; z < m.sz; ++z)
            for (int x = 0; x < m.sx; ++x) {
                const uint8_t c = m.at(x, y, z);
                if (!c) continue;
                const auto &pc = m.pal[size_t(c - 1)];
                const int sx = ox + x * S + y * dy, sy = ground - z * S - y * dy;
                const bool topOpen = !m.at(x, y, z + 1), frontOpen = !m.at(x, y - 1, z);
                for (int a = 0; a < S; ++a)
                    for (int b = 0; b < S; ++b) {
                        float k = frontOpen ? 0.9f : 0.75f;
                        if (b >= S - dy && topOpen) k = 1.08f;    // the top face
                        if (a >= S - 1 || b == 0) k *= 0.85f;     // a faint edge
                        im.set(sx + a, sy - b, int(pc[0] * k), int(pc[1] * k), int(pc[2] * k));
                    }
            }
}

}  // namespace

int main(int argc, char **argv) {
    const std::string out = argc > 1 ? argv[1] : "";
    const int seeds = argc > 2 ? std::atoi(argv[2]) : 21;
    // species ids never collide with the other kind-9 sets
    for (int i = 0; i < oakfloorgen::kOfCount; ++i) {
        const int s = oakfloorgen::ofSpeciesOf(i);
        if (s <= 21) { std::printf("slot %d species %d collides with shrubgen/borealgen/pads\n", i, s); return 99; }
    }
    const uint32_t seed = 0x0A4F5EEDu;
    const auto t0 = std::chrono::steady_clock::now();
    const std::vector<VoxModel> set = generateOakFloor(seed);
    const double ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count();
    std::printf("grew %zu in %.1f ms\n", set.size(), ms);
    int bad = 0;
    for (size_t i = 0; i < set.size(); ++i) {
        const VoxModel &m = set[i];
        std::string why;
        const bool ok = shrubGenSelfCheck(m, &why);
        if (!ok) ++bad;
        long n = 0;
        bool used[256] = {};
        int cols = 0;
        for (uint8_t c : m.m)
            if (c) { ++n; if (!used[c]) used[c] = true, ++cols; }
        const int sp = oakfloorgen::ofSpeciesOf(int(i));
        std::printf("%2zu %2d %-24s v%d %3d x %3d x %3d  vox %6ld  cols %2d  %s  %s%s\n", i, sp, oakfloorgen::ofSpeciesName(sp),
                    oakfloorgen::kOfSlots[i].variant, m.sx, m.sy, m.sz, n, cols, oakfloorgen::ofSolid(sp) ? "SOLID" : "walk ",
                    ok ? "ok" : "FAIL ", why.c_str());
    }
    // the contract over many seeds, and determinism
    int seedBad = 0;
    for (int s = 1; s <= seeds; ++s) {
        const std::vector<VoxModel> v = generateOakFloor(uint32_t(s) * 0x9E3779B1u);
        for (size_t i = 0; i < v.size(); ++i) {
            std::string why;
            if (!shrubGenSelfCheck(v[i], &why)) {
                ++seedBad;
                if (seedBad < 20) std::printf("seed %d slot %zu: %s\n", s, i, why.c_str());
            }
        }
    }
    const std::vector<VoxModel> again = generateOakFloor(seed);
    int nondet = 0;
    for (size_t i = 0; i < set.size(); ++i) nondet += again[i].m != set[i].m;
    std::printf("%d seeds: %d contract failures; %s\n", seeds, seedBad, nondet ? "NOT DETERMINISTIC" : "deterministic");
    bad += seedBad + nondet;

    if (!out.empty()) {
        // rows by what they are, each scaled to be seen
        struct Row { int a, b, S; const char *name; };
        const Row rows[] = {{0, 4, 5, "hazel"},        {4, 9, 5, "dogwood_ash"},   {9, 14, 6, "bramble_goose"},
                            {14, 19, 4, "vib_witch"},  {19, 24, 5, "iron_seed"},   {24, 31, 8, "ferns_sedge"},
                            {31, 38, 9, "forbs1"},     {38, 46, 10, "forbs2"},     {46, 51, 5, "pond1"},
                            {51, 55, 4, "pond2"},      {55, 62, 9, "fungi_litter"}, {62, 65, 5, "logs1"},
                            {65, 67, 4, "logs2"},      {67, 71, 7, "stumps"},
                            {71, 79, 5, "newengland_shrubs"}, {79, 85, 9, "newengland_floor"},
                            {85, 98, 5, "appalachia_shrubs"}, {98, 104, 9, "appalachia_floor"}};
        for (const Row &row : rows) {
            const int S = row.S;
            int W = 20, H = 0;
            for (int i = row.a; i < row.b; ++i) {
                const VoxModel &m = set[size_t(i)];
                W += m.sx * S + m.sy * std::max(1, S / 2) + 14;
                H = std::max(H, m.sz * S + m.sy * std::max(1, S / 2));
            }
            Img im(W, H + 30);
            int ox = 20;
            for (int i = row.a; i < row.b; ++i) {
                const VoxModel &m = set[size_t(i)];
                render(im, m, ox, H + 15, S);
                ox += m.sx * S + m.sy * std::max(1, S / 2) + 14;
            }
            im.save(out + "/oak_" + row.name + ".ppm");
        }
        std::printf("contact sheets written to %s\n", out.c_str());
    }
    std::printf("%s\n", bad ? "FAILURES" : "all pass the shrub contract");
    return bad;
}
