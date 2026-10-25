// ---------------------------------------------------------------------------
// geobake -- a UTM block of USGS 3DEP 1 m elevation + NAIP imagery -> .vbdem /
// .vbcov, through GDAL (the Kebler prototype, user 2026-10-10: "just do a
// portion of colorado ... put a hexagon dome around the area").
//
// rocky2vb renders a map through Rocky in a tangent plane round a lat/lon and
// holds the whole area in RAM several times over (~18 GB for 30 x 30 km). This
// reads the SAME products straight onto their own grid instead: the 1 m DEM
// tiles and the lidar are both NAD83 / UTM, so a block cut on that grid needs
// no resampling of the ground at all, and the lidar's trees and rocks land on
// it exactly (tools/lpc2trees reads the same easting/northing). GDAL mosaics
// and warps lazily (a VRT), and the rows are read in bands.
//
// THE COVER IS rocky2vb's, rule for rule (RB_FOREST=smooth, which is how the
// 5 x 6 km kebler.* was made): water flat to 2 cm over 5 x 5 m and dark; snow;
// forest = green-leaning and darker than the open ground's 80th percentile on
// a ~9 m blur; rock by grade or grey; else meadow. Then the ten-colour k-means
// ramp of the bare ground and the shore distance, as rocky2vb writes them.
//
//   geobake --dem-dir D --naip-dir N --epsg 26913 --e0 300000 --n1 4320000
//           --w 30000 --h 30000 --out C:/.../kebler30
//
// Build (vcvars64):  see tools/geobake.bat
// ---------------------------------------------------------------------------
#include <algorithm>
#include <array>
#include <atomic>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <string>
#include <thread>
#include <vector>

#include "gdal.h"
#include "gdal_utils.h"
#include "cpl_conv.h"
#include "cpl_string.h"
#include "ogr_srs_api.h"

namespace fs = std::filesystem;

static std::vector<std::string> tifsIn(const std::string &dir) {
    std::vector<std::string> v;
    std::error_code ec;
    for (const auto &e : fs::directory_iterator(dir, ec)) {
        const std::string p = e.path().generic_string();
        if (p.size() > 4 && (p.substr(p.size() - 4) == ".tif" || p.substr(p.size() - 5) == ".tiff")) v.push_back(p);
    }
    std::sort(v.begin(), v.end());
    return v;
}

// A mosaic of `files`, warped onto the block's grid: EPSG, [e0, e0+w) x (n1-h, n1], 1 m --
// ONE WARPED DATASET A PROJECTION, in order (the caller composites them: a later one wins
// where it has data). A warp to VRT takes only its FIRST source (GDAL says so, and the
// first Tahoe bake lost the whole Nevada side: its ground from the 10 m fill, its photo black).
static std::vector<GDALDatasetH> warped(const std::vector<std::string> &files, const char *vrtName, int epsg, double e0, double n1,
                           int w, int h, const char *resample, const char *type, const char *bands) {
    std::vector<const char *> names;
    for (const auto &f : files) names.push_back(f.c_str());
    // THE NEWEST ON TOP: where sources overlap the LAST one wins, and 3DEP's older
    // deliveries are named USGS_1m_x..y.. (no zone) against the newer USGS_1M_zz_x..y..
    // -- sorted by name the old ones came last and painted 2017 lidar over 2022's
    // (Lake Tahoe, 2026-10-10). The old naming goes first.
    std::stable_sort(names.begin(), names.end(), [](const char *a, const char *b) {
        auto old = [](const char *p) { const char *s = std::strrchr(p, '/'); s = s ? s + 1 : p; return std::strncmp(s, "USGS_1m_", 8) == 0; };
        return old(a) && !old(b);
    });
    char **vo = nullptr;
    if (bands) {
        // -b 1 -b 2 -b 3
        for (const char *b = bands; *b; ++b)
            if (*b != ',') { vo = CSLAddString(vo, "-b"); char s[2] = {*b, 0}; vo = CSLAddString(vo, s); }
    }
    // ONE MOSAIC A PROJECTION (Lake Tahoe, 2026-10-10: the block straddles UTM 10 and
    // 11, and gdalbuildvrt silently DROPS every file whose projection differs from
    // the first's -- half the ground would have been missing). Files are grouped by
    // their spatial reference, each group is its own VRT, and the warp below takes
    // them all as sources onto the block's one grid.
    std::vector<std::vector<const char *>> groups;
    std::vector<OGRSpatialReferenceH> groupSrs;
    for (const char *nm : names) {
        GDALDatasetH ds = GDALOpen(nm, GA_ReadOnly);
        OGRSpatialReferenceH srs = nullptr;
        if (ds) {
            const char *wkt = GDALGetProjectionRef(ds);
            if (wkt && *wkt) srs = OSRNewSpatialReference(wkt);
            GDALClose(ds);
        }
        size_t g = 0;
        for (; g < groups.size(); ++g)
            if ((!srs && !groupSrs[g]) || (srs && groupSrs[g] && OSRIsSame(srs, groupSrs[g]))) break;
        if (g == groups.size()) { groups.emplace_back(); groupSrs.push_back(srs); }
        else if (srs) OSRDestroySpatialReference(srs);
        groups[g].push_back(nm);
    }
    for (auto s : groupSrs) if (s) OSRDestroySpatialReference(s);
    if (groups.size() > 1) std::printf("  %s: %zu files in %zu projections, warped one by one\n", vrtName, names.size(), groups.size());
    GDALBuildVRTOptions *bo = GDALBuildVRTOptionsNew(vo, nullptr);
    CSLDestroy(vo);
    int usageErr = 0;
    std::vector<GDALDatasetH> mosaics;
    for (size_t g = 0; g < groups.size(); ++g) {
        const std::string vrtPath = std::string("/vsimem/") + vrtName + "_" + std::to_string(g) + ".vrt";
        GDALDatasetH m = GDALBuildVRT(vrtPath.c_str(), int(groups[g].size()), nullptr, groups[g].data(), bo, &usageErr);
        if (m) mosaics.push_back(m);
    }
    GDALBuildVRTOptionsFree(bo);
    if (mosaics.empty()) return {};
    char tsrs[32], te[4][32], tr[32], sz[2][16];
    std::snprintf(tsrs, sizeof tsrs, "EPSG:%d", epsg);
    std::snprintf(te[0], 32, "%.3f", e0);
    std::snprintf(te[1], 32, "%.3f", n1 - h);
    std::snprintf(te[2], 32, "%.3f", e0 + w);
    std::snprintf(te[3], 32, "%.3f", n1);
    std::snprintf(tr, sizeof tr, "1");
    (void)sz;
    const char *argv[] = {"-of", "VRT", "-t_srs", tsrs, "-te", te[0], te[1], te[2], te[3], "-tr", tr, tr,
                          "-r", resample, "-ot", type, "-wo", "NUM_THREADS=ALL_CPUS", "-multi", nullptr};
    GDALWarpAppOptions *wo = GDALWarpAppOptionsNew(const_cast<char **>(argv), nullptr);
    std::vector<GDALDatasetH> outs;
    for (size_t g = 0; g < mosaics.size(); ++g) {
        const std::string outPath = std::string("/vsimem/") + vrtName + "_w" + std::to_string(g) + ".vrt";
        GDALDatasetH o = GDALWarp(outPath.c_str(), nullptr, 1, &mosaics[g], wo, &usageErr);
        if (o) outs.push_back(o);
    }
    GDALWarpAppOptionsFree(wo);
    return outs;
}

static void utm2ll(double E, double N, int zone, double *lat, double *lon) {
    const double a = 6378137.0, f = 1 / 298.257222101, e2 = f * (2 - f), k0 = 0.9996;
    const double x = E - 500000.0, y = N;
    const double m = y / k0, mu = m / (a * (1 - e2 / 4 - 3 * e2 * e2 / 64 - 5 * e2 * e2 * e2 / 256));
    const double e1 = (1 - std::sqrt(1 - e2)) / (1 + std::sqrt(1 - e2));
    const double p = mu + (3 * e1 / 2 - 27 * std::pow(e1, 3) / 32) * std::sin(2 * mu) +
                     (21 * e1 * e1 / 16 - 55 * std::pow(e1, 4) / 32) * std::sin(4 * mu) +
                     (151 * std::pow(e1, 3) / 96) * std::sin(6 * mu);
    const double ep2 = e2 / (1 - e2), C = ep2 * std::pow(std::cos(p), 2), T = std::pow(std::tan(p), 2);
    const double Nn = a / std::sqrt(1 - e2 * std::pow(std::sin(p), 2));
    const double R = a * (1 - e2) / std::pow(1 - e2 * std::pow(std::sin(p), 2), 1.5), D = x / (Nn * k0);
    *lat = p - (Nn * std::tan(p) / R) *
                   (D * D / 2 - (5 + 3 * T + 10 * C - 4 * C * C - 9 * ep2) * std::pow(D, 4) / 24 +
                    (61 + 90 * T + 298 * C + 45 * T * T - 252 * ep2 - 3 * C * C) * std::pow(D, 6) / 720);
    *lon = (D - (1 + 2 * T + C) * std::pow(D, 3) / 6 +
            (5 - 2 * C + 28 * T - 3 * C * C + 8 * ep2 + 24 * T * T) * std::pow(D, 5) / 120) / std::cos(p);
    *lat *= 180.0 / 3.14159265358979323846;
    *lon = (zone - 1) * 6 - 180 + 3 + *lon * 180.0 / 3.14159265358979323846;
}

// THE LAKE BED, from an ARC/INFO export grid (.e00, uncompressed: "GRD  2", then
// cols rows type nodata / cellx celly / xll yll / xur yur, then each row north
// first, 5 values a line, a row starting on a fresh line). See main, --bathy.
static bool writeBed(const std::string &e00, const std::string &out, const std::vector<float> &dem,
                     const std::vector<uint8_t> &water, int W, int H, double e0, double n1) {
    FILE *f = std::fopen(e00.c_str(), "rb");
    if (!f) { std::fprintf(stderr, "geobake: cannot open %s\n", e00.c_str()); return false; }
    char line[256];
    int gx = 0, gy = 0;
    double cell = 10, xll = 0, yll = 0, xur = 0, yur = 0, nodata = -1e30;
    bool inGrd = false;
    while (std::fgets(line, sizeof line, f))
        if (std::strncmp(line, "GRD  ", 5) == 0) { inGrd = true; break; }
    if (inGrd) {
        int type = 0;
        double cy = 0;
        inGrd = std::fgets(line, sizeof line, f) && std::sscanf(line, "%d %d %d%lf", &gx, &gy, &type, &nodata) >= 2 &&
                std::fgets(line, sizeof line, f) && std::sscanf(line, "%lf %lf", &cell, &cy) == 2 &&
                std::fgets(line, sizeof line, f) && std::sscanf(line, "%lf %lf", &xll, &yll) == 2 &&
                std::fgets(line, sizeof line, f) && std::sscanf(line, "%lf %lf", &xur, &yur) == 2;
    }
    if (!inGrd || gx <= 0 || gy <= 0) { std::fclose(f); std::fprintf(stderr, "geobake: %s is not an e00 grid\n", e00.c_str()); return false; }
    // the nodata value is written as "2-0.34E+39" after the type: anything under -1e30 is nodata
    std::vector<float> bed(size_t(gx) * size_t(gy), NAN);
    for (int r = 0; r < gy; ++r) {
        int got = 0;
        while (got < gx && std::fgets(line, sizeof line, f)) {
            for (int q = 0; q < 5 && got < gx; ++q) {
                char fld[15] = {};
                std::memcpy(fld, line + q * 14, 14);
                const double v = std::atof(fld);
                bed[size_t(r) * size_t(gx) + size_t(got)] = (v < -1e30 || v > 9000.0) ? NAN : float(v);
                ++got;
            }
        }
    }
    std::fclose(f);
    // THE DEPTH LATTICE: the survey's own cells (centres), 0 on land, unknown (NaN)
    // where the block has water and the survey none
    std::vector<float> d(bed.size(), 0.0f);
    std::vector<uint8_t> fixed(bed.size(), 1), wet(bed.size(), 0);
    size_t surveyed = 0, gaps = 0;
    std::vector<double> surf;
    for (int r = 0; r < gy; ++r)
        for (int c = 0; c < gx; ++c) {
            const double E = xll + (c + 0.5) * cell, N = yur - (r + 0.5) * cell;
            const int i = int(std::floor(E - e0)), j = int(std::floor(n1 - N));
            const size_t q = size_t(r) * size_t(gx) + size_t(c);
            if (i < 0 || j < 0 || i >= W || j >= H) continue;
            const size_t k = size_t(j) * size_t(W) + size_t(i);
            if (!water[k]) continue;
            wet[q] = 1;
            if (!std::isnan(bed[q])) {
                d[q] = std::max(0.3f, dem[k] - bed[q]);
                ++surveyed;
                if ((q & 63) == 0) surf.push_back(dem[k]);
            }
        }
    // only water JOINED to the survey (4-connected on the lattice) is the surveyed lake
    std::vector<uint8_t> lake(bed.size(), 0);
    {
        std::vector<size_t> st;
        for (size_t q = 0; q < bed.size(); ++q)
            if (wet[q] && !std::isnan(bed[q])) lake[q] = 1, st.push_back(q);
        while (!st.empty()) {
            const size_t q = st.back();
            st.pop_back();
            const int r = int(q / size_t(gx)), c = int(q % size_t(gx));
            const int nr[4] = {r - 1, r + 1, r, r}, nc[4] = {c, c, c - 1, c + 1};
            for (int s = 0; s < 4; ++s) {
                if (nr[s] < 0 || nc[s] < 0 || nr[s] >= gy || nc[s] >= gx) continue;
                const size_t p = size_t(nr[s]) * size_t(gx) + size_t(nc[s]);
                if (wet[p] && !lake[p]) lake[p] = 1, st.push_back(p);
            }
        }
    }
    for (size_t q = 0; q < bed.size(); ++q)
        if (lake[q] && std::isnan(bed[q])) { fixed[q] = 0; ++gaps; }
    // THE SHALLOWS, RELAXED: Gauss-Seidel with over-relaxation, the survey's cells
    // and the shore held; a few thousand sweeps over only the gap cells
    {
        std::vector<size_t> gapIdx;
        for (size_t q = 0; q < bed.size(); ++q) if (!fixed[q]) gapIdx.push_back(q);
        for (int it = 0; it < 3000 && !gapIdx.empty(); ++it)
            for (size_t q : gapIdx) {
                const int r = int(q / size_t(gx)), c = int(q % size_t(gx));
                float s = 0;
                int nn = 0;
                const int nr[4] = {r - 1, r + 1, r, r}, nc[4] = {c, c, c - 1, c + 1};
                for (int t = 0; t < 4; ++t) {
                    if (nr[t] < 0 || nc[t] < 0 || nr[t] >= gy || nc[t] >= gx) continue;
                    const size_t p = size_t(nr[t]) * size_t(gx) + size_t(nc[t]);
                    s += lake[p] ? d[p] : 0.0f;   // land and other water: the shore, 0
                    ++nn;
                }
                if (nn) d[q] += 1.9f * (s / float(nn) - d[q]);
            }
    }
    std::sort(surf.begin(), surf.end());
    float deepest = 0;
    for (size_t q = 0; q < d.size(); ++q) if (lake[q]) deepest = std::max(deepest, d[q]);
    std::printf("bed      %s: %d x %d at %.0f m; %zu surveyed water cells, %zu shallows filled; surface %.2f m, deepest %.1f m\n",
                e00.c_str(), gx, gy, cell, surveyed, gaps, surf.empty() ? 0.0 : surf[surf.size() / 2], double(deepest));
    // THE TILES: 2 m cells over the block, bilinear on the lattice, only on water of the lake
    const float bc = 2.0f;
    const int bw = W / 2, bh = H / 2, tc = 256, tx = (bw + tc - 1) / tc, ty = (bh + tc - 1) / tc;
    auto depthAt = [&](double E, double N) {
        const double fc = (E - xll) / cell - 0.5, fr = (yur - N) / cell - 0.5;
        const int c0 = int(std::floor(fc)), r0 = int(std::floor(fr));
        const float u = float(fc - c0), v = float(fr - r0);
        float s = 0, wsum = 0;
        bool any = false;
        for (int b = 0; b < 2; ++b)
            for (int a = 0; a < 2; ++a) {
                const int c = std::clamp(c0 + a, 0, gx - 1), r = std::clamp(r0 + b, 0, gy - 1);
                const size_t q = size_t(r) * size_t(gx) + size_t(c);
                const float w = (a ? u : 1 - u) * (b ? v : 1 - v);
                s += w * (lake[q] ? d[q] : 0.0f);
                wsum += w;
                any |= lake[q] != 0;
            }
        return any ? s / std::max(wsum, 1e-6f) : -1.0f;
    };
    FILE *o = std::fopen((out + ".vbbed").c_str(), "wb");
    if (!o) return false;
    std::fwrite("VBBED1\0", 8, 1, o);
    const float hd[3] = {float(-0.5 * W), float(-0.5 * H), bc};
    const int32_t ti[3] = {tc, tx, ty};
    std::fwrite(hd, 4, 3, o);
    std::fwrite(ti, 4, 3, o);
    std::vector<int64_t> off(size_t(tx) * size_t(ty), 0);
    const long idxAt = std::ftell(o);
    std::fwrite(off.data(), 8, off.size(), o);
    std::vector<uint16_t> tile(size_t(tc) * tc);
    size_t stored = 0;
    for (int b = 0; b < ty; ++b)
        for (int a = 0; a < tx; ++a) {
            bool any = false;
            std::fill(tile.begin(), tile.end(), uint16_t(0));
            for (int j = 0; j < tc; ++j)
                for (int i = 0; i < tc; ++i) {
                    const int ci = a * tc + i, cj = b * tc + j;
                    if (ci >= bw || cj >= bh) continue;
                    const int bi = ci * 2 + 1, bj = cj * 2 + 1;   // the 1 m cell in the middle of the 2 m one
                    if (!water[size_t(bj) * size_t(W) + size_t(bi)]) continue;
                    const float dd = depthAt(e0 + ci * bc + 1.0, n1 - cj * bc - 1.0);
                    if (dd <= 0.0f) continue;
                    tile[size_t(j) * tc + i] = uint16_t(std::clamp(std::lround(dd * 100.0f), 1L, 65535L));
                    any = true;
                }
            if (!any) continue;
            off[size_t(b) * tx + a] = int64_t(_ftelli64(o));
            std::fwrite(tile.data(), 2, tile.size(), o);
            ++stored;
        }
    _fseeki64(o, idxAt, SEEK_SET);
    std::fwrite(off.data(), 8, off.size(), o);
    std::fclose(o);
    std::printf("wrote    %s.vbbed: %d x %d tiles of %d^2 at %.0f m, %zu stored\n", out.c_str(), tx, ty, tc, double(bc), stored);
    return true;
}

template <class F> static void parallelRows(int H, F fn) {
    const int nt = std::max(1u, std::thread::hardware_concurrency());
    std::atomic<int> next{0};
    std::vector<std::thread> ts;
    for (int t = 0; t < nt; ++t)
        ts.emplace_back([&] {
            for (;;) {
                const int j0 = next.fetch_add(64);
                if (j0 >= H) break;
                for (int j = j0; j < std::min(H, j0 + 64); ++j) fn(j);
            }
        });
    for (auto &t : ts) t.join();
}

// -- THE BLOCK IN STRIPS (user 2026-10-23, the 100 km block: "go ahead and build out the entire thing") ------------
// A whole block is held in RAM several times over (the DEM's floats, the photograph's bytes, their blur, the classes,
// the shore's distances): 40 km was ~30 GB, 100 km would be ~190 GB. --strip ROWS bakes it ROWS at a time, each strip
// read with --margin rows more on either side (default 300: the shore distance is capped at 255 m, the blur reaches
// 5 m, the water's clean-up 4) so what a strip keeps is exactly what the whole-block bake would have made -- and
// written straight into the block's files at its rows. TWO NUMBERS ARE THE WHOLE BLOCK'S and a strip cannot measure
// them: the open ground's luminance (--lum) and the photograph's eight colours (--ramp-from a .vbcov) -- given, every
// strip classes and shades by the same rule. (Given from tahoe40's own bake, the 40 km inside comes out as it was.)
struct Opt {
    std::string demDir, naipDir, fillDir, out, evtPath, bathyPath;
    int epsg = 26913, W = 0, H = 0;
    double e0 = 0, n1 = 0, evtE = 0, evtN = 0;
    int strip = 0, margin = 300;
    float lum = 0.0f;              // --lum: the open ground's luminance (0: measured, the whole-block way)
    int rampCount = 0;             // --ramp-from: the eight colours (0: k-means of this bake's own photograph)
    uint8_t ramp[30] = {};
};

// THE BLOCK'S FILES, written a strip's rows at a time: .vbdem (header, W x H floats), .vbcov (header, the cover
// bytes, the shore bytes), .vbndvi ("VBNDVI1", W, H, a byte a cell). The headers go last (finish), once the
// ground's lowest and highest are known.
struct Sink {
    FILE *dem = nullptr, *cov = nullptr, *ndvi = nullptr;
    int W = 0, H = 0;
    float lo = 1e9f, hi = -1e9f;
    static constexpr long kDemHdr = 8 + 8 + 6 * 8 + 8 + 8 * 4, kCovHdr = 8 + 8 + 6 * 8 + 4 + 30 + 28 * 4;
    bool open(const Opt &o) {
        W = o.W, H = o.H;
        dem = std::fopen((o.out + ".vbdem").c_str(), "wb");
        cov = std::fopen((o.out + ".vbcov").c_str(), "wb");
        return dem && cov;
    }
    static void at(FILE *f, uint64_t off) { _fseeki64(f, int64_t(off), SEEK_SET); }
    void rows(const float *d, const uint8_t *c, const uint8_t *shore, int row0, int nr) {
        for (int r = 0; r < nr; ++r)
            for (int i = 0; i < W; ++i) {
                const float v = d[size_t(r) * W + i];
                lo = std::min(lo, v), hi = std::max(hi, v);
            }
        at(dem, uint64_t(kDemHdr) + uint64_t(row0) * W * 4);
        std::fwrite(d, 4, size_t(W) * nr, dem);
        at(cov, uint64_t(kCovHdr) + uint64_t(row0) * W);
        std::fwrite(c, 1, size_t(W) * nr, cov);
        at(cov, uint64_t(kCovHdr) + uint64_t(W) * H + uint64_t(row0) * W);
        std::fwrite(shore, 1, size_t(W) * nr, cov);
    }
    void ndviRows(const std::string &out, const uint8_t *nd, int row0, int nr) {
        if (!ndvi) {
            ndvi = std::fopen((out + ".vbndvi").c_str(), "wb");
            if (!ndvi) return;
            std::fwrite("VBNDVI1", 8, 1, ndvi);
            const int32_t wh[2] = {W, H};
            std::fwrite(wh, 4, 2, ndvi);
        }
        at(ndvi, 16 + uint64_t(row0) * W);
        std::fwrite(nd, 1, size_t(W) * nr, ndvi);
    }
    void finish(const Opt &o, const uint8_t *ramp, int K) {
        const int zone = o.epsg % 100;
        double latNW, lonNW, latSE, lonSE;
        utm2ll(o.e0, o.n1, zone, &latNW, &lonNW);
        utm2ll(o.e0 + W, o.n1 - H, zone, &latSE, &lonSE);
        const double slon = (lonSE - lonNW) / W, slat = (latNW - latSE) / H;
#pragma pack(push, 1)
        struct { char magic[8]; int32_t w, h; double olon, olat, slon, slat, mx, my; float minM, maxM; int32_t pad[8]; } dh{};
        struct { char magic[8]; int32_t w, h; double olon, olat, slon, slat, mx, my; int32_t rampCount; uint8_t ramp[30]; int32_t pad[28]; } ch{};
#pragma pack(pop)
        static_assert(sizeof dh == kDemHdr && sizeof ch == kCovHdr, "the block's headers");
        std::memcpy(dh.magic, "VBDEM01", 8);
        dh.w = W; dh.h = H; dh.olon = lonNW; dh.olat = latNW; dh.slon = slon; dh.slat = slat;
        dh.mx = 1.0; dh.my = 1.0; dh.minM = lo; dh.maxM = hi;
        std::memcpy(ch.magic, "VBCOV03", 8);
        ch.w = W; ch.h = H; ch.olon = lonNW; ch.olat = latNW; ch.slon = slon; ch.slat = slat;
        ch.mx = 1.0; ch.my = 1.0; ch.rampCount = K;
        std::memcpy(ch.ramp, ramp, sizeof ch.ramp);
        at(dem, 0);
        std::fwrite(&dh, sizeof dh, 1, dem);
        at(cov, 0);
        std::fwrite(&ch, sizeof ch, 1, cov);
        std::fclose(dem), std::fclose(cov);
        if (ndvi) std::fclose(ndvi);
        dem = cov = ndvi = nullptr;
        std::printf("corners  NW %.6f, %.6f  SE %.6f, %.6f  (UTM %d: E %.0f..%.0f, N %.0f..%.0f)\n", latNW, lonNW, latSE,
                    lonSE, zone, o.e0, o.e0 + W, o.n1 - H, o.n1);
        std::printf("ground   %.1f .. %.1f m\n", double(lo), double(hi));
        std::printf("wrote    %s.vbdem / .vbcov  %d x %d at 1 m\n", o.out.c_str(), W, H);
    }
};

// ONE BAKE of the block's rows [rowTop, rowTop + H) -- its NW corner at northing n1 -- keeping rows [keepA, keepB)
// of it into the sink (the whole block: rowTop 0, H the block's, keep all). *rampOut gets the eight colours used.
static int bake(const Opt &o, double n1, int H, int rowTop, int keepA, int keepB, Sink &sink, uint8_t *rampOut) {
    const std::string &demDir = o.demDir, &naipDir = o.naipDir, &fillDir = o.fillDir, &out = o.out,
                      &evtPath = o.evtPath, &bathyPath = o.bathyPath;
    const int epsg = o.epsg, W = o.W;
    const double e0 = o.e0, evtE = o.evtE, evtN = o.evtN;
    const size_t n = size_t(W) * size_t(H);
    const double step = 1.0;

    // -- THE GROUND ------------------------------------------------------------
    const auto demFiles = tifsIn(demDir);
    std::printf("dem      %zu tiles in %s\n", demFiles.size(), demDir.c_str());
    const std::vector<GDALDatasetH> dds = warped(demFiles, "dem", epsg, e0, n1, W, H, "bilinear", "Float32", nullptr);
    if (dds.empty()) { std::fprintf(stderr, "geobake: the DEM mosaic failed\n"); return 1; }
    std::vector<float> dem(n, NAN);
    {
        const int band = 1024;
        std::vector<float> rowsBuf(size_t(W) * band);
        for (size_t g = 0; g < dds.size(); ++g) {
            GDALRasterBandH b = GDALGetRasterBand(dds[g], 1);
            int hasNd = 0;
            const double nd = GDALGetRasterNoDataValue(b, &hasNd);
            size_t got = 0;
            for (int j = 0; j < H; j += band) {
                const int rows = std::min(band, H - j);
                if (GDALRasterIO(b, GF_Read, 0, j, W, rows, rowsBuf.data(), W, rows, GDT_Float32, 0, 0) != CE_None) {
                    std::fprintf(stderr, "geobake: DEM read failed at row %d\n", j);
                    return 1;
                }
                for (size_t q = 0; q < size_t(W) * rows; ++q) {
                    const float v = rowsBuf[q];
                    if ((hasNd && v == float(nd)) || !(v > -500.0f && v < 9000.0f)) continue;
                    dem[size_t(j) * W + q] = v;
                    ++got;
                }
                std::printf("\r  ground rows %d / %d (projection %zu of %zu)", j + rows, H, g + 1, dds.size());
                std::fflush(stdout);
            }
            std::printf("\n  projection %zu: %.2f%% of the block\n", g + 1, 100.0 * got / double(n));
            GDALClose(dds[g]);
        }
        size_t holes = 0;
        for (float v : dem) holes += std::isnan(v);
        std::printf("holes    %zu samples (%.3f%%)\n", holes, 100.0 * holes / double(n));
    }
    // THE HOLES FROM A COARSER PRODUCT (2026-10-10: 8.8% of the Kebler block had no
    // 1 m sample, and the neighbour fill below smeared them into stripes): the 10 m
    // statewide 3DEP (--fill-dir), warped onto the same grid, fills what is missing
    if (!fillDir.empty()) {
        std::vector<std::string> ff;
        for (const auto &p : tifsIn(fillDir)) ff.push_back(p);
        const std::vector<GDALDatasetH> fdsAll = ff.empty() ? std::vector<GDALDatasetH>{} : warped(ff, "fill", epsg, e0, n1, W, H, "bilinear", "Float32", nullptr);
        for (GDALDatasetH fds : fdsAll) {
            GDALRasterBandH b = GDALGetRasterBand(fds, 1);
            int hasNd = 0;
            const double nd = GDALGetRasterNoDataValue(b, &hasNd);
            const int band = 512;
            std::vector<float> rows(size_t(W) * band);
            size_t filled = 0;
            for (int j = 0; j < H; j += band) {
                const int rn = std::min(band, H - j);
                bool any = false;
                for (size_t k = size_t(j) * W; k < size_t(j + rn) * W && !any; ++k) any = std::isnan(dem[k]);
                if (!any) continue;
                if (GDALRasterIO(b, GF_Read, 0, j, W, rn, rows.data(), W, rn, GDT_Float32, 0, 0) != CE_None) break;
                for (size_t q = 0; q < size_t(W) * rn; ++q) {
                    float &v = dem[size_t(j) * W + q];
                    const float f = rows[q];
                    if (std::isnan(v) && !(hasNd && f == float(nd)) && f > -500.0f && f < 9000.0f) { v = f; ++filled; }
                }
            }
            GDALClose(fds);
            std::printf("filled   %zu samples from %zu tiles in %s\n", filled, ff.size(), fillDir.c_str());
        }
    }
    float lo = 1e9f, hi = -1e9f;
    for (float v : dem) if (!std::isnan(v)) { lo = std::min(lo, v); hi = std::max(hi, v); }
    for (size_t k = 0; k < n; ++k)   // holes hold the neighbour to the left/above (rocky2vb's rule)
        if (std::isnan(dem[k])) dem[k] = (k % size_t(W)) ? dem[k - 1] : (k >= size_t(W) ? dem[k - size_t(W)] : lo);
    std::printf("ground   %.1f .. %.1f m\n", lo, hi);

    // -- THE PHOTOGRAPH --------------------------------------------------------
    std::vector<uint8_t> rgb, nir;   // nir: NAIP's 4th band, where the images carry one
    bool gotC = false, gotN = false;
    if (!naipDir.empty()) {
        const auto nf = tifsIn(naipDir);
        std::printf("naip     %zu images in %s\n", nf.size(), naipDir.c_str());
        // THE NEAR INFRARED TOO (the Kebler prototype, 2026-10-10, user: "the dirt is very
        // stale ... populate the ground with real lidar data"): NAIP's fourth band. Living
        // leaves throw it back, dirt and rock do not -- NDVI = (nir - red) / (nir + red)
        // tells a green swale from a dry one from bare ground at every metre, and a
        // lidar bump that is a bush from one that is a boulder (tools/lpc2trees)
        int nb = 3;
        if (!nf.empty()) {
            GDALDatasetH probe = GDALOpen(nf[0].c_str(), GA_ReadOnly);
            if (probe) { nb = GDALGetRasterCount(probe) >= 4 ? 4 : 3; GDALClose(probe); }
        }
        const std::vector<GDALDatasetH> idsAll =
            nf.empty() ? std::vector<GDALDatasetH>{} : warped(nf, "naip", epsg, e0, n1, W, H, "average", "Byte", nb == 4 ? "1,2,3,4" : "1,2,3");
        if (!idsAll.empty()) {
            rgb.assign(n * 3, 0);
            if (nb == 4) nir.assign(n, 0);
        }
        for (GDALDatasetH ids : idsAll) {
            const int band = 512;
            int bandMap[4] = {1, 2, 3, 4};
            std::vector<uint8_t> buf(size_t(W) * band * 4);
            for (int j = 0; j < H; j += band) {
                const int rows = std::min(band, H - j);
                if (GDALDatasetRasterIO(ids, GF_Read, 0, j, W, rows, buf.data(), W, rows, GDT_Byte, nb,
                                        bandMap, nb, nb * W, 1) != CE_None) {
                    std::fprintf(stderr, "geobake: NAIP read failed at row %d\n", j);
                    return 1;
                }
                for (size_t q = 0; q < size_t(W) * rows; ++q) {
                    if ((buf[q * nb] | buf[q * nb + 1] | buf[q * nb + 2]) == 0) continue;   // outside this projection's images
                    const size_t k = size_t(j) * W + q;
                    rgb[k * 3] = buf[q * nb], rgb[k * 3 + 1] = buf[q * nb + 1], rgb[k * 3 + 2] = buf[q * nb + 2];
                    if (nb == 4) nir[k] = buf[q * nb + 3];
                }
                std::printf("\r  photo rows %d / %d", j + rows, H);
                std::fflush(stdout);
            }
            std::printf("\n");
            GDALClose(ids);
        }
        if (!idsAll.empty()) {
            size_t black = 0;
            for (size_t k = 0; k < n; k += 97) black += (rgb[k * 3] | rgb[k * 3 + 1] | rgb[k * 3 + 2]) == 0;
            std::printf("photo    %.2f%% black (no image)%s\n", 100.0 * black * 97 / double(n), nb == 4 ? ", near infrared read" : "");
            gotC = true;
            gotN = nb == 4;
        }
    }

    // -- CLASSES (rocky2vb, RB_FOREST=smooth) -----------------------------------
    // 6..8 (2026-10-10): BARE ground (dirt, trails, the road), a DRY meadow, and the
    // floor of an ASPEN stand (LANDFIRE says so: under aspens it is tall grass and
    // forbs, not needle duff) -- see ClipGround::texelAt
    enum : uint8_t { Unknown = 0, Forest = 1, Meadow = 2, Rock = 3, Snow = 4, Water = 5, Bare = 6, Dry = 7, AspenFloor = 8 };
    // NDVI a cell, -1..1 (no NIR: 0.3, which leaves the rules below as they were)
    auto ndviAt = [&](size_t k) -> float {
        if (!gotN) return 0.3f;
        const float r = rgb[k * 3], q = nir[k];
        return (q + r) > 0.0f ? (q - r) / (q + r) : 0.0f;
    };
    // THE SPECIES MAP (tools/evt2raw.py's .vbevt, 30 m), when given: its NW corner at UTM --evt-nw
    std::vector<int16_t> evt;
    int evtW = 0, evtH = 0;
    float evtCell = 30.0f;
    if (!evtPath.empty()) {
        FILE *f = std::fopen(evtPath.c_str(), "rb");
        char mg[8] = {};
        int32_t wh[2] = {};
        float g3[3] = {};
        if (f && std::fread(mg, 8, 1, f) == 1 && std::memcmp(mg, "VBEVT1", 6) == 0 && std::fread(wh, 4, 2, f) == 2 &&
            std::fread(g3, 4, 3, f) == 3) {
            evt.resize(size_t(wh[0]) * size_t(wh[1]));
            if (std::fread(evt.data(), 2, evt.size(), f) != evt.size()) evt.clear();
            evtW = wh[0], evtH = wh[1], evtCell = g3[2];
        }
        if (f) std::fclose(f);
        std::printf("evt      %s: %s\n", evtPath.c_str(), evt.empty() ? "UNREADABLE" : "read");
    }
    // ...read through a smooth +-15 m warp, so a stand's edge wanders instead of
    // stepping round LANDFIRE's 30 m squares (value noise on a 24 m lattice, in UTM)
    auto vnoise = [](double x, double y, uint32_t salt) {
        auto hh = [&](int64_t a, int64_t b) {
            uint32_t q = uint32_t(a) * 0x8da6b343u ^ uint32_t(b) * 0xd8163841u ^ salt * 0xcb1ab31fu;
            q ^= q >> 15; q *= 0x2c1b3c6du; q ^= q >> 12; q *= 0x297a2d39u; q ^= q >> 15;
            return double(q & 0xFFFFu) / 65535.0 - 0.5;
        };
        const double fx = std::floor(x), fy = std::floor(y), tx = x - fx, ty = y - fy;
        const double sx = tx * tx * (3 - 2 * tx), sy = ty * ty * (3 - 2 * ty);
        const int64_t ix = int64_t(fx), iy = int64_t(fy);
        const double a0 = hh(ix, iy) + (hh(ix + 1, iy) - hh(ix, iy)) * sx;
        const double a1 = hh(ix, iy + 1) + (hh(ix + 1, iy + 1) - hh(ix, iy + 1)) * sx;
        return a0 + (a1 - a0) * sy;
    };
    auto evtAt = [&](int i, int j) -> int {
        if (evt.empty()) return 0;
        double E = e0 + i + 0.5, N = n1 - j - 0.5;
        const double wE = vnoise(E / 24.0, N / 24.0, 11u) * 22.0 + vnoise(E / 7.0, N / 7.0, 13u) * 8.0;
        const double wN = vnoise(E / 24.0, N / 24.0, 17u) * 22.0 + vnoise(E / 7.0, N / 7.0, 19u) * 8.0;
        E += wE, N += wN;
        const int u = int(std::floor((E - evtE) / evtCell)), v = int(std::floor((evtN - N) / evtCell));
        if (u < 0 || v < 0 || u >= evtW || v >= evtH) return 0;
        return evt[size_t(v) * size_t(evtW) + size_t(u)];
    };
    std::vector<uint8_t> cls(n, Meadow);
    // the ~9 m blur of each channel, by rolling box sums (no summed-area table:
    // that is 7 GB a channel here)
    std::vector<uint8_t> blur;
    float lumThr = 0.0f;
    if (gotC) {
        blur.assign(n * 3, 0);
        const int rr = std::max(1, int(std::lround(4.5 / step)));
        auto hsum = [&](int j, std::vector<uint32_t> &o) {
            const uint8_t *row = rgb.data() + size_t(j) * W * 3;
            for (int ch = 0; ch < 3; ++ch) {
                uint32_t s = 0;
                for (int i = 0; i <= std::min(W - 1, rr); ++i) s += row[i * 3 + ch];
                for (int i = 0; i < W; ++i) {
                    o[size_t(i) * 3 + ch] = s;
                    if (i + rr + 1 < W) s += row[(i + rr + 1) * 3 + ch];
                    if (i - rr >= 0) s -= row[(i - rr) * 3 + ch];
                }
            }
        };
        // columns split across threads: each thread rolls its own vertical window
        // over its own slice of columns, so nothing is shared
        const int nt = std::max(1u, std::thread::hardware_concurrency());
        std::vector<std::thread> ts;
        for (int t = 0; t < nt; ++t)
            ts.emplace_back([&, t] {
                // rows j0..j1 of the output for this thread
                const int j0 = int(int64_t(H) * t / nt), j1 = int(int64_t(H) * (t + 1) / nt);
                std::vector<uint64_t> col(size_t(W) * 3, 0);
                std::vector<uint32_t> hs(size_t(W) * 3);
                int a = std::max(0, j0 - rr), b = std::max(0, j0 - rr);   // window rows [a, b)
                for (int j = j0; j < j1; ++j) {
                    const int wa = std::max(0, j - rr), wb = std::min(H, j + rr + 1);
                    while (b < wb) { hsum(b, hs); for (size_t q = 0; q < hs.size(); ++q) col[q] += hs[q]; ++b; }
                    while (a < wa) { hsum(a, hs); for (size_t q = 0; q < hs.size(); ++q) col[q] -= hs[q]; ++a; }
                    const int vc = wb - wa;
                    uint8_t *o = blur.data() + size_t(j) * W * 3;
                    for (int i = 0; i < W; ++i) {
                        const int hc = std::min(W, i + rr + 1) - std::max(0, i - rr);
                        const double inv = 1.0 / double(hc * vc);
                        for (int ch = 0; ch < 3; ++ch) o[i * 3 + ch] = uint8_t(std::lround(double(col[size_t(i) * 3 + ch]) * inv));
                    }
                }
            });
        for (auto &th : ts) th.join();
        if (o.lum > 0.0f) {
            lumThr = o.lum;   // the whole block's, given (--lum: a strip cannot measure it)
        } else {
            std::vector<float> lum;
            lum.reserve(n / 7 + 1);
            for (size_t k = 0; k < n; k += 7) lum.push_back(0.3f * blur[k * 3] + 0.55f * blur[k * 3 + 1] + 0.15f * blur[k * 3 + 2]);
            std::nth_element(lum.begin(), lum.begin() + std::ptrdiff_t(lum.size() * 8 / 10), lum.end());
            lumThr = lum[lum.size() * 8 / 10];   // the brightest fifth is open ground
        }
        std::printf("blur     %d m box, open-ground luminance %.1f\n", 2 * rr + 1, double(lumThr));
    }
    std::atomic<long> cnt[9];
    for (auto &c : cnt) c = 0;
    parallelRows(H, [&](int j) {
        long local[9] = {0};
        for (int i = 0; i < W; ++i) {
            const size_t k = size_t(j) * size_t(W) + size_t(i);
            const int r = gotC ? rgb[k * 3] : 0, g = gotC ? rgb[k * 3 + 1] : 0, b = gotC ? rgb[k * 3 + 2] : 0;
            const int mx = std::max(r, std::max(g, b)), mn = std::min(r, std::min(g, b));
            const float dx = (i + 1 < W ? dem[k + 1] : dem[k]) - (i > 0 ? dem[k - 1] : dem[k]);
            const float dz = (j + 1 < H ? dem[k + size_t(W)] : dem[k]) - (j > 0 ? dem[k - size_t(W)] : dem[k]);
            const float grade = std::sqrt(dx * dx + dz * dz) / float(2.0 * step);
            const bool green = g > r + 3 && g >= b;
            bool flat = i >= 2 && j >= 2 && i < W - 2 && j < H - 2;
            for (int b2 = -2; b2 <= 2 && flat; ++b2)
                for (int a2 = -2; a2 <= 2 && flat; ++a2)
                    flat = std::fabs(dem[size_t(j + b2) * size_t(W) + size_t(i + a2)] - dem[k]) < 0.02f;
            // ...A LAKE'S FLAT, LOOSER (5 cm), for the near infrared's test below
            bool flatW = i >= 2 && j >= 2 && i < W - 2 && j < H - 2;
            for (int b2 = -2; b2 <= 2 && flatW; ++b2)
                for (int a2 = -2; a2 <= 2 && flatW; ++a2)
                    flatW = std::fabs(dem[size_t(j + b2) * size_t(W) + size_t(i + a2)] - dem[k]) < 0.10f;
            uint8_t c = Meadow;
            if (!gotC) c = flat ? Water : grade > 1.19f ? Rock : Meadow;
            else if (flat && mx < 110) c = Water;
            // WATER IS DARK IN THE INFRARED, HOWEVER BRIGHT THE PHOTO (Lake Tahoe, 2026-10-10,
            // user: "theres content within the ocean that should not be there"): sun glint and
            // a brighter NAIP flight left 4% of Emerald Bay's own flat "forest", "bare" and
            // "rock" -- dirt and duff specks on the water, cut off at the photo seam. Their
            // NDVI was -0.2; nothing that grows or lies dry reads below 0.
            else if (flatW && gotN && ndviAt(k) < 0.05f) c = Water;
            else if (b > r + 12 && b >= g && mx < 150 && grade < 0.02f) c = Water;
            // SNOW ONLY HIGH AND TRULY WHITE (2026-10-10): rocky2vb's mn > 185 took the
            // Kebler block's pale talus and dry meadow soil in a September photograph for
            // snow -- white patches in the grass; a summer snowfield is above ~3,500 m
            else if (mn > 210 && mx - mn < 25 && dem[k] > 3500.0f) c = Snow;
            else if (float(blur[k * 3 + 1]) + 1.0f >= float(blur[k * 3]) &&
                     0.3f * blur[k * 3] + 0.55f * blur[k * 3 + 1] + 0.15f * blur[k * 3 + 2] < lumThr) c = Forest;
            else if (grade > 1.19f) c = Rock;
            else if (!gotN && mx - mn < 22 && !green && mx > 70) c = Rock;
            else if (gotN) {
                // THE OPEN GROUND BY ITS LEAVES: bare where nothing grows (grey and
                // bare is rock), dry where little does, a green meadow where it is lush.
                // A deep shadow (mx < 40) says nothing either way: a dry meadow.
                const float nd = ndviAt(k);
                if (mx < 40) c = Dry;
                else if (nd < 0.06f) c = (mx - mn < 22 && !green) ? Rock : Bare;
                else if (nd < 0.20f) c = Dry;
                else c = Meadow;
            }
            if (c == Forest && !evt.empty()) {
                const int e = evtAt(i, j);
                if (e == 7011 || (e == 7061 && ((i * 7 + j * 13) & 1))) c = AspenFloor;
            }
            cls[k] = c;
            ++local[c];
        }
        for (int q = 0; q < 9; ++q) cnt[q] += local[q];
    });
    blur.clear();
    blur.shrink_to_fit();
    // ...AND A SPECK OF "LAND" ON THE WATER IS WATER: a cell not classed water with 5 or
    // more of its 8 neighbours water at its own height (5 cm) -- glint and noise, not an
    // island (a real one is higher than the lake). Twice, from a copy, so the order of
    // the rows cannot matter.
    {
        long healed = 0;
        for (int pass = 0; pass < 4; ++pass) {
            const std::vector<uint8_t> was = cls;
            std::atomic<long> h{0};
            parallelRows(H, [&](int j) {
                if (j < 1 || j >= H - 1) return;
                long hl = 0;
                for (int i = 1; i < W - 1; ++i) {
                    const size_t k = size_t(j) * size_t(W) + size_t(i);
                    if (was[k] == Water) continue;
                    int wet = 0;
                    for (int b2 = -1; b2 <= 1; ++b2)
                        for (int a2 = -1; a2 <= 1; ++a2) {
                            if (!a2 && !b2) continue;
                            const size_t q = size_t(j + b2) * size_t(W) + size_t(i + a2);
                            wet += was[q] == Water && std::fabs(dem[q] - dem[k]) < 0.05f;
                        }
                    if (wet >= 5) { cls[k] = Water; ++hl; }
                }
                h += hl;
            });
            healed += h.load();
        }
        std::printf("water    %ld specks of land on the water made water\n", healed);
    }
    std::printf("cover    forest %.1f%%  meadow %.1f%%  rock %.1f%%  snow %.1f%%  water %.2f%%  bare %.1f%%  dry %.1f%%  aspen floor %.1f%%\n",
                100.0 * cnt[Forest] / double(n), 100.0 * cnt[Meadow] / double(n), 100.0 * cnt[Rock] / double(n),
                100.0 * cnt[Snow] / double(n), 100.0 * cnt[Water] / double(n), 100.0 * cnt[Bare] / double(n),
                100.0 * cnt[Dry] / double(n), 100.0 * cnt[AspenFloor] / double(n));
    // THE NDVI ITSELF, for the lidar's bushes and boulders (tools/lpc2trees reads
    // <out>.vbndvi): "VBNDVI1", int32 w, h, then uint8 (ndvi + 1) * 127.5 a cell
    if (gotN) {
        std::vector<float> sm;
        for (size_t k = 0; k < n; k += 101) sm.push_back(ndviAt(k));
        std::sort(sm.begin(), sm.end());
        std::printf("ndvi     p10 %.2f  p50 %.2f  p90 %.2f\n", sm[sm.size() / 10], sm[sm.size() / 2], sm[sm.size() * 9 / 10]);
        // the kept rows only, into the block's .vbndvi at their own rows (Sink)
        std::vector<uint8_t> rows(size_t(W) * size_t(std::max(0, keepB - keepA)));
        for (int j = keepA; j < keepB; ++j)
            for (int i = 0; i < W; ++i)
                rows[size_t(j - keepA) * W + i] = uint8_t(std::clamp(std::lround((ndviAt(size_t(j) * W + i) + 1.0f) * 127.5f), 0L, 255L));
        sink.ndviRows(out, rows.data(), rowTop + keepA, keepB - keepA);
        nir.clear();
        nir.shrink_to_fit();
    }

    // -- THE PHOTOGRAPH'S OWN COLOURS: eight k-means colours of the WHOLE block
    //    (the Kebler prototype, 2026-10-10, user: "the dirt/grass on the terrain ...
    //    looks a little stale") -- every cell keeps its nearest, and the ground is
    //    shaded toward it: dry slopes, green swales, roads and talus as the air sees
    //    them. (rocky2vb's was ten colours of the bare ground only.)
    constexpr int K = 8;
    uint8_t ramp[30] = {};   // the header's 30 bytes: K colours, the rest zero
    if (o.rampCount == K) {   // the whole block's, given (--ramp-from: a strip cannot measure it)
        std::memcpy(ramp, o.ramp, sizeof ramp);
    } else {
        std::vector<std::array<float, 3>> samp;
        for (size_t k = 0; k < n; k += 131)
            if (gotC) samp.push_back({float(rgb[k * 3]), float(rgb[k * 3 + 1]), float(rgb[k * 3 + 2])});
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
        std::printf("ramp    ");
        for (int c = 0; c < K; ++c) {
            for (int q = 0; q < 3; ++q) ramp[c * 3 + q] = uint8_t(std::lround(cen[order[c]][q]));
            std::printf(" #%02x%02x%02x", ramp[c * 3], ramp[c * 3 + 1], ramp[c * 3 + 2]);
        }
        std::printf("\n");
    }
    // cls becomes the cover byte in place: class << 4 | the nearest ramp colour
    std::vector<uint8_t> water(n);
    for (size_t k = 0; k < n; ++k) water[k] = cls[k] == Water;
    // -- THE LAKE BED (Lake Tahoe, 2026-10-10, user: "recreate lake tahoe again with
    //    our new terrain engine"): the 1 m DEM is hydro-flattened, a lake is a flat
    //    at its surface. --bathy is the USGS 1998 multibeam grid (DDS-55 lt_bathy.e00:
    //    10 m, UTM 10, the BED's elevation in metres). The depth under the DEM's own
    //    surface is laid on the survey's 10 m lattice; the ~10% it missed (the
    //    shallows) is relaxed smoothly between the shore (0) and the surveyed bed, only
    //    in water joined to the survey (another lake in the rectangle is left to the
    //    engine's shore rule). Written as <out>.vbbed: sparse 512 m tiles of 2 m cells,
    //    uint16 depth in cm (world/bedtiles.h).
    if (!bathyPath.empty() && !writeBed(bathyPath, out, dem, water, W, H, e0, n1)) return 1;
    parallelRows(H, [&](int j) {
        for (int i = 0; i < W; ++i) {
            const size_t k = size_t(j) * size_t(W) + size_t(i);
            int best = 0, bd = 1 << 30;
            if (gotC)
                for (int c = 0; c < K; ++c) {
                    const int dr = rgb[k * 3] - ramp[c * 3], dg = rgb[k * 3 + 1] - ramp[c * 3 + 1], db = rgb[k * 3 + 2] - ramp[c * 3 + 2];
                    const int d = dr * dr + dg * dg + db * db;
                    if (d < bd) { bd = d; best = c; }
                }
            cls[k] = uint8_t((cls[k] << 4) | best);
        }
    });
    rgb.clear();
    rgb.shrink_to_fit();

    // -- DISTANCE TO SHORE (rocky2vb's chamfer, in tenths, capped at 255 m) ------
    std::vector<uint16_t> dist(n);
    const uint16_t CAP = 2550;
    for (size_t k = 0; k < n; ++k) dist[k] = water[k] ? CAP : 0;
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
                dist[k] = uint16_t(std::min<int>(best, CAP));
            }
    for (size_t k = 0; k < n; ++k) water[k] = uint8_t(std::min(255, int(dist[k] * step / 10.0)));   // now: the shore byte
    dist.clear();
    dist.shrink_to_fit();

    // -- THE KEPT ROWS into the block's files (Sink; the headers when the last strip is in) ------------------------
    sink.rows(dem.data() + size_t(keepA) * W, cls.data() + size_t(keepA) * W, water.data() + size_t(keepA) * W,
              rowTop + keepA, keepB - keepA);
    std::memcpy(rampOut, ramp, sizeof ramp);
    (void)lo, (void)hi;
    return 0;
}

int main(int argc, char **argv) {
    Opt o;
    std::string rampFrom;
    for (int i = 1; i + 1 < argc; ++i) {
        const std::string a = argv[i];
        if (a == "--dem-dir") o.demDir = argv[++i];
        else if (a == "--naip-dir") o.naipDir = argv[++i];
        else if (a == "--fill-dir") o.fillDir = argv[++i];
        else if (a == "--evt") o.evtPath = argv[++i];
        else if (a == "--bathy") o.bathyPath = argv[++i];
        else if (a == "--evt-nw" && i + 2 < argc) { o.evtE = std::atof(argv[++i]); o.evtN = std::atof(argv[++i]); }
        else if (a == "--out") o.out = argv[++i];
        else if (a == "--epsg") o.epsg = std::atoi(argv[++i]);
        else if (a == "--e0") o.e0 = std::atof(argv[++i]);
        else if (a == "--n1") o.n1 = std::atof(argv[++i]);
        else if (a == "--w") o.W = std::atoi(argv[++i]);
        else if (a == "--h") o.H = std::atoi(argv[++i]);
        else if (a == "--strip") o.strip = std::atoi(argv[++i]);
        else if (a == "--margin") o.margin = std::atoi(argv[++i]);
        else if (a == "--lum") o.lum = float(std::atof(argv[++i]));
        else if (a == "--ramp-from") rampFrom = argv[++i];
    }
    if (o.demDir.empty() || o.out.empty() || o.W <= 0 || o.H <= 0) {
        std::fprintf(stderr, "usage: geobake --dem-dir D [--naip-dir N] --epsg 26913 --e0 E --n1 N --w W --h H --out PREFIX\n"
                             "               [--strip ROWS [--margin M] --lum L --ramp-from BLOCK.vbcov]\n");
        return 1;
    }
    if (!rampFrom.empty()) {   // the eight colours of another bake's photograph (VBCOV03's header)
        FILE *f = std::fopen(rampFrom.c_str(), "rb");
        uint8_t hd[Sink::kCovHdr] = {};
        if (!f || std::fread(hd, sizeof hd, 1, f) != 1 || std::memcmp(hd, "VBCOV03", 7) != 0) {
            std::fprintf(stderr, "geobake: %s is not a VBCOV03\n", rampFrom.c_str());
            return 1;
        }
        std::fclose(f);
        std::memcpy(&o.rampCount, hd + 8 + 8 + 6 * 8, 4);
        std::memcpy(o.ramp, hd + 8 + 8 + 6 * 8 + 4, 30);
        std::printf("ramp     from %s (%d colours)\n", rampFrom.c_str(), o.rampCount);
    }
    if (o.strip > 0 && (o.lum <= 0.0f || o.rampCount != 8)) {
        std::fprintf(stderr, "geobake: --strip needs --lum and --ramp-from (the whole block's numbers)\n");
        return 1;
    }
    GDALAllRegister();
    CPLSetConfigOption("GDAL_CACHEMAX", "2048");
    Sink sink;
    if (!sink.open(o)) {
        std::fprintf(stderr, "geobake: cannot write %s.vbdem / .vbcov\n", o.out.c_str());
        return 1;
    }
    uint8_t ramp[30] = {};
    const int rows = o.strip > 0 ? o.strip : o.H;
    for (int s0 = 0; s0 < o.H; s0 += rows) {
        const int s1 = std::min(o.H, s0 + rows);
        const int a = o.strip > 0 ? std::max(0, s0 - o.margin) : 0, b = o.strip > 0 ? std::min(o.H, s1 + o.margin) : o.H;
        if (o.strip > 0) std::printf("== strip rows %d..%d of %d (read %d..%d)\n", s0, s1, o.H, a, b);
        if (bake(o, o.n1 - a, b - a, a, s0 - a, s1 - a, sink, ramp) != 0) return 1;
    }
    sink.finish(o, ramp, 8);
    return 0;
}
