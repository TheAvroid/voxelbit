// ---------------------------------------------------------------------------
// borealgen_probe.cpp -- grow the Boundary Waters understory (borealgen.h),
// check each against shrubgen's contract, and draw them. GPU-free.
//
//   g++ -std=c++20 -O2 -I src tests/borealgen_probe.cpp -o build/probe/borealgen_probe.exe
//   ./build/probe/borealgen_probe.exe <out dir>
// ---------------------------------------------------------------------------
#include <chrono>
#include <cstdio>
#include <string>

#include "world/shrubgen.h"
#include "world/borealgen.h"

using namespace v2;

struct Img {
    int w, h;
    std::vector<uint8_t> p;
    Img(int W, int H) : w(W), h(H), p(size_t(W) * H * 3, 0) {
        for (int y = 0; y < H; ++y)
            for (int x = 0; x < W; ++x) set(x, y, 150 + 60 * y / H, 185 + 45 * y / H, 235);
    }
    void set(int x, int y, int r, int g, int b) {
        if (x < 0 || y < 0 || x >= w || y >= h) return;
        const size_t o = (size_t(y) * w + x) * 3;
        p[o] = uint8_t(r), p[o + 1] = uint8_t(g), p[o + 2] = uint8_t(b);
    }
    void save(const std::string &path) const {
        FILE *f = std::fopen(path.c_str(), "wb");
        if (!f) return;
        std::fprintf(f, "P6 %d %d 255\n", w, h);
        std::fwrite(p.data(), 1, p.size(), f);
        std::fclose(f);
    }
};
// Side view, scaled up so a 2-voxel plant is visible: each voxel is S x S px.
void render(Img &im, const VoxModel &m, int ox, int ground, int S) {
    for (int z = 0; z < m.sz; ++z)
        for (int u = 0; u < m.sx; ++u)
            for (int d = 0; d < m.sy; ++d) {
                const uint8_t c = m.at(u, d, z);
                if (!c) continue;
                const auto &pc = m.pal[c - 1];
                const float k = 1.0f - 0.35f * float(d) / float(std::max(1, m.sy));
                for (int a = 0; a < S; ++a)
                    for (int b = 0; b < S; ++b)
                        im.set(ox + u * S + a, ground - z * S - b, int(pc[0] * k), int(pc[1] * k), int(pc[2] * k));
                break;
            }
}

int main(int argc, char **argv) {
    const std::string out = argc > 1 ? argv[1] : ".";
    const auto t0 = std::chrono::steady_clock::now();
    const std::vector<VoxModel> set = generateBorealUnderstory(0xB0E45EEDu);
    const double ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count();
    std::printf("grew %zu in %.0f ms\n", set.size(), ms);
    int bad = 0;
    for (size_t i = 0; i < set.size(); ++i) {
        const VoxModel &m = set[i];
        std::string why;
        const bool ok = shrubGenSelfCheck(m, &why);
        if (!ok) ++bad;
        long n = 0;
        for (uint8_t c : m.m) n += c != 0;
        std::printf("%2zu species %2d  %3d x %3d x %3d  voxels %6ld  %s%s\n", i, borealgen::bgSpeciesOf(int(i)), m.sx,
                    m.sy, m.sz, n, ok ? "ok" : "FAIL ", why.c_str());
    }
    // four rows: shrubs, ground layer, floor, the Sierra's dead wood -- each
    // scaled to be seen
    const int rows[5] = {0, 12, 25, 36, borealgen::kBgCount};
    const int scale[4] = {3, 6, 4, 4};
    for (int row = 0; row < 4; ++row) {
        const int S = scale[row];
        int W = 20, H = 0;
        for (int i = rows[row]; i < rows[row + 1]; ++i) { W += set[size_t(i)].sx * S + 12; H = std::max(H, set[size_t(i)].sz * S); }
        Img im(W, H + 30);
        int ox = 20;
        for (int i = rows[row]; i < rows[row + 1]; ++i) { render(im, set[size_t(i)], ox, H + 15, S); ox += set[size_t(i)].sx * S + 12; }
        im.save(out + "/boreal_" + std::to_string(row) + ".ppm");
    }
    std::printf("%s\n", bad ? "FAILURES" : "all pass the shrub contract");
    return bad ? 1 : 0;
}
