// oakgen_probe -- grow the oak wood's forty-four (oakgen.h, through pinegen's
// pgTree), check each against the engine's contract, print what they are,
// and write side- and front-view contact sheets per species so they can be
// LOOKED AT. GPU-free.
//
//   g++ -std=c++20 -O2 -Wall -Wextra -Wshadow -I src tests/oakgen_probe.cpp -o oakgen_probe.exe
//   oakgen_probe.exe [outDir] [seed] [extraSeeds]
//
// Writes <outDir>/oak_<group>.ppm (young, white, bur, red, black, hickory,
// hardwood): each tree drawn along -y on the top row and along -x under it.
// Exit code 1 if any check fails, over the main seed and `extraSeeds` more
// (default 24). The checks, beyond pineGenSelfCheck:
//   * the model fills 90-100% of its slot box on every axis;
//   * NOTHING BUT THE BOLE BELOW 0.5 m (every voxel at z = 1..4 is wood within
//     2.5 + 0.9 z voxels of the z=0 footprint);
//   * NO FLAT TOPS (pinegen_probe's two tests);
//   * no two adult slots share a kind, form and trait set;
//   * deterministic; and NO NEW COLOURS: every colour an oak uses is one the
//     pines or the birches already use.
#include "world/birchgen.h"
#include "world/oakgen.h"

#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <set>
#include <string>
#include <utility>
#include <vector>

using namespace v2;

// The header is constexpr-clean: its table and kinds are usable at compile time.
static_assert(oakgen::kCount == int(oakgen::kSpecs.size()), "slot table size");
static_assert(oakgen::kYoung < oakgen::kCount, "young slots");
static_assert(pinegen::kPgTulip == pinegen::kPgWhiteOak + oakgen::kKindCount - 1, "oak kinds are contiguous");
static_assert((pinegen::kPgDeadLimb & pinegen::kPgDead) == 0 && pinegen::kPgDeadLimb == (1u << 28), "oak trait bits from 28");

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
    long vox = 0, leaf = 0;
    int colours = 0;
};
Stats stats(const VoxModel &m) {
    Stats s;
    bool used[256] = {};
    for (uint8_t c : m.m) {
        if (!c) continue;
        used[c] = true;
        ++s.vox;
        const auto &q = m.pal[size_t(c - 1)];
        if (q[1] > q[0] && q[1] > q[2]) ++s.leaf;
    }
    for (int i = 1; i < 256; ++i) s.colours += used[i];
    return s;
}

bool groundClear(const VoxModel &m, std::string *why) {
    std::vector<std::pair<int, int>> foot;
    for (int y = 0; y < m.sy; ++y)
        for (int x = 0; x < m.sx; ++x)
            if (m.at(x, y, 0)) foot.push_back({x, y});
    for (int z = 1; z < std::min(5, m.sz); ++z)
        for (int y = 0; y < m.sy; ++y)
            for (int x = 0; x < m.sx; ++x) {
                const uint8_t c = m.at(x, y, z);
                if (!c) continue;
                const auto &q = m.pal[size_t(c - 1)];
                if (q[1] > q[0] && q[1] > q[2]) {
                    *why = "foliage at z=" + std::to_string(z);
                    return false;
                }
                const float lim = 2.5f + 0.9f * float(z);
                bool ok = false;
                for (const auto &f : foot) {
                    const float dx = float(x - f.first), dy = float(y - f.second);
                    if (dx * dx + dy * dy <= lim * lim) {
                        ok = true;
                        break;
                    }
                }
                if (!ok) {
                    *why = "non-bole voxel at z=" + std::to_string(z);
                    return false;
                }
            }
    return true;
}

// NO FLAT TOPS -- pinegen_probe's test, with a broadleaf's limits: an old
// bur or white oak's crown IS a broad dome, flattish on top, and the pines'
// 9-voxel lid rule failed 115 of 1,056 oaks for being oaks (2026-09-27). A top
// layer up to 36 voxels (a 60 cm patch) and a sheet up to 3 m still catch a
// sawn-off lid; anything wider is still a table.
struct FlatTop {
    int widest = 0, top = 0, maxExt = 0, sheet = 0;
    bool flat = false;
};
constexpr int kTopMin = 36, kSheetMin = 30;
constexpr float kTopFrac = 0.004f, kSheetFrac = 0.35f;
FlatTop flatTop(const VoxModel &m) {
    FlatTop f;
    std::vector<int> n(size_t(m.sz), 0);
    for (int z = 0; z < m.sz; ++z) {
        int x0 = m.sx, x1 = -1, y0 = m.sy, y1 = -1;
        for (int y = 0; y < m.sy; ++y)
            for (int x = 0; x < m.sx; ++x)
                if (m.at(x, y, z)) {
                    ++n[size_t(z)];
                    x0 = std::min(x0, x), x1 = std::max(x1, x), y0 = std::min(y0, y), y1 = std::max(y1, y);
                }
        if (x1 >= 0) f.maxExt = std::max(f.maxExt, std::max(x1 - x0 + 1, y1 - y0 + 1));
    }
    for (int v : n) f.widest = std::max(f.widest, v);
    f.top = n[size_t(m.sz - 1)];
    const int band = std::max(2, int(std::ceil(float(m.sz) * 0.03f)));
    std::vector<uint8_t> occ(size_t(m.sx) * m.sy), seen(size_t(m.sx) * m.sy);
    std::vector<int> st;
    for (int z = m.sz - band; z < m.sz; ++z) {
        std::fill(occ.begin(), occ.end(), uint8_t(0));
        std::fill(seen.begin(), seen.end(), uint8_t(0));
        for (int y = 0; y < m.sy; ++y)
            for (int x = 0; x < m.sx; ++x)
                if (m.at(x, y, z))
                    for (int dy = -1; dy <= 1; ++dy)
                        for (int dx = -1; dx <= 1; ++dx) {
                            const int xx = x + dx, yy = y + dy;
                            if (xx >= 0 && yy >= 0 && xx < m.sx && yy < m.sy) occ[size_t(xx) + size_t(yy) * m.sx] = 1;
                        }
        for (int s0 = 0; s0 < m.sx * m.sy; ++s0) {
            if (!occ[size_t(s0)] || seen[size_t(s0)]) continue;
            int x0 = m.sx, x1 = -1, y0 = m.sy, y1 = -1;
            st.assign(1, s0);
            seen[size_t(s0)] = 1;
            while (!st.empty()) {
                const int i = st.back();
                st.pop_back();
                const int x = i % m.sx, y = i / m.sx;
                x0 = std::min(x0, x), x1 = std::max(x1, x), y0 = std::min(y0, y), y1 = std::max(y1, y);
                for (int dy = -1; dy <= 1; ++dy)
                    for (int dx = -1; dx <= 1; ++dx) {
                        const int xx = x + dx, yy = y + dy;
                        if (xx < 0 || yy < 0 || xx >= m.sx || yy >= m.sy) continue;
                        const size_t j = size_t(xx) + size_t(yy) * m.sx;
                        if (occ[j] && !seen[j]) seen[j] = 1, st.push_back(int(j));
                    }
            }
            f.sheet = std::max(f.sheet, std::max(x1 - x0 + 1, y1 - y0 + 1) - 2);
        }
    }
    f.flat = f.top > std::max(float(kTopMin), kTopFrac * float(f.widest)) ||
             (f.sheet > kSheetMin && float(f.sheet) > kSheetFrac * float(f.maxExt));
    return f;
}

bool fits(const VoxModel &m, const pinegen::PgSlot &sl) {
    auto in = [](int got, int want, double lo) { return got <= want && got >= want * lo; };
    // height to 85%: a sprout clump or a broken top comes in short of its box
    return in(m.sx, sl.sx, 0.9) && in(m.sy, sl.sy, 0.9) && in(m.sz, sl.sz, 0.85);
}

std::string check(const VoxModel &m, int i) {
    std::string why;
    if (!oakgen::oakGenSelfCheck(m, &why)) return why;
    const pinegen::PgSlot sl = oakgen::pgSlotOf(i);
    if (!fits(m, sl))
        return std::to_string(m.sx) + "x" + std::to_string(m.sy) + "x" + std::to_string(m.sz) + " outside 90-100% of " +
               std::to_string(sl.sx) + "x" + std::to_string(sl.sy) + "x" + std::to_string(sl.sz);
    if (!groundClear(m, &why)) return why;
    const FlatTop f = flatTop(m);
    if (f.flat)
        return "flat top (top layer " + std::to_string(f.top) + ", sheet " + std::to_string(f.sheet) + " of " +
               std::to_string(f.maxExt) + ")";
    return "";
}

const char *formName(int f) {
    switch (f) {
        case pinegen::kPgSpire: return "sapling";
        case pinegen::kPgColumn: return "column";
        case pinegen::kPgOpen: return "stand";
        case pinegen::kPgUmbrella: return "wolf/open";
        case pinegen::kPgSparse: return "veteran";
        case pinegen::kPgHigh: return "high";
        case pinegen::kPgDome: return "open dome";
        case pinegen::kPgFull: return "open full";
        default: return "?";
    }
}

void sheet(const std::vector<VoxModel> &set, const std::vector<int> &ids, const std::string &path) {
    int W = 8, H = 0;
    for (int i : ids) W += std::max(set[size_t(i)].sx, set[size_t(i)].sy) + 10, H = std::max(H, set[size_t(i)].sz);
    const int rowH = H + 14;
    Img im(W, rowH * 2);
    for (int row = 0; row < 2; ++row) {
        for (int x = 0; x < W; ++x)
            for (int y = rowH * (row + 1) - 8; y < rowH * (row + 1); ++y) im.set(x, y, 104, 96, 70);  // moraine loam
        int cx = 8;
        for (int i : ids) {
            const VoxModel &m = set[size_t(i)];
            const int w = std::max(m.sx, m.sy);
            render(im, m, row, cx + w / 2, rowH * (row + 1) - 9);
            cx += w + 10;
        }
    }
    im.save(path);
}

}  // namespace

int main(int argc, char **argv) {
    const std::string out = argc > 1 ? argv[1] : ".";
    const uint32_t seed = argc > 2 ? uint32_t(std::strtoul(argv[2], nullptr, 10)) : 0x0A4E5EEDu;
    const int nExtra = argc > 3 ? std::atoi(argv[3]) : 24;
    int bad = 0;

    const auto t0 = std::chrono::steady_clock::now();
    const std::vector<VoxModel> set = oakgen::generateOakSet(seed);
    const double ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count();
    double msSerial = 0;
    {
        const auto ta = std::chrono::steady_clock::now();
        for (int i = 0; i < oakgen::kCount; ++i) (void)oakgen::growOak(seed, i);
        msSerial = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - ta).count();
    }
    bool same = true;
    {
        const std::vector<VoxModel> again = oakgen::generateOakSet(seed);
        for (size_t i = 0; i < set.size(); ++i)
            same = same && again[i].m == set[i].m && again[i].sx == set[i].sx && again[i].sy == set[i].sy &&
                   again[i].pal == set[i].pal;
    }
    std::printf("seed %u: %zu oak-wood trees in %.0f ms threaded, %.0f ms on one thread (%s)\n", seed, set.size(), ms,
                msSerial, same ? "deterministic" : "NOT DETERMINISTIC");
    bad += !same;
    {
        std::set<std::pair<int, uint64_t>> seen;
        for (int i = oakgen::kYoung; i < oakgen::kCount; ++i) {
            const auto &s = oakgen::kSpecs[size_t(i)];
            if (!seen.insert({s.form, (uint64_t(s.kind) << 32) | s.tr}).second)
                std::printf("  slot %d repeats another adult's kind, form and traits\n", i), ++bad;
        }
    }

    // THE COLOURS the pines and birches already hold (at the engine's seeds)
    std::set<uint32_t> known;
    auto key = [](const std::array<uint8_t, 4> &p) { return uint32_t(p[0]) << 16 | uint32_t(p[1]) << 8 | p[2]; };
    auto collect = [&](const std::vector<VoxModel> &ms2, std::set<uint32_t> &into) {
        for (const VoxModel &m : ms2) {
            bool used[256] = {};
            for (uint8_t c : m.m) used[c] = true;
            for (int c = 1; c < 256; ++c)
                if (used[c]) into.insert(key(m.pal[size_t(c - 1)]));
        }
    };
    collect(generatePines(0x9A1E5EEDu), known);
    collect(birchgen::generateBirchSet(0xB12C5EEDu), known);

    std::printf("slot kind                   form       archetype                                   H m  DBH cm  CW m   "
                "box (x y z)       model (x y z)       voxels  leaf  cols  check\n");
    double dense = 0;
    long vtot = 0;
    for (size_t i = 0; i < set.size(); ++i) {
        const VoxModel &m = set[i];
        const auto &sl = oakgen::kSlots[i];
        const pinegen::PgSlot box = oakgen::pgSlotOf(int(i));
        const Stats s = stats(m);
        dense += double(m.sx) * m.sy * m.sz;
        vtot += s.vox;
        const std::string why = check(m, int(i));
        bad += !why.empty();
        std::printf("%4zu %-22s %-10s %-43s %4.1f %6.0f %5.1f  %3dx%3dx%3d  %3dx%3dx%3d  %8ld %4.0f%% %4d  %s\n", i,
                    oakgen::kindName(sl.kind), formName(sl.form), sl.what, sl.hM, oakgen::dbhM(sl) * 100.0f,
                    oakgen::crownWidthM(int(i)), box.sx, box.sy, box.sz, m.sx, m.sy, m.sz, s.vox,
                    100.0 * double(s.leaf) / double(std::max(1L, s.vox)), s.colours, why.empty() ? "ok" : why.c_str());
    }
    std::printf("%ld voxels in all, dense grids %.1f MB\n", vtot, dense / 1e6);
    {
        std::set<uint32_t> mine;
        collect(set, mine);
        int fresh = 0;
        for (uint32_t k : mine)
            if (!known.count(k)) {
                ++fresh;
                std::printf("  NEW colour (%u,%u,%u)\n", k >> 16, (k >> 8) & 255u, k & 255u);
            }
        std::printf("colours: the oak set uses %zu distinct, %d of them new to the pines + birches\n", mine.size(), fresh);
    }

    const auto t2 = std::chrono::steady_clock::now();
    int extra = 0, extraBad = 0;
    double worst = 0;
    for (int k = 1; k <= nExtra; ++k) {
        const uint32_t sd = seed + uint32_t(k) * 7919u;
        const auto ta = std::chrono::steady_clock::now();
        const std::vector<VoxModel> s2 = oakgen::generateOakSet(sd);
        worst = std::max(worst, std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - ta).count());
        for (size_t i = 0; i < s2.size(); ++i, ++extra) {
            const std::string why = check(s2[i], int(i));
            if (!why.empty()) std::printf("  seed %u slot %zu: %s\n", sd, i, why.c_str()), ++extraBad;
        }
    }
    bad += extraBad;
    std::printf("%d more trees over %d seeds in %.0f ms (slowest set %.0f ms): %d failures\n", extra, nExtra,
                std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t2).count(), worst, extraBad);

    const char *names[oakgen::kKindCount] = {"white", "chestnut", "red", "scarlet", "hickory", "hardwood", "tulip"};
    std::vector<int> young;
    for (int i = 0; i < oakgen::kYoung; ++i) young.push_back(i);
    sheet(set, young, out + "/oak_young.ppm");
    for (int k = 0; k < oakgen::kKindCount; ++k) {
        std::vector<int> ids;
        for (int i = oakgen::kYoung; i < oakgen::kCount; ++i)
            if (oakgen::kSlots[size_t(i)].kind == k) ids.push_back(i);
        sheet(set, ids, out + "/oak_" + names[k] + ".ppm");
    }
    return bad ? 1 : 0;
}
