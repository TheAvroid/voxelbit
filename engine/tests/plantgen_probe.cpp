// ---------------------------------------------------------------------------
// plantgen_probe -- GPU-free checks and previews for world/plantgen.h.
//
//   g++ -std=c++20 -O2 -Wall -I src tests/plantgen_probe.cpp -o plantgen_probe.exe
//   plantgen_probe [--seeds N] [--seed S] [--out DIR] [--orig DIR]
//
// Prints each model of one seed (box, voxel count, every colour and what
// World::loadModelSet will do with it), then sweeps N seeds asserting:
//   * the boxes are exactly the boxes of the .vox models they replace
//   * plantGenSelfCheck passes (bands, tight bounds, centred base, nothing floats)
//   * a flower's centre stem is green and it has a non-green bloom
//   * a mushroom has no green, a chromatic cap and a grey (cherry-proof) base
//   * a lily pad's z = 0 is all green; small/medium are one voxel thick
//   * the same seed gives the same bytes; the last-resort "full" draw passes
// Exit code 0 when everything holds.
//
// --out DIR writes isometric preview sheets (PPM, plus PNG when ffmpeg is on
// PATH): three seeds per row set, two opposite views per model. --orig DIR
// adds the shipped .vox models (flowers.vox, mushroom.vox, lillypad_*.vox) as
// the bottom row, for comparison.
// ---------------------------------------------------------------------------
#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <vector>

#include "world/plantgen.h"

using namespace v2;
using namespace v2::plantgen;

namespace {

struct Box {
    int x, y, z;
};
const Box kFlowerBox[6] = {{3, 3, 3}, {3, 3, 3}, {3, 3, 3}, {3, 3, 8}, {3, 3, 3}, {5, 5, 5}};
const Box kMushBox[3] = {{8, 8, 7}, {12, 12, 11}, {23, 24, 21}};
const Box kLilyBox[4] = {{5, 4, 1}, {7, 6, 1}, {9, 9, 3}, {9, 9, 3}};   // the 4th: pink flower

int gFails = 0;
void failf(const char *what, uint32_t seed, int slot, const std::string &why) {
    if (gFails < 40) std::printf("  FAIL %s seed %u slot %d: %s\n", what, seed, slot, why.c_str());
    ++gFails;
}

// The loader's own reading of an entry -- see World::loadModelSet.
// Lily pads go through World::addFlyerModel instead, which remaps nothing.
const char *loaderReads(const std::array<uint8_t, 4> &p, bool lily) {
    if (lily) return plIsGreen(p[0], p[1], p[2]) ? "leaf   -> addFlyerModel, as authored"
                                                 : "flower -> addFlyerModel, as authored";
    if (plIsGreen(p[0], p[1], p[2])) return "stem   -> the wood's grass ramp (stemId)";
    if (plIsChromatic(p[0], p[1], p[2])) return "bloom  -> cherry pink ramp in the cherry copy";
    return "grey   -> kept as authored everywhere";
}

void describe(const char *kind, int slot, const char *name, const VoxModel &m) {
    int cnt[256] = {0}, total = 0;
    for (uint8_t v : m.m)
        if (v) {
            ++cnt[v];
            ++total;
        }
    int colours = 0;
    for (int e = 1; e < 256; ++e) colours += cnt[e] ? 1 : 0;
    std::printf("%s %d  %-20s %2dx%2dx%2d  %5d voxels  %2d colours\n", kind, slot, name, m.sx, m.sy, m.sz,
                total, colours);
    for (int e = 1; e < 256; ++e)
        if (cnt[e]) {
            const auto &p = m.pal[size_t(e - 1)];
            std::printf("      e%-3d (%3u,%3u,%3u) x%-5d %s\n", e, p[0], p[1], p[2], cnt[e],
                        loaderReads(p, kind[0] == 'l'));
        }
}

// Distinct colours a set asks the shared palette for, split the way the
// loader splits them: greens (a flower's go to the grass ramp and mint
// nothing) and everything else.
void paletteBudget(const char *what, const std::vector<VoxModel> &set) {
    std::vector<uint32_t> green, other;
    for (const VoxModel &m : set) {
        bool used[256] = {};
        for (uint8_t v : m.m) used[v] = true;
        for (int e = 1; e < 256; ++e) {
            if (!used[e]) continue;
            const auto &p = m.pal[size_t(e - 1)];
            const uint32_t key = uint32_t(p[0]) << 16 | uint32_t(p[1]) << 8 | p[2];
            auto &v = plIsGreen(p[0], p[1], p[2]) ? green : other;
            if (std::find(v.begin(), v.end(), key) == v.end()) v.push_back(key);
        }
    }
    std::printf("  %-26s %2zu green + %2zu other distinct colours\n", what, green.size(), other.size());
}

bool sameBytes(const VoxModel &a, const VoxModel &b) {
    return a.sx == b.sx && a.sy == b.sy && a.sz == b.sz && a.m == b.m && a.pal == b.pal;
}

bool boxIs(const VoxModel &m, const Box &b) { return m.sx == b.x && m.sy == b.y && m.sz == b.z; }

// -- per-kind checks beyond the self-check ------------------------------------
std::string flowerCheck(const VoxModel &m) {
    const auto &c = m.pal[size_t(m.at(m.sx / 2, m.sy / 2, 0)) - 1];
    if (!m.at(m.sx / 2, m.sy / 2, 0) || !plIsGreen(c[0], c[1], c[2])) return "the centre stem is not green";
    int green = 0, bloom = 0;
    for (uint8_t v : m.m) {
        if (!v) continue;
        const auto &p = m.pal[size_t(v - 1)];
        (plIsGreen(p[0], p[1], p[2]) ? green : bloom)++;
    }
    if (!green || !bloom) return "needs both a green stem and a non-green bloom";
    // The top layer is where the bloom shows: at least one non-green there.
    bool topBloom = false;
    for (int y = 0; y < m.sy; ++y)
        for (int x = 0; x < m.sx; ++x) {
            const uint8_t v = m.at(x, y, m.sz - 1);
            if (v && !plIsGreen(m.pal[v - 1][0], m.pal[v - 1][1], m.pal[v - 1][2])) topBloom = true;
        }
    if (!topBloom) return "no bloom on the top layer";
    return "";
}

std::string mushroomCheck(const VoxModel &m) {
    bool cap = false;
    for (uint8_t v : m.m) {
        if (!v) continue;
        const auto &p = m.pal[size_t(v - 1)];
        if (plIsGreen(p[0], p[1], p[2])) return "a green entry on a mushroom (would take the conifer lift)";
        if (plIsChromatic(p[0], p[1], p[2])) cap = true;
    }
    if (!cap) return "no chromatic cap (the cherry copy would have nothing to turn pink)";
    // The base must be grey -- the user's "keep the white base the same".
    for (int y = (m.sy - 1) / 2; y <= m.sy / 2; ++y)
        for (int x = (m.sx - 1) / 2; x <= m.sx / 2; ++x) {
            const uint8_t v = m.at(x, y, 0);
            if (v && plIsChromatic(m.pal[v - 1][0], m.pal[v - 1][1], m.pal[v - 1][2]))
                return "the base is chromatic (it would turn pink in the cherry wood)";
        }
    return "";
}

std::string lilyCheck(const VoxModel &m, int slot) {
    for (int y = 0; y < m.sy; ++y)
        for (int x = 0; x < m.sx; ++x) {
            const uint8_t v = m.at(x, y, 0);
            if (v && !plIsGreen(m.pal[v - 1][0], m.pal[v - 1][1], m.pal[v - 1][2])) return "a non-green voxel in the leaf";
        }
    if (slot < 2 && m.sz != 1) return "small/medium pads must be one voxel thick";
    if (slot >= 2) {
        int flower = 0;
        for (int z = 1; z < m.sz; ++z)
            for (int y = 0; y < m.sy; ++y)
                for (int x = 0; x < m.sx; ++x) flower += m.at(x, y, z) ? 1 : 0;
        if (!flower) return "the large pad has no flower";
    }
    return "";
}

// -- PREVIEW: a tiny isometric painter ----------------------------------------
struct Img {
    int w = 0, h = 0;
    std::vector<uint8_t> px;
    Img(int w_, int h_, int r, int g, int b) : w(w_), h(h_), px(size_t(w_) * h_ * 3) {
        for (size_t i = 0; i < px.size(); i += 3) {
            px[i] = uint8_t(r);
            px[i + 1] = uint8_t(g);
            px[i + 2] = uint8_t(b);
        }
    }
    void quad(const float (*v)[2], int r, int g, int b) {
        float x0 = 1e9f, x1 = -1e9f, y0 = 1e9f, y1 = -1e9f;
        for (int i = 0; i < 4; ++i) {
            x0 = std::min(x0, v[i][0]); x1 = std::max(x1, v[i][0]);
            y0 = std::min(y0, v[i][1]); y1 = std::max(y1, v[i][1]);
        }
        for (int y = std::max(0, int(y0)); y <= std::min(h - 1, int(y1)); ++y)
            for (int x = std::max(0, int(x0)); x <= std::min(w - 1, int(x1)); ++x) {
                const float px_ = float(x) + 0.5f, py_ = float(y) + 0.5f;
                bool pos = false, neg = false;
                for (int i = 0; i < 4; ++i) {
                    const float *a = v[i], *b2 = v[(i + 1) % 4];
                    const float e = (b2[0] - a[0]) * (py_ - a[1]) - (b2[1] - a[1]) * (px_ - a[0]);
                    if (e > 1e-4f) pos = true;
                    if (e < -1e-4f) neg = true;
                }
                if (pos && neg) continue;
                uint8_t *p = &px[(size_t(y) * w + x) * 3];
                p[0] = uint8_t(std::clamp(r, 0, 255));
                p[1] = uint8_t(std::clamp(g, 0, 255));
                p[2] = uint8_t(std::clamp(b, 0, 255));
            }
    }
    bool save(const std::string &path) const {
        FILE *f = std::fopen(path.c_str(), "wb");
        if (!f) return false;
        std::fprintf(f, "P6\n%d %d\n255\n", w, h);
        std::fwrite(px.data(), 1, px.size(), f);
        std::fclose(f);
        return true;
    }
};

// The footprint of one model view in pixels at scale s.
void viewSize(const VoxModel &m, int s, int *w, int *h) {
    *w = (m.sx + m.sy) * s + 2 * s;
    *h = (m.sx + m.sy) * s / 2 + m.sz * s + 2 * s;
}

// Draw at (ox, oy) = top-left of the view cell. `flip` looks from the other side.
void drawIso(Img &img, const VoxModel &m, int ox, int oy, int s, bool flip) {
    const float X0 = float(ox) + float(m.sy + 1) * s, Y0 = float(oy) + float(m.sz + 1) * s;
    auto P = [&](float x, float y, float z, float *o) {
        o[0] = X0 + (x - y) * s;
        o[1] = Y0 + (x + y) * s * 0.5f - z * s;
    };
    struct V {
        int x, y, z;
        uint8_t e;
    };
    std::vector<V> vs;
    for (int z = 0; z < m.sz; ++z)
        for (int y = 0; y < m.sy; ++y)
            for (int x = 0; x < m.sx; ++x) {
                const uint8_t e = m.at(x, y, z);
                if (!e) continue;
                const int vx = flip ? m.sx - 1 - x : x, vy = flip ? m.sy - 1 - y : y;
                vs.push_back({vx, vy, z, e});
            }
    std::sort(vs.begin(), vs.end(), [](const V &a, const V &b) { return a.x + a.y + a.z < b.x + b.y + b.z; });
    for (const V &v : vs) {
        const auto &c = m.pal[size_t(v.e - 1)];
        float q[4][2];
        const float x = float(v.x), y = float(v.y), z = float(v.z);
        // top
        P(x, y, z + 1, q[0]); P(x + 1, y, z + 1, q[1]); P(x + 1, y + 1, z + 1, q[2]); P(x, y + 1, z + 1, q[3]);
        img.quad(q, c[0], c[1], c[2]);
        // +x face
        P(x + 1, y, z, q[0]); P(x + 1, y + 1, z, q[1]); P(x + 1, y + 1, z + 1, q[2]); P(x + 1, y, z + 1, q[3]);
        img.quad(q, c[0] * 78 / 100, c[1] * 78 / 100, c[2] * 78 / 100);
        // +y face
        P(x, y + 1, z, q[0]); P(x + 1, y + 1, z, q[1]); P(x + 1, y + 1, z + 1, q[2]); P(x, y + 1, z + 1, q[3]);
        img.quad(q, c[0] * 58 / 100, c[1] * 58 / 100, c[2] * 58 / 100);
    }
}

// Rows of models, each drawn twice (front, back). Rows share a column layout
// by index so a slot lines up with the same slot above it.
void sheet(const std::vector<std::vector<VoxModel>> &rows, int s, const std::string &path) {
    size_t cols = 0;
    for (const auto &r : rows) cols = std::max(cols, r.size());
    std::vector<int> colW(cols, 0);
    std::vector<int> rowH(rows.size(), 0);
    for (size_t ri = 0; ri < rows.size(); ++ri)
        for (size_t ci = 0; ci < rows[ri].size(); ++ci) {
            int w, h;
            viewSize(rows[ri][ci], s, &w, &h);
            colW[ci] = std::max(colW[ci], 2 * w);
            rowH[ri] = std::max(rowH[ri], h);
        }
    int W = 0, H = 0;
    for (int w : colW) W += w + s;
    for (int h : rowH) H += h + s;
    Img img(W, H, 52, 60, 70);
    int y = 0;
    for (size_t ri = 0; ri < rows.size(); ++ri) {
        int x = 0;
        for (size_t ci = 0; ci < cols; ++ci) {
            if (ci < rows[ri].size()) {
                int w, h;
                viewSize(rows[ri][ci], s, &w, &h);
                // a slightly lighter cell so the box reads
                for (int yy = y; yy < y + rowH[ri]; ++yy)
                    for (int xx = x; xx < x + colW[ci]; ++xx) {
                        uint8_t *p = &img.px[(size_t(yy) * W + xx) * 3];
                        p[0] = 64; p[1] = 74; p[2] = 86;
                    }
                drawIso(img, rows[ri][ci], x, y, s, false);
                drawIso(img, rows[ri][ci], x + w, y, s, true);
            }
            x += colW[ci] + s;
        }
        y += rowH[ri] + s;
    }
    img.save(path + ".ppm");
    const std::string cmd = "ffmpeg -loglevel error -y -i \"" + path + ".ppm\" \"" + path + ".png\"";
    if (std::system(cmd.c_str()) == 0) std::printf("  wrote %s.png\n", path.c_str());
    else std::printf("  wrote %s.ppm (no ffmpeg)\n", path.c_str());
}

}  // namespace

int main(int argc, char **argv) {
    int nSeeds = 2000;
    uint32_t showSeed = 0x7A40E5u;  // Tahoe
    std::string outDir, origDir;
    for (int i = 1; i < argc; ++i) {
        if (!std::strcmp(argv[i], "--seeds") && i + 1 < argc) nSeeds = std::atoi(argv[++i]);
        else if (!std::strcmp(argv[i], "--seed") && i + 1 < argc) showSeed = uint32_t(std::strtoul(argv[++i], nullptr, 0));
        else if (!std::strcmp(argv[i], "--out") && i + 1 < argc) outDir = argv[++i];
        else if (!std::strcmp(argv[i], "--orig") && i + 1 < argc) origDir = argv[++i];
    }

    // -- 1. ONE SEED, DESCRIBED --------------------------------------------
    std::printf("plantgen, seed 0x%X\n", showSeed);
    const auto fl = generateFlowers(showSeed);
    const auto mu = generateMushrooms(showSeed);
    const auto li = generateLilyPads(showSeed);
    for (size_t i = 0; i < fl.size(); ++i) describe("flower  ", int(i), plFlowerName(int(i)), fl[i]);
    for (size_t i = 0; i < mu.size(); ++i) describe("mushroom", int(i), plMushroomName(int(i)), mu[i]);
    for (size_t i = 0; i < li.size(); ++i) describe("lily    ", int(i), plLilyName(int(i)), li[i]);
    std::printf("palette asks:\n");
    paletteBudget("generated flowers", fl);
    paletteBudget("generated mushrooms", mu);
    paletteBudget("generated lily pads", li);
    if (!origDir.empty()) {
        std::string err;
        std::vector<VoxModel> of, om, ol;
        if (voxLoadAll(origDir + "/flowers.vox", &of, &err)) paletteBudget("flowers.vox", of);
        if (voxLoadAll(origDir + "/mushroom.vox", &om, &err)) paletteBudget("mushroom.vox", om);
        for (const char *n : {"lillypad_small", "lillypad_medium", "lillypad_large"}) {
            VoxModel m;
            if (voxLoad(origDir + "/" + n + ".vox", &m, &err)) ol.push_back(m);
        }
        if (!ol.empty()) paletteBudget("lillypad_*.vox", ol);
    }

    // -- 2. THE SWEEP ---------------------------------------------------------
    int firstMiss[3] = {0, 0, 0}, draws[3] = {0, 0, 0};
    for (int s = 0; s < nSeeds; ++s) {
        const uint32_t seed = uint32_t(s) * 2654435761u + 17u;
        const auto f = generateFlowers(seed);
        const auto m = generateMushrooms(seed);
        const auto l = generateLilyPads(seed);
        if (f.size() != 6) failf("flowers", seed, -1, "count != 6");
        if (m.size() != 3) failf("mushrooms", seed, -1, "count != 3");
        if (l.size() != 4) failf("lilies", seed, -1, "count != 4");
        std::string why;
        for (int i = 0; i < 6 && i < int(f.size()); ++i) {
            if (!boxIs(f[i], kFlowerBox[i])) failf("flower", seed, i, "wrong box");
            if (!plantGenSelfCheck(f[i], &why)) failf("flower", seed, i, why);
            const std::string e = flowerCheck(f[i]);
            if (!e.empty()) failf("flower", seed, i, e);
        }
        for (int i = 0; i < 3 && i < int(m.size()); ++i) {
            if (!boxIs(m[i], kMushBox[i])) failf("mushroom", seed, i, "wrong box");
            if (!plantGenSelfCheck(m[i], &why)) failf("mushroom", seed, i, why);
            const std::string e = mushroomCheck(m[i]);
            if (!e.empty()) failf("mushroom", seed, i, e);
        }
        for (int i = 0; i < 4 && i < int(l.size()); ++i) {
            if (!boxIs(l[i], kLilyBox[i])) failf("lily", seed, i, "wrong box");
            if (!plantGenSelfCheck(l[i], &why)) failf("lily", seed, i, why);
            const std::string e = lilyCheck(l[i], i);
            if (!e.empty()) failf("lily", seed, i, e);
        }
        // Determinism, on a subset (it doubles the cost).
        if (s % 25 == 0) {
            const auto f2 = generateFlowers(seed);
            const auto m2 = generateMushrooms(seed);
            const auto l2 = generateLilyPads(seed);
            for (int i = 0; i < 6; ++i)
                if (!sameBytes(f[i], f2[i])) failf("flower", seed, i, "not deterministic");
            for (int i = 0; i < 3; ++i)
                if (!sameBytes(m[i], m2[i])) failf("mushroom", seed, i, "not deterministic");
            for (int i = 0; i < 3; ++i)
                if (!sameBytes(l[i], l2[i])) failf("lily", seed, i, "not deterministic");
        }
        // How often the first draw misses (and a redraw is needed), and that
        // the last-resort full draw always passes.
        for (int i = 0; i < 6; ++i) {
            PlRng r(plMix(seed, 0xF10u + uint32_t(i), 0));
            firstMiss[0] += plantGenSelfCheck(plFlowerRaw(i, r, false), nullptr) ? 0 : 1;
            ++draws[0];
            if (s < 300) {
                PlRng rf(plMix(seed, 0xF10u + uint32_t(i), 0xFFFFu));
                const VoxModel fm = plFlowerRaw(i, rf, true);
                if (!plantGenSelfCheck(fm, &why)) failf("flower FULL", seed, i, why);
            }
        }
        for (int i = 0; i < 3; ++i) {
            PlRng r(plMix(seed, 0x3A5u + uint32_t(i), 0));
            firstMiss[1] += plantGenSelfCheck(plMushroomRaw(i, r, false), nullptr) ? 0 : 1;
            ++draws[1];
            PlRng r2(plMix(seed, 0x11Du + uint32_t(i), 0));
            firstMiss[2] += plantGenSelfCheck(plLilyRaw(i, r2, false), nullptr) ? 0 : 1;
            ++draws[2];
            if (s < 100) {
                PlRng rf(plMix(seed, 0x3A5u + uint32_t(i), 0xFFFFu));
                if (!plantGenSelfCheck(plMushroomRaw(i, rf, true), &why)) failf("mushroom FULL", seed, i, why);
                PlRng rl(plMix(seed, 0x11Du + uint32_t(i), 0xFFFFu));
                if (!plantGenSelfCheck(plLilyRaw(i, rl, true), &why)) failf("lily FULL", seed, i, why);
            }
        }
    }
    std::printf("sweep: %d seeds; first draw redrawn %.1f%% flowers, %.1f%% mushrooms, %.1f%% lilies\n",
                nSeeds, 100.0 * firstMiss[0] / std::max(1, draws[0]),
                100.0 * firstMiss[1] / std::max(1, draws[1]), 100.0 * firstMiss[2] / std::max(1, draws[2]));

    // -- 3. PREVIEWS -------------------------------------------------------------
    if (!outDir.empty()) {
        const uint32_t seeds[3] = {showSeed, showSeed + 1u, showSeed + 2u};
        std::vector<std::vector<VoxModel>> fr, mr, lr;
        for (uint32_t s : seeds) {
            fr.push_back(generateFlowers(s));
            mr.push_back(generateMushrooms(s));
            lr.push_back(generateLilyPads(s));
        }
        if (!origDir.empty()) {
            std::string err;
            std::vector<VoxModel> of, om, ol;
            if (voxLoadAll(origDir + "/flowers.vox", &of, &err)) fr.push_back(of);
            if (voxLoadAll(origDir + "/mushroom.vox", &om, &err)) mr.push_back(om);
            for (const char *n : {"lillypad_small", "lillypad_medium", "lillypad_large"}) {
                VoxModel m;
                if (voxLoad(origDir + "/" + n + ".vox", &m, &err)) ol.push_back(m);
            }
            if (!ol.empty()) lr.push_back(ol);
        }
        sheet(fr, 14, outDir + "/plant_flowers");
        // The big fly agaric would dwarf the others at one scale; two sheets.
        std::vector<std::vector<VoxModel>> small, big;
        for (const auto &row : mr) {
            small.push_back({row.begin(), row.begin() + std::min<size_t>(2, row.size())});
            if (row.size() > 2) big.push_back({row[2]});
        }
        sheet(small, 7, outDir + "/plant_mushrooms");
        sheet(big, 4, outDir + "/plant_agaric");
        sheet(lr, 12, outDir + "/plant_lilies");
    }

    std::printf("%s (%d failure%s)\n", gFails ? "FAILED" : "all checks pass", gFails, gFails == 1 ? "" : "s");
    return gFails ? 1 : 0;
}
