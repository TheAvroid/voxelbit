// rocky2vb.cpp -- any place on Earth, through Rocky, into the engine's
// .vbdem / .vbcov.
//
//   rocky2vb MAP.json LAT LON SIZE_M STEP_M OUT_PREFIX
//
//   rocky2vb data/earth.map.json 46.5770 7.9090 4000 0.5 assets/dem/rocky
//
// A SIZE_M x SIZE_M square centred on (LAT, LON), SIZE_M/STEP_M samples a
// side, on the local transverse Mercator rockybridge lays out (x east, z
// south, true metres). Heights come from the map's elevation layers, top one
// first; colours from its imagery; the cover is classified from the colour
// and the slope -- no lidar here, so a wood is "dark and green".
//
// The .vbdem header's lon/lat origin and steps are the north-west corner and
// a linearised degree step, kept only so anything asking for a latitude gets
// a sane one; everything the engine does with the grid is in metres.
#include "rockybridge.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <vector>

int main(int argc, char **argv) {
    if (argc < 7) {
        std::fprintf(stderr, "usage: rocky2vb MAP.json LAT LON SIZE_M STEP_M OUT_PREFIX\n");
        return 2;
    }
    const double lat0 = std::atof(argv[2]), lon0 = std::atof(argv[3]);
    // SIZE_M is "6000" for a square or "5000x6000" for east-west x north-south.
    double size = std::atof(argv[4]), sizeZ = size;
    if (const char *xpos = std::strchr(argv[4], 'x')) sizeZ = std::atof(xpos + 1);
    const double step = std::atof(argv[5]);
    const std::string out = argv[6];
    const int W = int(std::lround(size / step)), H = int(std::lround(sizeZ / step));
    const size_t n = size_t(W) * size_t(H);
    if (W < 2 || n > 600000000ull) { std::fprintf(stderr, "grid %dx%d out of range\n", W, H); return 2; }

    char err[512] = {0};
    rb_map *m = rb_open(argv[1], err, sizeof err);
    if (!m) { std::fprintf(stderr, "rocky2vb: %s\n", err); return 1; }
    int ne = 0, ni = 0;
    rb_layers(m, &ne, &ni);
    std::printf("map      %s: %d elevation, %d imagery layer(s)\n", argv[1], ne, ni);
    for (int i = 0; i < ne; ++i) std::printf("  elevation %d (top first): %s\n", i, rb_layer_name(m, 0, i));
    for (int i = 0; i < ni; ++i) std::printf("  imagery   %d (top first): %s\n", i, rb_layer_name(m, 1, i));
    std::printf("block    %.0f x %.0f m at %.6f, %.6f, %d x %d at %.2f m\n", size, sizeZ, lat0, lon0, W, H, step);

    // Sample centres: the square spans [-size/2, size/2] on both axes.
    const double x0 = -size * 0.5 + step * 0.5, z0 = -sizeZ * 0.5 + step * 0.5;
    std::vector<float> dem(n);
    const int64_t gotH = rb_heights(m, lat0, lon0, x0, z0, W, H, step, dem.data());
    std::vector<uint8_t> rgb(n * 3);
    const int64_t gotC = ni ? rb_colours(m, lat0, lon0, x0, z0, W, H, step, rgb.data()) : 0;
    std::printf("sampled  heights %.1f%%, colours %.1f%%\n", 100.0 * gotH / double(n), 100.0 * gotC / double(n));
    if (gotH == 0) { std::fprintf(stderr, "rocky2vb: no heights at all\n"); rb_close(m); return 1; }

    float lo = 1e9f, hi = -1e9f;
    for (float v : dem) if (!std::isnan(v)) { lo = std::min(lo, v); hi = std::max(hi, v); }
    for (size_t k = 0; k < n; ++k)   // holes hold the neighbour to the left/above
        if (std::isnan(dem[k])) dem[k] = (k % size_t(W)) ? dem[k - 1] : (k >= size_t(W) ? dem[k - size_t(W)] : lo);
    std::printf("ground   %.1f .. %.1f m\n", lo, hi);

    // -- CLASSES ------------------------------------------------------------
    enum : uint8_t { Unknown = 0, Forest = 1, Meadow = 2, Rock = 3, Snow = 4, Water = 5 };
    std::vector<uint8_t> cls(n, Meadow);
    long cnt[6] = {0};
    // RB_FOREST=smooth: judge the wood on a crown-sized blur (~9 m) and
    // against this block's OWN brightness -- forest is green-leaning ground
    // darker than the open ground's median. The per-pixel rule below
    // (green and darker than 95) was tuned on Sierra conifer shade and called
    // Minnesota's sunlit broadleaf canopy "meadow" with forest speckle.
    const bool smoothForest = [] { const char *e = std::getenv("RB_FOREST"); return e && std::string(e) == "smooth"; }();
    // RB_DESERT=1 (2026-09-28, the Sonoran block): no snow -- pale desert
    // pavement passes the snow test -- and water only where the photograph
    // is blue as well as dark; and the ground ramp is sampled from ALL bare
    // ground, not only rock and snow, because in a desert the open floor IS
    // the ground colour.
    const bool desert = [] { const char *e = std::getenv("RB_DESERT"); return e && e[0] == '1'; }();
    std::vector<float> sr, sgc, sb;
    float lumThr = 0.0f;
    if (smoothForest && gotC) {
        auto blur = [&](int ch) {
            std::vector<double> S(size_t(W + 1) * size_t(H + 1), 0.0);
            for (int j = 0; j < H; ++j) {
                double row = 0;
                for (int i = 0; i < W; ++i) {
                    row += rgb[(size_t(j) * size_t(W) + size_t(i)) * 3 + size_t(ch)];
                    S[size_t(j + 1) * size_t(W + 1) + size_t(i + 1)] = S[size_t(j) * size_t(W + 1) + size_t(i + 1)] + row;
                }
            }
            const int rr = std::max(1, int(std::lround(4.5 / step)));
            std::vector<float> o(n);
            for (int j = 0; j < H; ++j)
                for (int i = 0; i < W; ++i) {
                    const int a0 = std::max(0, i - rr), a1 = std::min(W, i + rr + 1), b0 = std::max(0, j - rr), b1 = std::min(H, j + rr + 1);
                    const double s = S[size_t(b1) * size_t(W + 1) + size_t(a1)] - S[size_t(b0) * size_t(W + 1) + size_t(a1)] -
                                     S[size_t(b1) * size_t(W + 1) + size_t(a0)] + S[size_t(b0) * size_t(W + 1) + size_t(a0)];
                    o[size_t(j) * size_t(W) + size_t(i)] = float(s / double((a1 - a0) * (b1 - b0)));
                }
            return o;
        };
        sr = blur(0); sgc = blur(1); sb = blur(2);
        std::vector<float> lum;
        for (size_t k = 0; k < n; k += 7) lum.push_back(0.3f * sr[k] + 0.55f * sgc[k] + 0.15f * sb[k]);
        std::nth_element(lum.begin(), lum.begin() + std::ptrdiff_t(lum.size() * 8 / 10), lum.end());
        lumThr = lum[lum.size() * 8 / 10];   // the brightest fifth is open ground
    }
    for (int j = 0; j < H; ++j)
        for (int i = 0; i < W; ++i) {
            const size_t k = size_t(j) * size_t(W) + size_t(i);
            const int r = rgb[k * 3], g = rgb[k * 3 + 1], b = rgb[k * 3 + 2];
            const int mx = std::max(r, std::max(g, b)), mn = std::min(r, std::min(g, b));
            const float dx = (i + 1 < W ? dem[k + 1] : dem[k]) - (i > 0 ? dem[k - 1] : dem[k]);
            const float dz = (j + 1 < H ? dem[k + size_t(W)] : dem[k]) - (j > 0 ? dem[k - size_t(W)] : dem[k]);
            const float grade = std::sqrt(dx * dx + dz * dz) / float(2.0 * step);
            const bool green = g > r + 3 && g >= b;
            // WATER IS FLAT TO THE CENTIMETRE. Lidar DEMs are hydro-flattened
            // (USGS 3DEP levels every lake to one surface), and no meadow is
            // that flat over 2.5 m of ground -- so a dead-flat 5x5 patch that
            // the photograph also sees dark is a lake, whatever its colour
            // (Sierra tarns photograph black, green and blue).
            bool flat = i >= 2 && j >= 2 && i < W - 2 && j < H - 2;
            for (int b2 = -2; b2 <= 2 && flat; ++b2)
                for (int a2 = -2; a2 <= 2 && flat; ++a2)
                    flat = std::fabs(dem[size_t(j + b2) * size_t(W) + size_t(i + a2)] - dem[k]) < 0.02f;
            uint8_t c = Meadow;
            if (!gotC) c = flat ? Water : grade > 1.19f ? Rock : Meadow;
            else if (!desert && flat && mx < 110) c = Water;
            else if (b > r + 12 && b >= g && mx < 150 && grade < 0.02f) c = Water;
            else if (!desert && mn > 185 && mx - mn < 30) c = Snow;
            else if (!smoothForest && green && mx < 95) c = Forest;
            else if (smoothForest && sgc[k] + 1.0f >= sr[k] &&
                     0.3f * sr[k] + 0.55f * sgc[k] + 0.15f * sb[k] < lumThr) c = Forest;
            else if (grade > 1.19f) c = Rock;
            else if (mx - mn < 22 && !green && mx > 70) c = Rock;
            cls[k] = c;
            ++cnt[c];
        }
    std::printf("cover    forest %.1f%%  meadow %.1f%%  rock %.1f%%  snow %.1f%%  water %.2f%%\n",
                100.0 * cnt[Forest] / double(n), 100.0 * cnt[Meadow] / double(n), 100.0 * cnt[Rock] / double(n),
                100.0 * cnt[Snow] / double(n), 100.0 * cnt[Water] / double(n));

    // -- RAMP: ten k-means colours of the bare ground ------------------------
    constexpr int K = 10;
    std::vector<std::array<float, 3>> samp;
    for (size_t k = 0; k < n; k += 13)
        if (cls[k] == Rock || cls[k] == Snow || (desert && cls[k] == Meadow)) samp.push_back({float(rgb[k * 3]), float(rgb[k * 3 + 1]), float(rgb[k * 3 + 2])});
    while (samp.size() < size_t(K)) samp.push_back({128, 128, 128});
    std::sort(samp.begin(), samp.end(), [](const auto &a, const auto &b) { return a[0] + a[1] + a[2] < b[0] + b[1] + b[2]; });
    float cen[K][3];
    for (int c = 0; c < K; ++c) {
        const auto &s = samp[std::min(samp.size() - 1, (size_t(c) * 2 + 1) * samp.size() / (2 * K))];
        for (int q = 0; q < 3; ++q) cen[c][q] = s[size_t(q)];
    }
    std::vector<long> members(K, 0);
    for (int it = 0; it < 12; ++it) {
        double acc[K][3] = {};
        std::fill(members.begin(), members.end(), 0);
        for (const auto &s : samp) {
            int best = 0;
            float bd = 1e30f;
            for (int c = 0; c < K; ++c) {
                const float d = (s[0] - cen[c][0]) * (s[0] - cen[c][0]) + (s[1] - cen[c][1]) * (s[1] - cen[c][1]) +
                                (s[2] - cen[c][2]) * (s[2] - cen[c][2]);
                if (d < bd) { bd = d; best = c; }
            }
            for (int q = 0; q < 3; ++q) acc[best][q] += s[size_t(q)];
            ++members[size_t(best)];
        }
        for (int c = 0; c < K; ++c)
            if (members[size_t(c)])
                for (int q = 0; q < 3; ++q) cen[c][q] = float(acc[c][q] / double(members[size_t(c)]));
    }
    int order[K];
    for (int c = 0; c < K; ++c) order[c] = c;
    std::sort(order, order + K, [&](int a, int b) { return members[size_t(a)] > members[size_t(b)]; });
    uint8_t ramp[K * 3];
    std::printf("ramp    ");
    for (int c = 0; c < K; ++c) {
        for (int q = 0; q < 3; ++q) ramp[c * 3 + q] = uint8_t(std::lround(cen[order[c]][q]));
        std::printf(" #%02x%02x%02x", ramp[c * 3], ramp[c * 3 + 1], ramp[c * 3 + 2]);
    }
    std::printf("\n");
    std::vector<uint8_t> cov(n);
    for (size_t k = 0; k < n; ++k) {
        int best = 0, bd = 1 << 30;
        for (int c = 0; c < K; ++c) {
            const int dr = rgb[k * 3] - ramp[c * 3], dg = rgb[k * 3 + 1] - ramp[c * 3 + 1], db = rgb[k * 3 + 2] - ramp[c * 3 + 2];
            const int d = dr * dr + dg * dg + db * db;
            if (d < bd) { bd = d; best = c; }
        }
        cov[k] = uint8_t((cls[k] << 4) | best);
    }

    // -- DISTANCE TO SHORE (tools/naip2cov.py's chamfer) --------------------
    std::vector<int> dist(n);
    const int INF = 1 << 30;
    for (size_t k = 0; k < n; ++k) dist[k] = (cls[k] == Water) ? INF : 0;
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
    std::vector<uint8_t> shore(n);
    for (size_t k = 0; k < n; ++k) shore[k] = uint8_t(std::min(255, int((dist[k] >= INF ? 2550 : dist[k]) * step / 10.0)));

    // -- HEADERS ------------------------------------------------------------
    double lonNW = lon0, latNW = lat0, lonSE = lon0, latSE = lat0;
    rb_to_lonlat(lat0, lon0, -size * 0.5, -sizeZ * 0.5, &lonNW, &latNW);
    rb_to_lonlat(lat0, lon0, size * 0.5, sizeZ * 0.5, &lonSE, &latSE);
    const double slon = (lonSE - lonNW) / W, slat = (latNW - latSE) / H;
#pragma pack(push, 1)
    struct { char magic[8]; int32_t w, h; double olon, olat, slon, slat, mx, my; float minM, maxM; int32_t pad[8]; } dh{};
    struct { char magic[8]; int32_t w, h; double olon, olat, slon, slat, mx, my; int32_t rampCount; uint8_t ramp[K * 3]; int32_t pad[28]; } ch{};
#pragma pack(pop)
    std::memcpy(dh.magic, "VBDEM01", 8);
    dh.w = W; dh.h = H; dh.olon = lonNW; dh.olat = latNW; dh.slon = slon; dh.slat = slat;
    dh.mx = step; dh.my = step; dh.minM = lo; dh.maxM = hi;
    std::memcpy(ch.magic, "VBCOV03", 8);
    ch.w = W; ch.h = H; ch.olon = lonNW; ch.olat = latNW; ch.slon = slon; ch.slat = slat;
    ch.mx = step; ch.my = step; ch.rampCount = K;
    std::memcpy(ch.ramp, ramp, sizeof ramp);
    FILE *f = std::fopen((out + ".vbdem").c_str(), "wb");
    if (!f) return 1;
    std::fwrite(&dh, sizeof dh, 1, f);
    std::fwrite(dem.data(), 4, n, f);
    std::fclose(f);
    f = std::fopen((out + ".vbcov").c_str(), "wb");
    if (!f) return 1;
    std::fwrite(&ch, sizeof ch, 1, f);
    std::fwrite(cov.data(), 1, n, f);
    std::fwrite(shore.data(), 1, n, f);
    std::fclose(f);
    // A preview of what the imagery gave, for checking by eye.
    f = std::fopen((out + "_rgb.raw").c_str(), "wb");
    if (f) { std::fwrite(rgb.data(), 1, rgb.size(), f); std::fclose(f); }
    std::printf("corners  NW %.6f, %.6f  SE %.6f, %.6f\n", latNW, lonNW, latSE, lonSE);
    std::printf("wrote    %s.vbdem / .vbcov (+ _rgb.raw %dx%d)\n", out.c_str(), W, H);
    rb_close(m);
    return 0;
}
