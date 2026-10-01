// reptile_probe.cpp -- dumps every generated reptile frame as top and side
// views (raw RGB), for a contact sheet. See ai/reptilegen.h.
//
//   g++ -std=c++20 -O2 -I src tests/reptile_probe.cpp -o build/reptile_probe.exe
//   build/reptile_probe.exe OUT.rgb   (writes W H header line to stdout)
#include "ai/reptilegen.h"

#include <cstdio>
#include <vector>

using namespace v2;

int main(int argc, char **argv) {
    std::vector<VoxModel> ms;
    for (int f = 0; f < reptilegen::kGatorFrames; ++f) ms.push_back(reptilegen::alligatorFrame(f));
    for (int f = 0; f < reptilegen::kTurtleFrames; ++f) ms.push_back(reptilegen::turtleFrame(f));
    for (int f = 0; f < reptilegen::kSnakeFrames; f += 2) ms.push_back(reptilegen::cottonmouthFrame(f));
    const int S = 8, cellW = 34, cellH = 34 + 10;
    const int W = int(ms.size()) * cellW * S, H = cellH * S;
    std::vector<unsigned char> img(size_t(W) * size_t(H) * 3, 230);
    auto px = [&](int x, int y, const std::array<uint8_t, 4> &c, float sh) {
        for (int a = 0; a < S; ++a)
            for (int b = 0; b < S; ++b) {
                const size_t k = (size_t(y * S + b) * size_t(W) + size_t(x * S + a)) * 3;
                img[k] = (unsigned char)(c[0] * sh), img[k + 1] = (unsigned char)(c[1] * sh), img[k + 2] = (unsigned char)(c[2] * sh);
            }
    };
    for (size_t i = 0; i < ms.size(); ++i) {
        const VoxModel &m = ms[i];
        const int ox = int(i) * cellW;
        // TOP: looking down, nose up the page
        for (int y = 0; y < m.sy; ++y)
            for (int x = 0; x < m.sx; ++x)
                for (int z = m.sz - 1; z >= 0; --z)
                    if (uint8_t c = m.at(x, y, z)) { px(ox + x, y, m.pal[size_t(c) - 1], 0.6f + 0.4f * float(z) / float(m.sz)); break; }
        // SIDE: nose left, z up
        for (int y = 0; y < m.sy; ++y)
            for (int z = 0; z < m.sz; ++z)
                for (int x = 0; x < m.sx; ++x)
                    if (uint8_t c = m.at(x, y, z)) { px(ox + y, 34 + 8 - z, m.pal[size_t(c) - 1], 1.0f); break; }
    }
    FILE *f = std::fopen(argc > 1 ? argv[1] : "reptiles.rgb", "wb");
    std::fwrite(img.data(), 1, img.size(), f);
    std::fclose(f);
    std::printf("%d %d\n", W, H);
    return 0;
}
