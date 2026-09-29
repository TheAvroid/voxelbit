// pinegen_probe -- grow the fifty procedural pines (forty adults, ten young)
// and a cone, check each against the engine's contract, print what they are,
// and write side- and front-view contact sheets so they can be LOOKED AT.
// GPU-free.
//
//   g++ -std=c++20 -O2 -Wall -I src tests/pinegen_probe.cpp -o pinegen_probe.exe
//   pinegen_probe.exe [outDir] [seed] [extraSeeds]
//
// Writes <outDir>/sheet_<group>.ppm: one per species group (and one for the
// young), each tree drawn along -y on the top row and along -x under it, so a
// flag, a fork or a lean shows in one view or the other. Exit code 1 if any
// check fails, over the main seed and `extraSeeds` more (default 24).
//
// The checks, beyond pineGenSelfCheck:
//   * the model fills 90-100% of its slot box on every axis;
//   * NOTHING BUT THE BOLE BELOW 0.5 m: every voxel at z = 1..4 is wood and
//     lies within 2.5 + 0.9 z voxels (x/y) of the z=0 footprint -- a limb or a
//     tuft reaching the bottom rows would anchor a felled crown;
//   * no two adult slots share a form and trait set;
//   * NO FLAT TOPS -- see flatTop().
#include "world/pinegen.h"

#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <set>
#include <string>
#include <utility>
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

// NOTHING BUT THE BOLE BELOW 0.5 m (see the header comment).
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
                    *why = "non-bole voxel at z=" + std::to_string(z) + " (" + std::to_string(x) + "," + std::to_string(y) + ")";
                    return false;
                }
            }
    return true;
}

// NO FLAT TOPS (user 2026-09-27: "some of the trees have flat tops: fix
// this"). A crown that grows into its box ceiling is clipped by the grid into
// a PLATE: a wide, filled sheet at the top. A real top is a point, a small
// tuft, a clump or a rounded dome of clumps, or several leaders each ending in
// its own tip. Two tests, both must pass:
//   * THE TOP LAYER (z = sz-1) holds at most max(kTopMin, kTopFrac * widest)
//     voxels, `widest` being the most voxels any one layer holds -- a
//     clipped crown puts its plate exactly there;
//   * NO WIDE SHEET NEAR THE TOP: in every layer of the top 3% of the height
//     the voxels are split into clusters (8-connected in the layer after a
//     one-voxel dilation, so a tuft's strands are one cluster), and no cluster
//     wider than kSheetMin may span more than kSheetFrac of the widest
//     layer's extent (a narrow sapling's leader tuft is not a plate). Several
//     leaders side by side are several small clusters, so a candelabra or a
//     double top passes; one plate the width of the crown does not.
struct FlatTop {
    int widest = 0, top = 0;  // voxel counts
    int maxExt = 0;           // widest layer extent (voxels)
    int sheet = 0;            // widest cluster in the top band (voxels)
    bool flat = false;
};
constexpr int kTopMin = 9, kSheetMin = 11;  // a sheet narrower than 1.1 m is a tuft, not a plate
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
        // the layer, dilated by one voxel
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
            // the dilation added a voxel each side
            f.sheet = std::max(f.sheet, std::max(x1 - x0 + 1, y1 - y0 + 1) - 2);
        }
    }
    f.flat = f.top > std::max(float(kTopMin), kTopFrac * float(f.widest)) ||
             (f.sheet > kSheetMin && float(f.sheet) > kSheetFrac * float(f.maxExt));
    return f;
}

// A SNAG (slots kPgLiveCount..) has lost limbs and most have lost the top, so
// it is allowed to fall short of its box -- and its snapped top is flat on
// purpose, so flatTop does not judge it.
bool isSnag(size_t i) { return int(i) >= pinegen::kPgLiveCount; }

bool fits(const VoxModel &m, const pinegen::PgSlot &sl, bool snag = false) {
    auto in = [](int got, int want, double lo) { return got <= want && got >= want * lo; };
    return in(m.sx, sl.sx, snag ? 0.4 : 0.9) && in(m.sy, sl.sy, snag ? 0.4 : 0.9) && in(m.sz, sl.sz, snag ? 0.7 : 0.9);
}

void sheet(const std::vector<VoxModel> &pines, const std::vector<int> &ids, const std::string &path) {
    int W = 8, H = 0;
    for (int i : ids) W += std::max(pines[size_t(i)].sx, pines[size_t(i)].sy) + 10, H = std::max(H, pines[size_t(i)].sz);
    const int rowH = H + 14;
    Img im(W, rowH * 2);
    for (int row = 0; row < 2; ++row) {
        for (int x = 0; x < W; ++x)
            for (int y = rowH * (row + 1) - 8; y < rowH * (row + 1); ++y) im.set(x, y, 128, 122, 112);  // granite
        int cx = 8;
        for (int i : ids) {
            const VoxModel &m = pines[size_t(i)];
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
    const uint32_t seed = argc > 2 ? uint32_t(std::strtoul(argv[2], nullptr, 10)) : 1234u;
    const int nExtra = argc > 3 ? std::atoi(argv[3]) : 24;

    const auto t0 = std::chrono::steady_clock::now();
    std::vector<VoxModel> pines = generatePines(seed);
    const auto t1 = std::chrono::steady_clock::now();
    VoxModel cone = generatePinecone(seed);
    const double ms = std::chrono::duration<double, std::milli>(t1 - t0).count();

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
    {  // every adult an individual: no two share a form and trait set
        std::set<std::pair<int, uint64_t>> seen;
        for (int i = pinegen::kPgYoungCount; i < pinegen::kPgPineCount; ++i) {
            const auto &s = pinegen::kPgSlotSpecs[size_t(i)];
            if (!seen.insert({s.form, (uint64_t(s.kind) << 32) | s.tr}).second)
                std::printf("  slot %d repeats another adult's form and traits\n", i), ++bad;
        }
    }
    std::printf("slot species              archetype                                    size (slot box)                 voxels  needle   cols bare  check\n");
    double dense = 0;
    for (size_t i = 0; i < pines.size(); ++i) {
        const VoxModel &m = pines[i];
        const auto &sl = pinegen::kPgSlots[i];
        const Stats s = stats(m);
        dense += double(m.sx) * m.sy * m.sz;
        std::string why;
        bool ok = pineGenSelfCheck(m, &why);
        if (ok && !fits(m, sl, isSnag(i))) ok = false, why = "size outside 90-100% of the slot";
        if (ok && !groundClear(m, &why)) ok = false;
        if (ok && !isSnag(i) && flatTop(m).flat) ok = false, why = "flat top";
        bad += !ok;
        std::printf("%4zu %-19s %-44s %3dx%3dx%3d (%3dx%3dx%3d) %4.1fm %8ld %7ld %5d %3d%%  %s\n", i,
                    pinegen::pgKindName(sl.kind), pinegen::pgSlotArchetype(int(i)), m.sx, m.sy, m.sz, sl.sx, sl.sy,
                    sl.sz, sl.sz * 0.1, s.vox, s.needle, s.colours, int(100.0 * s.firstNeedleZ / m.sz),
                    ok ? "ok" : why.c_str());
    }
    std::printf("dense grids: %.1f MB for all fifty\n", dense / 1e6);
    {
        const Stats s = stats(cone);
        std::string why;
        const bool ok = pineGenSelfCheck(cone, &why);
        bad += !ok;
        std::printf("cone %-19s %3dx%3dx%3d  %8ld %5d  %s\n", "pinecone", cone.sx, cone.sy, cone.sz, s.vox, s.colours,
                    ok ? "ok" : why.c_str());
    }
    {  // the flat-top table at the engine's own seed (World::generateModels)
        const std::vector<VoxModel> eng = generatePines(0x9A1E5EEDu);
        std::printf("flat tops at the engine seed: top-layer voxels (limit), widest sheet in the top 3%% / crown extent\n");
        for (size_t i = 0; i < eng.size(); ++i) {
            const FlatTop f = flatTop(eng[i]);
            std::printf("  %2zu %-44s top %4d (%3.0f)  sheet %3d / %3d = %.2f %s\n", i, pinegen::pgSlotArchetype(int(i)),
                        f.top, std::max(float(kTopMin), kTopFrac * float(f.widest)), f.sheet, f.maxExt,
                        double(f.sheet) / double(std::max(1, f.maxExt)), f.flat ? "FLAT" : "");
            bad += f.flat && !isSnag(i);
        }
    }
    // more seeds through every check, so a rare failure shows up here
    const auto t2 = std::chrono::steady_clock::now();
    int extra = 0, extraBad = 0;
    double worst = 0;
    for (int k = 1; k <= nExtra; ++k) {
        const uint32_t sd = seed + uint32_t(k) * 7919u;
        const auto ta = std::chrono::steady_clock::now();
        const std::vector<VoxModel> set = generatePines(sd);
        worst = std::max(worst, std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - ta).count());
        for (size_t i = 0; i < set.size(); ++i) {
            const VoxModel &m = set[i];
            std::string why;
            bool ok = pineGenSelfCheck(m, &why);
            if (ok && !fits(m, pinegen::kPgSlots[i], isSnag(i)))
                ok = false, why = std::to_string(m.sx) + "x" + std::to_string(m.sy) + "x" + std::to_string(m.sz) +
                                  " outside 90-100% of the slot";
            if (ok && !groundClear(m, &why)) ok = false;
            if (ok && !isSnag(i) && flatTop(m).flat) {
                const FlatTop f = flatTop(m);
                ok = false, why = "flat top (top layer " + std::to_string(f.top) + ", sheet " + std::to_string(f.sheet) +
                                  " of " + std::to_string(f.maxExt) + ")";
            }
            if (!ok) std::printf("  seed %u slot %zu: %s\n", sd, i, why.c_str()), ++extraBad;
            ++extra;
        }
        std::string why;
        if (!pineGenSelfCheck(generatePinecone(sd), &why)) std::printf("  cone %u: %s\n", sd, why.c_str()), ++extraBad;
    }
    bad += extraBad;
    const double ms2 = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t2).count();
    std::printf("%d more trees over %d seeds checked in %.0f ms (slowest set %.0f ms): %d failures\n", extra, nExtra, ms2,
                worst, extraBad);

    // contact sheets: the young, then each species' adults
    std::vector<int> young;
    for (int i = 0; i < pinegen::kPgYoungCount; ++i) young.push_back(i);
    sheet(pines, young, out + "/sheet_young.ppm");
    // the short adults (<= 16 m) together: most measured trees are this size
    std::vector<int> shortAdults;
    for (int i = pinegen::kPgYoungCount; i < pinegen::kPgLiveCount; ++i)
        if (pinegen::kPgSlots[size_t(i)].sz <= int(160 * pinegen::kPgGrow)) shortAdults.push_back(i);
    sheet(pines, shortAdults, out + "/sheet_short.ppm");
    const char *names[7] = {"jeffrey", "lodgepole", "whitepine", "redfir", "sugarpine", "whitebark", "hemlock"};
    for (int k = 0; k < 7; ++k) {
        std::vector<int> ids;
        for (int i = pinegen::kPgYoungCount; i < pinegen::kPgLiveCount; ++i)
            if (pinegen::kPgSlots[size_t(i)].kind == k) ids.push_back(i);
        sheet(pines, ids, out + "/sheet_" + names[k] + ".ppm");
    }
    std::vector<int> snags;
    for (int i = pinegen::kPgLiveCount; i < pinegen::kPgPineCount; ++i) snags.push_back(i);
    sheet(pines, snags, out + "/sheet_snags.ppm");
    return bad ? 1 : 0;
}
