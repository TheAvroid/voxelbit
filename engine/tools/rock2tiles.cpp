// rock2tiles.cpp -- lpc2veg's / lpc2trees' .vbrock windows into ONE streamed rock file
// (.vbrocks) in the game's WORLD metres, read by the clipmap a tile at a time
// (world/rocktiles.h). The streaming test, 2026-10-09 (user: "ddo rocks too").
//
//   g++ -std=c++20 -O2 tools/rock2tiles.cpp -o tools/rock2tiles.exe
//   tools/rock2tiles.exe OUT.vbrocks DX DZ X0 Z0 SIZE CORE  W1.vbrock [W2.vbrock ...]
//
//   DX DZ   world = a window's engine metres + (DX, DZ)  (Tahoe in forest: 6000 0)
//   X0 Z0   the block's world NW corner, SIZE its side (metres): the raster
//   CORE    each window keeps only the cells within CORE/2 of its own middle --
//           the windows overlap, and a rock cut by a window's edge is read from
//           the window it lies inside
//
// THE EDGE FIELD is computed here, not in the game: each rock cell's distance to
// the nearest cell that is not rock (metres, out to 4 cells) -- the shoulders
// round off by it (the prototype's GroundTile, b2aeb410).
//
// ONE BAND OF TILES AT A TIME (Lake Tahoe, 2026-10-10): the whole raster in memory
// was SIZE/cell squared -- 19 GB for the 40 km block. Now a band of tc rows (plus
// the edge field's 4-row apron each side) is gathered from the windows' own files
// by seeking their rows, its tiles written, and the next band read: ~0.2 GB at
// 40 km. The output is byte for byte what the whole-raster version wrote.
//
// .vbrocks: "VBROCKS1", float x0, z0, cell, int32 tileCells, tilesX, tilesY,
//           int64 offset[tilesX * tilesY] (0: no rock in the tile), then each
//           stored tile: tileCells^2 uint16 cm above the ground, tileCells^2
//           uint8 edge (cm)
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <thread>
#include <vector>

namespace {
struct Win {
    std::string path;
    FILE *f = nullptr;
    float x0 = 0, z0 = 0, cell = 0;
    int w = 0, h = 0;
    double mx = 0, mz = 0;   // the window's middle (engine metres)
};
}  // namespace

int main(int argc, char **argv) {
    if (argc < 9) {
        std::fprintf(stderr, "usage: rock2tiles OUT.vbrocks DX DZ X0 Z0 SIZE CORE W1.vbrock [...]\n");
        return 2;
    }
    const std::string out = argv[1];
    const double dx = std::atof(argv[2]), dz = std::atof(argv[3]);
    const double X0 = std::atof(argv[4]), Z0 = std::atof(argv[5]), size = std::atof(argv[6]), core = std::atof(argv[7]);
    // (the windows' own cell -- 0.5 m, or a place's finer rock_cell: Sequoia's 0.25, 2026-10-29 -- all alike)
    double cell = 0.0;
    std::vector<Win> wins;
    for (int a = 8; a < argc; ++a) {
        Win w;
        w.path = argv[a];
        w.f = std::fopen(argv[a], "rb");
        char mg[8] = {};
        float hd[3] = {};
        int32_t wh[2] = {};
        if (!w.f || std::fread(mg, 8, 1, w.f) != 1 || std::memcmp(mg, "VBROCK1", 7) != 0 || std::fread(hd, 4, 3, w.f) != 3 ||
            std::fread(wh, 4, 2, w.f) != 2 || (cell > 0.0 && std::fabs(hd[2] - cell) > 1e-6)) {
            std::fprintf(stderr, "cannot read %s\n", argv[a]);
            return 1;
        }
        if (cell <= 0.0) cell = hd[2];
        w.x0 = hd[0], w.z0 = hd[1], w.cell = hd[2], w.w = wh[0], w.h = wh[1];
        w.mx = w.x0 + w.w * cell * 0.5, w.mz = w.z0 + w.h * cell * 0.5;
        wins.push_back(w);
    }
    const int N = int(std::lround(size / cell));
    const int tc = 256;
    const int tx = (N + tc - 1) / tc, ty = (N + tc - 1) / tc;
    constexpr int kApron = 4;
    // one band's rows [g0, g1) of the block raster, gathered from every window's cores
    std::vector<uint16_t> band;
    std::vector<size_t> kept(wins.size(), 0);
    std::vector<uint16_t> row;
    auto gather = [&](int g0, int g1) {
        band.assign(size_t(g1 - g0) * size_t(N), 0);
        for (size_t q = 0; q < wins.size(); ++q) {
            Win &w = wins[q];
            row.resize(size_t(w.w));
            for (int j = 0; j < w.h; ++j) {
                const double ez = w.z0 + (j + 0.5) * cell;
                if (std::fabs(ez - w.mz) >= core * 0.5) continue;
                const int gj = int(std::floor((ez + dz - Z0) / cell));
                if (gj < g0 || gj >= g1) continue;
                _fseeki64(w.f, 28 + (int64_t(j) * w.w) * 2, SEEK_SET);
                if (std::fread(row.data(), 2, row.size(), w.f) != row.size()) continue;
                for (int i = 0; i < w.w; ++i) {
                    if (!row[size_t(i)]) continue;
                    const double ex = w.x0 + (i + 0.5) * cell;
                    if (std::fabs(ex - w.mx) >= core * 0.5) continue;
                    const int gi = int(std::floor((ex + dx - X0) / cell));
                    if (gi < 0 || gi >= N) continue;
                    band[size_t(gj - g0) * N + gi] = row[size_t(i)];
                    ++kept[q];
                }
            }
        }
    };
    FILE *f = std::fopen(out.c_str(), "wb");
    if (!f) { std::fprintf(stderr, "cannot write %s\n", out.c_str()); return 1; }
    std::fwrite("VBROCKS1", 8, 1, f);
    const float hd[3] = {float(X0), float(Z0), float(cell)};
    const int32_t ti[3] = {tc, tx, ty};
    std::fwrite(hd, 4, 3, f);
    std::fwrite(ti, 4, 3, f);
    std::vector<int64_t> off(size_t(tx) * ty, 0);
    const long idxAt = std::ftell(f);
    std::fwrite(off.data(), 8, off.size(), f);
    size_t stored = 0, cells = 0;
    std::vector<uint16_t> tcm(size_t(tc) * tc);
    std::vector<uint8_t> ted(size_t(tc) * tc);
    std::vector<uint8_t> edge;
    for (int b = 0; b < ty; ++b) {
        const int r0 = b * tc, r1 = std::min(N, r0 + tc);       // the band's own rows
        const int g0 = std::max(0, r0 - kApron), g1 = std::min(N, r1 + kApron);   // ...and the apron the edge field reads
        gather(g0, g1);
        // THE EDGE FIELD for the band's own rows
        edge.assign(size_t(r1 - r0) * size_t(N), 0);
        {
            const int T = std::max(2u, std::thread::hardware_concurrency());
            std::vector<std::thread> ts;
            for (int t = 0; t < T; ++t)
                ts.emplace_back([&, t] {
                    for (int z = r0 + (r1 - r0) * t / T; z < r0 + (r1 - r0) * (t + 1) / T; ++z)
                        for (int x = 0; x < N; ++x) {
                            if (!band[size_t(z - g0) * N + x]) continue;
                            float best = 4.5f * float(cell);
                            for (int ddz = -4; ddz <= 4; ++ddz)
                                for (int ddx = -4; ddx <= 4; ++ddx) {
                                    const int nx = x + ddx, nz = z + ddz;
                                    const bool rock = nx >= 0 && nz >= 0 && nx < N && nz < N && nz >= g0 && nz < g1 &&
                                                      band[size_t(nz - g0) * N + nx];
                                    if (!rock) best = std::min(best, std::sqrt(float(ddx * ddx + ddz * ddz)) * float(cell));
                                }
                            const float e = best - 0.5f * float(cell);   // centre to the cell's own edge
                            edge[size_t(z - r0) * N + x] = uint8_t(std::clamp(std::lround(e * 100.0f), 0L, 255L));
                        }
                });
            for (auto &t : ts) t.join();
        }
        // THE BAND'S TILES
        for (int a = 0; a < tx; ++a) {
            bool any = false;
            std::fill(tcm.begin(), tcm.end(), uint16_t(0));
            std::fill(ted.begin(), ted.end(), uint8_t(0));
            for (int j = 0; j < tc; ++j)
                for (int i = 0; i < tc; ++i) {
                    const int gi = a * tc + i, gj = r0 + j;
                    if (gi >= N || gj >= r1) continue;
                    const uint16_t v = band[size_t(gj - g0) * N + gi];
                    if (!v) continue;
                    any = true;
                    ++cells;
                    tcm[size_t(j) * tc + i] = v;
                    ted[size_t(j) * tc + i] = edge[size_t(gj - r0) * N + gi];
                }
            if (!any) continue;
            off[size_t(b) * tx + a] = int64_t(_ftelli64(f));
            std::fwrite(tcm.data(), 2, tcm.size(), f);
            std::fwrite(ted.data(), 1, ted.size(), f);
            ++stored;
        }
    }
    _fseeki64(f, idxAt, SEEK_SET);
    std::fwrite(off.data(), 8, off.size(), f);
    std::fclose(f);
    for (size_t q = 0; q < wins.size(); ++q) {
        std::printf("  %s: %zu rock cells kept\n", wins[q].path.c_str(), kept[q] / 1);
        std::fclose(wins[q].f);
    }
    std::printf("wrote %s: %d x %d tiles of %d^2 at %.1f m, %zu stored, %zu rock cells (%.1f%%)\n", out.c_str(), tx, ty, tc,
                cell, stored, cells, 100.0 * double(cells) / (double(N) * N));
    return 0;
}
