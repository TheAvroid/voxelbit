// birchgen_probe -- grow the sixteen procedural birches and aspens, check each
// against the engine's contract, print what they are, and write side-view
// previews so they can be LOOKED AT. GPU-free.
//
//   g++ -std=c++20 -O2 -Wall -Wextra -I src tests/birchgen_probe.cpp -o birchgen_probe.exe
//   birchgen_probe.exe [outDir] [seed]
//
// Writes <outDir>/birches_side_{0,1}.ppm (slots 0-7 and 8-15 along +y),
// <outDir>/birches_front_{0,1}.ppm (the same along +x) and
// <outDir>/birch_trunk.ppm (the lower trunks of four slots at 4x). Exit code 1
// if any check fails.
#include "world/pinegen.h"

#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <map>
#include <string>
#include <vector>

using namespace v2;

namespace {

struct Img {
    int w, h;
    std::vector<uint8_t> p;
    Img(int W, int H) : w(W), h(H), p(static_cast<size_t>(W) * static_cast<size_t>(H) * 3u) {
        for (int y = 0; y < H; ++y)
            for (int x = 0; x < W; ++x) {
                const float t = float(y) / float(H);
                set(x, y, uint8_t(150 + 60 * t), uint8_t(185 + 45 * t), uint8_t(230 + 15 * t));
            }
    }
    void set(int x, int y, uint8_t r, uint8_t g, uint8_t b) {
        if (x < 0 || y < 0 || x >= w || y >= h) return;
        const size_t o = (size_t(y) * w + x) * 3;
        p[o] = r, p[o + 1] = g, p[o + 2] = b;
    }
    bool save(const std::string &path) const {
        FILE *f = std::fopen(path.c_str(), "wb");
        if (!f) return false;
        std::fprintf(f, "P6 %d %d 255\n", w, h);
        std::fwrite(p.data(), 1, p.size(), f);
        std::fclose(f);
        return true;
    }
};

// Orthographic, looking along +y (axis=0) or +x (axis=1); z=0 on `groundRow`,
// the model's centre on column `cx`, each voxel `px` pixels. Front-most voxel,
// lit from above and the left, darker with depth.
void render(Img &im, const VoxModel &m, int axis, int cx, int groundRow, int px = 1, int zFrom = 0, int zTo = -1) {
    const int W = axis == 0 ? m.sx : m.sy, D = axis == 0 ? m.sy : m.sx;
    if (zTo < 0) zTo = m.sz;
    auto at = [&](int u, int d, int z) { return axis == 0 ? m.at(u, d, z) : m.at(d, u, z); };
    for (int z = zFrom; z < zTo; ++z)
        for (int u = 0; u < W; ++u)
            for (int d = 0; d < D; ++d) {
                const uint8_t c = at(u, d, z);
                if (!c) continue;
                const auto &q = m.pal[size_t(c - 1)];
                float l = 0.62f;
                if (!at(u, d, z + 1)) l += 0.2f;
                if (!at(u - 1, d, z)) l += 0.1f;
                if (!at(u, d - 1, z)) l += 0.08f;
                l *= 1.0f - 0.25f * float(d) / float(D);
                auto ch = [&](int v) { return uint8_t(std::min(255.0f, float(v) * l * 1.1f)); };
                for (int a = 0; a < px; ++a)
                    for (int b = 0; b < px; ++b)
                        im.set(cx + (u - W / 2) * px + a, groundRow - (z - zFrom) * px - b, ch(q[0]), ch(q[1]), ch(q[2]));
                break;
            }
}

struct Stats {
    long vox = 0, leaf = 0, wood = 0;
    int colours = 0, firstLeafZ = -1;
    std::map<int, long> perColour;
};
Stats stats(const VoxModel &m) {
    Stats s;
    for (int z = 0; z < m.sz; ++z)
        for (int y = 0; y < m.sy; ++y)
            for (int x = 0; x < m.sx; ++x) {
                const uint8_t c = m.at(x, y, z);
                if (!c) continue;
                ++s.perColour[c];
                ++s.vox;
                const auto &q = m.pal[size_t(c - 1)];
                if (q[1] > q[0] && q[1] > q[2]) {
                    ++s.leaf;
                    if (s.firstLeafZ < 0) s.firstLeafZ = z;
                } else {
                    ++s.wood;
                }
            }
    s.colours = int(s.perColour.size());
    return s;
}

}  // namespace

int main(int argc, char **argv) {
    const std::string out = argc > 1 ? argv[1] : ".";
    const uint32_t seed = argc > 2 ? uint32_t(std::strtoul(argv[2], nullptr, 10)) : 1234u;

    const auto t0 = std::chrono::steady_clock::now();
    std::vector<VoxModel> trees = generateBirches(seed);
    const double ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count();

    bool same = trees.size() == pinegen::kPgBirchSlots.size();
    {
        std::vector<VoxModel> again = generateBirches(seed);
        for (size_t i = 0; i < trees.size() && same; ++i)
            same = again[i].m == trees[i].m && again[i].sx == trees[i].sx && again[i].pal == trees[i].pal;
    }
    int bad = 0;
    std::printf("seed %u: %zu birches in %.1f ms (%s)\n", seed, trees.size(), ms,
                same ? "deterministic" : "NOT DETERMINISTIC");
    if (!same) ++bad;
    std::printf("slot file kind           stems size (target)                voxels    leaf    wood  cols  crown-base  check\n");
    std::map<uint32_t, long> global;
    for (size_t i = 0; i < trees.size(); ++i) {
        const VoxModel &m = trees[i];
        const auto &sl = pinegen::kPgBirchSlots[i];
        const Stats s = stats(m);
        std::string why;
        bool ok = pineGenSelfCheck(m, &why);
        auto within = [](int got, int want) { return got >= want * 0.9 && got <= want * 1.1; };
        if (ok && !(within(m.sx, sl.sx) && within(m.sy, sl.sy) && m.sz == sl.sz))
            ok = false, why = "size outside +-10% of the slot (or height not exact)";
        bad += !ok;
        std::printf("%4zu %4zu %-15s %4d %3dx%3dx%3d (%3dx%3dx%3d)  %8ld %7ld %7ld %5d  %4d (%2.0f%%)  %s\n", i, i + 1,
                    pinegen::pgBirchKindName(sl.kind), sl.stems, m.sx, m.sy, m.sz, sl.sx, sl.sy, sl.sz, s.vox, s.leaf,
                    s.wood, s.colours, s.firstLeafZ, 100.0 * s.firstLeafZ / m.sz, ok ? "ok" : why.c_str());
        for (const auto &kv : s.perColour) {
            const auto &q = m.pal[size_t(kv.first - 1)];
            global[(uint32_t(q[0]) << 16) | (uint32_t(q[1]) << 8) | q[2]] += kv.second;
        }
    }
    std::printf("colours over the set (%zu):\n", global.size());
    for (const auto &kv : global) {
        const int r = int(kv.first >> 16), g = int((kv.first >> 8) & 255u), b = int(kv.first & 255u);
        bool isNew = false;
        for (const auto &c : pinegen::kPgBirchNewColours) isNew = isNew || (c.r == r && c.g == g && c.b == b);
        std::printf("  (%3d,%3d,%3d) %8ld  %s%s\n", r, g, b, kv.second, (g > r && g > b) ? "leaf" : "bark",
                    isNew ? "  NEW to the table" : "");
    }

    // more seeds through the checker, so a rare failure shows up here
    const auto t2 = std::chrono::steady_clock::now();
    int extra = 0;
    for (uint32_t s = 1; s <= 20; ++s) {
        const std::vector<VoxModel> set = generateBirches(seed + s * 7919u);
        for (size_t i = 0; i < set.size(); ++i) {
            const VoxModel &m = set[i];
            const auto &sl = pinegen::kPgBirchSlots[i];
            std::string why;
            if (!pineGenSelfCheck(m, &why)) std::printf("  seed %u slot %zu: %s\n", seed + s * 7919u, i, why.c_str()), ++bad;
            if (m.sx < sl.sx * 0.9 || m.sy < sl.sy * 0.9 || m.sz != sl.sz)
                std::printf("  seed %u slot %zu: %dx%dx%d vs %dx%dx%d\n", seed + s * 7919u, i, m.sx, m.sy, m.sz, sl.sx,
                            sl.sy, sl.sz),
                    ++bad;
            ++extra;
        }
    }
    const double ms2 = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t2).count();
    std::printf("%d more trees over 20 seeds checked in %.0f ms (%.1f ms per set): %s\n", extra, ms2, ms2 / 20.0,
                bad ? "FAILURES" : "all ok");

    // previews: two strips of eight, side and front
    for (int half = 0; half < 2; ++half)
        for (int axis = 0; axis < 2; ++axis) {
            int W = 8, H = 0;
            for (int i = half * 8; i < half * 8 + 8; ++i)
                W += std::max(trees[size_t(i)].sx, trees[size_t(i)].sy) + 8, H = std::max(H, trees[size_t(i)].sz);
            H += 16;
            Img im(W, H);
            for (int x = 0; x < W; ++x)
                for (int y = H - 10; y < H; ++y) im.set(x, y, 96, 110, 70);
            int cx = 8;
            for (int i = half * 8; i < half * 8 + 8; ++i) {
                const VoxModel &m = trees[size_t(i)];
                const int w = std::max(m.sx, m.sy);
                render(im, m, axis, cx + w / 2, H - 11);
                cx += w + 8;
            }
            im.save(out + "/birches_" + (axis == 0 ? "side_" : "front_") + std::to_string(half) + ".ppm");
        }
    {
        const int pick[4] = {1, 6, 10, 14};
        const int zTo = 110, px = 4, w = 30;
        Img im(4 * w * px + 40, zTo * px + 10);
        for (int k = 0; k < 4; ++k)
            render(im, trees[size_t(pick[k])], 0, 10 + (k * w + w / 2) * px, zTo * px + 4, px, 0, zTo);
        im.save(out + "/birch_trunk.ppm");
    }
    return bad ? 1 : 0;
}
