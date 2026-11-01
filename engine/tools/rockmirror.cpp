// ---------------------------------------------------------------------------
// rockmirror.cpp -- THE EAST'S ROCKS FROM THE WEST (user 2026-10-31: "on the east. make it have mountains like the rest of
// the pine forest. not flat like it currently is"): tools/tahoe_east_mirror.py lays the west's real ground over the east,
// turned a half turn round the map's middle (world x, z -> -x, -z); this does the same to the outcrops. Every rock cell
// whose world point P has noise(P) < weight(P) takes the cell at -P (the weight grid the .py wrote: 0 outside the east,
// 1 well inside it); every other cell is its own. Tiles where the weight is 0 throughout are copied byte for byte.
//
//   rockmirror IN.vboutcrops WEIGHT.vbwgt OUT.vboutcrops
//
// Build: cl /O2 /std:c++20 /EHsc /DNOMINMAX /I ..\src rockmirror.cpp ..\src\world\tilepack.cpp /link Cabinet.lib
// ---------------------------------------------------------------------------
#include "world/tilepack.h"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <unordered_map>
#include <vector>

using namespace v2;

namespace {
int gw = 0, gh = 0;
float gx0 = 0, gz0 = 0, gcell = 1;
std::vector<float> wgt;

double weight(double x, double z) {   // bilinear over the grid's cell middles (scipy map_coordinates order 1)
    const double fx = (x - gx0) / gcell - 0.5, fz = (z - gz0) / gcell - 0.5;
    const int i = int(std::floor(fx)), j = int(std::floor(fz));
    const double tx = fx - i, tz = fz - j;
    auto at = [](int a, int b) -> double { return a < 0 || b < 0 || a >= gw || b >= gh ? 0.0 : wgt[size_t(b) * gw + a]; };
    return (at(i, j) * (1 - tx) + at(i + 1, j) * tx) * (1 - tz) + (at(i, j + 1) * (1 - tx) + at(i + 1, j + 1) * tx) * tz;
}

double noise(double x, double z) {   // tahoe_east_mirror.py's
    const double n = 0.5 + 0.25 * std::sin(x / 83.0 + 1.1) * std::cos(z / 71.0 + 0.3) + 0.15 * std::sin((x - z) / 37.0 + 2.0) +
                     0.1 * std::sin(x / 13.1) * std::sin(z / 11.7);
    return std::clamp(n, 0.0, 1.0);
}
}  // namespace

int main(int argc, char **argv) {
    if (argc < 4) {
        std::fprintf(stderr, "rockmirror IN WEIGHT OUT\n");
        return 1;
    }
    FILE *wf = std::fopen(argv[2], "rb");
    char wm[8];
    if (!wf || std::fread(wm, 8, 1, wf) != 1 || std::memcmp(wm, "VBWGT1\0\0", 8) != 0 || std::fread(&gw, 4, 1, wf) != 1 ||
        std::fread(&gh, 4, 1, wf) != 1 || std::fread(&gx0, 4, 1, wf) != 1 || std::fread(&gz0, 4, 1, wf) != 1 ||
        std::fread(&gcell, 4, 1, wf) != 1) {
        std::fprintf(stderr, "rockmirror: bad weight file\n");
        return 1;
    }
    wgt.resize(size_t(gw) * gh);
    if (std::fread(wgt.data(), 4, wgt.size(), wf) != wgt.size()) return 1;
    std::fclose(wf);

    FILE *f = std::fopen(argv[1], "rb");
    if (!f) return 1;
    char mg[8];
    float hd[3];
    int32_t ti[3];
    if (std::fread(mg, 8, 1, f) != 1 || std::memcmp(mg, "VBROCKS2", 8) != 0 || std::fread(hd, 4, 3, f) != 3 ||
        std::fread(ti, 4, 3, f) != 3) {
        std::fprintf(stderr, "rockmirror: not a VBROCKS2\n");
        return 1;
    }
    const double x0 = hd[0], z0 = hd[1], cell = hd[2];
    const int tc = ti[0], tx = ti[1], ty = ti[2];
    const size_t nt = size_t(tx) * ty;
    std::vector<int64_t> off(nt);
    std::vector<uint32_t> len(nt);
    if (std::fread(off.data(), 8, nt, f) != nt || std::fread(len.data(), 4, nt, f) != nt) return 1;
    const int n = tc * tc;
    const double tileM = tc * cell;

    // the source's tiles unpacked on demand (the reflected cells come from at most 4 of them a tile)
    std::unordered_map<size_t, std::vector<uint8_t>> cache;
    std::vector<uint8_t> bl, empty(size_t(n) * 3, 0);
    auto tile = [&](int a, int b) -> const std::vector<uint8_t> & {
        if (a < 0 || b < 0 || a >= tx || b >= ty) return empty;
        const size_t k = size_t(b) * tx + a;
        if (off[k] == 0) return empty;
        auto it = cache.find(k);
        if (it != cache.end()) return it->second;
        if (cache.size() > 4000) cache.clear();
        bl.resize(len[k]);
        std::vector<uint8_t> raw(size_t(n) * 3);
        if (_fseeki64(f, off[k], SEEK_SET) != 0 || std::fread(bl.data(), 1, bl.size(), f) != bl.size() ||
            !tpUnpack(bl.data(), bl.size(), raw.data(), raw.size())) {
            std::fprintf(stderr, "rockmirror: tile %d %d unreadable\n", a, b);
            std::exit(1);
        }
        return cache.emplace(k, std::move(raw)).first->second;
    };

    FILE *o = std::fopen(argv[3], "wb");
    if (!o) return 1;
    std::vector<int64_t> noff(nt, 0);
    std::vector<uint32_t> nlen(nt, 0);
    std::fwrite(mg, 8, 1, o), std::fwrite(hd, 4, 3, o), std::fwrite(ti, 4, 3, o);
    std::fwrite(noff.data(), 8, nt, o), std::fwrite(nlen.data(), 4, nt, o);
    int64_t at = 32 + int64_t(nt) * 12;
    size_t copied = 0, mixed = 0;
    long long taken = 0;
    std::vector<uint8_t> raw(size_t(n) * 3), packed;
    for (int b = 0; b < ty; ++b) {
        for (int a = 0; a < tx; ++a) {
            const size_t k = size_t(b) * tx + a;
            const double ax = x0 + a * tileM, az = z0 + b * tileM;
            double wmax = 0.0;   // (the weight grid's cells are 30 m: 5 x 5 samples over a 128 m tile catch any)
            for (int s = 0; s < 25 && wmax <= 0.0; ++s) wmax = std::max(wmax, weight(ax + (s % 5) * 0.25 * tileM, az + (s / 5) * 0.25 * tileM));
            if (wmax <= 0.0) {
                if (off[k] == 0) continue;
                bl.resize(len[k]);
                if (_fseeki64(f, off[k], SEEK_SET) != 0 || std::fread(bl.data(), 1, bl.size(), f) != bl.size()) return 1;
                noff[k] = at, nlen[k] = uint32_t(bl.size());
                std::fwrite(bl.data(), 1, bl.size(), o);
                at += int64_t(bl.size());
                ++copied;
                continue;
            }
            {
                const std::vector<uint8_t> &own = tile(a, b);
                std::memcpy(raw.data(), own.data(), raw.size());
            }
            uint16_t *cm = reinterpret_cast<uint16_t *>(raw.data());
            uint8_t *e = raw.data() + size_t(n) * 2;
            bool any = false;
            for (int j = 0; j < tc; ++j)
                for (int i = 0; i < tc; ++i) {
                    const size_t q = size_t(j) * tc + i;
                    const double x = ax + (i + 0.5) * cell, z = az + (j + 0.5) * cell;
                    if (noise(x, z) < weight(x, z)) {
                        // the cell at -x, -z
                        const int64_t gi = int64_t(std::floor((-x - x0) / cell)), gj = int64_t(std::floor((-z - z0) / cell));
                        const std::vector<uint8_t> &src = tile(int(gi / tc), int(gj / tc));
                        const size_t sq = size_t(gj % tc) * tc + size_t(gi % tc);
                        cm[q] = gi < 0 || gj < 0 ? 0 : reinterpret_cast<const uint16_t *>(src.data())[sq];
                        e[q] = gi < 0 || gj < 0 ? 0 : src[size_t(n) * 2 + sq];
                        ++taken;
                    }
                    if (cm[q]) any = true;
                }
            if (!any) continue;
            if (!tpPack(raw.data(), raw.size(), &packed)) return 1;
            noff[k] = at, nlen[k] = uint32_t(packed.size());
            std::fwrite(packed.data(), 1, packed.size(), o);
            at += int64_t(packed.size());
            ++mixed;
        }
        if (b % 100 == 0) std::printf("rockmirror: tile row %d of %d\n", b, ty), std::fflush(stdout);
    }
    _fseeki64(o, 32, SEEK_SET);
    std::fwrite(noff.data(), 8, nt, o), std::fwrite(nlen.data(), 4, nt, o);
    std::fclose(o);
    std::printf("rockmirror: %zu tiles copied, %zu laid from the half turn (%lld cells taken)\n", copied, mixed, taken);
    return 0;
}
