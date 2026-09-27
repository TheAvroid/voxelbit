// shrubgen_probe -- grow the twenty-four montane-chaparral shrubs, check each
// against the engine's contract, print what they are, and write contact
// sheets so they can be LOOKED AT. GPU-free.
//
//   g++ -std=c++20 -O2 -Wall -I src tests/shrubgen_probe.cpp -o shrubgen_probe.exe
//   shrubgen_probe.exe [outDir] [seed]
//
// Writes <outDir>/shrubs_side.ppm (6 x 4, slot order, looking along +y),
// <outDir>/shrubs_front.ppm (the same along +x), <outDir>/shrubs_top.ppm (the
// same from above) and <outDir>/shrubs_detail.ppm (the largest slot of each
// species, side view, bigger). Exit code 1 if any check fails.
#include "world/shrubgen.h"

#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <string>
#include <vector>

using namespace v2;

namespace {

struct Img {
    int w, h, s;  // s: pixels per voxel
    std::vector<uint8_t> p;
    Img(int W, int H, int S) : w(W * S), h(H * S), s(S), p(size_t(W * S) * H * S * 3) {
        for (int y = 0; y < h; ++y)
            for (int x = 0; x < w; ++x) {
                const float t = float(y) / float(h);
                px(x, y, uint8_t(150 + 60 * t), uint8_t(185 + 45 * t), uint8_t(230 + 15 * t));
            }
    }
    void px(int x, int y, uint8_t r, uint8_t g, uint8_t b) {
        if (x < 0 || y < 0 || x >= w || y >= h) return;
        const size_t o = (size_t(y) * w + x) * 3;
        p[o] = r, p[o + 1] = g, p[o + 2] = b;
    }
    void set(int x, int y, uint8_t r, uint8_t g, uint8_t b) {  // one voxel cell
        for (int j = 0; j < s; ++j)
            for (int i = 0; i < s; ++i) px(x * s + i, y * s + j, r, g, b);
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
                float l = 0.62f;
                if (!at(u, d, z + 1)) l += 0.2f;
                if (!at(u - 1, d, z)) l += 0.1f;
                if (!at(u, d - 1, z)) l += 0.08f;
                l *= 1.0f - 0.3f * float(d) / float(D);
                auto ch = [&](int v) { return uint8_t(std::min(255.0f, float(v) * l * 1.12f)); };
                im.set(cx - W / 2 + u, groundRow - z, ch(q[0]), ch(q[1]), ch(q[2]));
                break;
            }
}

// From above: the topmost voxel of each column, brighter the higher it is,
// shadowed where the neighbour up-left stands taller.
void renderTop(Img &im, const VoxModel &m, int cx, int cy) {
    for (int y = 0; y < m.sy; ++y)
        for (int x = 0; x < m.sx; ++x) {
            int top = -1;
            for (int z = m.sz - 1; z >= 0; --z)
                if (m.at(x, y, z)) {
                    top = z;
                    break;
                }
            if (top < 0) continue;
            int nb = -1;
            for (int z = m.sz - 1; z >= 0; --z)
                if (m.at(x - 1, y - 1, z)) {
                    nb = z;
                    break;
                }
            const auto &q = m.pal[size_t(m.at(x, y, top) - 1)];
            float l = 0.7f + 0.3f * float(top + 1) / float(m.sz);
            if (nb > top) l *= 0.75f;
            auto ch = [&](int v) { return uint8_t(std::min(255.0f, float(v) * l * 1.1f)); };
            im.set(cx - m.sx / 2 + x, cy - m.sy / 2 + y, ch(q[0]), ch(q[1]), ch(q[2]));
        }
}

// Roles by palette band, the same rule the self-check enforces.
struct Stats {
    long vox = 0, wood = 0, leaf = 0, accent = 0, base = 0;
    int colours = 0;
};
Stats stats(const VoxModel &m) {
    Stats s;
    int band[256] = {};
    int phase = 0;
    for (int c = 1; c < 256; ++c) {
        const auto &p = m.pal[size_t(c - 1)];
        if (!p[3]) continue;
        const bool lf = p[1] >= std::max(p[0], p[2]) + 8;
        if (phase == 0 && lf) phase = 1;
        else if (phase == 1 && !lf) phase = 2;
        band[c] = phase;
    }
    bool used[256] = {};
    for (int z = 0; z < m.sz; ++z)
        for (int y = 0; y < m.sy; ++y)
            for (int x = 0; x < m.sx; ++x) {
                const uint8_t c = m.at(x, y, z);
                if (!c) continue;
                used[c] = true;
                ++s.vox;
                if (!z) ++s.base;
                (band[c] == 0 ? s.wood : band[c] == 1 ? s.leaf : s.accent)++;
            }
    for (int i = 1; i < 256; ++i) s.colours += used[i];
    return s;
}

bool sameSet(const std::vector<VoxModel> &a, const std::vector<VoxModel> &b) {
    if (a.size() != b.size()) return false;
    for (size_t i = 0; i < a.size(); ++i)
        if (a[i].m != b[i].m || a[i].sx != b[i].sx || a[i].sy != b[i].sy || a[i].sz != b[i].sz ||
            a[i].pal != b[i].pal)
            return false;
    return true;
}

}  // namespace

int main(int argc, char **argv) {
    const std::string out = argc > 1 ? argv[1] : ".";
    const uint32_t seed = argc > 2 ? uint32_t(std::strtoul(argv[2], nullptr, 10)) : 1234u;
    using namespace shrubgen;

    const auto t0 = std::chrono::steady_clock::now();
    const std::vector<VoxModel> set = generateSierraShrubs(seed);
    const double ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count();
    const bool same = sameSet(set, generateSierraShrubs(seed));

    int bad = 0;
    std::printf("seed %u: %zu shrubs in %.1f ms (%s)\n", seed, set.size(), ms,
                same ? "deterministic" : "NOT DETERMINISTIC");
    if (!same) ++bad;
    if (int(set.size()) != kSgShrubCount) std::printf("  WRONG COUNT\n"), ++bad;
    std::printf("slot species               target (cm)      size (vox)    voxels   wood   leaf accent  base cols  check\n");
    for (size_t i = 0; i < set.size(); ++i) {
        const VoxModel &m = set[i];
        const SgSlot &sl = kSgSlots[i];
        const Stats s = stats(m);
        std::string why;
        const bool ok = shrubGenSelfCheck(m, &why);
        bad += !ok;
        if (sgSpeciesOf(int(i)) != sl.species) ++bad;
        std::printf("%4zu %-20s %3.0fx%3.0fx%3.0f  %3dx%3dx%3d  %8ld %6ld %6ld %6ld %5ld %4d  %s\n", i,
                    sgSpeciesName(sl.species), sl.wM * 100, sl.dM * 100, sl.hM * 100, m.sx, m.sy, m.sz, s.vox,
                    s.wood, s.leaf, s.accent, s.base, s.colours, ok ? "ok" : why.c_str());
    }
    // the colours, per species (from the first slot of each)
    for (int sp = 0, last = -1; sp < kSgShrubCount; ++sp) {
        if (sgSpeciesOf(sp) == last) continue;
        last = sgSpeciesOf(sp);
        const VoxModel &m = set[size_t(sp)];
        std::printf("  %-20s", sgSpeciesName(last));
        for (int c = 0; c < 255 && m.pal[size_t(c)][3]; ++c)
            std::printf(" (%d,%d,%d)", m.pal[size_t(c)][0], m.pal[size_t(c)][1], m.pal[size_t(c)][2]);
        std::printf("\n");
    }
    // more seeds through the checker, so a rare failure shows up here
    const auto t2 = std::chrono::steady_clock::now();
    int extra = 0;
    double worst = 0.0;
    for (uint32_t k = 1; k <= 24; ++k) {
        const uint32_t s = seed + k * 7919u;
        const auto ta = std::chrono::steady_clock::now();
        const std::vector<VoxModel> more = generateSierraShrubs(s);
        worst = std::max(worst, std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - ta).count());
        for (size_t i = 0; i < more.size(); ++i) {
            std::string why;
            if (!shrubGenSelfCheck(more[i], &why)) std::printf("  seed %u slot %zu: %s\n", s, i, why.c_str()), ++bad;
            ++extra;
        }
        if (k <= 3 && !sameSet(more, generateSierraShrubs(s))) std::printf("  seed %u NOT DETERMINISTIC\n", s), ++bad;
    }
    const double ms2 = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t2).count();
    std::printf("%d more shrubs over 24 seeds checked in %.0f ms (slowest set %.1f ms): %s\n", extra, ms2, worst,
                bad ? "FAILURES" : "all ok");

    // -- the checker must CATCH what it claims to: break a good model four
    // ways and expect four refusals ------------------------------------------
    {
        const VoxModel &good = set[5];  // the largest manzanita
        auto expectFail = [&](const char *what, const VoxModel &m) {
            std::string why;
            const bool ok = shrubGenSelfCheck(m, &why);
            std::printf("  negative test %-28s %s\n", what, ok ? "NOT CAUGHT" : ("caught: " + why).c_str());
            bad += ok;
        };
        int leafIdx = 0;  // the first green entry
        for (int c = 1; c < 256 && !leafIdx; ++c) {
            const auto &p = good.pal[size_t(c - 1)];
            if (p[3] && p[1] >= std::max(p[0], p[2]) + 8) leafIdx = c;
        }
        VoxModel a = good;  // a leaf on the ground layer
        for (size_t i = 0; i < size_t(a.sx) * a.sy; ++i)
            if (a.m[i]) {
                a.m[i] = uint8_t(leafIdx);
                break;
            }
        expectFail("leaf on z=0", a);
        VoxModel b = good;  // a floating voxel in the top corner
        b.m[size_t(b.sx - 1) + size_t(b.sy - 1) * b.sx + size_t(b.sz - 1) * b.sx * b.sy] = uint8_t(leafIdx);
        b.m[size_t(b.sx - 2) + size_t(b.sy - 1) * b.sx + size_t(b.sz - 1) * b.sx * b.sy] = 0;
        b.m[size_t(b.sx - 1) + size_t(b.sy - 2) * b.sx + size_t(b.sz - 1) * b.sx * b.sy] = 0;
        b.m[size_t(b.sx - 2) + size_t(b.sy - 2) * b.sx + size_t(b.sz - 1) * b.sx * b.sy] = 0;
        for (int dz = 2; dz <= 2; ++dz)
            for (int dy = 1; dy <= 2; ++dy)
                for (int dx = 1; dx <= 2; ++dx)
                    b.m[size_t(b.sx - dx) + size_t(b.sy - dy) * b.sx + size_t(b.sz - dz) * b.sx * b.sy] = 0;
        expectFail("floating voxel", b);
        VoxModel c = good;  // an ambiguous colour
        c.pal[0] = {100, 100, 100, 255};
        expectFail("ambiguous colour", c);
        VoxModel d = good;  // a base far off the centre
        for (size_t i = 0; i < size_t(d.sx) * d.sy; ++i) d.m[i] = 0;
        d.m[0] = 1;
        expectFail("base off centre", d);
    }

    // -- contact sheets: 6 columns x 4 rows in slot order ----------------------
    int cw = 0, chh = 0;
    for (const VoxModel &m : set) cw = std::max({cw, m.sx, m.sy}), chh = std::max(chh, m.sz);
    cw += 4, chh += 5;
    const int cols = 6, rows = (int(set.size()) + cols - 1) / cols;
    for (int axis = 0; axis < 2; ++axis) {
        Img im(cw * cols, chh * rows, 6);
        for (size_t i = 0; i < set.size(); ++i) {
            const int col = int(i) % cols, row = int(i) / cols;
            const int ground = row * chh + chh - 3;
            for (int x = col * cw; x < col * cw + cw; ++x)
                for (int y = ground + 1; y < row * chh + chh; ++y) im.set(x, y, 128, 122, 112);  // granite
            render(im, set[i], axis, col * cw + cw / 2, ground);
        }
        im.save(out + (axis == 0 ? "/shrubs_side.ppm" : "/shrubs_front.ppm"));
    }
    {
        Img im(cw * cols, cw * rows, 6);
        for (int y = 0; y < cw * rows; ++y)
            for (int x = 0; x < cw * cols; ++x) im.set(x, y, 128, 122, 112);
        for (size_t i = 0; i < set.size(); ++i) {
            const int col = int(i) % cols, row = int(i) / cols;
            renderTop(im, set[i], col * cw + cw / 2, row * cw + cw / 2);
        }
        im.save(out + "/shrubs_top.ppm");
    }
    {
        // the largest of each species, bigger
        std::vector<size_t> pick;
        for (int sp = 0; sp < 6; ++sp) {
            size_t best = 0;
            long bv = -1;
            for (size_t i = 0; i < set.size(); ++i)
                if (sgSpeciesOf(int(i)) == sp && long(set[i].m.size()) > bv) bv = long(set[i].m.size()), best = i;
            pick.push_back(best);
        }
        Img im(cw * 3, chh * 2, 12);
        for (size_t k = 0; k < pick.size(); ++k) {
            const int col = int(k) % 3, row = int(k) / 3;
            const int ground = row * chh + chh - 3;
            for (int x = col * cw; x < col * cw + cw; ++x)
                for (int y = ground + 1; y < row * chh + chh; ++y) im.set(x, y, 128, 122, 112);
            render(im, set[pick[k]], 0, col * cw + cw / 2, ground);
        }
        im.save(out + "/shrubs_detail.ppm");
    }
    return bad ? 1 : 0;
}
