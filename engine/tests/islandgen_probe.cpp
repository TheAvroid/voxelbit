// islandgen_probe -- grow Sanibel's broadleaf trees (islandgen.h,
// through pinegen's pgTree), check each against the engine's contract, print
// what they are, and write side-view contact sheets per class so they can be
// LOOKED AT. GPU-free.
//
//   g++ -std=c++20 -O2 -Wall -Wextra -Wshadow -I src tests/islandgen_probe.cpp -o islandgen_probe.exe
//   islandgen_probe.exe [outDir]
//
// Writes <outDir>/rain_<class>.ppm: each tree drawn along -y, shaded by depth.
// Exit code 1 if any model fails pineGenSelfCheck (one component from z=0,
// bark-only foot, <= 12 colours, every colour clearly bark or clearly leaf).
#include "world/islandgen.h"

#include <chrono>
#include <cstdio>
#include <future>
#include <string>
#include <vector>

using namespace v2;


namespace {
void writeSheet(const std::string &path, const std::vector<const VoxModel *> &ms) {
    int W = 10, H = 10;
    for (const VoxModel *m : ms) W += m->sx + 10, H = std::max(H, m->sz + 20);
    std::vector<uint8_t> img(size_t(W) * H * 3, 235);
    int x0 = 10;
    for (const VoxModel *m : ms) {
        for (int z = 0; z < m->sz; ++z)
            for (int x = 0; x < m->sx; ++x) {
                for (int y = 0; y < m->sy; ++y) {
                    const uint8_t c = m->m[size_t(x) + size_t(y) * m->sx + size_t(z) * m->sx * m->sy];
                    if (!c) continue;
                    const auto &p = m->pal[size_t(c - 1)];
                    const float shade = 1.0f - 0.45f * float(y) / float(m->sy);
                    const int px = x0 + x, py = H - 10 - z;
                    uint8_t *o = &img[(size_t(py) * W + size_t(px)) * 3];
                    for (int k = 0; k < 3; ++k) o[k] = uint8_t(std::min(255.0f, float(p[size_t(k)]) * shade));
                    break;
                }
            }
        x0 += m->sx + 10;
    }
    if (FILE *f = std::fopen(path.c_str(), "wb")) {
        std::fprintf(f, "P6\n%d %d\n255\n", W, H);
        std::fwrite(img.data(), 1, img.size(), f);
        std::fclose(f);
    }
}
}  // namespace

int main(int argc, char **argv) {
    const std::string out = argc > 1 ? argv[1] : ".";
    using namespace islandgen;
    const auto t0 = std::chrono::steady_clock::now();
    std::vector<std::future<VoxModel>> fs;
    for (int i = 0; i < kCount; ++i) fs.push_back(std::async(std::launch::async, [i] { return grow(0x15A7DEEDu, i); }));
    std::vector<VoxModel> ms;
    for (auto &f : fs) ms.push_back(f.get());
    const double ms_ = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count();
    int bad = 0;
    size_t vox = 0;
    for (int i = 0; i < kCount; ++i) {
        const VoxModel &m = ms[size_t(i)];
        std::string why;
        const bool ok = pineGenSelfCheck(m, &why);
        size_t n = 0;
        for (uint8_t c : m.m) n += c != 0;
        vox += n;
        std::printf("%2d %-20s %5.1f m  %3d x %3d x %3d  %8zu vox  %-48s %s\n", i, kindName(kSpecs[size_t(i)].kind),
                    double(heightM(i)), m.sx, m.sy, m.sz, n, kSpecs[size_t(i)].what, ok ? "ok" : ("FAIL: " + why).c_str());
        bad += !ok;
    }
    std::printf("%d models, %.1f M voxels, grown in %.0f ms; %d failed\n", kCount, double(vox) * 1e-6, ms_, bad);
    const char *names[kKindCount] = {"kukui", "hau", "monkeypod", "ironwood", "ohia"};
    for (int c = 0; c < kKindCount; ++c) {
        std::vector<const VoxModel *> row;
        for (int i = 0; i < kCount; ++i)
            if (kindOf(i) == c) row.push_back(&ms[size_t(i)]);
        writeSheet(out + "/isl_" + names[c] + ".ppm", row);
    }
    return bad ? 1 : 0;
}
