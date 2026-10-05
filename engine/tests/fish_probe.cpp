// fish_probe.cpp -- every grown fish's swim strip as a contact sheet (side and
// top views), with each frame's size and voxel count. See ai/fishgen.h.
//
//   g++ -std=c++20 -O2 -I src tests/fish_probe.cpp -o build/fish_probe.exe
//   build/fish_probe.exe OUT.rgb        (prints "W H" -- raw RGB)
#include "ai/fishgen.h"

#include <cstdio>
#include <cstdlib>
#include <vector>

using namespace v2;
using namespace v2::fishgen;

int main(int argc, char **argv) {
    const char *names[] = {"salmon", "bass", "koi", "minnow", "catfish", "bluegill", "betta", "cod", "goldfish", "pike", "walleye", "laketrout", "perch", "bowfin", "gar", "yellowtang", "idol", "parrot", "trigger", "shark", "turtle", "dolphin", "stingray", "octopus"};
    const int s0 = argc > 2 ? std::atoi(argv[2]) : 0;   // the first species to draw (15: the sea)
    std::vector<std::vector<VoxModel>> rows;
    int maxF = 0, cw = 0, ch = 0;
    for (int s = s0; s < kSpeciesCount; ++s) {
        std::vector<VoxModel> row;
        for (int f = 0; f < framesOf(Species(s)); ++f) row.push_back(frame(Species(s), f));
        size_t n = 0;
        for (auto v : row[0].m) n += v != 0;
        std::printf("%-8s %2d frames, grid %d x %d x %d, %zu voxels in frame 0\n", names[s], int(row.size()), row[0].sx,
                    row[0].sy, row[0].sz, n);
        maxF = std::max(maxF, int(row.size()));
        cw = std::max(cw, row[0].sy + 2), ch = std::max(ch, row[0].sz + row[0].sx + 3);
        rows.push_back(std::move(row));
    }
    if (argc < 2) return 0;
    const int S = 12;
    const int W = maxF * cw * S, H = int(rows.size()) * ch * S;
    std::vector<unsigned char> img(size_t(W) * H * 3, 235);
    auto px = [&](int X, int Y, const std::array<uint8_t, 4> &c, float sh) {
        for (int a = 0; a < S; ++a)
            for (int b = 0; b < S; ++b) {
                const int xx = X * S + a, yy = Y * S + b;
                if (xx < 0 || yy < 0 || xx >= W || yy >= H) continue;
                unsigned char *q = &img[(size_t(yy) * W + xx) * 3];
                q[0] = (unsigned char)(c[0] * sh), q[1] = (unsigned char)(c[1] * sh), q[2] = (unsigned char)(c[2] * sh);
            }
    };
    for (size_t r = 0; r < rows.size(); ++r)
        for (size_t f = 0; f < rows[r].size(); ++f) {
            const VoxModel &m = rows[r][f];
            const int ox = int(f) * cw, oy = int(r) * ch;
            for (int y = 0; y < m.sy; ++y)
                for (int z = 0; z < m.sz; ++z)   // side
                    for (int x = 0; x < m.sx; ++x)
                        if (uint8_t c = m.at(x, y, z)) {
                            px(ox + y, oy + m.sz - 1 - z, m.pal[c - 1], 1.0f);
                            break;
                        }
            for (int y = 0; y < m.sy; ++y)
                for (int x = 0; x < m.sx; ++x)   // top
                    for (int z = m.sz - 1; z >= 0; --z)
                        if (uint8_t c = m.at(x, y, z)) {
                            px(ox + y, oy + m.sz + 1 + x, m.pal[c - 1], 0.8f);
                            break;
                        }
        }
    FILE *f = std::fopen(argv[1], "wb");
    std::fwrite(img.data(), 1, img.size(), f);
    std::fclose(f);
    std::printf("%d %d\n", W, H);
}
