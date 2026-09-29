// vbflatwater.cpp -- THE DEM GETS THE LAST WORD ON WATER, for a rocky2vb block.
//
//   g++ -std=c++20 -O2 tools/vbflatwater.cpp -o tools/vbflatwater.exe
//   tools/vbflatwater.exe PREFIX [--min-m2 800] [--tol 0.01] [--dry]
//
//   tools/vbflatwater.exe assets/dem/oak
//
// (2026-09-27, the Kettle Moraine oak block: Lulu Lake is a marl lake and
//  photographs bright TURQUOISE, so rocky2vb's "dead flat AND dark" rule found
//  only a dark ring round its shore and called the 38 ha middle forest.)
//
// USGS hydro-flattens every mapped water body in a 3DEP DEM: all postings
// inside it are one elevation, which a measured land surface never is over a
// few hundred square metres. naip2cov.py already trusts that ("flat means
// water"); rocky2vb only asks it of a 5 x 5 patch that is also dark. This
// grows 4-connected regions whose neighbours differ by less than --tol metres
// and marks every region of at least --min-m2 square metres WATER, whatever
// the photograph says. It never removes water. The shore plane (distance to
// water, rocky2vb's chamfer) is recomputed. The input .vbcov is rewritten in
// place unless --dry; keep a copy if you want the old one.
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <vector>

#pragma pack(push, 1)
struct DemHd { char magic[8]; int32_t w, h; double olon, olat, slon, slat, mx, my; float minM, maxM; int32_t pad[8]; };
struct CovHd { char magic[8]; int32_t w, h; double olon, olat, slon, slat, mx, my; int32_t rampCount; uint8_t ramp[30]; int32_t pad[28]; };
#pragma pack(pop)

int main(int argc, char **argv) {
    if (argc < 2) { std::fprintf(stderr, "usage: vbflatwater PREFIX [--min-m2 800] [--tol 0.01] [--dry]\n"); return 2; }
    const std::string pre = argv[1];
    double minM2 = 800, tol = 0.01;
    bool dry = false;
    for (int a = 2; a < argc; ++a) {
        const std::string s = argv[a];
        if (s == "--min-m2" && a + 1 < argc) minM2 = std::atof(argv[++a]);
        else if (s == "--tol" && a + 1 < argc) tol = std::atof(argv[++a]);
        else if (s == "--dry") dry = true;
        else { std::fprintf(stderr, "unknown option %s\n", s.c_str()); return 2; }
    }
    DemHd dh{};
    CovHd ch{};
    FILE *f = std::fopen((pre + ".vbdem").c_str(), "rb");
    if (!f || std::fread(&dh, sizeof dh, 1, f) != 1) { std::fprintf(stderr, "cannot read %s.vbdem\n", pre.c_str()); return 1; }
    const int W = dh.w, H = dh.h;
    const size_t n = size_t(W) * size_t(H);
    std::vector<float> h(n);
    if (std::fread(h.data(), 4, n, f) != n) { std::fprintf(stderr, "short dem\n"); return 1; }
    std::fclose(f);
    f = std::fopen((pre + ".vbcov").c_str(), "rb");
    if (!f || std::fread(&ch, sizeof ch, 1, f) != 1 || ch.w != W || ch.h != H) { std::fprintf(stderr, "cannot read %s.vbcov\n", pre.c_str()); return 1; }
    std::vector<uint8_t> cov(n), shore(n);
    if (std::fread(cov.data(), 1, n, f) != n || std::fread(shore.data(), 1, n, f) != n) { std::fprintf(stderr, "short cov\n"); return 1; }
    std::fclose(f);
    enum : uint8_t { Water = 5 };
    const double cellM2 = dh.mx * dh.my;
    const size_t minCells = size_t(std::ceil(minM2 / cellM2));

    long before = 0;
    for (size_t k = 0; k < n; ++k) before += (cov[k] >> 4) == Water;
    // Region grow over "flat" edges: two 4-neighbours within tol.
    std::vector<uint32_t> lab(n, 0);
    std::vector<uint32_t> stack, cells;
    struct Body { size_t cells, wasWater; float z; int i, j; };
    std::vector<Body> bodies;
    long added = 0;
    uint32_t next = 0;
    for (size_t s = 0; s < n; ++s) {
        if (lab[s]) continue;
        ++next;
        cells.clear();
        stack.assign(1, uint32_t(s));
        lab[s] = next;
        while (!stack.empty()) {
            const uint32_t k = stack.back();
            stack.pop_back();
            cells.push_back(k);
            const int j = int(k / uint32_t(W)), i = int(k % uint32_t(W));
            const float z = h[k];
            auto visit = [&](int ii, int jj) {
                if (ii < 0 || jj < 0 || ii >= W || jj >= H) return;
                const size_t q = size_t(jj) * size_t(W) + size_t(ii);
                if (lab[q] || std::fabs(h[q] - z) >= tol) return;
                lab[q] = next;
                stack.push_back(uint32_t(q));
            };
            visit(i + 1, j); visit(i - 1, j); visit(i, j + 1); visit(i, j - 1);
        }
        if (cells.size() < minCells) continue;
        size_t was = 0;
        for (uint32_t k : cells) was += (cov[k] >> 4) == Water;
        bodies.push_back({cells.size(), was, h[cells[0]], int(cells[0] % uint32_t(W)), int(cells[0] / uint32_t(W))});
        for (uint32_t k : cells)
            if ((cov[k] >> 4) != Water) { cov[k] = uint8_t((Water << 4) | (cov[k] & 0x0F)); ++added; }
    }
    std::sort(bodies.begin(), bodies.end(), [](const Body &a, const Body &b) { return a.cells > b.cells; });
    std::printf("flat regions >= %.0f m2 (tol %.3f m): %zu bodies\n", minM2, tol, bodies.size());
    for (size_t b = 0; b < bodies.size() && b < 40; ++b)
        std::printf("  %8.2f ha at %.2f m, first cell (%d, %d): %.1f%% was already water\n", bodies[b].cells * cellM2 / 1e4,
                    bodies[b].z, bodies[b].i, bodies[b].j, 100.0 * double(bodies[b].wasWater) / double(bodies[b].cells));
    long after = before + added;
    std::printf("water %.2f%% -> %.2f%% of the block (+%ld cells)\n", 100.0 * before / double(n), 100.0 * after / double(n), added);
    if (dry) return 0;

    // Shore plane: rocky2vb's chamfer (10/14), metres, capped at 255.
    std::vector<int> dist(n);
    const int INF = 1 << 30;
    for (size_t k = 0; k < n; ++k) dist[k] = ((cov[k] >> 4) == Water) ? INF : 0;
    for (int pass = 0; pass < 2; ++pass)
        for (int jj = 0; jj < H; ++jj)
            for (int ii = 0; ii < W; ++ii) {
                const int j = pass ? H - 1 - jj : jj, i = pass ? W - 1 - ii : ii, s = pass ? 1 : -1;
                const size_t k = size_t(j) * size_t(W) + size_t(i);
                if (!dist[k]) continue;
                int best = dist[k];
                const int ia = i + s, ja = j + s;
                if (ia >= 0 && ia < W) best = std::min(best, dist[size_t(j) * size_t(W) + size_t(ia)] + 10);
                if (ja >= 0 && ja < H) {
                    best = std::min(best, dist[size_t(ja) * size_t(W) + size_t(i)] + 10);
                    if (i > 0) best = std::min(best, dist[size_t(ja) * size_t(W) + size_t(i - 1)] + 14);
                    if (i < W - 1) best = std::min(best, dist[size_t(ja) * size_t(W) + size_t(i + 1)] + 14);
                }
                dist[k] = best;
            }
    for (size_t k = 0; k < n; ++k) shore[k] = uint8_t(std::min(255, int((dist[k] >= INF ? 2550 : dist[k]) * dh.mx / 10.0)));
    f = std::fopen((pre + ".vbcov").c_str(), "wb");
    if (!f) return 1;
    std::fwrite(&ch, sizeof ch, 1, f);
    std::fwrite(cov.data(), 1, n, f);
    std::fwrite(shore.data(), 1, n, f);
    std::fclose(f);
    std::printf("wrote %s.vbcov\n", pre.c_str());
    return 0;
}
