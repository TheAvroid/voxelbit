// pinegen_probe -- grow the nine procedural pines and a cone, check each
// against the engine's contract, print what they are, and write side-view
// previews so they can be LOOKED AT. GPU-free.
//
//   g++ -std=c++20 -O2 -Wall -I src tests/pinegen_probe.cpp -o pinegen_probe.exe
//   pinegen_probe.exe [outDir] [seed]
//
// Writes <outDir>/pines_side.ppm (all nine along -y, then the cone),
// <outDir>/pines_front.ppm (the same along -x) and <outDir>/pine_<i>.ppm
// per tree. Exit code 1 if any self-check fails.
#include "world/pinegen.h"

#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <string>
#include <vector>

using namespace v2;

namespace {

struct Img {
    int w, h;
    std::vector<uint8_t> p;
    Img(int W, int H) : w(W), h(H), p(size_t(W) * H * 3) {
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

// Orthographic, looking along +y (axis=0) or +x (axis=1); the model's z=0 on
// row `groundRow`, its centre on column `cx`. Front-most voxel, lit from the
// upper left, darker with depth.
void render(Img &im, const VoxModel &m, int axis, int cx, int groundRow) {
    const int W = axis == 0 ? m.sx : m.sy, D = axis == 0 ? m.sy : m.sx;
    auto at = [&](int u, int d, int z) { return axis == 0 ? m.at(u, d, z) : m.at(d, u, z); };
    for (int z = 0; z < m.sz; ++z)
        for (int u = 0; u < W; ++u)
            for (int d = 0; d < D; ++d) {
                const uint8_t c = at(u, d, z);
                if (!c) continue;
                const auto &q = m.pal[size_t(c - 1)];
                float l = 0.58f;
                if (!at(u, d, z + 1)) l += 0.22f;
                if (!at(u - 1, d, z)) l += 0.12f;
                if (!at(u, d - 1, z)) l += 0.08f;
                l *= 1.0f - 0.3f * float(d) / float(D);
                auto ch = [&](int v) { return uint8_t(std::min(255.0f, float(v) * l * 1.15f)); };
                im.set(cx - W / 2 + u, groundRow - z, ch(q[0]), ch(q[1]), ch(q[2]));
                break;
            }
}

struct Stats {
    long vox = 0, needle = 0, wood = 0;
    int colours = 0, firstNeedleZ = -1;
};
Stats stats(const VoxModel &m) {
    Stats s;
    bool used[256] = {};
    for (int z = 0; z < m.sz; ++z)
        for (int y = 0; y < m.sy; ++y)
            for (int x = 0; x < m.sx; ++x) {
                const uint8_t c = m.at(x, y, z);
                if (!c) continue;
                used[c] = true;
                ++s.vox;
                const auto &q = m.pal[size_t(c - 1)];
                if (q[1] > q[0] && q[1] > q[2]) {
                    ++s.needle;
                    if (s.firstNeedleZ < 0) s.firstNeedleZ = z;
                } else {
                    ++s.wood;
                }
            }
    for (int i = 1; i < 256; ++i) s.colours += used[i];
    return s;
}

}  // namespace

int main(int argc, char **argv) {
    const std::string out = argc > 1 ? argv[1] : ".";
    const uint32_t seed = argc > 2 ? uint32_t(std::strtoul(argv[2], nullptr, 10)) : 1234u;

    const auto t0 = std::chrono::steady_clock::now();
    std::vector<VoxModel> pines = generatePines(seed);
    const auto t1 = std::chrono::steady_clock::now();
    VoxModel cone = generatePinecone(seed);
    const double ms = std::chrono::duration<double, std::milli>(t1 - t0).count();

    // determinism
    bool same = true;
    {
        std::vector<VoxModel> again = generatePines(seed);
        for (size_t i = 0; i < pines.size(); ++i)
            same = same && again[i].m == pines[i].m && again[i].sx == pines[i].sx && again[i].pal == pines[i].pal;
        same = same && generatePinecone(seed).m == cone.m;
    }

    int bad = 0;
    std::printf("seed %u: %zu pines in %.1f ms (%s)\n", seed, pines.size(), ms,
                same ? "deterministic" : "NOT DETERMINISTIC");
    if (!same) ++bad;
    std::printf("slot species               size (target)                voxels  needle    wood  cols  bare-trunk  check\n");
    for (size_t i = 0; i < pines.size(); ++i) {
        const VoxModel &m = pines[i];
        const auto &sl = pinegen::kPgSlots[i];
        const Stats s = stats(m);
        std::string why;
        bool ok = pineGenSelfCheck(m, &why);
        // the slot size is a promise to the density/spacing tuning: +-10%
        auto within = [](int got, int want) { return got >= want * 0.9 && got <= want * 1.1; };
        if (ok && !(within(m.sx, sl.sx) && within(m.sy, sl.sy) && within(m.sz, sl.sz)))
            ok = false, why = "size outside +-10% of the slot";
        bad += !ok;
        std::printf("%4zu %-19s %3dx%3dx%3d (%3dx%3dx%3d)  %8ld %7ld %7ld %5d  %4d (%2.0f%%)  %s\n", i,
                    pinegen::pgKindName(sl.kind), m.sx, m.sy, m.sz, sl.sx, sl.sy, sl.sz, s.vox, s.needle, s.wood,
                    s.colours, s.firstNeedleZ, 100.0 * s.firstNeedleZ / m.sz, ok ? "ok" : why.c_str());
    }
    {
        const Stats s = stats(cone);
        std::string why;
        const bool ok = pineGenSelfCheck(cone, &why);
        bad += !ok;
        std::printf("cone %-19s %3dx%3dx%3d                 %8ld %7ld %7ld %5d              %s\n", "pinecone", cone.sx,
                    cone.sy, cone.sz, s.vox, s.needle, s.wood, s.colours, ok ? "ok" : why.c_str());
    }
    // a few more seeds through the checker, so a rare failure shows up here
    const auto t2 = std::chrono::steady_clock::now();
    int extra = 0;
    for (uint32_t s = 1; s <= 20; ++s) {
        const std::vector<VoxModel> set = generatePines(seed + s * 7919u);
        for (size_t i = 0; i < set.size(); ++i) {
            const VoxModel &m = set[i];
            const auto &sl = pinegen::kPgSlots[i];
            std::string why;
            if (!pineGenSelfCheck(m, &why)) std::printf("  seed %u slot %zu: %s\n", seed + s * 7919u, i, why.c_str()), ++bad;
            if (m.sx < sl.sx * 0.9 || m.sy < sl.sy * 0.9 || m.sz < sl.sz * 0.9)
                std::printf("  seed %u slot %zu: %dx%dx%d under 90%% of %dx%dx%d\n", seed + s * 7919u, i, m.sx, m.sy,
                            m.sz, sl.sx, sl.sy, sl.sz),
                    ++bad;
            ++extra;
        }
        std::string why;
        if (!pineGenSelfCheck(generatePinecone(seed + s), &why)) std::printf("  cone %u: %s\n", seed + s, why.c_str()), ++bad;
    }
    const double ms2 = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t2).count();
    std::printf("%d more trees over 20 seeds checked in %.0f ms: %s\n", extra, ms2, bad ? "FAILURES" : "all ok");

    // previews
    int W = 8;
    for (const VoxModel &m : pines) W += std::max(m.sx, m.sy) + 8;
    W += 20;
    int H = 0;
    for (const VoxModel &m : pines) H = std::max(H, m.sz);
    H += 16;
    for (int axis = 0; axis < 2; ++axis) {
        Img im(W, H);
        for (int x = 0; x < W; ++x)
            for (int y = H - 10; y < H; ++y) im.set(x, y, 128, 122, 112);  // granite
        int cx = 8;
        for (const VoxModel &m : pines) {
            const int w = std::max(m.sx, m.sy);
            render(im, m, axis, cx + w / 2, H - 11);
            cx += w + 8;
        }
        render(im, cone, axis, cx + 6, H - 11);
        im.save(out + (axis == 0 ? "/pines_side.ppm" : "/pines_front.ppm"));
    }
    for (size_t i = 0; i < pines.size(); ++i) {
        Img im(pines[i].sx + 8, pines[i].sz + 8);
        render(im, pines[i], 0, (pines[i].sx + 8) / 2, pines[i].sz + 3);
        im.save(out + "/pine_" + std::to_string(i) + ".ppm");
    }
    return bad ? 1 : 0;
}
