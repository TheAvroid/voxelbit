// ---------------------------------------------------------------------------
// rock2boulders.cpp -- THE LIDAR ROCKS, PARTED INTO BOULDERS AND OUTCROPS
// (user 2026-10-11: "can you overhaul the rocks. they need to resemble rocks as their own
//  bodies. currently they seem to just be glued to the flore" -> a grown library matched to
//  the lidar, outcrops kept in the terrain).
//
//   rock2boulders IN.vbrocks OUT_PREFIX [--max-len M] [--max-area M2] [--min-h M]
//
// Reads a VBROCKS1 (tools/rock2tiles: 128 m tiles of 0.5 m cells, each cell the rock's top over
// the ground in cm and its distance to the rock's edge), labels every 8-connected patch of rock
// cells, and parts them:
//   * a BOULDER -- no longer than --max-len (8 m) along its long axis, no more than --max-area
//     (40 m2), at least --min-h (0.3 m) tall -- becomes one record of OUT_PREFIX.vbboulders:
//     its middle (world x, z), long and short extent and the long axis's heading, its tallest
//     and its mean top over the ground, and its area. The engine stands a grown stone there.
//   * everything else (outcrops, cliff bands, slabs of bedrock) stays: OUT_PREFIX.vboutcrops is
//     the same VBROCKS1 with the boulders' cells cleared -- the terrain keeps raising those.
// A patch is labelled over a tile and its eight neighbours and kept by the tile holding its
// first cell; one touching the 3 x 3 window's rim is far too big to be a boulder (outcrop).
// Both outputs come from ONE .vbrocks, so they always agree (the lidar watcher rewrites the
// .vbrocks as windows bake; the engine reads these two instead when they are there).
// ---------------------------------------------------------------------------
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <map>
#include <string>
#include <vector>

struct Tile {
    std::vector<uint16_t> cm;
    std::vector<uint8_t> e;
};

int main(int argc, char **argv) {
    if (argc < 3) {
        std::fprintf(stderr, "rock2boulders IN.vbrocks OUT_PREFIX [--max-len M] [--max-area M2] [--min-h M]\n");
        return 2;
    }
    const std::string inPath = argv[1], outPrefix = argv[2];
    double maxLen = 8.0, maxArea = 40.0, minH = 0.3;
    for (int i = 3; i + 1 < argc; ++i) {
        if (!std::strcmp(argv[i], "--max-len")) maxLen = std::atof(argv[++i]);
        else if (!std::strcmp(argv[i], "--max-area")) maxArea = std::atof(argv[++i]);
        else if (!std::strcmp(argv[i], "--min-h")) minH = std::atof(argv[++i]);
    }
    FILE *f = std::fopen(inPath.c_str(), "rb");
    if (!f) { std::fprintf(stderr, "cannot open %s\n", inPath.c_str()); return 1; }
    char mg[8] = {};
    float hd[3] = {};
    int32_t ti[3] = {};
    if (std::fread(mg, 8, 1, f) != 1 || std::memcmp(mg, "VBROCKS1", 8) != 0 || std::fread(hd, 4, 3, f) != 3 ||
        std::fread(ti, 4, 3, f) != 3) {
        std::fprintf(stderr, "%s is not a VBROCKS1\n", inPath.c_str());
        return 1;
    }
    const double x0 = hd[0], z0 = hd[1], cell = hd[2];
    const int tc = ti[0], tx = ti[1], ty = ti[2];
    std::vector<int64_t> off(size_t(tx) * size_t(ty));
    if (std::fread(off.data(), 8, off.size(), f) != off.size()) { std::fprintf(stderr, "short index\n"); return 1; }
    const size_t n = size_t(tc) * size_t(tc);
    // three rows of tiles at a time
    std::map<int64_t, Tile> rows;
    auto load = [&](int a, int b) -> const Tile * {
        if (a < 0 || b < 0 || a >= tx || b >= ty) return nullptr;
        const int64_t k = int64_t(b) * tx + a;
        if (!off[size_t(k)]) return nullptr;
        auto it = rows.find(k);
        if (it != rows.end()) return &it->second;
        Tile t;
        t.cm.resize(n), t.e.resize(n);
        _fseeki64(f, off[size_t(k)], SEEK_SET);
        std::fread(t.cm.data(), 2, n, f);
        std::fread(t.e.data(), 1, n, f);
        return &rows.emplace(k, std::move(t)).first->second;
    };
    struct Boulder { float x, z, len, wid, yaw, hMax, hMean, area; };
    std::vector<Boulder> boulders;
    // per tile, the cells to clear (the boulders'), in tile-local index
    std::vector<std::vector<uint32_t>> clear(off.size());
    const int W = 3 * tc;
    std::vector<uint16_t> win(size_t(W) * W);
    std::vector<int32_t> lab(size_t(W) * W);
    std::vector<int32_t> stack;
    long outcrops = 0, small = 0;
    for (int b = 0; b < ty; ++b) {
        // drop the row above the window
        for (auto it = rows.begin(); it != rows.end();)
            if (it->first / tx < b - 1) it = rows.erase(it); else ++it;
        for (int a = 0; a < tx; ++a) {
            if (!off[size_t(b) * tx + a]) continue;
            // the 3 x 3 window
            std::fill(win.begin(), win.end(), 0);
            for (int db = -1; db <= 1; ++db)
                for (int da = -1; da <= 1; ++da) {
                    const Tile *t = load(a + da, b + db);
                    if (!t) continue;
                    for (int j = 0; j < tc; ++j)
                        std::memcpy(&win[size_t((db + 1) * tc + j) * W + size_t((da + 1) * tc)], &t->cm[size_t(j) * tc], size_t(tc) * 2);
                }
            std::fill(lab.begin(), lab.end(), -1);
            int next = 0;
            for (int j = tc; j < 2 * tc; ++j)
                for (int i = tc; i < 2 * tc; ++i) {
                    const size_t k0 = size_t(j) * W + i;
                    if (!win[k0] || lab[k0] >= 0) continue;
                    // flood the patch over the whole window
                    const int id = next++;
                    std::vector<int32_t> cells;
                    bool rim = false, ownFirst = true;
                    stack.assign(1, int32_t(k0));
                    lab[k0] = id;
                    while (!stack.empty()) {
                        const int32_t k = stack.back();
                        stack.pop_back();
                        cells.push_back(k);
                        const int ci = k % W, cj = k / W;
                        if (ci == 0 || cj == 0 || ci == W - 1 || cj == W - 1) rim = true;
                        for (int dj = -1; dj <= 1; ++dj)
                            for (int di = -1; di <= 1; ++di) {
                                const int ni = ci + di, nj = cj + dj;
                                if ((!di && !dj) || ni < 0 || nj < 0 || ni >= W || nj >= W) continue;
                                const size_t nk = size_t(nj) * W + ni;
                                if (!win[nk] || lab[nk] >= 0) continue;
                                lab[nk] = id;
                                stack.push_back(int32_t(nk));
                            }
                    }
                    // kept by the tile holding its FIRST cell (raster order over the window)
                    const int32_t first = *std::min_element(cells.begin(), cells.end());
                    {
                        const int fi = first % W, fj = first / W;
                        ownFirst = fi >= tc && fi < 2 * tc && fj >= tc && fj < 2 * tc;
                    }
                    if (!ownFirst) continue;
                    const double area = double(cells.size()) * cell * cell;
                    if (rim || area > maxArea) { ++outcrops; continue; }
                    // its shape: the cells' spread (PCA), extents along the long and short axes
                    double mx = 0, mz = 0, hs = 0;
                    int hmax = 0;
                    for (int32_t k : cells) {
                        mx += k % W, mz += k / W;
                        hs += win[size_t(k)], hmax = std::max<int>(hmax, win[size_t(k)]);
                    }
                    mx /= double(cells.size()), mz /= double(cells.size());
                    double sxx = 0, szz = 0, sxz = 0;
                    for (int32_t k : cells) {
                        const double dx = k % W - mx, dz = k / W - mz;
                        sxx += dx * dx, szz += dz * dz, sxz += dx * dz;
                    }
                    const double yaw = 0.5 * std::atan2(2.0 * sxz, sxx - szz);
                    const double ux = std::cos(yaw), uz = std::sin(yaw);
                    double a0 = 1e30, a1 = -1e30, b0 = 1e30, b1 = -1e30;
                    for (int32_t k : cells) {
                        const double dx = k % W - mx, dz = k / W - mz;
                        const double pa = dx * ux + dz * uz, pb = -dx * uz + dz * ux;
                        a0 = std::min(a0, pa), a1 = std::max(a1, pa), b0 = std::min(b0, pb), b1 = std::max(b1, pb);
                    }
                    const double len = (a1 - a0 + 1.0) * cell, wid = (b1 - b0 + 1.0) * cell;
                    const double hMaxM = hmax * 0.01;
                    if (len > maxLen || hMaxM < minH) {
                        if (len > maxLen) ++outcrops; else ++small;
                        if (len > maxLen) continue;
                        // too low to stand up as a body: it stays a bump in the ground
                        continue;
                    }
                    Boulder bd;
                    // window cell -> world: the window's corner is tile (a-1, b-1)'s
                    bd.x = float(x0 + (double(a - 1) * tc + mx + 0.5) * cell);
                    bd.z = float(z0 + (double(b - 1) * tc + mz + 0.5) * cell);
                    bd.len = float(len), bd.wid = float(wid), bd.yaw = float(yaw);
                    bd.hMax = float(hMaxM), bd.hMean = float(hs / double(cells.size()) * 0.01), bd.area = float(area);
                    boulders.push_back(bd);
                    // its cells leave the terrain (they may lie in a neighbouring tile)
                    for (int32_t k : cells) {
                        const int ci = k % W, cj = k / W;
                        const int ta = a - 1 + ci / tc, tb = b - 1 + cj / tc;
                        if (ta < 0 || tb < 0 || ta >= tx || tb >= ty) continue;
                        clear[size_t(tb) * tx + ta].push_back(uint32_t((cj % tc) * tc + (ci % tc)));
                    }
                }
        }
        if (b % 16 == 0) std::printf("  row %d / %d: %zu boulders so far\n", b, ty, boulders.size()), std::fflush(stdout);
    }
    // -- THE BOULDERS
    {
        const std::string p = outPrefix + ".vbboulders";
        FILE *o = std::fopen(p.c_str(), "wb");
        if (!o) { std::fprintf(stderr, "cannot write %s\n", p.c_str()); return 1; }
        std::fwrite("VBBOULD1", 8, 1, o);
        const int32_t cnt = int32_t(boulders.size());
        std::fwrite(&cnt, 4, 1, o);
        std::fwrite(boulders.data(), sizeof(Boulder), boulders.size(), o);
        std::fclose(o);
    }
    // -- THE OUTCROPS: the same tiles, the boulders' cells cleared
    {
        const std::string p = outPrefix + ".vboutcrops";
        FILE *o = std::fopen(p.c_str(), "wb");
        if (!o) { std::fprintf(stderr, "cannot write %s\n", p.c_str()); return 1; }
        std::fwrite("VBROCKS1", 8, 1, o);
        std::fwrite(hd, 4, 3, o);
        std::fwrite(ti, 4, 3, o);
        std::vector<int64_t> noff(off.size(), 0);
        const int64_t indexAt = _ftelli64(o);
        std::fwrite(noff.data(), 8, noff.size(), o);
        Tile t;
        t.cm.resize(n), t.e.resize(n);
        long kept = 0;
        for (size_t k = 0; k < off.size(); ++k) {
            if (!off[k]) continue;
            _fseeki64(f, off[k], SEEK_SET);
            std::fread(t.cm.data(), 2, n, f);
            std::fread(t.e.data(), 1, n, f);
            for (uint32_t c : clear[k]) t.cm[c] = 0, t.e[c] = 0;
            bool any = false;
            for (uint16_t v : t.cm) if (v) { any = true; break; }
            if (!any) continue;
            noff[k] = _ftelli64(o);
            std::fwrite(t.cm.data(), 2, n, o);
            std::fwrite(t.e.data(), 1, n, o);
            ++kept;
        }
        _fseeki64(o, indexAt, SEEK_SET);
        std::fwrite(noff.data(), 8, noff.size(), o);
        std::fclose(o);
        std::printf("outcrops %ld patches stay in the terrain, %ld too low for a body (bumps); %ld of %zu tiles keep rock\n",
                    outcrops, small, kept, off.size());
    }
    // the sizes, for the library
    std::vector<float> L, H;
    for (const Boulder &bd : boulders) L.push_back(bd.len), H.push_back(bd.hMax);
    std::sort(L.begin(), L.end()), std::sort(H.begin(), H.end());
    auto q = [](const std::vector<float> &v, double p) { return v.empty() ? 0.0f : v[size_t(p * (v.size() - 1))]; };
    std::printf("boulders %zu -> %s.vbboulders | long axis p10 %.1f p50 %.1f p90 %.1f m | height p10 %.2f p50 %.2f p90 %.2f m\n",
                boulders.size(), outPrefix.c_str(), q(L, .1), q(L, .5), q(L, .9), q(H, .1), q(H, .5), q(H, .9));
    std::fclose(f);
    return 0;
}
