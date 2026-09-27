// ---------------------------------------------------------------------------
// birchset_probe.cpp -- grow birchgen's forty-eight, check each against the
// contract, measure them the way birch_originals_probe measures the hand-made
// sixteen, and draw them for looking at. GPU-free.
//
//   g++ -std=c++20 -O2 -I src tests/birchset_probe.cpp -o build/probe/birchset_probe.exe
//   ./build/probe/birchset_probe.exe <out dir>
// ---------------------------------------------------------------------------
#include <chrono>
#include <cstdio>
#include <map>
#include <string>

#include "world/birchgen.h"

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
void render(Img &im, const VoxModel &m, int ox, int ground) {
    for (int z = 0; z < m.sz; ++z)
        for (int u = 0; u < m.sx; ++u)
            for (int d = 0; d < m.sy; ++d) {
                const uint8_t c = m.at(u, d, z);
                if (!c) continue;
                const auto &pc = m.pal[c - 1];
                const float k = 1.0f - 0.35f * float(d) / float(std::max(1, m.sy));
                im.set(ox + u, ground - z, int(pc[0] * k), int(pc[1] * k), int(pc[2] * k));
                break;
            }
}

int main(int argc, char **argv) {
    const std::string out = argc > 1 ? argv[1] : ".";
    const auto t0 = std::chrono::steady_clock::now();
    const std::vector<VoxModel> set = birchgen::generateBirchSet(0xB12C5EEDu);
    const double ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count();
    std::printf("grew %zu in %.0f ms\n", set.size(), ms);
    int bad = 0;
    long greens[4] = {};
    for (size_t i = 0; i < set.size(); ++i) {
        const VoxModel &m = set[i];
        std::string why;
        const bool ok = birchgen::birchGenSelfCheck(m, &why);
        if (!ok) ++bad;
        long n = 0, leaf = 0, nb = 0;
        for (int z = 0; z < m.sz; ++z)
            for (int y = 0; y < m.sy; ++y)
                for (int x = 0; x < m.sx; ++x) {
                    const uint8_t c = m.at(x, y, z);
                    if (!c) continue;
                    ++n;
                    if (c >= 5) {
                        ++leaf;
                        ++greens[c - 5];
                        static const int D[6][3] = {{1,0,0},{-1,0,0},{0,1,0},{0,-1,0},{0,0,1},{0,0,-1}};
                        for (auto &dd : D) if (m.at(x + dd[0], y + dd[1], z + dd[2])) ++nb;
                    }
                }
        std::printf("%2zu %-34s %3d x %3d x %3d  voxels %6ld  leaf %4.1f%%  nbrs %.2f  %s%s\n", i,
                    birchgen::kSlots[i].what, m.sx, m.sy, m.sz, n, 100.0 * leaf / std::max(1L, n),
                    leaf ? double(nb) / leaf : 0.0, ok ? "ok" : "FAIL ", why.c_str());
    }
    const long gt = greens[0] + greens[1] + greens[2] + greens[3];
    std::printf("green shares: dark %.0f%%  mid %.0f%%  grey %.0f%%  light %.0f%%   (originals 53/26/16/4)\n",
                100.0 * greens[0] / gt, 100.0 * greens[1] / gt, 100.0 * greens[2] / gt, 100.0 * greens[3] / gt);
    for (int row = 0; row < int(set.size() + 7) / 8; ++row) {
        int W = 20, H = 0;
        for (int i = row * 8; i < std::min(int(set.size()), row * 8 + 8); ++i) { W += set[size_t(i)].sx + 16; H = std::max(H, set[size_t(i)].sz); }
        Img im(W, H + 20);
        int ox = 20;
        for (int i = row * 8; i < std::min(int(set.size()), row * 8 + 8); ++i) { render(im, set[size_t(i)], ox, H + 10); ox += set[size_t(i)].sx + 16; }
        im.save(out + "/birchset_" + std::to_string(row) + ".ppm");
    }
    return bad ? 1 : 0;
}
