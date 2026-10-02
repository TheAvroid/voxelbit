// palmgen_probe -- grow the Keys' palms (palmgen.h), check each, print what they
// are, and write contact sheets per species (side view above, front view under)
// so they can be LOOKED AT. GPU-free.
//
//   g++ -std=c++20 -O2 -Wall -Wextra -Wshadow -I src tests/palmgen_probe.cpp -o palmgen_probe.exe
//   palmgen_probe.exe [outDir]
//
// Checks: non-empty; z = 0 layer present; every colour either clearly leaf
// (green-dominant by 8) or clearly not (the engine's collider rule); <= 32 colours.
#include "world/palmgen.h"

#include <chrono>
#include <cstdio>
#include <future>
#include <string>
#include <vector>

using namespace v2;

namespace {
void writeSheet(const std::string &path, const std::vector<const VoxModel *> &ms) {
    int W = 10, H = 10;
    for (const VoxModel *m : ms) W += std::max(m->sx, m->sy) + 10, H = std::max(H, m->sz + 20);
    H = 2 * H;
    std::vector<uint8_t> img(size_t(W) * H * 3, 235);
    int x0 = 10;
    for (const VoxModel *m : ms) {
        for (int view = 0; view < 2; ++view) {
            const int base = view == 0 ? H / 2 - 10 : H - 10;
            const int across = view == 0 ? m->sx : m->sy, depth = view == 0 ? m->sy : m->sx;
            for (int z = 0; z < m->sz; ++z)
                for (int a = 0; a < across; ++a)
                    for (int d = 0; d < depth; ++d) {
                        const int x = view == 0 ? a : d, y = view == 0 ? d : a;
                        const uint8_t c = m->m[size_t(x) + size_t(y) * m->sx + size_t(z) * m->sx * m->sy];
                        if (!c) continue;
                        const auto &p = m->pal[size_t(c - 1)];
                        const float shade = 1.0f - 0.45f * float(d) / float(depth);
                        uint8_t *o = &img[(size_t(base - z) * W + size_t(x0 + a)) * 3];
                        for (int k = 0; k < 3; ++k) o[k] = uint8_t(std::min(255.0f, float(p[size_t(k)]) * shade));
                        break;
                    }
        }
        x0 += std::max(m->sx, m->sy) + 10;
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
    using namespace palmgen;
    const auto t0 = std::chrono::steady_clock::now();
    std::vector<std::future<VoxModel>> fs;
    for (int i = 0; i < kCount; ++i) fs.push_back(std::async(std::launch::async, [i] { return grow(0x9A1A5EEDu, i); }));
    std::vector<VoxModel> ms;
    for (auto &f : fs) ms.push_back(f.get());
    const double el = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count();
    int bad = 0;
    for (int i = 0; i < kCount; ++i) {
        const VoxModel &m = ms[size_t(i)];
        std::string why;
        size_t n = 0, base = 0;
        bool used[256] = {};
        for (size_t k = 0; k < m.m.size(); ++k)
            if (m.m[k]) ++n, used[m.m[k]] = true, base += k < size_t(m.sx) * m.sy;
        int cols = 0;
        for (int c = 1; c < 256; ++c) {
            if (!used[c]) continue;
            ++cols;
            const auto &p = m.pal[size_t(c - 1)];
            const int mx = std::max(p[0], p[2]);
            if (!(p[1] >= mx + 8 || p[1] + 5 <= mx)) why += " colour " + std::to_string(c) + " ambiguous";
        }
        if (!n) why += " empty";
        if (!base) why += " no z=0";
        if (cols > 32) why += " too many colours";
        std::printf("%2d %-13s %5.1f m  %3d x %3d x %3d  %7zu vox %2d cols  %-56s %s\n", i, speciesName(kSlots[i].species),
                    double(kSlots[i].hM), m.sx, m.sy, m.sz, n, cols, kSlots[i].what, why.empty() ? "ok" : ("FAIL:" + why).c_str());
        bad += !why.empty();
    }
    std::printf("%d models grown in %.0f ms; %d failed\n", kCount, el, bad);
    const char *names[kPmSpeciesCount] = {"coconut", "loulu", "royal", "hala"};
    for (int s = 0; s < kPmSpeciesCount; ++s) {
        std::vector<const VoxModel *> row;
        for (int i = 0; i < kCount; ++i)
            if (kSlots[i].species == s) row.push_back(&ms[size_t(i)]);
        writeSheet(out + "/palm_" + names[s] + ".ppm", row);
    }
    return bad ? 1 : 0;
}
