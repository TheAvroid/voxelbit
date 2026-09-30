// duck_probe.cpp -- every duck clip as a contact sheet (side views). See ai/duckgen.h.
//   g++ -std=c++20 -O2 -I src tests/duck_probe.cpp -o build/duck_probe.exe
//   build/duck_probe.exe OUT.rgb        (prints "W H" -- raw RGB)
#include "ai/duckgen.h"

#include <cstdio>
#include <vector>

using namespace v2;
using namespace v2::duckgen;

int main(int argc, char **argv) {
    std::vector<std::vector<VoxModel>> rows;
    int maxF = 0, cw = 0, ch = 0;
    for (int s = 0; s < kSpeciesCount; ++s)
        for (int c = 0; c < kClipCount; ++c) {
            std::vector<VoxModel> row;
            for (int f = 0; f < framesOf(c); ++f) row.push_back(frame(Species(s), c, f));
            size_t n = 0;
            for (auto v : row[0].m) n += v != 0;
            std::printf("%s clip %d: %d frames, grid %d x %d x %d, %zu voxels\n", s ? "duckling" : "hen", c, int(row.size()),
                        row[0].sx, row[0].sy, row[0].sz, n);
            maxF = std::max(maxF, int(row.size()));
            cw = std::max(cw, row[0].sy + 2), ch = std::max(ch, row[0].sz + 2);
            rows.push_back(std::move(row));
        }
    if (argc < 2) return 0;
    const int S = 10;
    const int W = maxF * cw * S, H = int(rows.size()) * ch * S;
    std::vector<unsigned char> img(size_t(W) * H * 3, 200);
    for (size_t r = 0; r < rows.size(); ++r)
        for (size_t f = 0; f < rows[r].size(); ++f) {
            const VoxModel &m = rows[r][f];
            const int ox = int(f) * cw, oy = int(r) * ch;
            for (int y = 0; y < m.sy; ++y)
                for (int z = 0; z < m.sz; ++z)
                    for (int x = 0; x < m.sx; ++x)
                        if (uint8_t c = m.at(x, y, z)) {
                            for (int a = 0; a < S; ++a)
                                for (int b = 0; b < S; ++b) {
                                    const int xx = (ox + y) * S + a, yy = (oy + m.sz - 1 - z) * S + b;
                                    unsigned char *q = &img[(size_t(yy) * W + xx) * 3];
                                    q[0] = m.pal[c - 1][0], q[1] = m.pal[c - 1][1], q[2] = m.pal[c - 1][2];
                                }
                            break;
                        }
            // the waterline
            for (int y = 0; y < m.sy; ++y)
                for (int a = 0; a < S; ++a) {
                    const int xx = (ox + y) * S + a, yy = (oy + m.sz / 2) * S;
                    unsigned char *q = &img[(size_t(yy) * W + xx) * 3];
                    q[0] = 40, q[1] = 90, q[2] = 200;
                }
        }
    FILE *f = std::fopen(argv[1], "wb");
    std::fwrite(img.data(), 1, img.size(), f);
    std::fclose(f);
    std::printf("%d %d\n", W, H);
}
