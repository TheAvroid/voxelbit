// ---------------------------------------------------------------------------
// rockclip.cpp -- AN ISLAND'S OUTCROPS (user 2026-10-31: "the map needs to be turned into a circle. then make it into an
// island"): tools/island_coast.py makes the ground an island; this takes the outcrops off the sand bank and out of the sea
// -- every rock cell whose world point lies less than CLEAR metres in from the coast is zeroed, every tile clear of the
// coast copied byte for byte. The coast is island_coast.py's coast(), the same numbers.
//
//   rockclip IN.vboutcrops OUT.vboutcrops RADIUS NOISE CLEAR [THIN_M THIN_KEEP [CORNER]]
//
// ...AND THE BEACH'S THINNED (user 2026-10-31: "decrease the rocks in half on the beaches"): THIN_M m in from the coast,
// a rock cell stays only where patch() < THIN_KEEP -- organic patches ~20 m across, so whole rocks go, not every other cell
//
// Build: cl /O2 /std:c++20 /EHsc /DNOMINMAX /I ..\src rockclip.cpp ..\src\world\tilepack.cpp /link Cabinet.lib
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

static double R0 = 37000.0, NOISE = 900.0, CORNER = 0.0;   // CORNER > 0: a round-cornered square (tools/coastshape.py)
static double LOBE = 0.0;   // > 0: the ORGANIC shape -- its slow waves, bays and headland (coastshape.py lobes(), BAYS)
static bool RUGGED = false;   // ...and RAGGED, the north-west bay of islets, inlets, islets offshore (coastshape.py rugged())

// coastshape.py's RUGGED pieces -- the same numbers
static double rugAt(double wx, double wz) {
    return 1300.0 * (0.42 * std::sin(wx / 2900.0 + 0.6) * std::cos(wz / 3300.0 + 1.1) + 0.26 * std::sin((wx - wz) / 2100.0 + 2.4) +
                     0.18 * std::sin((wx + 0.7 * wz) / 1300.0 + 0.2) + 0.14 * std::sin(wx / 760.0 + 1.9) * std::cos(wz / 830.0 + 0.5));
}
static double rugged(double wx, double wz, double main) {
    constexpr double kSoft = 1800.0;
    static const double kBites[3][3] = {{-29500.0, -27500.0, 10500.0}, {22500.0, -32000.0, 3600.0}, {-35500.0, 6500.0, 2600.0}};
    static const double kIslets[8][3] = {{-28500.0, -28500.0, 2300.0}, {-23000.0, -31500.0, 1500.0}, {-32500.0, -22000.0, 1300.0},
                                         {-24500.0, -24500.0, 1000.0}, {11000.0, -37600.0, 1300.0}, {-9000.0, 37700.0, 1100.0},
                                         {-37700.0, 9000.0, 1000.0},   {2500.0, -38200.0, 700.0}};
    double d = main + rugAt(wx, wz);
    for (const auto &c : kBites) {
        const double th = std::atan2(wz - c[1], wx - c[0]);
        const double rim = c[2] + 0.06 * c[2] * std::sin(5 * th + 1.3) + 0.04 * c[2] * std::sin(9 * th + 0.4);
        const double b = std::hypot(wx - c[0], wz - c[1]) - rim;
        const double h = std::clamp(0.5 + 0.5 * (b - d) / kSoft, 0.0, 1.0);
        d = b * (1.0 - h) + d * h - kSoft * h * (1.0 - h);
    }
    for (const auto &c : kIslets) {
        const double th = std::atan2(wz - c[1], wx - c[0]);
        const double rim = c[2] * (1.0 + 0.18 * std::sin(2 * th + c[0] * 0.001) + 0.07 * std::sin(3 * th + c[1] * 0.001) +
                                   0.04 * std::sin(7 * th));
        d = std::max(d, rim - std::hypot(wx - c[0], wz - c[1]));
    }
    return d;
}

static double patch(double x, double z) {   // 0..1, patches ~20 m (incommensurate waves)
    const double n = 0.5 + 0.3 * std::sin(x / 23.0 + 0.7) * std::cos(z / 19.0 + 1.3) + 0.2 * std::sin((x + z) / 11.0 + 0.4);
    return std::clamp(n, 0.0, 1.0);
}

static double coast(double wx, double wz) {   // tools/coastshape.py's: metres in from the coast, negative at sea
    const double th = std::atan2(wz, wx);
    const double wander = NOISE * (0.55 * std::sin(3 * th + 0.7) + 0.3 * std::sin(5 * th + 2.1) + 0.15 * std::sin(11 * th + 4.0)) +
                          160.0 * std::sin(wx / 310.0 + 1.3) * std::cos(wz / 270.0 + 0.4);
    if (CORNER > 0.0) {   // (a square, its corners CORNER round -- user 2026-10-31: "make the edges curved")
        const double qx = std::fabs(wx) - (R0 - CORNER), qz = std::fabs(wz) - (R0 - CORNER);
        const double out = std::hypot(std::max(qx, 0.0), std::max(qz, 0.0)) + std::min(std::max(qx, qz), 0.0) - CORNER;
        double lobes = 0.0;
        if (LOBE > 0.0) {   // (the organic island -- user 2026-11-01: "more organic curves around the edges")
            lobes = LOBE * (0.42 * std::sin(2 * th + 0.3) + 0.33 * std::sin(3 * th + 1.7) + 0.22 * std::sin(4 * th + 0.9) +
                            0.14 * std::sin(6 * th + 2.6));
            static const double kBays[4][3] = {{-1.45, 2400.0, 0.17}, {3.02, 2000.0, 0.15}, {1.78, 1700.0, 0.13}, {-2.35, -1600.0, 0.20}};
            for (const auto &b : kBays) {
                const double d = std::remainder(th - b[0], 2.0 * 3.14159265358979323846);
                lobes -= b[1] * std::exp(-(d / b[2]) * (d / b[2]));
            }
        }
        return RUGGED ? rugged(wx, wz, -out + wander + lobes) : -out + wander + lobes;
    }
    return R0 + wander - std::hypot(wx, wz);
}

int main(int argc, char **argv) {
    if (argc < 6) {
        std::fprintf(stderr, "rockclip IN OUT RADIUS NOISE CLEAR\n");
        return 1;
    }
    R0 = std::atof(argv[3]), NOISE = std::atof(argv[4]);
    const double clear = std::atof(argv[5]);
    const double thinM = argc > 7 ? std::atof(argv[6]) : 0.0, thinKeep = argc > 7 ? std::atof(argv[7]) : 1.0;
    if (argc > 8) CORNER = std::atof(argv[8]);
    if (argc > 9) LOBE = std::atof(argv[9]);
    if (argc > 10) RUGGED = std::atoi(argv[10]) != 0;
    const double reach = std::max(clear, thinM);
    FILE *f = std::fopen(argv[1], "rb");
    if (!f) return 1;
    char mg[8];
    float hd[3];
    int32_t ti[3];
    if (std::fread(mg, 8, 1, f) != 1 || std::memcmp(mg, "VBROCKS2", 8) != 0 || std::fread(hd, 4, 3, f) != 3 ||
        std::fread(ti, 4, 3, f) != 3) {
        std::fprintf(stderr, "rockclip: not a VBROCKS2\n");
        return 1;
    }
    const float x0 = hd[0], z0 = hd[1], cell = hd[2];
    const int tc = ti[0], tx = ti[1], ty = ti[2];
    const size_t nt = size_t(tx) * ty;
    std::vector<int64_t> off(nt);
    std::vector<uint32_t> len(nt);
    if (std::fread(off.data(), 8, nt, f) != nt || std::fread(len.data(), 4, nt, f) != nt) return 1;
    FILE *o = std::fopen(argv[2], "wb");
    if (!o) return 1;
    std::vector<int64_t> noff(nt, 0);
    std::vector<uint32_t> nlen(nt, 0);
    std::fwrite(mg, 8, 1, o), std::fwrite(hd, 4, 3, o), std::fwrite(ti, 4, 3, o);
    std::fwrite(noff.data(), 8, nt, o), std::fwrite(nlen.data(), 4, nt, o);
    int64_t at = 32 + int64_t(nt) * 12;
    const double tileM = tc * double(cell);
    const int n = tc * tc;
    size_t copied = 0, clipped = 0, gone = 0;
    long long cells = 0;
    std::vector<uint8_t> bl, raw(size_t(n) * 3), packed;
    for (int b = 0; b < ty; ++b)
        for (int a = 0; a < tx; ++a) {
            const size_t k = size_t(b) * tx + a;
            if (off[k] == 0) continue;
            bl.resize(len[k]);
            if (_fseeki64(f, off[k], SEEK_SET) != 0 || std::fread(bl.data(), 1, bl.size(), f) != bl.size()) return 1;
            const double ax = x0 + a * tileM, az = z0 + b * tileM;
            // the tile's corners' and middle's distance in from the coast: well inside it, copied as it is
            double dmin = 1e30;
            for (int c = 0; c < 9; ++c) dmin = std::min(dmin, coast(ax + (c % 3) * 0.5 * tileM, az + (c / 3) * 0.5 * tileM));
            if (dmin > reach + tileM) {
                noff[k] = at, nlen[k] = uint32_t(bl.size());
                std::fwrite(bl.data(), 1, bl.size(), o);
                at += int64_t(bl.size());
                ++copied;
                continue;
            }
            if (!tpUnpack(bl.data(), bl.size(), raw.data(), raw.size())) return 1;
            uint16_t *cm = reinterpret_cast<uint16_t *>(raw.data());
            uint8_t *e = raw.data() + size_t(n) * 2;
            bool any = false;
            for (int j = 0; j < tc; ++j)
                for (int i = 0; i < tc; ++i) {
                    const size_t q = size_t(j) * tc + i;
                    if (!cm[q]) continue;
                    const double x = ax + (i + 0.5) * cell, z = az + (j + 0.5) * cell, d = coast(x, z);
                    if (d < clear || (d < thinM && patch(x, z) >= thinKeep)) cm[q] = 0, e[q] = 0, ++cells;
                    else any = true;
                }
            if (!any) {
                ++gone;
                continue;
            }
            if (!tpPack(raw.data(), raw.size(), &packed)) return 1;
            noff[k] = at, nlen[k] = uint32_t(packed.size());
            std::fwrite(packed.data(), 1, packed.size(), o);
            at += int64_t(packed.size());
            ++clipped;
        }
    _fseeki64(o, 32, SEEK_SET);
    std::fwrite(noff.data(), 8, nt, o), std::fwrite(nlen.data(), 4, nt, o);
    std::fclose(o);
    std::printf("rockclip: %zu tiles copied, %zu clipped at the coast, %zu gone into the sea; %lld rock cells taken off\n", copied,
                clipped, gone, cells);
    return 0;
}
