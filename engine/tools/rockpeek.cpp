// ---------------------------------------------------------------------------
// rockpeek.cpp -- A LOOK AT THE OUTCROPS round one spot (2026-11-27, the user's Ross Lake screenshot: pale straight lines and
// right angles on the water -- drift logs the lidar read as rock?). Reads only the tiles over the square, writes its cells'
// height over the ground as a grey PGM (0 = none, white = 2 m or more) and prints what it found.
//
//   rockpeek IN.vboutcrops X Z HALF OUT.pgm        (world metres; VBROCKS2 or VBROCKS3)
//
// Build: cl /O2 /std:c++20 /EHsc /DNOMINMAX /I ..\src rockpeek.cpp ..\src\world\tilepack.cpp /link Cabinet.lib
// ---------------------------------------------------------------------------
#include "world/tilepack.h"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <vector>

using namespace v2;

int main(int argc, char **argv) {
    if (argc < 6) {
        std::fprintf(stderr, "rockpeek IN X Z HALF OUT.pgm\n");
        return 1;
    }
    const double cx = std::atof(argv[2]), cz = std::atof(argv[3]), half = std::atof(argv[4]);
    FILE *f = std::fopen(argv[1], "rb");
    if (!f) return 1;
    char mg[8];
    float hd[3];
    int32_t ti[3];
    if (std::fread(mg, 8, 1, f) != 1 || std::fread(hd, 4, 3, f) != 3 || std::fread(ti, 4, 3, f) != 3) return 1;
    const int codec = std::memcmp(mg, "VBROCKS3", 8) == 0 ? kTpLzms : kTpXpress;
    const int tc = ti[0], tx = ti[1], ty = ti[2];
    const size_t nt = size_t(tx) * ty;
    std::vector<int64_t> off(nt);
    std::vector<uint32_t> len(nt);
    if (std::fread(off.data(), 8, nt, f) != nt || std::fread(len.data(), 4, nt, f) != nt) return 1;
    const double cell = hd[2];
    const int N = int(std::ceil(2.0 * half / cell));
    const double x0 = cx - half, z0 = cz - half;
    std::vector<uint16_t> img(size_t(N) * N, 0);
    const int n = tc * tc;
    std::vector<uint8_t> bl, raw(size_t(n) * 3);
    const int ta = std::max(0, int((x0 - hd[0]) / cell) / tc), tb = std::min(tx - 1, int((x0 + 2 * half - hd[0]) / cell) / tc);
    const int za = std::max(0, int((z0 - hd[1]) / cell) / tc), zb = std::min(ty - 1, int((z0 + 2 * half - hd[1]) / cell) / tc);
    long long cells = 0, tall = 0;
    for (int b = za; b <= zb; ++b)
        for (int a = ta; a <= tb; ++a) {
            const size_t k = size_t(b) * tx + a;
            if (off[k] == 0) continue;
            bl.resize(len[k]);
            if (_fseeki64(f, off[k], SEEK_SET) != 0 || std::fread(bl.data(), 1, bl.size(), f) != bl.size() ||
                !tpUnpack(bl.data(), bl.size(), raw.data(), raw.size(), codec))
                return 1;
            const uint16_t *cm = reinterpret_cast<const uint16_t *>(raw.data());
            for (int j = 0; j < tc; ++j)
                for (int i = 0; i < tc; ++i) {
                    const double wx = hd[0] + (double(a) * tc + i + 0.5) * cell, wz = hd[1] + (double(b) * tc + j + 0.5) * cell;
                    const int px = int((wx - x0) / cell), pz = int((wz - z0) / cell);
                    if (px < 0 || pz < 0 || px >= N || pz >= N) continue;
                    const uint16_t v = cm[size_t(j) * tc + i];
                    img[size_t(pz) * N + px] = v;
                    cells += v > 0, tall += v >= 100;
                }
        }
    FILE *o = std::fopen(argv[5], "wb");
    if (!o) return 1;
    std::fprintf(o, "P5\n%d %d\n255\n", N, N);
    for (uint16_t v : img) std::fputc(v == 0 ? 0 : std::min(255, 60 + v * 195 / 200), o);
    std::fclose(o);
    std::printf("rockpeek: %d x %d cells of %.2f m round %.0f, %.0f: %lld with rock, %lld of them 1 m or more\n", N, N, cell, cx,
                cz, cells, tall);
    return 0;
}
