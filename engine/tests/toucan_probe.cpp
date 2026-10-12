// toucan_probe.cpp -- the tropics' birds (ai/songgen.h): the keel-billed toucan, and
// (2026-10-02) the scarlet, blue-and-yellow and great green macaws and the
// sulphur-crested cockatoo -- build/toucan_probe.exe OUT.ppm [toucan|scarlet|blue|green|cockatoo]:
// the perched turn and the flight poses as a contact sheet, side view above and
// top view below. GPU-free.
//
//   g++ -std=c++20 -O2 -I src tests/toucan_probe.cpp -o build/toucan_probe.exe
//   build/toucan_probe.exe OUT.ppm
#include "ai/songgen.h"

#include <cstdio>
#include <string>
#include <vector>

using namespace v2;

int main(int argc, char **argv) {
    const std::string out = argc > 1 ? argv[1] : "toucan.ppm";
    const std::string who = argc > 2 ? argv[2] : "toucan";
    const songgen::Kind k = who == "scarlet" ? songgen::kScarletMacaw : who == "blue" ? songgen::kBlueMacaw
                          : who == "green" ? songgen::kGreenMacaw : who == "cockatoo" ? songgen::kCockatoo : who == "hummingbird" ? songgen::kHummingbird : who == "cardinal" ? songgen::kCardinal : songgen::kToucan;
    std::vector<VoxModel> ms;
    for (int f : {0, 5, 10}) ms.push_back(songgen::perchFrame(k, f));
    for (int f = 0; f < songgen::kAirFrames; f += 2) ms.push_back(songgen::airFrame(k, f));
    ms.push_back(songgen::perchFrame(songgen::kToucan, 0));   // the toucan, for scale
    ms.push_back(songgen::perchFrame(songgen::kCardinal, 0));   // for scale
    const int sc = 6;
    int W = 0, H = 0;
    for (const VoxModel &m : ms) W += (std::max(m.sx, m.sy) + 2) * sc, H = std::max(H, (m.sz + std::max(m.sx, m.sy) + 4) * sc);
    std::vector<uint8_t> img(size_t(W) * H * 3, 236);
    int ox = 0;
    for (const VoxModel &m : ms) {
        size_t n = 0;
        for (uint8_t v : m.m) n += v != 0;
        std::printf("%dx%dx%d  %zu voxels\n", m.sx, m.sy, m.sz, n);
        for (int view = 0; view < 2; ++view) {
            // side: across = y, depth = x, rows = z; top: across = x, rows = y, depth = z (from above)
            const int rows = view == 0 ? m.sz : m.sy, across = view == 0 ? m.sy : m.sx, depth = view == 0 ? m.sx : m.sz;
            const int oy = view == 0 ? 0 : (m.sz + 2) * sc;
            for (int r = 0; r < rows; ++r)
                for (int a = 0; a < across; ++a)
                    for (int d = 0; d < depth; ++d) {
                        int x, y, z;
                        if (view == 0) x = d, y = a, z = r;
                        else x = a, y = r, z = m.sz - 1 - d;
                        const uint8_t v = m.m[size_t(x) + size_t(y) * m.sx + size_t(z) * m.sx * m.sy];
                        if (!v) continue;
                        const auto &p = m.pal[size_t(v - 1)];
                        const float sh = 1.0f - 0.35f * float(d) / float(depth);
                        const int row = view == 0 ? (m.sz - 1 - r) : r;
                        for (int py = 0; py < sc; ++py)
                            for (int px = 0; px < sc; ++px) {
                                uint8_t *o = &img[(size_t(oy + row * sc + py) * W + size_t(ox + a * sc + px)) * 3];
                                for (int q = 0; q < 3; ++q) o[q] = uint8_t(float(p[size_t(q)]) * sh);
                            }
                        break;
                    }
        }
        ox += (std::max(m.sx, m.sy) + 2) * sc;
    }
    if (FILE *fp = std::fopen(out.c_str(), "wb")) {
        std::fprintf(fp, "P6\n%d %d\n255\n", W, H);
        std::fwrite(img.data(), 1, img.size(), fp);
        std::fclose(fp);
    }
    return 0;
}
