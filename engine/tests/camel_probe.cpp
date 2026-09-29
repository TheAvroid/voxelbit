// camel_probe.cpp -- every camel frame as a contact sheet (side views, plus the
// front and top of frame 0), and the measured heights. See ai/camelgen.h.
//
//   g++ -std=c++20 -O2 -I src tests/camel_probe.cpp -o build/camel_probe.exe
//   build/camel_probe.exe OUT.rgb      (prints "W H" -- raw RGB)
#include "ai/camelgen.h"

#include <cstdio>
#include <vector>

using namespace v2;

int main(int argc, char **argv) {
    std::vector<VoxModel> fr;
    for (int f = 0; f < camelgen::kCamelFrames; ++f) fr.push_back(camelgen::camelFrame(f));
    const VoxModel &m0 = fr[0];
    // heights: the top voxel over the hump (y ~ 1.8 m), over the shoulder (y ~ 1.2 m), anywhere
    auto topAt = [&](const VoxModel &m, int y0, int y1) {
        int top = -1;
        for (int z = 0; z < m.sz; ++z)
            for (int y = y0; y <= y1; ++y)
                for (int x = 0; x < m.sx; ++x)
                    if (m.at(x, y, z)) top = z;
        return float(top + 1) * 0.1f;
    };
    size_t n = 0;
    for (auto c : m0.m) n += c != 0;
    std::printf("frame 0: %zu voxels, box %dx%dx%d\n", n, m0.sx, m0.sy, m0.sz);
    std::printf("hump top %.2f m, shoulder %.2f m, head top %.2f m, overall %.2f m\n", topAt(m0, 16, 20),
                topAt(m0, 11, 13), topAt(m0, 0, 7), topAt(m0, 0, m0.sy - 1));
    const int S = 6, cw = m0.sy + 2, ch = m0.sz + 2;
    const int cols = 8, rows = 2 + 1;
    const int W = cols * cw * S, H = rows * ch * S;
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
    for (int f = 0; f < camelgen::kCamelFrames; ++f) {
        const VoxModel &m = fr[size_t(f)];
        const int ox = (f % cols) * cw, oy = (f / cols) * ch;
        for (int y = 0; y < m.sy; ++y)
            for (int z = 0; z < m.sz; ++z)
                for (int x = 0; x < m.sx; ++x)   // seen from -x: the near (left) side first
                    if (uint8_t c = m.at(x, y, z)) { px(ox + y, oy + m.sz - 1 - z, m.pal[c - 1], 1.0f - 0.35f * float(x) / m.sx); break; }
    }
    // front (from -y) and top of frame 0
    {
        const int oy = 2 * ch;
        for (int x = 0; x < m0.sx; ++x)
            for (int z = 0; z < m0.sz; ++z)
                for (int y = 0; y < m0.sy; ++y)
                    if (uint8_t c = m0.at(x, y, z)) { px(x, oy + m0.sz - 1 - z, m0.pal[c - 1], 1.0f - 0.4f * float(y) / m0.sy); break; }
        for (int y = 0; y < m0.sy; ++y)
            for (int x = 0; x < m0.sx; ++x)
                for (int z = m0.sz - 1; z >= 0; --z)
                    if (uint8_t c = m0.at(x, y, z)) { px(cw + y, oy + x, m0.pal[c - 1], 0.6f + 0.4f * float(z) / m0.sz); break; }
    }
    FILE *fo = std::fopen(argc > 1 ? argv[1] : "camel.rgb", "wb");
    std::fwrite(img.data(), 1, img.size(), fo);
    std::fclose(fo);
    std::printf("%d %d\n", W, H);
    return 0;
}
