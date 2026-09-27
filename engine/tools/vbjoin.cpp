// vbjoin.cpp -- two measured blocks, side by side, as one world.
//
//   g++ -std=c++20 -O2 tools/vbjoin.cpp -o tools/vbjoin.exe
//   tools/vbjoin.exe WEST_PREFIX EAST_PREFIX BLEND_M OUT_PREFIX
//
//   tools/vbjoin.exe assets/dem/bwca assets/dem/tahoe 1000 assets/dem/forest
//
// (user 2026-09-26: "can you use real birch forest terrain from the world?
//  much like the current pine forest is real terrain?" -> "Second real place
//  beside Tahoe" -> "make sure the real birch forest has alot of water pockets
//  as well".)
//
// WEST is placed to the west of EAST, the two grids joined at one column.
// Both must share the posting and the height (north-south extent).
//
// HEIGHTS. The two places are 2,000 m apart in altitude and nothing about
// that is to be kept -- only each one's own relief. So WEST is raised by one
// constant (EAST's west-edge mean minus WEST's east-edge mean), which keeps
// every lake of it flat, and then, within BLEND_M of the seam only, bent
// smoothly onto EAST's edge row by row (the per-row mismatch is smoothed along
// the seam first, so no row draws a ridge). Water inside that strip would be
// tilted by the bend, so it becomes meadow there.
//
// COVER. One ten-colour ground ramp for the world: EAST's (it is the larger
// share of bare ground, granite), with WEST's colour indices remapped to the
// nearest entry of it. The shore plane is carried over as-is.
//
// Writes OUT.vbdem and OUT.vbcov, and prints the seam's world x (the engine's
// world is centred on the joined grid) for the birch-region option.
#include <algorithm>
#include <array>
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

struct Block {
    DemHd dh{};
    CovHd ch{};
    std::vector<float> h;
    std::vector<uint8_t> cov, shore;
};

static bool load(const std::string &p, Block *b) {
    FILE *f = std::fopen((p + ".vbdem").c_str(), "rb");
    if (!f) return false;
    if (std::fread(&b->dh, sizeof b->dh, 1, f) != 1) { std::fclose(f); return false; }
    const size_t n = size_t(b->dh.w) * size_t(b->dh.h);
    b->h.resize(n);
    const size_t got = std::fread(b->h.data(), 4, n, f);
    std::fclose(f);
    if (got != n) return false;
    f = std::fopen((p + ".vbcov").c_str(), "rb");
    if (!f) return false;
    if (std::fread(&b->ch, sizeof b->ch, 1, f) != 1) { std::fclose(f); return false; }
    b->cov.resize(n);
    b->shore.resize(n);
    const size_t g1 = std::fread(b->cov.data(), 1, n, f), g2 = std::fread(b->shore.data(), 1, n, f);
    std::fclose(f);
    return g1 == n && g2 == n && b->ch.w == b->dh.w && b->ch.h == b->dh.h;
}

int main(int argc, char **argv) {
    if (argc < 5) {
        std::fprintf(stderr, "usage: vbjoin WEST_PREFIX EAST_PREFIX BLEND_M OUT_PREFIX\n");
        return 2;
    }
    Block Wb, Eb;
    if (!load(argv[1], &Wb) || !load(argv[2], &Eb)) { std::fprintf(stderr, "vbjoin: cannot read the inputs\n"); return 1; }
    if (Wb.dh.h != Eb.dh.h || std::fabs(Wb.dh.mx - Eb.dh.mx) > 1e-6) {
        std::fprintf(stderr, "vbjoin: blocks differ in height (%d vs %d rows) or posting\n", Wb.dh.h, Eb.dh.h);
        return 1;
    }
    const int H = Eb.dh.h, WW = Wb.dh.w, WE = Eb.dh.w, W = WW + WE;
    const double post = Eb.dh.mx;
    const int blend = int(std::atof(argv[3]) / post);
    enum : uint8_t { Forest = 1, Meadow = 2, Rock = 3, Snow = 4, Water = 5 };

    // -- THE CONSTANT: EAST's west-edge mean minus WEST's east-edge mean,
    // over a 30-column strip each side, land only.
    auto edgeMean = [&](const Block &b, int i0, int i1) {
        double s = 0; long n = 0;
        for (int j = 0; j < H; j += 3)
            for (int i = i0; i < i1; ++i) {
                const size_t k = size_t(j) * size_t(b.dh.w) + size_t(i);
                if ((b.cov[k] >> 4) == Water) continue;
                s += b.h[k]; ++n;
            }
        return n ? s / double(n) : 0.0;
    };
    const double eEdge = edgeMean(Eb, 0, 30), wEdge = edgeMean(Wb, WW - 30, WW);
    const float offset = float(eEdge - wEdge);
    std::printf("west edge mean %.1f m, east edge mean %.1f m -> west raised by %.1f m\n", wEdge, eEdge, offset);

    // -- THE PER-ROW MISMATCH at the seam, EXACT: the east block's first
    // column minus the (raised) west block's last. It used to be averaged
    // over 8 columns and then smoothed along the seam (~150 m box, twice) to
    // keep it from drawing ridges -- which it could not have done: both edge
    // profiles are continuous real ground, so their difference is continuous
    // too. The smoothing only left each row's local disagreement behind as a
    // cliff ON the seam (user 2026-09-26, at -493 640 367: "the terrain has a
    // wall here" -- 52 m). Exact, the west side meets the east to the
    // centimetre and the bend over BLEND_M does all the work.
    std::vector<float> mis(static_cast<size_t>(H));
    for (int j = 0; j < H; ++j)
        mis[size_t(j)] = Eb.h[size_t(j) * size_t(WE)] - (Wb.h[size_t(j) * size_t(WW) + size_t(WW - 1)] + offset);
    float misMax = 0;
    for (float m : mis) misMax = std::max(misMax, std::fabs(m));
    std::printf("seam mismatch after the constant: up to %.0f m, bent away over %d m\n", misMax, int(blend * post));

    // -- THE RAMP: EAST's, WEST's indices remapped to its nearest entry.
    uint8_t remap[16];
    for (int c = 0; c < 16; ++c) {
        if (c >= 10) { remap[c] = uint8_t(c); continue; }
        int best = 0, bd = 1 << 30;
        for (int e = 0; e < 10; ++e) {
            int d = 0;
            for (int q = 0; q < 3; ++q) {
                const int dv = int(Wb.ch.ramp[c * 3 + q]) - int(Eb.ch.ramp[e * 3 + q]);
                d += dv * dv;
            }
            if (d < bd) { bd = d; best = e; }
        }
        remap[c] = uint8_t(best);
    }

    // -- JOIN.
    const size_t N = size_t(W) * size_t(H);
    std::vector<float> h(N);
    std::vector<uint8_t> cov(N), shore(N);
    long dried = 0;
    float lo = 1e30f, hi = -1e30f;
    for (int j = 0; j < H; ++j) {
        for (int i = 0; i < WW; ++i) {
            const size_t s = size_t(j) * size_t(WW) + size_t(i), d = size_t(j) * size_t(W) + size_t(i);
            const int fromSeam = WW - 1 - i;
            float t = fromSeam < blend ? 1.0f - float(fromSeam) / float(blend) : 0.0f;
            t = t * t * (3.0f - 2.0f * t);
            h[d] = Wb.h[s] + offset + mis[size_t(j)] * t;
            uint8_t c = Wb.cov[s];
            uint8_t cls = uint8_t(c >> 4), idx = remap[c & 0x0F];
            uint8_t sh = Wb.shore[s];
            if (cls == Water && t > 0.0f) { cls = Meadow; sh = 0; ++dried; }
            cov[d] = uint8_t((cls << 4) | idx);
            shore[d] = sh;
        }
        for (int i = 0; i < WE; ++i) {
            const size_t s = size_t(j) * size_t(WE) + size_t(i), d = size_t(j) * size_t(W) + size_t(WW + i);
            h[d] = Eb.h[s];
            cov[d] = Eb.cov[s];
            shore[d] = Eb.shore[s];
        }
    }
    for (float v : h) { lo = std::min(lo, v); hi = std::max(hi, v); }
    std::printf("joined %d x %d at %.2f m: %.0f .. %.0f m; %ld water cells in the blend strip made meadow\n", W, H, post,
                lo, hi, dried);

    DemHd dh = Eb.dh;
    dh.w = W; dh.minM = lo; dh.maxM = hi;
    dh.olon = Wb.dh.olon;   // nominal only -- the grid is two places
    CovHd ch = Eb.ch;
    ch.w = W; ch.olon = Wb.ch.olon;
    const std::string out = argv[4];
    FILE *f = std::fopen((out + ".vbdem").c_str(), "wb");
    if (!f) return 1;
    std::fwrite(&dh, sizeof dh, 1, f);
    std::fwrite(h.data(), 4, N, f);
    std::fclose(f);
    f = std::fopen((out + ".vbcov").c_str(), "wb");
    if (!f) return 1;
    std::fwrite(&ch, sizeof ch, 1, f);
    std::fwrite(cov.data(), 1, N, f);
    std::fwrite(shore.data(), 1, N, f);
    std::fclose(f);
    // World x is centred on the joined grid: the seam sits at -W/2 + WW.
    std::printf("seam at world x %.1f (west block is x < this); east block's old x maps to old + %.1f\n",
                (double(WW) - double(W) * 0.5) * post, double(WW) * 0.5 * post);
    std::printf("wrote %s.vbdem / .vbcov\n", out.c_str());
    return 0;
}
