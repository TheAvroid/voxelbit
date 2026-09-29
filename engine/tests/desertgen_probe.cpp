// desertgen_probe.cpp -- grows every desertgen slot, checks the contract, and
// draws a contact sheet (side view, lit by a simple depth shade) per set.
//
//   g++ -std=c++20 -O2 -I src tests/desertgen_probe.cpp -o build/desertgen_probe.exe
//   build/desertgen_probe.exe <outDir>
//
// Writes <outDir>/desert_cacti.png, desert_shrubs.png, desert_trees.png.
#include "world/desertgen.h"
#include "world/desertstone.h"
#include "world/swampgen.h"

#include <chrono>
#include <cstdio>
#include <string>
#include <vector>

using namespace v2;

static bool check(const VoxModel &m, std::string *why) {
    if (m.sx <= 0) { *why = "empty"; return false; }
    if (m.sx % 2 == 0 || m.sy % 2 == 0) { *why = "even width"; return false; }
    // z = 0 wood only: wood is the palette's first band, never green
    for (int y = 0; y < m.sy; ++y)
        for (int x = 0; x < m.sx; ++x) {
            const uint8_t c = m.at(x, y, 0);
            if (!c) continue;
            const auto &p = m.pal[size_t(c) - 1];
            if (p[1] > p[0] + 4 && p[1] > p[2] + 4) { *why = "green voxel at z=0"; return false; }
        }
    return true;
}

struct Img {
    int w, h;
    std::vector<uint8_t> px;
    Img(int W, int H) : w(W), h(H), px(size_t(W) * size_t(H) * 3, 235) {}
    void set(int x, int y, uint8_t r, uint8_t g, uint8_t b) {
        if (x < 0 || y < 0 || x >= w || y >= h) return;
        uint8_t *p = &px[(size_t(y) * size_t(w) + size_t(x)) * 3];
        p[0] = r, p[1] = g, p[2] = b;
    }
    // A PNG with STORED (uncompressed) deflate blocks: no zlib needed.
    void save(const std::string &path) {
        FILE *f = std::fopen(path.c_str(), "wb");
        if (!f) return;
        static uint32_t crcT[256];
        if (!crcT[1])
            for (uint32_t n = 0; n < 256; ++n) {
                uint32_t c = n;
                for (int k = 0; k < 8; ++k) c = (c & 1) ? 0xEDB88320u ^ (c >> 1) : c >> 1;
                crcT[n] = c;
            }
        auto be = [](std::vector<uint8_t> &v, uint32_t x) {
            for (int s = 24; s >= 0; s -= 8) v.push_back(uint8_t(x >> s));
        };
        auto chunk = [&](const char *type, const std::vector<uint8_t> &data) {
            std::vector<uint8_t> c;
            be(c, uint32_t(data.size()));
            c.insert(c.end(), type, type + 4);
            c.insert(c.end(), data.begin(), data.end());
            uint32_t crc = 0xFFFFFFFFu;
            for (size_t i = 4; i < c.size(); ++i) crc = crcT[(crc ^ c[i]) & 0xFF] ^ (crc >> 8);
            be(c, crc ^ 0xFFFFFFFFu);
            std::fwrite(c.data(), 1, c.size(), f);
        };
        const uint8_t sig[8] = {137, 80, 78, 71, 13, 10, 26, 10};
        std::fwrite(sig, 1, 8, f);
        std::vector<uint8_t> hdr;
        be(hdr, uint32_t(w));
        be(hdr, uint32_t(h));
        hdr.insert(hdr.end(), {8, 2, 0, 0, 0});
        chunk("IHDR", hdr);
        std::vector<uint8_t> raw;
        for (int y = 0; y < h; ++y) {
            raw.push_back(0);
            raw.insert(raw.end(), px.begin() + ptrdiff_t(size_t(y) * size_t(w) * 3), px.begin() + ptrdiff_t(size_t(y + 1) * size_t(w) * 3));
        }
        std::vector<uint8_t> z = {0x78, 0x01};
        uint32_t a = 1, b = 0;
        for (uint8_t v : raw) a = (a + v) % 65521u, b = (b + a) % 65521u;
        for (size_t i = 0; i < raw.size(); i += 65535) {
            const size_t n = std::min<size_t>(65535, raw.size() - i);
            z.push_back(i + n >= raw.size() ? 1 : 0);
            z.push_back(uint8_t(n)), z.push_back(uint8_t(n >> 8));
            z.push_back(uint8_t(~n)), z.push_back(uint8_t((~n) >> 8));
            z.insert(z.end(), raw.begin() + ptrdiff_t(i), raw.begin() + ptrdiff_t(i + n));
        }
        be(z, (b << 16) | a);
        chunk("IDAT", z);
        chunk("IEND", {});
        std::fclose(f);
    }
};

static void sheet(const std::vector<VoxModel> &ms, const std::string &path, int scale) {
    const int cols = 7;
    int cellW = 0, cellH = 0;
    for (const VoxModel &m : ms) cellW = std::max(cellW, m.sx), cellH = std::max(cellH, m.sz);
    cellW += 4, cellH += 4;
    const int rows = (int(ms.size()) + cols - 1) / cols;
    Img im(cols * cellW * scale, rows * cellH * scale);
    for (size_t i = 0; i < ms.size(); ++i) {
        const VoxModel &m = ms[i];
        const int ox = int(i % cols) * cellW + (cellW - m.sx) / 2, oy = int(i / cols) * cellH;
        // ground line
        for (int x = 0; x < cellW; ++x)
            for (int s = 0; s < scale; ++s)
                im.set((int(i % cols) * cellW + x) * scale + s, (oy + cellH - 2) * scale, 150, 130, 100);
        for (int z = 0; z < m.sz; ++z)
            for (int x = 0; x < m.sx; ++x)
                for (int y = 0; y < m.sy; ++y) {
                    const uint8_t c = m.at(x, y, z);
                    if (!c) continue;
                    const auto &p = m.pal[size_t(c) - 1];
                    const float sh = 1.0f - 0.45f * float(y) / float(std::max(1, m.sy));
                    for (int a = 0; a < scale; ++a)
                        for (int b = 0; b < scale; ++b)
                            im.set((ox + x) * scale + a, (oy + cellH - 3 - z) * scale + b, uint8_t(float(p[0]) * sh),
                                   uint8_t(float(p[1]) * sh), uint8_t(float(p[2]) * sh));
                    break;
                }
    }
    im.save(path);
}

int main(int argc, char **argv) {
    const std::string out = argc > 1 ? argv[1] : ".";
    const auto t0 = std::chrono::steady_clock::now();
    auto cacti = desertgen::generateDesertCacti(0xDE5E27EDu);
    auto shrubs = desertgen::generateDesertShrubs(0xDE5E27EDu);
    auto trees = desertgen::generateDesertTrees(0xDE5E27EDu);
    const double ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count();
    int bad = 0;
    auto report = [&](const char *set, const std::vector<VoxModel> &v, auto slotOf) {
        for (size_t k = 0; k < v.size(); ++k) {
            const VoxModel &m = v[k];
            size_t n = 0;
            for (uint8_t c : m.m) n += c != 0;
            int cols = 0;
            for (const auto &p : m.pal) cols += p[3] != 0;
            std::string why;
            const bool ok = check(m, &why);
            bad += !ok;
            std::printf("%-6s %2zu  sp %2d  want %5.2f m  got %3dx%3dx%3d (%.1f m tall)  %7zu vox  %2d cols  %s\n", set, k,
                        slotOf(int(k)).species, double(slotOf(int(k)).heightM), m.sx, m.sy, m.sz, double(m.sz) * 0.1, n,
                        cols, ok ? "ok" : why.c_str());
        }
    };
    report("cactus", cacti, [](int k) { return desertgen::kCactusSlots[k]; });
    report("shrub", shrubs, [](int k) { return desertgen::kShrubSlots[k]; });
    report("tree", trees, [](int k) { return desertgen::kTreeSlots[k]; });
    std::printf("grown in %.0f ms, %d failed the contract\n", ms, bad);
    sheet(cacti, out + "/desert_cacti.png", 3);
    sheet(shrubs, out + "/desert_shrubs.png", 6);
    sheet(trees, out + "/desert_trees.png", 3);
    {
        std::vector<VoxModel> st, ss;
        for (int k = 0; k < swampgen::kTreeCount; ++k) {
            st.push_back(swampgen::swGrow(swampgen::kTreeSlots[k], swampgen::swSlotSeed(0x5A4B9u, 1, k)));
            const VoxModel &m = st.back();
            std::string why;
            size_t n = 0;
            for (uint8_t c : m.m) n += c != 0;
            std::printf("swamp  %2d  sp %d  want %5.1f m  got %3dx%3dx%3d  %7zu vox  %s|", k, swampgen::kTreeSlots[k].species,
                        double(swampgen::kTreeSlots[k].heightM), m.sx, m.sy, m.sz, n, check(m, &why) ? "ok" : why.c_str());
        }
        for (int k = 0; k < swampgen::kShrubCount; ++k)
            ss.push_back(swampgen::swGrow(swampgen::kShrubSlots[k], swampgen::swSlotSeed(0x5A4B9u, 2, k)));
        sheet(st, out + "/swamp_trees.png", 2);
        sheet(ss, out + "/swamp_shrubs.png", 6);
    }
    std::vector<VoxModel> stones;
    for (int k = 0; k < stonegen::kSgSlots; ++k) stones.push_back(desertstone::dsGenerateOne(k, 0xDE5E57EDu));
    std::vector<VoxModel> big(stones.begin(), stones.begin() + 11), small(stones.begin() + 11, stones.end());
    sheet(big, out + "/desert_stones_big.png", 1);
    sheet(small, out + "/desert_stones_small.png", 8);
    return bad ? 1 : 0;
}
