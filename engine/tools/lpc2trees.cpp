// lpc2trees.cpp -- USGS 3DEP lidar point clouds into the engine's .vbtrees,
// on a block that rocky2vb laid out (tools/rockybridge/rocky2vb.cpp).
//
//   g++ -std=c++20 -O2 -pthread tools/lpc2trees.cpp -o tools/lpc2trees.exe
//   tools/lpc2trees.exe LAZ_DIR BLOCK_PREFIX LAT0 LON0 SIZE_M OUT.vbtrees [options]
//
//   L=C:/voxelbit/source/tahoe/lpc  D=C:/voxelbit/source/tahoe/dem
//   tools/lpc2trees.exe $L/laz assets/dem/tahoe 38.948 -120.127 6000 assets/dem/forest.vbtrees
//       --join-dx 5000 --joined assets/dem/forest --shift 0.45 -0.05 --work $L --csv $L/tahoe_trees.csv
//       --dem-tif $D/USGS_1M_10_x74y432_CA_SierraNevada_B22.tif --dem-tif $D/USGS_1M_10_x75y432_CA_SierraNevada_B22.tif
//
// (tools/lpcfetch.py fetches the LAZ; --reuse re-detects from the cache.)
//
// LAT0 LON0 SIZE_M are rocky2vb's own arguments for the block (SIZE_M may be
// "WxH"). BLOCK_PREFIX.vbdem / .vbcov are what rocky2vb wrote for it.
//
// THE PROJECTION. rockybridge lays a block out on
//   +proj=tmerc +lat_0=LAT0 +lon_0=LON0 +k=1 +x_0=0 +y_0=0 +datum=WGS84
// (rockybridge.cpp, localSRS), x east and y NORTH, the square spanning
// [-SIZE/2, SIZE/2]; grid cell (i, j) is centred at x = -SIZE/2 + (i+0.5)*step,
// y = SIZE/2 - (j+0.5)*step. So "metres east / south of the grid's north-west
// corner" -- the .vbtrees coordinates -- are gx = x + SIZE/2, gz = SIZE/2 - y.
// The point clouds are NAD83(2011) / UTM zone N (read from the LAS WKT). The
// chain is UTM -> lon/lat (inverse TM, zone meridian, k0 0.9996) -> local TM
// (forward, k 1). NAD83(2011) is taken AS WGS84 (no datum shift): that is what
// PROJ did when Rocky put the 1 m DEM (also NAD83(2011)) onto the block, and
// the verification below measures whatever is left.
//
// THE VERIFICATION, BEFORE ANYTHING IS WRITTEN. Ground returns (class 2) are
// transformed the same way and compared with the block's .vbdem at that spot.
// A wrong zone, a swapped axis or a half-cell slip still gives plausible
// numbers everywhere; it does not give centimetres against the DEM that was
// interpolated from these very points. Reported: median and p90 |dz| (all, and
// on slopes over 30%, where a horizontal slip shows), and the horizontal shift
// that minimises the median (grid search +-3 m, 0.1 m). The .vbtrees is NOT
// written if the median exceeds --max-dz (default 0.5 m) or the best shift is
// more than 0.5 m, unless --force. --shift DX DZ applies a correction: the
// points stay where the projection puts them and the BLOCK is read at
// (x + DX, z + DZ) -- trees are written where the engine's ground has them.
//
// --dem-tif is the CONTROL: the same returns against the source 3DEP GeoTIFF in
// UTM, no reprojection. Tahoe, 2026-09-27 (CA_SierraNevada_B22, 823k returns):
//   vs the GeoTIFFs      median |dz| 0.028-0.031 m, best shift 0.0, 0.0
//   vs tahoe.vbdem       median 0.118 m, p90 0.438; least squares: the block sits
//                        +0.45 m EAST, -0.05 m south of the true position
//                        (+0.5 over the x74 GeoTIFF, +0.2-0.4 over x75)
//   with --shift 0.45 -0.05: median 0.088 m, p90 0.321, residual shift 0.0
// So the series here is exact (it also matches rocky2vb's PROJ corner to 0.03 mm
// and PDAL's tile corners to 1 mm); the half metre is Rocky's own resampling of
// the GeoTIFFs onto the block, and the engine's ground is what trees stand on.
//
// THE TREES (the method, and why):
//  1. CANOPY TOP: the highest return of the canopy classes (default 1,3,4,5 --
//     USGS QL1 deliveries often leave vegetation as class 1) in each 0.5 m
//     cell. Noise (7, 18), withheld points, water (9), buildings (6) and
//     everything else are dropped.
//  2. GROUND: the block's own .vbdem (bilinear), i.e. the engine's ground, so a
//     height is what the tree will stand on in the game; in the padding round
//     the block, the mean of class-2 returns a 1 m cell.
//  3. CHM = top - ground. Over 60 m is a cliff-face artefact (swiss2raw found
//     341 m "trees") -> 0; the tallest Sierra conifers are ~60-80 m but none
//     grow in this block's 1,900-2,840 m. --max-chm M moves the cut (the Hoh
//     rain forest, 2026-10-01: its Sitka spruce and Douglas-fir reach 80-90 m,
//     so --max-chm 95 there). Empty cells with >= 5 of 8 canopy
//     neighbours take their mean; then a 3x3 binomial smooth.
//  4. TOPS: local maxima of the smoothed CHM >= 2 m inside a circular window of
//     radius 0.8 + 0.12 h m (a variable window after Popescu & Wynne 2004;
//     their all-species crown-width fit CW = 2.51 + 0.009 h^2 is wider than
//     Sierra fir/lodgepole crowns past 20 m, so the linear conifer ratio
//     swiss2raw used, a touch wider). Height = the raw CHM max within 0.5 m.
//  5. CROWN RADIUS: 16 rays from the top over the smoothed CHM, each stopped
//     where the canopy falls below half the top height OR climbs 0.5 m out of
//     its lowest point so far (the saddle into a neighbour's crown), capped at
//     0.3 h + 1 m; the mean ray length, at least 0.5 m.
//  6. KEPT when inside the block, not on Water in the .vbcov, not on a 1 m
//     cell with class-9 returns, and not a HARD SURFACE: the multi-return
//     share round the top (pulses that went on through, which a crown has and
//     rock or a roof does not) must be >= --min-multi (0.10) everywhere and
//     >= --min-multi-steep (0.20) on Rock cover or ground steeper than 0.6.
//     --wet-crowns (2026-09-28, the cypress swamp) keeps the tops over water:
//     in a swamp a crown standing in the water IS the forest -- bald cypress
//     and tupelo -- and open water has no canopy returns to invent one from.
//
// THE OTHER LAYERS (the Kebler prototype, 2026-10-10, user: "what about the bushes
// from the lidar? ... populate the ground with real lidar data"), from the same
// cached rasters (--reuse), written to OUT instead of trees:
//   --layer shrubs  the tops 0.5..2 m (smoothed; raw max under 2.2 m) -- a bush, not
//                   a tree -- that stand on LEAVES: the block's NDVI (geobake's
//                   <prefix>.vbndvi, NAIP's near infrared) >= 0.15 round the top.
//                   Under ~1.5 m a pulse cannot come back twice off one bush, so the
//                   multi-return share cannot tell a bush from a boulder; the
//                   photograph's infrared can. Written as a VBTREE1.
//   --layer rocks   THE HARD BUMPS: every 0.5 m cell of the block whose highest
//                   return stands 0.2..6 m over the ground on bare ground (NDVI
//                   under 0.15), with few second returns (under 0.25), not on water
//                   and not on a cliff (slope under 0.8), and with at least 3 of its
//                   8 neighbours the same (a lone cell is a bird or noise). Written
//                   as a VBROCK1 window (tools/rock2tiles), its corner at the block's
//                   NW + --origin DX DZ (WORLD metres: the windows go in as they are).
//
// Big intermediate: each .laz is decompressed by tools/laz2las.exe into
// --work/las_tmp and deleted as soon as it is read. The rasters are cached in
// --work/lpc2trees.cache so a second run (--reuse) re-detects without the LAZ.
#include <algorithm>
#include <array>
#include <atomic>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <mutex>
#include <process.h>
#include <string>
#include <thread>
#include <vector>
#define NOMINMAX
#define WIN32_LEAN_AND_MEAN
#include <windows.h>   // (laz2las on a pipe -- spawnLazPipe)
#include <fcntl.h>
#include <io.h>

namespace fs = std::filesystem;

namespace {

// -- TRANSVERSE MERCATOR (Snyder's series, GRS80/WGS84 ellipsoid) ------------
constexpr double kA = 6378137.0;
constexpr double kF = 1.0 / 298.257223563;   // GRS80's 298.257222101 moves nothing here by 0.1 mm
constexpr double kE2 = kF * (2.0 - kF);
constexpr double kPi = 3.14159265358979323846;
constexpr double kD2R = kPi / 180.0;

double meridianArc(double phi) {
    const double e4 = kE2 * kE2, e6 = e4 * kE2;
    return kA * ((1.0 - kE2 / 4 - 3 * e4 / 64 - 5 * e6 / 256) * phi - (3 * kE2 / 8 + 3 * e4 / 32 + 45 * e6 / 1024) * std::sin(2 * phi) +
                 (15 * e4 / 256 + 45 * e6 / 1024) * std::sin(4 * phi) - (35 * e6 / 3072) * std::sin(6 * phi));
}

struct TM {
    double lat0 = 0, lon0 = 0, k0 = 1, fe = 0, fn = 0, M0 = 0;
    TM() = default;
    TM(double la0, double lo0, double k, double e, double n) : lat0(la0), lon0(lo0), k0(k), fe(e), fn(n), M0(meridianArc(la0 * kD2R)) {}
    void fwd(double lonDeg, double latDeg, double *x, double *y) const {
        const double phi = latDeg * kD2R, lam = (lonDeg - lon0) * kD2R;
        const double ep2 = kE2 / (1.0 - kE2);
        const double sp = std::sin(phi), cp = std::cos(phi), tp = std::tan(phi);
        const double N = kA / std::sqrt(1.0 - kE2 * sp * sp), T = tp * tp, C = ep2 * cp * cp, A = lam * cp;
        const double M = meridianArc(phi);
        const double A2 = A * A, A3 = A2 * A, A4 = A3 * A, A5 = A4 * A, A6 = A5 * A;
        *x = fe + k0 * N * (A + (1 - T + C) * A3 / 6 + (5 - 18 * T + T * T + 72 * C - 58 * ep2) * A5 / 120);
        *y = fn + k0 * (M - M0 + N * tp * (A2 / 2 + (5 - T + 9 * C + 4 * C * C) * A4 / 24 + (61 - 58 * T + T * T + 600 * C - 330 * ep2) * A6 / 720));
    }
    void inv(double x, double y, double *lonDeg, double *latDeg) const {
        const double ep2 = kE2 / (1.0 - kE2), e4 = kE2 * kE2, e6 = e4 * kE2;
        const double M = M0 + (y - fn) / k0;
        const double mu = M / (kA * (1.0 - kE2 / 4 - 3 * e4 / 64 - 5 * e6 / 256));
        const double e1 = (1.0 - std::sqrt(1.0 - kE2)) / (1.0 + std::sqrt(1.0 - kE2));
        const double e1_2 = e1 * e1, e1_3 = e1_2 * e1, e1_4 = e1_3 * e1;
        const double p1 = mu + (3 * e1 / 2 - 27 * e1_3 / 32) * std::sin(2 * mu) + (21 * e1_2 / 16 - 55 * e1_4 / 32) * std::sin(4 * mu) +
                          (151 * e1_3 / 96) * std::sin(6 * mu) + (1097 * e1_4 / 512) * std::sin(8 * mu);
        const double sp = std::sin(p1), cp = std::cos(p1), tp = std::tan(p1);
        const double C1 = ep2 * cp * cp, T1 = tp * tp;
        const double N1 = kA / std::sqrt(1.0 - kE2 * sp * sp);
        const double R1 = kA * (1.0 - kE2) / std::pow(1.0 - kE2 * sp * sp, 1.5);
        const double D = (x - fe) / (N1 * k0);
        const double D2 = D * D, D3 = D2 * D, D4 = D3 * D, D5 = D4 * D, D6 = D5 * D;
        const double phi = p1 - (N1 * tp / R1) * (D2 / 2 - (5 + 3 * T1 + 10 * C1 - 4 * C1 * C1 - 9 * ep2) * D4 / 24 +
                                                  (61 + 90 * T1 + 298 * C1 + 45 * T1 * T1 - 252 * ep2 - 3 * C1 * C1) * D6 / 720);
        const double lam = (D - (1 + 2 * T1 + C1) * D3 / 6 + (5 - 2 * C1 + 28 * T1 - 3 * C1 * C1 + 8 * ep2 + 24 * T1 * T1) * D5 / 120) / cp;
        *latDeg = phi / kD2R;
        *lonDeg = lon0 + lam / kD2R;
    }
};

// -- STATE PLANE (2026-09-27: Pachaug, Connecticut / Rhode Island) -------------
// The CT and RI statewide lidar is NAD83(2011) State Plane in US survey feet,
// not UTM: Connecticut (EPSG 6434) is a Lambert conformal conic on two
// standard parallels, Rhode Island (EPSG 6568) a transverse Mercator. Snyder's
// ellipsoidal LCC (Map Projections -- A Working Manual, 15-1..15-11), on the
// same ellipsoid constants as TM above (GRS80 and WGS84 differ by 0.1 mm here).
struct LCC {
    double lon0 = 0, fe = 0, fn = 0, n = 1, F = 1, rho0 = 0;
    static double mfun(double phi) { return std::cos(phi) / std::sqrt(1.0 - kE2 * std::sin(phi) * std::sin(phi)); }
    static double tfun(double phi) {
        const double e = std::sqrt(kE2), es = e * std::sin(phi);
        return std::tan(kPi / 4 - phi / 2) / std::pow((1.0 - es) / (1.0 + es), e / 2);
    }
    LCC() = default;
    LCC(double lat1, double lat2, double lat0, double lo0, double e, double nn) : lon0(lo0), fe(e), fn(nn) {
        const double p1 = lat1 * kD2R, p2 = lat2 * kD2R, p0 = lat0 * kD2R;
        n = (std::log(mfun(p1)) - std::log(mfun(p2))) / (std::log(tfun(p1)) - std::log(tfun(p2)));
        F = mfun(p1) / (n * std::pow(tfun(p1), n));
        rho0 = kA * F * std::pow(tfun(p0), n);
    }
    void fwd(double lonDeg, double latDeg, double *x, double *y) const {
        const double rho = kA * F * std::pow(tfun(latDeg * kD2R), n), th = n * (lonDeg - lon0) * kD2R;
        *x = fe + rho * std::sin(th);
        *y = fn + rho0 - rho * std::cos(th);
    }
    void inv(double x, double y, double *lonDeg, double *latDeg) const {
        const double dx = x - fe, dy = rho0 - (y - fn);
        const double rho = std::copysign(std::sqrt(dx * dx + dy * dy), n);
        const double th = std::atan2(dx, dy);
        const double t = std::pow(rho / (kA * F), 1.0 / n), e = std::sqrt(kE2);
        double phi = kPi / 2 - 2 * std::atan(t);
        for (int i = 0; i < 12; ++i) {
            const double es = e * std::sin(phi);
            phi = kPi / 2 - 2 * std::atan(t * std::pow((1.0 - es) / (1.0 + es), e / 2));
        }
        *latDeg = phi / kD2R;
        *lonDeg = lon0 + th / n / kD2R;
    }
};
// The point cloud's own CRS: UTM (metres), or a state plane in US survey feet.
// fwd/inv work in the SOURCE's units; `unit` is metres per source unit, which
// also scales every z (NAVD88 heights in US survey feet on CT/RI).
// ellipsoidal ALBERS EQUAL AREA (Snyder 14-1..14-21), for EPSG 6350 NAD83(2011) /
// Conus Albers -- the USGS's CO_WestCentral_2019 delivery (the Kebler prototype,
// 2026-10-10): parallels 29.5 / 45.5, origin 23 N 96 W, no false origin.
struct ALB {
    double lon0 = 0, fe = 0, fn = 0, n = 1, C = 0, rho0 = 0;
    static double e() { return std::sqrt(kE2); }
    static double qf(double phi) {
        const double s = std::sin(phi), es = e() * s;
        return (1.0 - kE2) * (s / (1.0 - kE2 * s * s) - (1.0 / (2.0 * e())) * std::log((1.0 - es) / (1.0 + es)));
    }
    static double mf(double phi) { const double s = std::sin(phi); return std::cos(phi) / std::sqrt(1.0 - kE2 * s * s); }
    ALB() = default;
    ALB(double lat1, double lat2, double lat0, double lo0, double e0, double n0) : lon0(lo0), fe(e0), fn(n0) {
        const double p1 = lat1 * kD2R, p2 = lat2 * kD2R, p0 = lat0 * kD2R;
        const double m1 = mf(p1), m2 = mf(p2), q1 = qf(p1), q2 = qf(p2), q0 = qf(p0);
        n = (m1 * m1 - m2 * m2) / (q2 - q1);
        C = m1 * m1 + n * q1;
        rho0 = kA * std::sqrt(C - n * q0) / n;
    }
    void fwd(double lonDeg, double latDeg, double *x, double *y) const {
        const double rho = kA * std::sqrt(C - n * qf(latDeg * kD2R)) / n, th = n * (lonDeg - lon0) * kD2R;
        *x = fe + rho * std::sin(th);
        *y = fn + rho0 - rho * std::cos(th);
    }
    void inv(double x, double y, double *lonDeg, double *latDeg) const {
        const double dx = x - fe, dy = rho0 - (y - fn);
        const double rho = std::sqrt(dx * dx + dy * dy), th = std::atan2(dx, dy);
        const double q = (C - rho * rho * n * n / (kA * kA)) / n;
        double phi = std::asin(std::clamp(q / 2.0, -1.0, 1.0));
        for (int i = 0; i < 8; ++i) {
            const double s = std::sin(phi), es = e() * s, w = 1.0 - kE2 * s * s;
            phi += w * w / (2.0 * std::cos(phi)) *
                   (q / (1.0 - kE2) - s / w + (1.0 / (2.0 * e())) * std::log((1.0 - es) / (1.0 + es)));
        }
        *latDeg = phi / kD2R;
        *lonDeg = lon0 + th / n / kD2R;
    }
};

struct SrcProj {
    int kind = 0;   // 0 TM, 1 LCC, 2 Web Mercator (EPSG 3857, the USGS Entwine tiles), 3 Albers (EPSG 6350)
    TM tm;
    LCC lcc;
    ALB alb;
    double unit = 1.0;
    void fwd(double lonDeg, double latDeg, double *x, double *y) const {
        double mx, my;
        if (kind == 3) alb.fwd(lonDeg, latDeg, &mx, &my);
        else if (kind == 2) {
            constexpr double R = 6378137.0, D = 3.14159265358979323846 / 180.0;
            mx = R * lonDeg * D, my = R * std::log(std::tan(0.25 * 3.14159265358979323846 + 0.5 * latDeg * D));
        } else if (kind == 1) lcc.fwd(lonDeg, latDeg, &mx, &my);
        else tm.fwd(lonDeg, latDeg, &mx, &my);
        *x = mx / unit, *y = my / unit;
    }
    void inv(double x, double y, double *lonDeg, double *latDeg) const {
        if (kind == 3) alb.inv(x * unit, y * unit, lonDeg, latDeg);
        else if (kind == 2) {
            constexpr double R = 6378137.0, Rd = 180.0 / 3.14159265358979323846;
            *lonDeg = x * unit / R * Rd, *latDeg = 90.0 - 2.0 * std::atan(std::exp(-y * unit / R)) * Rd;
        } else if (kind == 1) lcc.inv(x * unit, y * unit, lonDeg, latDeg);
        else tm.inv(x * unit, y * unit, lonDeg, latDeg);
    }
};
constexpr double kFtUS = 1200.0 / 3937.0;
// --src: utm (default, the zone from the block's centre), ct-ftus, ri-ftus, nc-ftus, sc-ft.
std::string gSrc = "utm";   // ...or merc
// --min-h: the lowest crown kept, metres (2 = a tree; the arctic's shrubs want 0.5).
float gMinH = 2.0f;
bool gAssumeUtm = false;
// --fill-tag STR: A SECOND SURVEY THAT ONLY FILLS HOLES (Lake Tahoe 2026-10-14, user: "there seems to be missing lidar
// data here" -- a bare slope of Mt Rose with straight edges): tiles whose name holds STR are read into a grid of their
// own, and only the 1 m cells where the other tiles left NO return at all take theirs. CA_SierraNevada_B22's tile
// 11SKD4847 is half flown; NV_USFSR4_D23 flew the rest -- but "one project a place" kept D23's tiles out by B22's
// bounding boxes, so the hole stayed bare. Per cell, not per tile: no seam where both flew.
std::string gFillTag;
bool gUtmBlock = false;          // --utm-block E0 N1: see Xform::utmBlock
// --utm-zone N: THE BLOCK'S OWN ZONE (2026-10-12, user: "im noticing trees are not here"): with --utm-block the block is
// one UTM grid (geobake's) -- Tahoe's is zone 10 across all 40 km -- but the zone was taken from each WINDOW's own
// longitude, so every window east of -120 deg called itself zone 11, put each point ~38 km off and kept none: the
// Nevada shore and the Carson Range came out with no trees, shrubs or rocks at all. 0: from the longitude, as before.
int gUtmZone = 0;
double gUtmE0 = 0, gUtmN1 = 0;   // see the zone check where a tile is read
double gZUnit = 1.0;

// -- THE BLOCK ----------------------------------------------------------------
#pragma pack(push, 1)
struct DemHd { char magic[8]; int32_t w, h; double olon, olat, slon, slat, mx, my; float minM, maxM; int32_t pad[8]; };
struct CovHd { char magic[8]; int32_t w, h; double olon, olat, slon, slat, mx, my; int32_t rampCount; uint8_t ramp[30]; int32_t pad[28]; };
#pragma pack(pop)
static_assert(sizeof(DemHd) == 104 && sizeof(CovHd) == 210, "header layout");

struct Block {
    DemHd dh{};
    std::vector<float> h;
    std::vector<uint8_t> cov;   // class << 4 | ramp
    std::vector<uint8_t> ndvi;  // <prefix>.vbndvi, (ndvi + 1) * 127.5 a cell (empty: none)
    int W = 0, H = 0;
    double step = 1;
    // --shift: where a TRUE position (gx, gz) is found in this grid. Every
    // read of the block goes through it; the points never move.
    double offX = 0, offZ = 0;
    // Bilinear on cell centres; gx, gz metres from the NW corner.
    float at(double gx, double gz) const {
        const double fx = (gx + offX) / step - 0.5, fz = (gz + offZ) / step - 0.5;
        int i = int(std::floor(fx)), j = int(std::floor(fz));
        double tx = fx - i, tz = fz - j;
        if (i < 0) { i = 0; tx = 0; }
        if (j < 0) { j = 0; tz = 0; }
        if (i >= W - 1) { i = W - 2; tx = 1; }
        if (j >= H - 1) { j = H - 2; tz = 1; }
        const float *r0 = &h[size_t(j) * size_t(W)], *r1 = r0 + W;
        return float((r0[i] * (1 - tx) + r0[i + 1] * tx) * (1 - tz) + (r1[i] * (1 - tx) + r1[i + 1] * tx) * tz);
    }
    int cls(double gx, double gz) const {
        const int i = int(std::floor((gx + offX) / step)), j = int(std::floor((gz + offZ) / step));
        if (i < 0 || j < 0 || i >= W || j >= H || cov.empty()) return 0;
        return cov[size_t(j) * size_t(W) + size_t(i)] >> 4;
    }
    // the NDVI round (gx, gz): the MEAN over r cells each way (-2: no map)
    float nd(double gx, double gz, int r = 0) const {
        if (ndvi.empty()) return -2.0f;
        const int i = int(std::floor((gx + offX) / step)), j = int(std::floor((gz + offZ) / step));
        float s = 0;
        int c = 0;
        for (int b = -r; b <= r; ++b)
            for (int a = -r; a <= r; ++a) {
                const int u = i + a, v = j + b;
                if (u < 0 || v < 0 || u >= W || v >= H) continue;
                s += float(ndvi[size_t(v) * size_t(W) + size_t(u)]) / 127.5f - 1.0f;
                ++c;
            }
        return c ? s / float(c) : -2.0f;
    }
};
enum : int { Forest = 1, Meadow = 2, Rock = 3, Snow = 4, Water = 5 };

bool loadBlock(const std::string &prefix, Block *b) {
    FILE *f = std::fopen((prefix + ".vbdem").c_str(), "rb");
    if (!f) return false;
    if (std::fread(&b->dh, sizeof b->dh, 1, f) != 1) { std::fclose(f); return false; }
    b->W = b->dh.w; b->H = b->dh.h; b->step = b->dh.mx;
    const size_t n = size_t(b->W) * size_t(b->H);
    b->h.resize(n);
    const size_t got = std::fread(b->h.data(), 4, n, f);
    std::fclose(f);
    if (got != n) return false;
    f = std::fopen((prefix + ".vbcov").c_str(), "rb");
    if (f) {
        CovHd ch{};
        if (std::fread(&ch, sizeof ch, 1, f) == 1 && ch.w == b->W && ch.h == b->H) {
            b->cov.resize(n);
            if (std::fread(b->cov.data(), 1, n, f) != n) b->cov.clear();
        }
        std::fclose(f);
    }
    f = std::fopen((prefix + ".vbndvi").c_str(), "rb");
    if (f) {
        char mg[8] = {};
        int32_t wh[2] = {};
        if (std::fread(mg, 8, 1, f) == 1 && std::memcmp(mg, "VBNDVI1", 7) == 0 && std::fread(wh, 4, 2, f) == 2 && wh[0] == b->W &&
            wh[1] == b->H) {
            b->ndvi.resize(n);
            if (std::fread(b->ndvi.data(), 1, n, f) != n) b->ndvi.clear();
        }
        std::fclose(f);
    }
    return true;
}

// -- THE SOURCE DEM, for the control check (--dem-tif) ---------------------
// A 3DEP 1 m GeoTIFF: float32, LZW, floating-point predictor (3), 512 px tiles,
// PixelIsArea, tie point = the NW corner of pixel (0,0). Comparing ground
// returns with it in UTM, no reprojection at all, says what the DATA agree to;
// the .vbdem comparison then says what Rocky's reprojection added.
bool lzwDecode(const uint8_t *in, size_t n, uint8_t *out, size_t outN) {
    std::vector<uint16_t> prefix(4096);
    std::vector<uint8_t> suffix(4096), first(4096), stack(4096);
    for (int i = 0; i < 256; ++i) { prefix[size_t(i)] = 0xFFFF; suffix[size_t(i)] = uint8_t(i); first[size_t(i)] = uint8_t(i); }
    int next = 258, width = 9, prev = -1;
    size_t pos = 0, o = 0;
    const size_t nbits = n * 8;
    while (pos + size_t(width) <= nbits) {
        const size_t byte = pos >> 3;
        const int bit = int(pos & 7);
        uint32_t chunk = 0;
        for (int k = 0; k < 3; ++k) chunk = (chunk << 8) | (byte + size_t(k) < n ? in[byte + size_t(k)] : 0);
        const int code = int((chunk >> (24 - bit - width)) & ((1u << width) - 1));
        pos += size_t(width);
        if (code == 256) { next = 258; width = 9; prev = -1; continue; }
        if (code == 257) break;
        uint8_t firstByte;
        if (code < next) firstByte = first[size_t(code)];
        else if (prev >= 0) firstByte = first[size_t(prev)];
        else return false;
        if (prev >= 0 && next < 4096) {
            prefix[size_t(next)] = uint16_t(prev); suffix[size_t(next)] = firstByte; first[size_t(next)] = first[size_t(prev)]; ++next;
        }
        int sp = 0;
        for (int k = code;;) { stack[size_t(sp++)] = suffix[size_t(k)]; if (k < 256) break; k = prefix[size_t(k)]; }
        while (sp > 0 && o < outN) out[o++] = stack[size_t(--sp)];
        prev = code;
        if (next + 1 >= (1 << width) && width < 12) ++width;
    }
    return o == outN;
}

struct DemTif {
    int W = 0, H = 0;
    double e0 = 0, n0 = 0, px = 1;   // NW corner of pixel (0,0), pixel size
    std::vector<float> v;
    bool load(const std::string &path) {
        FILE *f = std::fopen(path.c_str(), "rb");
        if (!f) return false;
        _fseeki64(f, 0, SEEK_END);
        const int64_t sz = _ftelli64(f);
        _fseeki64(f, 0, SEEK_SET);
        std::vector<uint8_t> d(static_cast<size_t>(sz));
        const bool rd = std::fread(d.data(), 1, d.size(), f) == d.size();
        std::fclose(f);
        if (!rd || d[0] != 'I') return false;
        auto u16 = [&](size_t o) { uint16_t x; std::memcpy(&x, &d[o], 2); return x; };
        auto u32 = [&](size_t o) { uint32_t x; std::memcpy(&x, &d[o], 4); return x; };
        auto f64 = [&](size_t o) { double x; std::memcpy(&x, &d[o], 8); return x; };
        const size_t ifd = u32(4);
        int tw = 0, th = 0, comp = 0, pred = 1, nt = 0;
        size_t offAt = 0, cntAt = 0;
        for (int k = 0; k < u16(ifd); ++k) {
            const size_t e = ifd + 2 + 12 * size_t(k);
            const int tag = u16(e), typ = u16(e + 2);
            const uint32_t cnt = u32(e + 4), val = typ == 3 ? u16(e + 8) : u32(e + 8);
            if (tag == 256) W = int(val);
            else if (tag == 257) H = int(val);
            else if (tag == 259) comp = int(val);
            else if (tag == 317) pred = int(val);
            else if (tag == 322) tw = int(val);
            else if (tag == 323) th = int(val);
            else if (tag == 324) { offAt = cnt > 1 ? val : e + 8; nt = int(cnt); }
            else if (tag == 325) cntAt = cnt > 1 ? val : e + 8;
            else if (tag == 33550) px = f64(val);
            else if (tag == 33922) { e0 = f64(val + 24); n0 = f64(val + 32); }
        }
        if (comp != 5 || pred != 3 || tw <= 0) { std::fprintf(stderr, "%s: want LZW + float predictor, tiled\n", path.c_str()); return false; }
        v.assign(size_t(W) * size_t(H), NAN);
        const int across = (W + tw - 1) / tw;
        std::vector<uint8_t> tile(size_t(tw) * size_t(th) * 4);
        for (int t = 0; t < nt; ++t) {
            if (!lzwDecode(&d[u32(offAt + 4 * size_t(t))], u32(cntAt + 4 * size_t(t)), tile.data(), tile.size())) return false;
            const int tx = (t % across) * tw, ty = (t / across) * th;
            for (int r = 0; r < th; ++r) {
                uint8_t *row = &tile[size_t(r) * size_t(tw) * 4];
                for (int q = 1; q < tw * 4; ++q) row[q] = uint8_t(row[q] + row[q - 1]);
                if (ty + r >= H) continue;
                for (int q = 0; q < tw && tx + q < W; ++q) {
                    uint8_t b[4];
                    for (int p = 0; p < 4; ++p) b[3 - p] = row[size_t(p) * size_t(tw) + size_t(q)];   // plane 0 is the MSB
                    float x;
                    std::memcpy(&x, b, 4);
                    v[size_t(ty + r) * size_t(W) + size_t(tx + q)] = x > -1e5f ? x : NAN;
                }
            }
        }
        return true;
    }
    // Bilinear on pixel centres; NaN outside or on nodata.
    float at(double e, double n) const {
        const double fx = (e - e0) / px - 0.5, fy = (n0 - n) / px - 0.5;
        const int i = int(std::floor(fx)), j = int(std::floor(fy));
        if (i < 0 || j < 0 || i >= W - 1 || j >= H - 1) return NAN;
        const double tx = fx - i, ty = fy - j;
        const float *r0 = &v[size_t(j) * size_t(W)], *r1 = r0 + W;
        return float((r0[i] * (1 - tx) + r0[i + 1] * tx) * (1 - ty) + (r1[i] * (1 - tx) + r1[i + 1] * tx) * ty);
    }
};

// -- LAS ----------------------------------------------------------------------
struct LasInfo {
    int major = 0, minor = 0, fmt = 0, recLen = 0;
    uint16_t day = 0, year = 0, globalEnc = 0;
    uint32_t dataOff = 0;
    uint64_t n = 0;
    double sc[3]{}, of[3]{}, mn[3]{}, mx[3]{};
    std::string wkt;
};

bool readLasHeader(FILE *f, LasInfo &L) {
    uint8_t h[375] = {0};
    std::fseek(f, 0, SEEK_SET);
    if (std::fread(h, 1, 227, f) != 227 || std::memcmp(h, "LASF", 4) != 0) return false;
    auto u16 = [&](int o) { uint16_t v; std::memcpy(&v, h + o, 2); return v; };
    auto u32 = [&](int o) { uint32_t v; std::memcpy(&v, h + o, 4); return v; };
    auto u64 = [&](int o) { uint64_t v; std::memcpy(&v, h + o, 8); return v; };
    auto f64 = [&](int o) { double v; std::memcpy(&v, h + o, 8); return v; };
    L.globalEnc = u16(6);
    L.major = h[24]; L.minor = h[25];
    L.day = u16(90); L.year = u16(92);
    const uint16_t hdrSize = u16(94);
    L.dataOff = u32(96);
    const uint32_t nVlr = u32(100);
    L.fmt = h[104] & 0x3F;
    L.recLen = u16(105);
    L.n = u32(107);
    for (int k = 0; k < 3; ++k) { L.sc[k] = f64(131 + 8 * k); L.of[k] = f64(155 + 8 * k); }
    L.mx[0] = f64(179); L.mn[0] = f64(187); L.mx[1] = f64(195); L.mn[1] = f64(203); L.mx[2] = f64(211); L.mn[2] = f64(219);
    uint64_t evlrStart = 0;
    uint32_t nEvlr = 0;
    if (L.major == 1 && L.minor >= 4 && hdrSize >= 375) {
        std::fseek(f, 0, SEEK_SET);
        if (std::fread(h, 1, 375, f) != 375) return false;
        evlrStart = u64(235); nEvlr = u32(243);
        const uint64_t n64 = u64(247);
        if (n64) L.n = n64;
    }
    // VLRs: the OGC WKT (LASF_Projection 2112) names the CRS.
    std::fseek(f, long(hdrSize), SEEK_SET);
    for (uint32_t v = 0; v < nVlr; ++v) {
        uint8_t vh[54];
        if (std::fread(vh, 1, 54, f) != 54) break;
        uint16_t rid, len;
        std::memcpy(&rid, vh + 18, 2);
        std::memcpy(&len, vh + 20, 2);
        std::string body(len, '\0');
        if (len && std::fread(body.data(), 1, len, f) != len) break;
        if (std::strncmp(reinterpret_cast<char *>(vh + 2), "LASF_Projection", 15) == 0 && rid == 2112) L.wkt = body.c_str();
    }
    if (L.wkt.empty() && nEvlr && evlrStart) {
        _fseeki64(f, int64_t(evlrStart), SEEK_SET);
        for (uint32_t v = 0; v < nEvlr; ++v) {
            uint8_t vh[60];
            if (std::fread(vh, 1, 60, f) != 60) break;
            uint16_t rid;
            uint64_t len;
            std::memcpy(&rid, vh + 18, 2);
            std::memcpy(&len, vh + 20, 8);
            if (std::strncmp(reinterpret_cast<char *>(vh + 2), "LASF_Projection", 15) == 0 && rid == 2112 && len < (1u << 20)) {
                std::string body(size_t(len), '\0');
                if (std::fread(body.data(), 1, size_t(len), f) == len) L.wkt = body.c_str();
                break;
            }
            _fseeki64(f, int64_t(len), SEEK_CUR);
        }
    }
    return L.recLen > 0;
}

// THE HEADER OFF A PIPE (laz2las <in> -, 2026-11-12 -- the bake's speed-ups: "implement all 5"): forward only, so the
// header and the VLRs up to the points are read once, in order, and nothing seeks. No EVLR (it is past the points) --
// the CRS then comes from the source .laz (readLas's wktFrom), as it always did for a tile whose WKT lives there.
bool readLasHeaderStream(FILE *f, LasInfo &L) {
    std::vector<uint8_t> h(375, 0);
    if (std::fread(h.data(), 1, 227, f) != 227 || std::memcmp(h.data(), "LASF", 4) != 0) return false;
    auto u16 = [&](int o) { uint16_t v; std::memcpy(&v, h.data() + o, 2); return v; };
    auto u32 = [&](int o) { uint32_t v; std::memcpy(&v, h.data() + o, 4); return v; };
    auto u64 = [&](int o) { uint64_t v; std::memcpy(&v, h.data() + o, 8); return v; };
    auto f64 = [&](int o) { double v; std::memcpy(&v, h.data() + o, 8); return v; };
    L.globalEnc = u16(6);
    L.major = h[24]; L.minor = h[25];
    L.day = u16(90); L.year = u16(92);
    const uint16_t hdrSize = u16(94);
    L.dataOff = u32(96);
    const uint32_t nVlr = u32(100);
    L.fmt = h[104] & 0x3F;
    L.recLen = u16(105);
    L.n = u32(107);
    for (int k = 0; k < 3; ++k) { L.sc[k] = f64(131 + 8 * k); L.of[k] = f64(155 + 8 * k); }
    L.mx[0] = f64(179); L.mn[0] = f64(187); L.mx[1] = f64(195); L.mn[1] = f64(203); L.mx[2] = f64(211); L.mn[2] = f64(219);
    size_t at = 227;
    if (hdrSize < 227 || L.dataOff < hdrSize) return false;
    if (L.major == 1 && L.minor >= 4 && hdrSize >= 375) {
        if (std::fread(h.data() + 227, 1, 375 - 227, f) != 375 - 227) return false;
        at = 375;
        const uint64_t n64 = u64(247);
        if (n64) L.n = n64;
    }
    // the rest up to the points: the header's own tail, then the VLRs
    std::vector<uint8_t> rest(size_t(L.dataOff) - at);
    if (!rest.empty() && std::fread(rest.data(), 1, rest.size(), f) != rest.size()) return false;
    size_t p = size_t(hdrSize) > at ? size_t(hdrSize) - at : 0;
    for (uint32_t v = 0; v < nVlr && p + 54 <= rest.size(); ++v) {
        uint16_t rid, len;
        std::memcpy(&rid, &rest[p + 18], 2);
        std::memcpy(&len, &rest[p + 20], 2);
        const char *uid = reinterpret_cast<const char *>(&rest[p + 2]);
        if (p + 54 + len > rest.size()) break;
        if (std::strncmp(uid, "LASF_Projection", 15) == 0 && rid == 2112)
            L.wkt = std::string(reinterpret_cast<const char *>(&rest[p + 54]), len).c_str();
        p += 54 + size_t(len);
    }
    return L.recLen > 0;
}

// laz2las <in> - with its stdout on a pipe this end reads (nothing else inherited: two tiles' decoders running at once
// must not each hold the other's pipe open, or neither ever sees its end). nullptr: the caller falls back to a file.
FILE *spawnLazPipe(const fs::path &exe, const fs::path &in, HANDLE *proc) {
    SECURITY_ATTRIBUTES sa{sizeof sa, nullptr, TRUE};
    HANDLE rd = nullptr, wr = nullptr;
    if (!CreatePipe(&rd, &wr, &sa, 1u << 22)) return nullptr;
    SetHandleInformation(rd, HANDLE_FLAG_INHERIT, 0);
    HANDLE nul = CreateFileA("NUL", GENERIC_READ | GENERIC_WRITE, FILE_SHARE_READ | FILE_SHARE_WRITE, &sa, OPEN_EXISTING, 0, nullptr);
    SIZE_T attrSize = 0;
    InitializeProcThreadAttributeList(nullptr, 1, 0, &attrSize);
    std::vector<uint8_t> attrBuf(attrSize);
    auto *attr = reinterpret_cast<LPPROC_THREAD_ATTRIBUTE_LIST>(attrBuf.data());
    HANDLE inherit[2] = {wr, nul};
    bool ok = nul != INVALID_HANDLE_VALUE && InitializeProcThreadAttributeList(attr, 1, 0, &attrSize) &&
              UpdateProcThreadAttribute(attr, 0, PROC_THREAD_ATTRIBUTE_HANDLE_LIST, inherit, sizeof inherit, nullptr, nullptr);
    PROCESS_INFORMATION pi{};
    if (ok) {
        STARTUPINFOEXA si{};
        si.StartupInfo.cb = sizeof si;
        si.StartupInfo.dwFlags = STARTF_USESTDHANDLES;
        si.StartupInfo.hStdInput = nul;
        si.StartupInfo.hStdOutput = wr;
        si.StartupInfo.hStdError = nul;   // (its progress: nobody reads it)
        std::string cmd = "\"" + exe.string() + "\" \"" + in.string() + "\" -";
        ok = CreateProcessA(nullptr, cmd.data(), nullptr, nullptr, TRUE, EXTENDED_STARTUPINFO_PRESENT | CREATE_NO_WINDOW,
                            nullptr, nullptr, &si.StartupInfo, &pi) != 0;
        DeleteProcThreadAttributeList(attr);
    }
    CloseHandle(wr);
    if (nul != INVALID_HANDLE_VALUE) CloseHandle(nul);
    if (!ok) { CloseHandle(rd); return nullptr; }
    CloseHandle(pi.hThread);
    const int fd = _open_osfhandle(intptr_t(rd), _O_RDONLY | _O_BINARY);
    FILE *f = fd >= 0 ? _fdopen(fd, "rb") : nullptr;
    if (!f) { TerminateProcess(pi.hProcess, 1); CloseHandle(pi.hProcess); if (fd < 0) CloseHandle(rd); else _close(fd); return nullptr; }
    std::setvbuf(f, nullptr, _IOFBF, 1u << 22);
    *proc = pi.hProcess;
    return f;
}

// "UTM zone 10N" in the WKT -> 10 (0 if none: refused rather than guessed).
int utmZoneFromWkt(const std::string &w) {
    const size_t p = w.find("UTM zone ");
    if (p == std::string::npos) return 0;
    const int z = std::atoi(w.c_str() + p + 9);
    const char hemi = w[p + 9 + (z >= 10 ? 2 : 1)];
    return hemi == 'N' ? z : 0;
}

// -- RASTERS ------------------------------------------------------------------
// Canopy raster, metres. 0.5 for dense QL1 (Tahoe: 17 first returns a m2);
// --cell 1 for a sparse QL2 flight (the Boundary Waters, MN_RainyLake_2020:
// 0.9 first returns a m2, so three 0.5 m cells in four held no return).
double kCell = 0.5;
constexpr int kPad = 40;        // metres of padding round the block (whole metres)

struct Grid {
    double sizeX = 0, sizeZ = 0;
    int W5 = 0, H5 = 0;         // 0.5 m cells over [-pad, size+pad)
    int W1 = 0, H1 = 0;         // 1 m cells over the same
    std::vector<float> top;     // highest canopy return, -inf none
    std::vector<float> gsum;    // class-2 z sum (1 m)
    std::vector<uint16_t> gcnt, water, nNG, nMulti;   // 1 m counters
    void init(double sx, double sz) {
        sizeX = sx; sizeZ = sz;
        W5 = int(std::lround((sx + 2 * kPad) / kCell)); H5 = int(std::lround((sz + 2 * kPad) / kCell));
        W1 = int(std::lround(sx + 2 * kPad)); H1 = int(std::lround(sz + 2 * kPad));
        top.assign(size_t(W5) * size_t(H5), -1e30f);
        const size_t n1 = size_t(W1) * size_t(H1);
        gsum.assign(n1, 0.0f); gcnt.assign(n1, 0); water.assign(n1, 0); nNG.assign(n1, 0); nMulti.assign(n1, 0);
    }
};

// UTM -> (gx, gz) through a 20 m lattice: the map is smooth to far below a
// millimetre over 20 m, and it spares ~1.5 G points two series each.
struct Lattice {
    double e0 = 0, n0 = 0, d = 20;
    int nx = 0, ny = 0;
    std::vector<double> gx, gz;
    bool at(double e, double n, double *ox, double *oz) const {
        const double fx = (e - e0) / d, fy = (n - n0) / d;
        const int i = int(std::floor(fx)), j = int(std::floor(fy));
        if (i < 0 || j < 0 || i >= nx - 1 || j >= ny - 1) return false;
        const double tx = fx - i, ty = fy - j;
        const size_t k = size_t(j) * size_t(nx) + size_t(i);
        *ox = (gx[k] * (1 - tx) + gx[k + 1] * tx) * (1 - ty) + (gx[k + nx] * (1 - tx) + gx[k + nx + 1] * tx) * ty;
        *oz = (gz[k] * (1 - tx) + gz[k + 1] * tx) * (1 - ty) + (gz[k + nx] * (1 - tx) + gz[k + nx + 1] * tx) * ty;
        return true;
    }
};

struct Xform {
    SrcProj utm;   // the point cloud's CRS (named for the UTM it usually is)
    TM local;
    double sizeX = 0, sizeZ = 0, shiftX = 0, shiftZ = 0;
    // --utm-block E0 N1 (2026-10-10, tools/geobake): the block IS the UTM grid
    // -- cell (i, j) spans E0+i.., N1-j.. -- so grid metres are plain offsets
    bool utmBlock = false;
    double ue0 = 0, un1 = 0;
    bool srcIsBlockUtm = true;   // false: the points are in another CRS (Albers): via lon/lat into blockTm
    TM blockTm;                  // the block's own UTM zone
    void exact(double e, double n, double *gx, double *gz) const {
        if (utmBlock) {
            if (!srcIsBlockUtm) {
                double lon, lat;
                utm.inv(e, n, &lon, &lat);
                blockTm.fwd(lon, lat, &e, &n);
            }
            *gx = e - ue0 + shiftX;
            *gz = un1 - n + shiftZ;
            return;
        }
        double lon, lat, x, y;
        utm.inv(e, n, &lon, &lat);
        local.fwd(lon, lat, &x, &y);
        *gx = x + sizeX * 0.5 + shiftX;
        *gz = sizeZ * 0.5 - y + shiftZ;
    }
    void toUtm(double gx, double gz, double *e, double *n) const {
        if (utmBlock) {
            *e = gx - shiftX + ue0;
            *n = un1 - (gz - shiftZ);
            if (!srcIsBlockUtm) {
                double lon, lat;
                blockTm.inv(*e, *n, &lon, &lat);
                utm.fwd(lon, lat, e, n);
            }
            return;
        }
        double lon, lat;
        local.inv(gx - shiftX - sizeX * 0.5, sizeZ * 0.5 - (gz - shiftZ), &lon, &lat);
        utm.fwd(lon, lat, e, n);
    }
};

template <class T>
void atomicMax(T &slot, T v) {
    std::atomic_ref<T> a(slot);
    T cur = a.load(std::memory_order_relaxed);
    while (v > cur && !a.compare_exchange_weak(cur, v, std::memory_order_relaxed)) {}
}

struct Stats {
    uint64_t points = 0, inGrid = 0, inBlock = 0, firstInBlock = 0, withheld = 0;
    uint64_t byClass[256] = {0};
    double gpsMin = 1e300, gpsMax = -1e300;
    void add(const Stats &o) {
        points += o.points; inGrid += o.inGrid; inBlock += o.inBlock; firstInBlock += o.firstInBlock; withheld += o.withheld;
        for (int c = 0; c < 256; ++c) byClass[c] += o.byClass[c];
        gpsMin = std::min(gpsMin, o.gpsMin); gpsMax = std::max(gpsMax, o.gpsMax);
    }
};

struct GroundSample { float gx, gz, z; };

// One decompressed LAS into the rasters.
// THE NEIGHBOURING UTM ZONES (Lake Tahoe, 2026-10-10: the block sits on 120 W, the line
// between zones 10 and 11, and CA_SierraNevada_B22 delivers its tiles east of it in 11):
// a tile in zone wantZone +- 1 is placed through its own lattice -- the points via
// lon/lat into the block's zone, as an Albers source is. lats[0] west, [1] the block's, [2] east.
// ...and a tile in CONUS ALBERS (EPSG 6350: NV_USFSR4_D23 on the Nevada shore) through its own,
// whatever --src says, when the run has one (alb)
struct ZoneLattices { const Lattice *z[3] = {nullptr, nullptr, nullptr}; const Lattice *alb = nullptr; };
bool readLas(const fs::path &p, const ZoneLattices &lats, Grid &G, const bool canopy[256], int wantZone, Stats &st,
             std::vector<GroundSample> &samples, std::string *wktOut, uint16_t *encOut, const fs::path *wktFrom = nullptr,
             FILE *stream = nullptr) {
    // "N": NOT INHERITED. Every laz2las a sibling thread spawns would otherwise
    // inherit this handle and hold the file open, and it could not be deleted.
    // (stream: laz2las's stdout -- spawnLazPipe; read forward only, closed here like the file)
    FILE *f = stream ? stream : std::fopen(p.string().c_str(), "rbN");
    if (!f) return false;
    LasInfo L;
    if (!(stream ? readLasHeaderStream(f, L) : readLasHeader(f, L))) { std::fclose(f); return false; }
    // THE CRS MAY ONLY BE IN THE .LAZ. MN_RainyLake_2020 (LAS 1.4) keeps its
    // WKT in an EVLR at the very end of the file, and laz2las's output does
    // not carry it -- so a tile with no WKT asks its source .laz, whose EVLR
    // offset is its own.
    if (L.wkt.empty() && wktFrom) {
        if (FILE *z = std::fopen(wktFrom->string().c_str(), "rbN")) {
            LasInfo Z;
            if (readLasHeader(z, Z)) L.wkt = Z.wkt;
            std::fclose(z);
        }
    }
    if (wktOut) *wktOut = L.wkt;
    if (encOut) *encOut = L.globalEnc;
    // A STATE PLANE source names itself in the WKT instead of a UTM zone.
    const bool spOk = (gSrc == "ct-ftus" && L.wkt.find("Connecticut") != std::string::npos) ||
                      (gSrc == "ri-ftus" && L.wkt.find("Rhode Island") != std::string::npos) ||
                      (gSrc == "nc-ftus" && L.wkt.find("North Carolina") != std::string::npos) ||
                      (gSrc == "sc-ft" && L.wkt.find("South Carolina") != std::string::npos) ||
                      (gSrc == "albers" && L.wkt.find("Conus Albers") != std::string::npos) ||
                      gSrc == "merc";   // an EPT node carries no WKT; ept.json says 3857
    // --assume-utm: a source that names its CRS in GeoTIFF keys (NEON AOP:
    // ProjectedCSTypeGeoKey 32606), not a WKT, reads as zone 0; the flag vouches.
    const bool albTile = lats.alb && L.wkt.find("Conus Albers") != std::string::npos;
    const int zone = (spOk || gAssumeUtm || albTile) ? wantZone : utmZoneFromWkt(L.wkt);
    if (gSrc != "utm" && !spOk) {
        std::fprintf(stderr, "%s: not %s -- refused\n", p.filename().string().c_str(), gSrc.c_str());
        std::fclose(f);
        return false;
    }
    const int dz = zone - wantZone;
    if (dz < -1 || dz > 1 || !lats.z[dz + 1]) {
        std::fprintf(stderr, "%s: UTM zone %d, expected %d -- refused\n", p.filename().string().c_str(), zone, wantZone);
        std::fclose(f);
        return false;
    }
    const Lattice &lat = albTile ? *lats.alb : *lats.z[dz + 1];
    const bool newFmt = L.fmt >= 6;
    const int gpsAt = newFmt ? 22 : (L.fmt == 1 || L.fmt >= 3 ? 20 : -1);
    if (!stream) _fseeki64(f, int64_t(L.dataOff), SEEK_SET);   // (a stream is there already: readLasHeaderStream read to it)
    const size_t chunk = 1 << 20;
    std::vector<uint8_t> buf(chunk * size_t(L.recLen));
    uint64_t left = L.n, seen = 0;
    const double padX = kPad, padZ = kPad;
    while (left) {
        const size_t want = size_t(std::min<uint64_t>(left, chunk));
        const size_t got = std::fread(buf.data(), size_t(L.recLen), want, f);
        if (got == 0) break;
        left -= got;
        for (size_t q = 0; q < got; ++q) {
            const uint8_t *r = &buf[q * size_t(L.recLen)];
            ++st.points;
            int cls, ret, nret;
            bool withheld;
            if (newFmt) { ret = r[14] & 15; nret = r[14] >> 4; withheld = (r[15] & 4) != 0; cls = r[16]; }
            else { ret = r[14] & 7; nret = (r[14] >> 3) & 7; withheld = (r[15] & 128) != 0; cls = r[15] & 31; }
            if (withheld) { ++st.withheld; continue; }
            ++st.byClass[cls];
            if (gpsAt >= 0) {
                double t;
                std::memcpy(&t, r + gpsAt, 8);
                if ((++seen & 1023) == 0) { st.gpsMin = std::min(st.gpsMin, t); st.gpsMax = std::max(st.gpsMax, t); }
            }
            if (cls == 7 || cls == 18) continue;
            int32_t X, Y, Z;
            std::memcpy(&X, r, 4); std::memcpy(&Y, r + 4, 4); std::memcpy(&Z, r + 8, 4);
            const double e = X * L.sc[0] + L.of[0], n = Y * L.sc[1] + L.of[1];
            const float z = float((Z * L.sc[2] + L.of[2]) * gZUnit);
            double gx, gz;
            if (!lat.at(e, n, &gx, &gz)) continue;
            const double ux = gx + padX, uz = gz + padZ;
            if (ux < 0 || uz < 0 || ux >= G.W1 || uz >= G.H1) continue;
            ++st.inGrid;
            const bool inBlock = gx >= 0 && gz >= 0 && gx < G.sizeX && gz < G.sizeZ;
            if (inBlock) { ++st.inBlock; if (ret == 1) ++st.firstInBlock; }
            const size_t k1 = size_t(int(uz)) * size_t(G.W1) + size_t(int(ux));
            if (cls == 2) {
                std::atomic_ref<float>(G.gsum[k1]).fetch_add(z, std::memory_order_relaxed);
                std::atomic_ref<uint16_t>(G.gcnt[k1]).fetch_add(1, std::memory_order_relaxed);
                // Every 199th ground return, for the transform check.
                if (inBlock && (st.byClass[2] % 199) == 0) samples.push_back({float(gx), float(gz), z});
                continue;
            }
            if (cls == 9) { std::atomic_ref<uint16_t>(G.water[k1]).fetch_add(1, std::memory_order_relaxed); continue; }
            if (!canopy[cls]) continue;
            std::atomic_ref<uint16_t>(G.nNG[k1]).fetch_add(1, std::memory_order_relaxed);
            if (nret > 1 && ret < nret) std::atomic_ref<uint16_t>(G.nMulti[k1]).fetch_add(1, std::memory_order_relaxed);
            const size_t k5 = size_t(int(uz / kCell)) * size_t(G.W5) + size_t(int(ux / kCell));
            atomicMax(G.top[k5], z);
        }
    }
    std::fclose(f);
    if (stream && left) {   // (the decoder stopped short: said, not read through a file again -- its points are in G)
        std::fprintf(stderr, "  %s: the pipe ended %llu points short\n", p.filename().string().c_str(), (unsigned long long)left);
        return false;
    }
    return true;
}

double pct(std::vector<float> v, double p) {
    if (v.empty()) return NAN;
    const size_t k = std::min(v.size() - 1, size_t(p * double(v.size())));
    std::nth_element(v.begin(), v.begin() + std::ptrdiff_t(k), v.end());
    return v[k];
}

std::string gpsDate(double t, bool adjusted) {
    // Adjusted standard GPS time = GPS seconds - 1e9; GPS epoch 1980-01-06, no leap seconds (~18 s: irrelevant for a date).
    const double secs = adjusted ? t + 1e9 : t;
    const int64_t unix = int64_t(secs) + 315964800;
    const int64_t days = unix / 86400;
    // civil from days (Howard Hinnant)
    int64_t z = days + 719468;
    const int64_t era = (z >= 0 ? z : z - 146096) / 146097;
    const unsigned doe = unsigned(z - era * 146097);
    const unsigned yoe = (doe - doe / 1460 + doe / 36524 - doe / 146096) / 365;
    const int64_t y = int64_t(yoe) + era * 400;
    const unsigned doy = doe - (365 * yoe + yoe / 4 - yoe / 100);
    const unsigned mp = (5 * doy + 2) / 153;
    const unsigned d = doy - (153 * mp + 2) / 5 + 1;
    const unsigned m = mp < 10 ? mp + 3 : mp - 9;
    char s[32];
    std::snprintf(s, sizeof s, "%04lld-%02u-%02u", (long long)(y + (m <= 2)), m, d);
    return s;
}

template <class F>
void parallelRows(int n, F &&fn) {
    const unsigned nt = std::max(1u, std::min(24u, std::thread::hardware_concurrency()));
    std::atomic<int> next{0};
    std::vector<std::thread> pool;
    for (unsigned t = 0; t < nt; ++t)
        pool.emplace_back([&]() { for (int j = next.fetch_add(1); j < n; j = next.fetch_add(1)) fn(j); });
    for (auto &t : pool) t.join();
}

}  // namespace

int main(int argc, char **argv) {
    if (argc < 7) {
        std::fprintf(stderr,
                     "usage: lpc2trees LAZ_DIR BLOCK_PREFIX LAT0 LON0 SIZE_M OUT.vbtrees [--join-dx M] [--joined PREFIX]\n"
                     "       [--work DIR] [--csv FILE] [--reuse] [--shift DX DZ] [--canopy 1,3,4,5] [--min-multi F] [--wet-crowns]\n"
                     "       [--max-dz M] [--force] [--threads N] [--cell M] [--src utm|ct-ftus|ri-ftus|nc-ftus|sc-ft] [--min-h M] [--assume-utm]\n");
        return 2;
    }
    const fs::path lazDir = argv[1];
    const std::string blockPrefix = argv[2];
    const double lat0 = std::atof(argv[3]), lon0 = std::atof(argv[4]);
    double sizeX = std::atof(argv[5]), sizeZ = sizeX;
    if (const char *xp = std::strchr(argv[5], 'x')) sizeZ = std::atof(xp + 1);
    const std::string outPath = argv[6];
    double joinDx = 0, shiftX = 0, shiftZ = 0, minMulti = 0.10, minMultiSteep = 0.20, maxDz = 0.5, maxChm = 60.0;
    // --rock-max-slope (2026-11-12, Diablo Lake, user: "cliffs should be rock"): the rocks layer's cliff cut. 0.8 kept the
    // Sierra's granite domes and slabs; the North Cascades' rock is CLIFF, so there it is raised and the faces' own relief
    // over the 1 m ground becomes rock cells (outcrops) instead of grey-painted terrain
    double rockMaxSlope = 0.8;
    // --min-ndvi: a bush's leaves against bare ground and rock (the shrubs and rocks layers). 0.15 is the Sierra's green
    // brush; the Great Basin's grey sagebrush reads lower (user 2026-10-24: "its like theres no lidar data in the east
    // of the map" -- 68,151 of a Carson Valley window's tops fell under it)
    // (--min-ndvi-rock: the cut on ROCK cover, kept at the old 0.15 -- the Sierra's granite reads 0.05-0.15 too, and a
    //  boulder there must stay a boulder)
    double minNdvi = 0.15, minNdviRock = 0.15;
    std::string joined, csvPath;
    std::vector<std::string> demTifs;
    fs::path work = lazDir.parent_path();
    bool reuse = false, force = false, wetCrowns = false;
    std::string layer = "trees";
    double originX = 0, originZ = 0;
    bool minHSet = false;
    bool canopy[256] = {false};
    canopy[1] = canopy[3] = canopy[4] = canopy[5] = true;
    unsigned threads = 8;
    for (int a = 7; a < argc; ++a) {
        const std::string s = argv[a];
        if (s == "--join-dx" && a + 1 < argc) joinDx = std::atof(argv[++a]);
        else if (s == "--joined" && a + 1 < argc) joined = argv[++a];
        else if (s == "--work" && a + 1 < argc) work = argv[++a];
        else if (s == "--csv" && a + 1 < argc) csvPath = argv[++a];
        else if (s == "--dem-tif" && a + 1 < argc) demTifs.push_back(argv[++a]);
        else if (s == "--reuse") reuse = true;
        else if (s == "--force") force = true;
        else if (s == "--wet-crowns") wetCrowns = true;
        else if (s == "--shift" && a + 2 < argc) { shiftX = std::atof(argv[++a]); shiftZ = std::atof(argv[++a]); }
        else if (s == "--min-multi" && a + 1 < argc) minMulti = std::atof(argv[++a]);
        else if (s == "--min-ndvi" && a + 1 < argc) minNdvi = std::atof(argv[++a]);
        else if (s == "--min-ndvi-rock" && a + 1 < argc) minNdviRock = std::atof(argv[++a]);
        else if (s == "--max-chm" && a + 1 < argc) maxChm = std::atof(argv[++a]);
        else if (s == "--min-multi-steep" && a + 1 < argc) minMultiSteep = std::atof(argv[++a]);
        else if (s == "--max-dz" && a + 1 < argc) maxDz = std::atof(argv[++a]);
        else if (s == "--rock-max-slope" && a + 1 < argc) rockMaxSlope = std::atof(argv[++a]);
        else if (s == "--threads" && a + 1 < argc) threads = unsigned(std::atoi(argv[++a]));
        else if (s == "--cell" && a + 1 < argc) kCell = std::atof(argv[++a]);
        else if (s == "--min-h" && a + 1 < argc) { gMinH = float(std::atof(argv[++a])); minHSet = true; }
        else if (s == "--layer" && a + 1 < argc) layer = argv[++a];
        else if (s == "--origin" && a + 2 < argc) { originX = std::atof(argv[++a]); originZ = std::atof(argv[++a]); }
        else if (s == "--assume-utm") gAssumeUtm = true;
        else if (s == "--utm-block" && a + 2 < argc) { gUtmE0 = std::atof(argv[++a]); gUtmN1 = std::atof(argv[++a]); gUtmBlock = true; }
        else if (s == "--utm-zone" && a + 1 < argc) gUtmZone = std::atoi(argv[++a]);
        else if (s == "--src" && a + 1 < argc) gSrc = argv[++a];
        else if (s == "--fill-tag" && a + 1 < argc) gFillTag = argv[++a];
        else if (s == "--canopy" && a + 1 < argc) {
            std::fill(canopy, canopy + 256, false);
            for (const char *c = argv[++a]; *c;) { canopy[std::atoi(c) & 255] = true; while (*c && *c != ',') ++c; if (*c) ++c; }
        } else { std::fprintf(stderr, "unknown option %s\n", s.c_str()); return 2; }
    }

    if (layer != "trees" && layer != "shrubs" && layer != "rocks") { std::fprintf(stderr, "--layer trees|shrubs|rocks\n"); return 2; }
    if (layer == "shrubs" && !minHSet) gMinH = 0.5f;

    // -- 0. THE BLOCK, AND THE JOIN ------------------------------------------
    Block B;
    if (!loadBlock(blockPrefix, &B)) { std::fprintf(stderr, "cannot read %s.vbdem\n", blockPrefix.c_str()); return 1; }
    std::printf("layer    %s (ndvi %s)\n", layer.c_str(), B.ndvi.empty() ? "MISSING" : "ok");
    if (layer != "trees" && B.ndvi.empty()) std::printf("         no NDVI: bushes and boulders are told apart by the second returns only\n");
    std::printf("block    %s: %d x %d at %.2f m, %.1f .. %.1f m, cover %s\n", blockPrefix.c_str(), B.W, B.H, B.step, B.dh.minM,
                B.dh.maxM, B.cov.empty() ? "MISSING" : "ok");
    if (std::fabs(B.W * B.step - sizeX) > 1e-6 || std::fabs(B.H * B.step - sizeZ) > 1e-6) {
        std::fprintf(stderr, "block is %.0f x %.0f m, SIZE_M says %.0f x %.0f\n", B.W * B.step, B.H * B.step, sizeX, sizeZ);
        return 1;
    }
    if (!joined.empty()) {
        // The join must hold this block's heights UNMODIFIED at column + joinDx/step.
        FILE *f = std::fopen((joined + ".vbdem").c_str(), "rb");
        DemHd jh{};
        if (!f || std::fread(&jh, sizeof jh, 1, f) != 1) { std::fprintf(stderr, "cannot read %s.vbdem\n", joined.c_str()); return 1; }
        const int dc = int(std::lround(joinDx / B.step));
        long same = 0, diff = 0;
        std::vector<float> row(size_t(jh.w));
        for (int j = 0; j < B.H && j < jh.h; j += 97) {
            _fseeki64(f, int64_t(sizeof jh) + int64_t(j) * jh.w * 4, SEEK_SET);
            if (std::fread(row.data(), 4, size_t(jh.w), f) != size_t(jh.w)) break;
            for (int i = 0; i < B.W; i += 13) (row[size_t(i + dc)] == B.h[size_t(j) * size_t(B.W) + size_t(i)] ? same : diff)++;
        }
        std::fclose(f);
        std::printf("join     %s: %d x %d; this block at column +%d: %ld samples identical, %ld differ\n", joined.c_str(), jh.w, jh.h,
                    dc, same, diff);
        if (diff || jh.h != B.H || jh.w < dc + B.W) { std::fprintf(stderr, "the join does not hold this block unmodified there\n"); return 1; }
    }

    // -- 1. THE PROJECTION ----------------------------------------------------
    // The zone comes from the first LAS's WKT (checked on every tile).
    std::vector<fs::path> lazs;
    for (const auto &de : fs::directory_iterator(lazDir))
        if (de.path().extension() == ".laz" || de.path().extension() == ".las") lazs.push_back(de.path());
    std::sort(lazs.begin(), lazs.end());
    // The block's own zone, from its centre (Tahoe 10, the Boundary Waters 15);
    // refused per tile below if the WKT says otherwise.
    const int zone = gUtmZone > 0 ? gUtmZone : int(std::floor((lon0 + 180.0) / 6.0)) + 1;   // (--utm-zone: see gUtmZone)
    Xform X;
    if (gSrc == "ct-ftus") {   // EPSG 6434: LCC 41 12' / 41 52', origin 40 50' -72 45', FE 1,000,000 ftUS, FN 500,000
        X.utm.kind = 1, X.utm.unit = kFtUS;
        X.utm.lcc = LCC(41.0 + 52.0 / 60.0, 41.2, 40.0 + 50.0 / 60.0, -72.75, 1000000.0 * kFtUS, 500000.0 * kFtUS);
        gZUnit = kFtUS;
    } else if (gSrc == "nc-ftus") {   // EPSG 6543: LCC 34 20' / 36 10', origin 33 45' -79, FE 2,000,000 ftUS, FN 0
        // (2026-09-27, the Appalachian oak wood: NC_Phase5_2018_A18, Hazel Creek)
        X.utm.kind = 1, X.utm.unit = kFtUS;
        X.utm.lcc = LCC(36.0 + 10.0 / 60.0, 34.0 + 20.0 / 60.0, 33.75, -79.0, 2000000.0 * kFtUS, 0.0);
        gZUnit = kFtUS;
    } else if (gSrc == "sc-ft") {   // EPSG 6570: LCC 34 50' / 32 30', origin 31 50' -81, FE 2,000,000 ft, FN 0
        // (2026-09-29, the swamp at Congaree: SC_SavannahPeeDee_2019_B19). The
        // INTERNATIONAL foot across (the WKT's UNIT["foot",0.3048]), but the
        // heights are NAVD88 in US survey feet -- two units, 2 ppm apart, which
        // at 2,000,000 ft of false easting is 4 m of misplaced crown.
        X.utm.kind = 1, X.utm.unit = 0.3048;
        X.utm.lcc = LCC(34.0 + 50.0 / 60.0, 32.5, 31.0 + 50.0 / 60.0, -81.0, 2000000.0 * 0.3048, 0.0);
        gZUnit = kFtUS;
    } else if (gSrc == "merc") {   // EPSG 3857 (2026-10-01, Kualoa: the USGS Entwine set on AWS)
        X.utm.kind = 2;
    } else if (gSrc == "albers") {   // EPSG 6350 NAD83(2011) / Conus Albers (2026-10-10, CO_WestCentral_2019)
        X.utm.kind = 3;
        X.utm.alb = ALB(29.5, 45.5, 23.0, -96.0, 0.0, 0.0);
    } else if (gSrc == "ri-ftus") {   // EPSG 6568: TM origin 41 05' -71 30', k 0.99999375, FE 328,083.333 ftUS
        X.utm.kind = 0, X.utm.unit = kFtUS;
        X.utm.tm = TM(41.0 + 5.0 / 60.0, -71.5, 0.99999375, 100000.0, 0.0);
        gZUnit = kFtUS;
    } else {
        X.utm.tm = TM(0.0, zone * 6.0 - 183.0, 0.9996, 500000.0, 0.0);
    }
    std::printf("source   %s (%s units, z x %.10f)\n", gSrc.c_str(), X.utm.unit == 1.0 ? "metre" : X.utm.unit == 0.3048 ? "international foot" : "US survey foot", gZUnit);
    X.local = TM(lat0, lon0, 1.0, 0.0, 0.0);
    X.sizeX = sizeX; X.sizeZ = sizeZ;
    X.utmBlock = gUtmBlock; X.ue0 = gUtmE0; X.un1 = gUtmN1;
    X.srcIsBlockUtm = gSrc == "utm";
    X.blockTm = TM(0.0, zone * 6.0 - 183.0, 0.9996, 500000.0, 0.0);
    if (gUtmBlock) std::printf("block    the UTM grid itself: E %.0f.., N ..%.0f (no local projection)\n", gUtmE0, gUtmN1);
    {
        // rocky2vb wrote the NW corner's lon/lat through PROJ; the series must agree.
        double lon, lat;
        X.local.inv(-sizeX * 0.5, sizeZ * 0.5, &lon, &lat);
        std::printf("corner   NW by PROJ (header) %.9f, %.9f; by this series %.9f, %.9f -> %.3f mm apart\n", B.dh.olat, B.dh.olon, lat,
                    lon, 1000.0 * std::hypot((lon - B.dh.olon) * 111320.0 * std::cos(lat * kD2R), (lat - B.dh.olat) * 110950.0));
        double lonSE, latSE;
        X.local.inv(sizeX * 0.5, -sizeZ * 0.5, &lonSE, &latSE);
        std::printf("corner   SE by PROJ (header) %.9f, %.9f; by this series %.9f, %.9f\n", B.dh.olat - B.dh.slat * B.H,
                    B.dh.olon + B.dh.slon * B.W, latSE, lonSE);
        double e, n;
        X.utm.fwd(lon0, lat0, &e, &n);
        std::printf("centre   %.6f, %.6f = UTM %dN E %.2f N %.2f\n", lat0, lon0, zone, e, n);
        double rx, rz;
        X.exact(e, n, &rx, &rz);
        std::printf("         -> grid %.4f, %.4f (want %.1f, %.1f + shift)\n", rx, rz, sizeX * 0.5, sizeZ * 0.5);
    }
    auto buildLattice = [&](const Xform &X, Lattice &lat) {
        double emin = 1e300, emax = -1e300, nmin = 1e300, nmax = -1e300;
        for (int c = 0; c < 4; ++c) {
            double e, n;
            X.toUtm((c & 1) ? sizeX + kPad + 100 : -kPad - 100, (c & 2) ? sizeZ + kPad + 100 : -kPad - 100, &e, &n);
            emin = std::min(emin, e); emax = std::max(emax, e); nmin = std::min(nmin, n); nmax = std::max(nmax, n);
        }
        lat.e0 = std::floor(emin / 20) * 20; lat.n0 = std::floor(nmin / 20) * 20;
        lat.nx = int((emax - lat.e0) / 20) + 2; lat.ny = int((nmax - lat.n0) / 20) + 2;
        lat.gx.resize(size_t(lat.nx) * size_t(lat.ny)); lat.gz.resize(lat.gx.size());
        for (int j = 0; j < lat.ny; ++j)
            for (int i = 0; i < lat.nx; ++i) X.exact(lat.e0 + i * 20.0, lat.n0 + j * 20.0, &lat.gx[size_t(j) * size_t(lat.nx) + size_t(i)],
                                                     &lat.gz[size_t(j) * size_t(lat.nx) + size_t(i)]);
        double worst = 0;
        uint32_t s = 12345;
        for (int k = 0; k < 100000; ++k) {
            s = s * 1664525u + 1013904223u; const double e = emin + (emax - emin) * (s / 4294967296.0);
            s = s * 1664525u + 1013904223u; const double n = nmin + (nmax - nmin) * (s / 4294967296.0);
            double ax, az, bx, bz;
            if (!lat.at(e, n, &ax, &az)) continue;
            X.exact(e, n, &bx, &bz);
            worst = std::max(worst, std::hypot(ax - bx, az - bz));
        }
        std::printf("lattice  UTM E %.0f..%.0f N %.0f..%.0f at 20 m; worst error vs the series %.4f mm\n", emin, emax, nmin, nmax,
                    worst * 1000);
    };
    Lattice lat, latW, latE, latA;
    buildLattice(X, lat);
    ZoneLattices lats;
    lats.z[1] = &lat;
    if (gSrc == "utm") {
        for (int side = -1; side <= 1; side += 2) {
            Xform XN = X;
            XN.utm.tm = TM(0.0, (zone + side) * 6.0 - 183.0, 0.9996, 500000.0, 0.0);
            XN.srcIsBlockUtm = false;
            std::printf("zone %d   ", zone + side);
            buildLattice(XN, side < 0 ? latW : latE);
            lats.z[side + 1] = side < 0 ? &latW : &latE;
        }
        Xform XA = X;
        XA.utm.kind = 3;
        XA.utm.alb = ALB(29.5, 45.5, 23.0, -96.0, 0.0, 0.0);
        XA.srcIsBlockUtm = false;
        std::printf("albers   ");
        buildLattice(XA, latA);
        lats.alb = &latA;
    }
    {
        std::printf("         block+pad in lon/lat: ");
        double lo, la;
        X.local.inv(-sizeX * 0.5 - kPad, sizeZ * 0.5 + kPad, &lo, &la);
        std::printf("NW %.5f, %.5f  ", la, lo);
        X.local.inv(sizeX * 0.5 + kPad, -sizeZ * 0.5 - kPad, &lo, &la);
        std::printf("SE %.5f, %.5f\n", la, lo);
    }

    // -- 2. THE POINTS ---------------------------------------------------------
    Grid G;
    G.init(sizeX, sizeZ);
    Stats total;
    std::vector<GroundSample> samples;
    std::string wkt;
    const fs::path cache = work / "lpc2trees.cache";
    bool adjustedGps = true;
    int tilesRead = 0;
    if (reuse && fs::exists(cache)) {
        FILE *f = std::fopen(cache.string().c_str(), "rb");
        size_t ns = 0;
        bool ok = f && std::fread(&total, sizeof total, 1, f) == 1 && std::fread(&ns, sizeof ns, 1, f) == 1;
        if (ok) { samples.resize(ns); ok = std::fread(samples.data(), sizeof(GroundSample), ns, f) == ns; }
        ok = ok && std::fread(G.top.data(), 4, G.top.size(), f) == G.top.size() && std::fread(G.gsum.data(), 4, G.gsum.size(), f) == G.gsum.size() &&
             std::fread(G.gcnt.data(), 2, G.gcnt.size(), f) == G.gcnt.size() && std::fread(G.water.data(), 2, G.water.size(), f) == G.water.size() &&
             std::fread(G.nNG.data(), 2, G.nNG.size(), f) == G.nNG.size() && std::fread(G.nMulti.data(), 2, G.nMulti.size(), f) == G.nMulti.size();
        if (f) std::fclose(f);
        if (!ok) { std::fprintf(stderr, "cache %s unreadable\n", cache.string().c_str()); return 1; }
        std::printf("points   reused %s (%.2f G points)\n", cache.string().c_str(), total.points / 1e9);
    } else {
        const fs::path tmp = work / "las_tmp";
        fs::create_directories(tmp);
        const fs::path laz2las = fs::path(argv[0]).parent_path() / "laz2las.exe";
        // the main survey's tiles, then (--fill-tag) the hole-filler's into a grid of its own
        std::vector<fs::path> mainL, fillL;
        for (const fs::path &p : lazs)
            (!gFillTag.empty() && p.filename().string().find(gFillTag) != std::string::npos ? fillL : mainL).push_back(p);
        Grid GF;
        std::vector<GroundSample> fillSamples;
        auto readSet = [&](const std::vector<fs::path> &lazs, Grid &G, std::vector<GroundSample> &samples) {
        std::atomic<size_t> next{0};
        std::mutex mu;
        std::vector<std::thread> pool;
        for (unsigned t = 0; t < threads; ++t)
            pool.emplace_back([&]() {
                for (size_t i = next.fetch_add(1); i < lazs.size(); i = next.fetch_add(1)) {
                    fs::path las = lazs[i];
                    bool temp = false;
                    // ON A PIPE FIRST (2026-11-12): laz2las straight into readLas, no LAS file between (one Diablo tile
                    // is 1.6 GB of it, written and read back); V2_LAZ_FILE=1, or a pipe that fails, = the file as before
                    static const bool kLazFile = std::getenv("V2_LAZ_FILE") != nullptr;
                    if (las.extension() == ".laz" && !kLazFile) {
                        HANDLE proc = nullptr;
                        if (FILE *s = spawnLazPipe(laz2las, lazs[i], &proc)) {
                            Stats st;
                            std::vector<GroundSample> smp;
                            std::string w;
                            uint16_t enc = 0;
                            const bool ok = readLas(lazs[i], lats, G, canopy, zone, st, smp, &w, &enc, &lazs[i], s);
                            WaitForSingleObject(proc, INFINITE);
                            CloseHandle(proc);
                            if (ok) {
                                std::lock_guard<std::mutex> g(mu);
                                total.add(st);
                                samples.insert(samples.end(), smp.begin(), smp.end());
                                if (wkt.empty()) { wkt = w; adjustedGps = (enc & 1) != 0; }
                                ++tilesRead;
                                std::printf("  [%2d/%zu] %s  %.1f M points (piped), %.1f M in the grid\n", tilesRead, lazs.size(),
                                            lazs[i].filename().string().c_str(), st.points / 1e6, st.inGrid / 1e6);
                                std::fflush(stdout);
                                continue;
                            }
                            // (NOT read again through a file: whatever points it gave are in G already, and twice would be
                            //  wrong -- the tile is FAILED, as a bad file always was)
                            std::lock_guard<std::mutex> g(mu);
                            std::fprintf(stderr, "  %s: FAILED (piped)\n", lazs[i].filename().string().c_str());
                            continue;
                        }
                        // (the decoder would not start: the file way below)
                    }
                    if (las.extension() == ".laz") {
                        las = tmp / (lazs[i].stem().string() + ".las");
                        const std::string exe = laz2las.string(), in = lazs[i].string(), out = las.string();
                        const intptr_t rc = _spawnl(_P_WAIT, exe.c_str(), exe.c_str(), in.c_str(), out.c_str(), nullptr);
                        if (rc != 0) { std::fprintf(stderr, "  %s: laz2las failed (%lld)\n", in.c_str(), (long long)rc); continue; }
                        temp = true;
                    }
                    Stats st;
                    std::vector<GroundSample> smp;
                    std::string w;
                    uint16_t enc = 0;
                    const bool ok = readLas(las, lats, G, canopy, zone, st, smp, &w, &enc, &lazs[i]);
                    const uint64_t bytes = fs::exists(las) ? fs::file_size(las) : 0;
                    if (temp) {
                        std::error_code ec;
                        fs::remove(las, ec);
                        if (ec) std::fprintf(stderr, "  cannot remove %s: %s\n", las.string().c_str(), ec.message().c_str());
                    }
                    std::lock_guard<std::mutex> g(mu);
                    if (!ok) { std::fprintf(stderr, "  %s: FAILED\n", lazs[i].filename().string().c_str()); continue; }
                    total.add(st);
                    samples.insert(samples.end(), smp.begin(), smp.end());
                    if (wkt.empty()) { wkt = w; adjustedGps = (enc & 1) != 0; }
                    ++tilesRead;
                    std::printf("  [%2d/%zu] %s  %.1f M points (%.2f GB LAS), %.1f M in the grid\n", tilesRead, lazs.size(),
                                lazs[i].filename().string().c_str(), st.points / 1e6, bytes / 1e9, st.inGrid / 1e6);
                    std::fflush(stdout);
                }
            });
        for (auto &t : pool) t.join();
        };
        readSet(mainL, G, samples);
        if (!fillL.empty()) {
            GF.init(sizeX, sizeZ);
            readSet(fillL, GF, fillSamples);
            // ...ONLY WHERE THE MAIN SURVEY HAS NOTHING: a 1 m cell with no return of any class takes the filler's
            long filled = 0;
            const int per = int(std::lround(1.0 / kCell));
            for (int j = 0; j < G.H1; ++j)
                for (int i = 0; i < G.W1; ++i) {
                    const size_t k1 = size_t(j) * size_t(G.W1) + size_t(i);
                    if (G.gcnt[k1] || G.water[k1] || G.nNG[k1]) continue;
                    if (!(GF.gcnt[k1] || GF.water[k1] || GF.nNG[k1])) continue;
                    G.gsum[k1] = GF.gsum[k1], G.gcnt[k1] = GF.gcnt[k1], G.water[k1] = GF.water[k1];
                    G.nNG[k1] = GF.nNG[k1], G.nMulti[k1] = GF.nMulti[k1];
                    for (int dj = 0; dj < per; ++dj)
                        for (int di = 0; di < per; ++di) {
                            const size_t k5 = size_t(j * per + dj) * size_t(G.W5) + size_t(i * per + di);
                            if (k5 < G.top.size()) G.top[k5] = std::max(G.top[k5], GF.top[k5]);
                        }
                    ++filled;
                }
            samples.insert(samples.end(), fillSamples.begin(), fillSamples.end());   // (a sample only checks the transform)
            std::printf("fill     %zu tile(s) tagged %s: %ld empty 1 m cells of the main survey filled (%.3f km2)\n", fillL.size(),
                        gFillTag.c_str(), filled, filled / 1e6);
        }
        if (tilesRead != int(lazs.size())) { std::fprintf(stderr, "only %d of %zu tiles read\n", tilesRead, lazs.size()); return 1; }
        {
            std::error_code ec;
            fs::remove(tmp, ec);   // only if empty: a leftover .las is left to be seen
        }
        FILE *f = std::fopen(cache.string().c_str(), "wb");
        if (f) {
            const size_t ns = samples.size();
            std::fwrite(&total, sizeof total, 1, f);
            std::fwrite(&ns, sizeof ns, 1, f);
            std::fwrite(samples.data(), sizeof(GroundSample), ns, f);
            std::fwrite(G.top.data(), 4, G.top.size(), f); std::fwrite(G.gsum.data(), 4, G.gsum.size(), f);
            std::fwrite(G.gcnt.data(), 2, G.gcnt.size(), f); std::fwrite(G.water.data(), 2, G.water.size(), f);
            std::fwrite(G.nNG.data(), 2, G.nNG.size(), f); std::fwrite(G.nMulti.data(), 2, G.nMulti.size(), f);
            std::fclose(f);
        }
        std::printf("crs      %.160s...\n", wkt.c_str());
    }
    std::printf("points   %.3f G read, %.3f G in the block (%.1f /m2 all returns, %.1f /m2 first returns), %llu withheld\n",
                total.points / 1e9, total.inBlock / 1e9, total.inBlock / (sizeX * sizeZ), total.firstInBlock / (sizeX * sizeZ),
                (unsigned long long)total.withheld);
    std::printf("classes ");
    for (int c = 0; c < 256; ++c)
        if (total.byClass[c]) std::printf(" %d:%.2f%%", c, 100.0 * total.byClass[c] / double(total.points));
    std::printf("\n");
    if (total.gpsMax > total.gpsMin)
        std::printf("flown    %s .. %s (GPS time, %s)\n", gpsDate(total.gpsMin, adjustedGps).c_str(), gpsDate(total.gpsMax, adjustedGps).c_str(),
                    adjustedGps ? "adjusted standard" : "week");

    // -- 3. THE TRANSFORM, VERIFIED -------------------------------------------
    // Water is hydro-flattened in the DEM, and the DEM's edge rows are held
    // copies (rocky2vb fills holes from the left/above) -- both left out.
    std::vector<GroundSample> vs;
    for (const GroundSample &s : samples)
        if (s.gx > 5 && s.gz > 5 && s.gx < sizeX - 5 && s.gz < sizeZ - 5 && B.cls(s.gx, s.gz) != Water) vs.push_back(s);
    auto slopeAt = [&](double gx, double gz) {
        const double dx = B.at(gx + 1, gz) - B.at(gx - 1, gz), dz = B.at(gx, gz + 1) - B.at(gx, gz - 1);
        return std::hypot(dx, dz) / 2.0;
    };
    auto dzStats = [&](double ox, double oz, bool steepOnly, size_t stride, double *med, double *p90, double *mean, size_t *count) {
        std::vector<float> a;
        double s = 0;
        for (size_t k = 0; k < vs.size(); k += stride) {
            const GroundSample &g = vs[k];
            if (steepOnly && slopeAt(g.gx, g.gz) < 0.3) continue;
            const double d = g.z - B.at(g.gx + ox, g.gz + oz);
            a.push_back(float(std::fabs(d)));
            s += d;
        }
        *count = a.size();
        *mean = a.empty() ? 0 : s / double(a.size());
        *med = pct(a, 0.5);
        *p90 = pct(a, 0.9);
    };
    // Least squares, dz = c + dh/dx * sx + dh/dz * sz: the shift (sx, sz)
    // that the residual asks for, on any subset of the returns.
    auto lsq = [&](auto &&keep, double out[3]) {
        double M[3][4] = {{0}};
        for (size_t k = 0; k < vs.size(); ++k) {
            const GroundSample &g = vs[k];
            if (!keep(g)) continue;
            const double hx = (B.at(g.gx + 1, g.gz) - B.at(g.gx - 1, g.gz)) / 2, hz = (B.at(g.gx, g.gz + 1) - B.at(g.gx, g.gz - 1)) / 2;
            const double d = g.z - B.at(g.gx, g.gz);
            if (std::fabs(d) > 3) continue;
            const double v[3] = {1, hx, hz};
            for (int r = 0; r < 3; ++r) { for (int c = 0; c < 3; ++c) M[r][c] += v[r] * v[c]; M[r][3] += v[r] * d; }
        }
        for (int c = 0; c < 3; ++c)
            for (int r = 0; r < 3; ++r)
                if (r != c && M[c][c] != 0) { const double f = M[r][c] / M[c][c]; for (int q = 0; q < 4; ++q) M[r][q] -= f * M[c][q]; }
        for (int r = 0; r < 3; ++r) out[r] = M[r][r] != 0 ? M[r][3] / M[r][r] : 0.0;
    };
    double med, p90, mean, medS, p90S, meanS;
    size_t cnt, cntS;
    // THE BLOCK AS rocky2vb WROTE IT, no shift.
    B.offX = 0; B.offZ = 0;
    dzStats(0, 0, false, 1, &med, &p90, &mean, &cnt);
    dzStats(0, 0, true, 1, &medS, &p90S, &meanS, &cntS);
    std::printf("verify   %zu ground returns vs %s.vbdem, NO shift: |dz| median %.3f m, p90 %.3f m, mean dz %+.3f m\n", cnt,
                blockPrefix.c_str(), med, p90, mean);
    std::printf("         on slopes > 30%% (%zu): |dz| median %.3f m, p90 %.3f m, mean dz %+.3f m\n", cntS, medS, p90S, meanS);
    double all3[3];
    lsq([](const GroundSample &) { return true; }, all3);
    std::printf("         least squares: dz = %+.3f m + dh/dx * %+.3f m + dh/dz * %+.3f m  (the block sits that far east/south)\n", all3[0],
                all3[1], all3[2]);
    std::printf("         least-squares shift by sub-block (2 x 2 km; dx, dz m):");
    for (int bj = 0; bj < 3; ++bj) {
        std::printf("\n          ");
        for (int bi = 0; bi < 3; ++bi) {
            double o[3];
            lsq([&](const GroundSample &g) { return int(g.gx / (sizeX / 3)) == bi && int(g.gz / (sizeZ / 3)) == bj; }, o);
            std::printf("  %+.2f %+.2f", o[1], o[2]);
        }
    }
    std::printf("\n");
    // THE BLOCK WITH --shift: every sample of it from here on is moved.
    B.offX = shiftX; B.offZ = shiftZ;
    if (shiftX != 0 || shiftZ != 0) {
        dzStats(0, 0, false, 1, &med, &p90, &mean, &cnt);
        dzStats(0, 0, true, 1, &medS, &p90S, &meanS, &cntS);
        std::printf("verify   WITH --shift %+.2f %+.2f: |dz| median %.3f m, p90 %.3f m, mean dz %+.3f m; slopes median %.3f m, p90 %.3f m\n", shiftX,
                    shiftZ, med, p90, mean, medS, p90S);
    }
    // What shift is LEFT, by grid search on the slopes' median.
    double bestX = 0, bestZ = 0, bestMed = 1e30;
    {
        const size_t stride = std::max<size_t>(1, cntS / 60000);
        for (int b = -30; b <= 30; b += 2)
            for (int a = -30; a <= 30; a += 2) {
                double m, p, mm; size_t c;
                dzStats(a * 0.1, b * 0.1, true, stride, &m, &p, &mm, &c);
                if (m < bestMed) { bestMed = m; bestX = a * 0.1; bestZ = b * 0.1; }
            }
        const double cx = bestX, cz = bestZ;
        for (int b = -2; b <= 2; ++b)
            for (int a = -2; a <= 2; ++a) {
                double m, p, mm; size_t c;
                dzStats(cx + a * 0.05, cz + b * 0.05, true, stride, &m, &p, &mm, &c);
                if (m < bestMed) { bestMed = m; bestX = cx + a * 0.05; bestZ = cz + b * 0.05; }
            }
    }
    std::printf("         residual shift, grid search on slopes: dx %+.2f m, dz %+.2f m -> median %.3f m (at 0: %.3f)\n", bestX, bestZ, bestMed,
                medS);
    std::printf("         median |dz| by sub-block:");
    for (int bj = 0; bj < 3; ++bj) {
        std::printf("\n          ");
        for (int bi = 0; bi < 3; ++bi) {
            std::vector<float> a;
            for (const GroundSample &g : vs)
                if (int(g.gx / (sizeX / 3)) == bi && int(g.gz / (sizeZ / 3)) == bj) a.push_back(float(std::fabs(g.z - B.at(g.gx, g.gz))));
            std::printf("  %.3f (%zu)", pct(a, 0.5), a.size());
        }
    }
    std::printf("\n");
    // The control: the same returns against the SOURCE GeoTIFFs, in UTM.
    for (const std::string &tp : demTifs) {
        DemTif T;
        if (!T.load(tp)) { std::fprintf(stderr, "cannot read %s\n", tp.c_str()); continue; }
        struct EN { double e, n; float z; bool steep; };
        std::vector<EN> en;
        for (const GroundSample &g : vs) {
            double e, n;
            X.toUtm(g.gx, g.gz, &e, &n);
            if (std::isnan(T.at(e, n))) continue;
            en.push_back({e, n, g.z, slopeAt(g.gx, g.gz) >= 0.3});
        }
        auto run = [&](double de, double dn, bool steep, double *m, double *p) {
            std::vector<float> a;
            for (const EN &q : en) {
                if (steep && !q.steep) continue;
                const float h = T.at(q.e + de, q.n + dn);
                if (!std::isnan(h)) a.push_back(float(std::fabs(q.z - h)));
            }
            *m = pct(a, 0.5); *p = pct(a, 0.9);
            return a.size();
        };
        double m, p, ms, ps;
        const size_t c = run(0, 0, false, &m, &p), cs = run(0, 0, true, &ms, &ps);
        double be = 0, bn = 0, bm = 1e30;
        for (int b = -20; b <= 20; b += 2)
            for (int a = -20; a <= 20; a += 2) { double mm, pp; run(a * 0.1, b * 0.1, true, &mm, &pp); if (mm < bm) { bm = mm; be = a * 0.1; bn = b * 0.1; } }
        std::printf("control  %s (%dx%d, NW %.3f %.3f): %zu returns |dz| median %.3f p90 %.3f; slopes (%zu) median %.3f p90 %.3f;\n"
                    "         best UTM shift dE %+.1f dN %+.1f -> %.3f\n", fs::path(tp).filename().string().c_str(), T.W, T.H, T.e0, T.n0, c, m, p, cs,
                    ms, ps, be, bn, bm);
    }
    const bool verified = med <= maxDz && std::hypot(bestX, bestZ) <= 0.5;   // med, bestX/Z are at the applied --shift
    if (!verified && !force) {
        std::fprintf(stderr, "TRANSFORM NOT VERIFIED (median %.3f m > %.2f, or shift %.2f m > 0.5): nothing written. "
                             "Fix the projection, or --shift / --force.\n", med, maxDz, std::hypot(bestX, bestZ));
        return 1;
    }

    // -- 4. GROUND, CANOPY HEIGHT ---------------------------------------------
    const int W5 = G.W5, H5 = G.H5, W1 = G.W1, H1 = G.H1;
    std::vector<float> g1(size_t(W1) * size_t(H1));
    for (int j = 0; j < H1; ++j)
        for (int i = 0; i < W1; ++i) {
            const size_t k = size_t(j) * size_t(W1) + size_t(i);
            const double gx = i - kPad + 0.5, gz = j - kPad + 0.5;
            const double bx = gx + shiftX, bz = gz + shiftZ;
            const bool inside = bx >= 0 && bz >= 0 && bx < sizeX && bz < sizeZ;
            g1[k] = (inside || !G.gcnt[k]) ? B.at(gx, gz) : G.gsum[k] / G.gcnt[k];
        }
    auto ground = [&](double gx, double gz) {
        const double fx = gx + kPad - 0.5, fz = gz + kPad - 0.5;
        int i = std::clamp(int(std::floor(fx)), 0, W1 - 2), j = std::clamp(int(std::floor(fz)), 0, H1 - 2);
        const double tx = std::clamp(fx - i, 0.0, 1.0), tz = std::clamp(fz - j, 0.0, 1.0);
        const float *r0 = &g1[size_t(j) * size_t(W1)], *r1 = r0 + W1;
        return float((r0[i] * (1 - tx) + r0[i + 1] * tx) * (1 - tz) + (r1[i] * (1 - tx) + r1[i + 1] * tx) * tz);
    };
    const size_t n5 = size_t(W5) * size_t(H5);
    std::vector<float> chm(n5, 0.0f);
    std::atomic<long> tooTall{0};
    parallelRows(H5, [&](int j) {
        long tall = 0;
        for (int i = 0; i < W5; ++i) {
            const size_t k = size_t(j) * size_t(W5) + size_t(i);
            if (G.top[k] < -1e29f) continue;
            const float h = G.top[k] - ground((i + 0.5) * kCell - kPad, (j + 0.5) * kCell - kPad);
            if (h > float(maxChm)) { ++tall; continue; }
            chm[k] = std::max(0.0f, h);
        }
        tooTall += tall;
    });
    {
        std::vector<float> f = chm;
        parallelRows(H5 - 2, [&](int jj) {
            const int j = jj + 1;
            for (int i = 1; i < W5 - 1; ++i) {
                const size_t k = size_t(j) * size_t(W5) + size_t(i);
                if (chm[k] > 0.0f) continue;
                float s = 0; int c = 0;
                for (int b = -1; b <= 1; ++b)
                    for (int a = -1; a <= 1; ++a) { const float v = chm[k + size_t(b) * size_t(W5) + size_t(a)]; if (v > 0) { s += v; ++c; } }
                if (c >= 5) f[k] = s / float(c);
            }
        });
        chm.swap(f);
    }
    std::vector<float> sm(n5, 0.0f);
    parallelRows(H5 - 2, [&](int jj) {
        const int j = jj + 1;
        static const float w[3] = {1, 2, 1};
        for (int i = 1; i < W5 - 1; ++i) {
            float s = 0;
            for (int b = -1; b <= 1; ++b)
                for (int a = -1; a <= 1; ++a) s += w[a + 1] * w[b + 1] * chm[size_t(j + b) * size_t(W5) + size_t(i + a)];
            sm[size_t(j) * size_t(W5) + size_t(i)] = s / 16.0f;
        }
    });
    std::printf("chm      %ld cells over 60 m dropped (cliff faces)\n", tooTall.load());

    if (layer == "rocks") {
        // THE HARD BUMPS, cell by cell over the block (not the padding)
        const int bw = int(std::lround(sizeX / kCell)), bh = int(std::lround(sizeZ / kCell)), off5 = int(std::lround(kPad / kCell));
        std::vector<uint16_t> cm(size_t(bw) * size_t(bh), 0);
        std::atomic<long> cand{0}, leafy{0}, soft{0};
        parallelRows(bh, [&](int j) {
            long c0 = 0, c1 = 0, c2 = 0;
            for (int i = 0; i < bw; ++i) {
                const size_t k = size_t(j + off5) * size_t(W5) + size_t(i + off5);
                if (G.top[k] < -1e29f) continue;
                const double gx = (i + 0.5) * kCell, gz = (j + 0.5) * kCell;
                const float h = G.top[k] - ground(gx, gz);
                if (h < 0.2f || h > 6.0f) continue;
                const int c = B.cls(gx, gz);
                if (c == Water || slopeAt(gx, gz) > rockMaxSlope) continue;   // (--rock-max-slope: Diablo's cliffs, 11-12)
                const int i1 = int(gx + kPad), j1 = int(gz + kPad);
                const size_t k1 = size_t(j1) * size_t(W1) + size_t(i1);
                if (G.water[k1] > 0) continue;
                ++c0;
                const float nd = B.nd(gx, gz, 1);
                if (nd > -1.5f && nd >= float(c == Rock ? minNdviRock : minNdvi)) { ++c1; continue; }
                const float multi = G.nNG[k1] ? float(G.nMulti[k1]) / float(G.nNG[k1]) : 0.0f;
                if (multi >= 0.25f) { ++c2; continue; }
                cm[size_t(j) * size_t(bw) + size_t(i)] = uint16_t(std::lround(h * 100.0f));
            }
            cand += c0, leafy += c1, soft += c2;
        });
        std::vector<uint16_t> kept(cm.size(), 0);
        long cells = 0;
        for (int j = 1; j < bh - 1; ++j)
            for (int i = 1; i < bw - 1; ++i) {
                const size_t k = size_t(j) * size_t(bw) + size_t(i);
                if (!cm[k]) continue;
                int nb = 0;
                for (int b = -1; b <= 1; ++b)
                    for (int a = -1; a <= 1; ++a) nb += (a || b) && cm[k + size_t(ptrdiff_t(b) * bw + a)] != 0;
                if (nb >= 3) { kept[k] = cm[k]; ++cells; }
            }
        std::printf("rocks    %ld bumps 0.2-6 m; %ld on leaves (NDVI >= 0.15: bushes), %ld soft (second returns), %ld rock cells kept (%.2f%%)\n",
                    cand.load(), leafy.load(), soft.load(), cells, 100.0 * cells / double(cm.size()));
        FILE *f = std::fopen(outPath.c_str(), "wb");
        if (!f) { std::fprintf(stderr, "cannot write %s\n", outPath.c_str()); return 1; }
        std::fwrite("VBROCK1", 8, 1, f);
        const float hd[3] = {float(originX), float(originZ), float(kCell)};
        const int32_t wh[2] = {bw, bh};
        std::fwrite(hd, 4, 3, f);
        std::fwrite(wh, 4, 2, f);
        std::fwrite(kept.data(), 2, kept.size(), f);
        std::fclose(f);
        std::printf("wrote    %s: %d x %d cells at %.1f m, corner %.1f %.1f\n", outPath.c_str(), bw, bh, kCell, originX, originZ);
        return 0;
    }

    // -- 5. TOPS ----------------------------------------------------------------
    struct Tree { float gx, gz, h, r, ground, multi; int cls; };
    std::vector<std::vector<Tree>> rows(static_cast<size_t>(H5));
    std::atomic<long> onWater{0}, lowMulti{0}, lowMultiSteep{0}, outside{0};
    std::array<std::atomic<long>, 8> ndHist{};   // (the shrubs layer: every land top's NDVI, 0.05 bins from 0 -- the log)
    parallelRows(H5, [&](int j) {
        if (j < 2 || j >= H5 - 2) return;
        for (int i = 2; i < W5 - 2; ++i) {
            const size_t k = size_t(j) * size_t(W5) + size_t(i);
            const float h = sm[k];
            if (h < gMinH) continue;
            const double rw = 0.8 + 0.12 * h;
            const int rad = std::max(2, int(std::lround(rw / kCell)));
            bool top = true;
            for (int b = -rad; b <= rad && top; ++b)
                for (int a = -rad; a <= rad; ++a) {
                    if ((!a && !b) || a * a + b * b > rad * rad) continue;
                    const int u = i + a, v = j + b;
                    if (u < 0 || v < 0 || u >= W5 || v >= H5) continue;
                    const float o = sm[size_t(v) * size_t(W5) + size_t(u)];
                    if (o > h || (o == h && (b < 0 || (b == 0 && a < 0)))) { top = false; break; }
                }
            if (!top) continue;
            const double gx = (i + 0.5) * kCell - kPad, gz = (j + 0.5) * kCell - kPad;
            if (gx + shiftX < 0 || gz + shiftZ < 0 || gx + shiftX >= sizeX || gz + shiftZ >= sizeZ) { ++outside; continue; }
            float hr = 0;
            for (int b = -1; b <= 1; ++b)
                for (int a = -1; a <= 1; ++a) hr = std::max(hr, chm[size_t(j + b) * size_t(W5) + size_t(i + a)]);
            if (layer == "shrubs" && (h >= 2.0f || hr >= 2.2f)) continue;   // a tree: the trees layer has it
            // Crown: 16 rays over the smoothed canopy.
            const float cap = 0.3f * hr + 1.0f;
            float rs = 0;
            for (int d = 0; d < 16; ++d) {
                const double ax = std::cos(d * kPi / 8), az = std::sin(d * kPi / 8);
                float r = 0, lo = h, loAt = 0;
                for (int s = 1; s * kCell <= cap; ++s) {
                    const int u = i + int(std::lround(ax * s)), v = j + int(std::lround(az * s));
                    if (u < 0 || v < 0 || u >= W5 || v >= H5) break;
                    const float c = sm[size_t(v) * size_t(W5) + size_t(u)];
                    if (c < 0.5f * h) break;
                    if (c > lo + 0.5f) { r = loAt; break; }
                    if (c < lo) { lo = c; loAt = float(s * kCell); }
                    r = float(s * kCell);
                }
                rs += r;
            }
            // Multi-return share of the canopy returns within ~ the window.
            const int i1 = int(gx + kPad), j1 = int(gz + kPad), rr = std::max(1, int(std::lround(0.5 * rw)));
            long ng = 0, mu = 0;
            for (int b = -rr; b <= rr; ++b)
                for (int a = -rr; a <= rr; ++a) {
                    const int u = i1 + a, v = j1 + b;
                    if (u < 0 || v < 0 || u >= W1 || v >= H1) continue;
                    ng += G.nNG[size_t(v) * size_t(W1) + size_t(u)];
                    mu += G.nMulti[size_t(v) * size_t(W1) + size_t(u)];
                }
            const float multi = ng ? float(mu) / float(ng) : 0.0f;
            const int cls = B.cls(gx, gz);
            if (!wetCrowns && (cls == Water || G.water[size_t(j1) * size_t(W1) + size_t(i1)] > 0)) { ++onWater; continue; }
            // HARD SURFACES ARE NOT CROWNS. This delivery classifies only ground
            // and water: rock faces, boulders, cabins and walls are class 1 like
            // the trees. A crown lets pulses through (a multi-return share of
            // 0.3-0.6 round a top); rock and roofs do not. Measured on the first
            // run: tops under 0.2 sat 57-68% on Rock cover at a median slope of
            // 1.3-1.5 (over 50 deg) -- cliff steps against the ground at their foot.
            if (layer == "shrubs" && !B.ndvi.empty()) {
                // A BUSH IS LEAVES: the photograph's infrared round the top (see --layer)
                const float nd = B.nd(gx, gz, 1);
                ++ndHist[size_t(std::clamp(int(std::floor(nd / 0.05f)), 0, 7))];
                if (nd < float(cls == Rock ? minNdviRock : minNdvi)) { ++lowMulti; continue; }
                if (slopeAt(gx, gz) > 0.8) { ++lowMultiSteep; continue; }
            } else {
                if (multi < minMulti) { ++lowMulti; continue; }
                if (multi < minMultiSteep && (cls == Rock || slopeAt(gx, gz) > 0.6)) { ++lowMultiSteep; continue; }
            }
            // Stored in BLOCK coordinates (true + shift): where the engine's ground has it.
            rows[size_t(j)].push_back({float(gx + shiftX), float(gz + shiftZ), hr, std::max(0.5f, rs / 16.0f), ground(gx, gz), multi, cls});
        }
    });
    std::vector<Tree> trees;
    for (auto &r : rows) trees.insert(trees.end(), r.begin(), r.end());
    std::printf("tops     %zu kept; dropped %ld on water, %ld with multi-return share < %.2f, %ld < %.2f on rock or slope > 0.6,"
                " %ld in the padding\n", trees.size(), onWater.load(), lowMulti.load(), minMulti, lowMultiSteep.load(), minMultiSteep,
                outside.load());
    if (layer == "shrubs" && !B.ndvi.empty()) {   // (for the shrubs, that second count is the NDVI test's: < --min-ndvi)
        std::printf("ndvi     tops by NDVI (cut %.2f):", minNdvi);
        for (int q = 0; q < 8; ++q) std::printf(" %s%.2f:%ld", q == 7 ? ">=" : "", 0.05 * q, ndHist[size_t(q)].load());
        std::printf("\n");
    }

    // -- 6. STATISTICS ----------------------------------------------------------
    // GAPS: 1 m cells of the block's land with no return at all, and the
    // largest share of them in any 100 m square (a missing swath shows there).
    {
        long empty = 0, land = 0;
        std::vector<long> sq(size_t(sizeX / 100) * size_t(sizeZ / 100), 0);
        for (int j = 0; j < int(sizeZ); ++j)
            for (int i = 0; i < int(sizeX); ++i) {
                const double gx = i + 0.5 - shiftX, gz = j + 0.5 - shiftZ;   // true position of block cell (i, j)
                if (B.cls(gx, gz) == Water) continue;
                ++land;
                const int u = int(gx + kPad), v = int(gz + kPad);
                if (u < 0 || v < 0 || u >= W1 || v >= H1) continue;
                const size_t k = size_t(v) * size_t(W1) + size_t(u);
                if (G.gcnt[k] || G.nNG[k] || G.water[k]) continue;
                ++empty;
                ++sq[size_t(j / 100) * size_t(sizeX / 100) + size_t(i / 100)];
            }
        std::vector<size_t> order(sq.size());
        for (size_t q = 0; q < sq.size(); ++q) order[q] = q;
        std::sort(order.begin(), order.end(), [&](size_t a, size_t b) { return sq[a] > sq[b]; });
        std::printf("gaps     %.3f%% of the land's 1 m cells have no return; emptiest 100 m squares (block x, z: %% empty, ground m):",
                    100.0 * empty / double(land));
        const int nxq = int(sizeX / 100);
        for (size_t q = 0; q < 5 && q < order.size(); ++q) {
            const int bx = int(order[q] % size_t(nxq)) * 100 + 50, bz = int(order[q] / size_t(nxq)) * 100 + 50;
            std::printf("\n           %4d, %4d: %.1f%%, %.0f", bx, bz, sq[order[q]] / 100.0, B.at(bx - shiftX, bz - shiftZ));
        }
        std::printf("\n");
    }
    // Forested ground: 20 x 20 m cells with >= 10% canopy (CHM >= 2 m) -- the
    // FAO forest threshold on a plot-sized cell; water cells never count.
    const int P = int(std::lround(20.0 / kCell)), px = int(sizeX / 20), pz = int(sizeZ / 20);
    std::vector<uint8_t> forested(size_t(px) * size_t(pz), 0);
    std::vector<float> plotElev(forested.size());
    std::vector<uint8_t> plotWater(forested.size(), 0);
    double canopyCells = 0;
    const int off5 = int(kPad / kCell);
    for (int pj = 0; pj < pz; ++pj)
        for (int pi = 0; pi < px; ++pi) {
            long c = 0;
            for (int b = 0; b < P; ++b)
                for (int a = 0; a < P; ++a) if (chm[size_t(off5 + pj * P + b) * size_t(W5) + size_t(off5 + pi * P + a)] >= 2.0f) ++c;
            canopyCells += c;
            const size_t q = size_t(pj) * size_t(px) + size_t(pi);
            forested[q] = c >= 0.10 * P * P;
            plotElev[q] = B.at(pi * 20 + 10 - shiftX, pj * 20 + 10 - shiftZ);
            plotWater[q] = B.cls(pi * 20 + 10 - shiftX, pj * 20 + 10 - shiftZ) == Water;
        }
    const double bands[] = {1900, 2100, 2300, 2500, 2700, 1e9};
    std::printf("density  trees per hectare (forested = 20 m cells with >= 10%% canopy cover over 2 m)\n");
    std::printf("         band          land ha  forest ha  canopy%%    trees   >=4 m   /ha land  /ha forest\n");
    for (int bnd = -1; bnd < 5; ++bnd) {
        const double lo = bnd < 0 ? -1e9 : bands[bnd], hi = bnd < 0 ? 1e9 : bands[bnd + 1];
        double land = 0, forest = 0;
        for (size_t q = 0; q < forested.size(); ++q) {
            if (plotElev[q] < lo || plotElev[q] >= hi || plotWater[q]) continue;
            land += 0.04;
            if (forested[q]) forest += 0.04;
        }
        long nt = 0, nt4 = 0, ntF = 0;
        for (const Tree &t : trees) {
            if (t.ground < lo || t.ground >= hi) continue;
            ++nt; if (t.h >= 4) ++nt4;
            const int pi = std::min(px - 1, int(t.gx / 20)), pj = std::min(pz - 1, int(t.gz / 20));
            if (forested[size_t(pj) * size_t(px) + size_t(pi)]) ++ntF;
        }
        char name[32];
        if (bnd < 0) std::snprintf(name, sizeof name, "all");
        else if (bnd == 4) std::snprintf(name, sizeof name, "%.0f+", lo);
        else std::snprintf(name, sizeof name, "%.0f-%.0f", lo, hi);
        std::printf("         %-12s %8.0f %9.0f  %7s %8ld %7ld %9.1f %10.1f\n", name, land, forest, "", nt, nt4, land > 0 ? nt / land : 0.0,
                    forest > 0 ? ntF / forest : 0.0);
    }
    std::printf("         canopy cover (CHM >= 2 m) over the whole block: %.1f%%\n", 100.0 * canopyCells / (double(px) * pz * P * P));
    std::vector<float> hs, rs;
    for (const Tree &t : trees) { hs.push_back(t.h); rs.push_back(t.r); }
    std::printf("height   min %.1f  p10 %.1f  p50 %.1f  p90 %.1f  p99 %.1f  max %.1f m\n", pct(hs, 0), pct(hs, 0.1), pct(hs, 0.5), pct(hs, 0.9),
                pct(hs, 0.99), pct(hs, 1.0 - 1e-12));
    std::printf("crown r  min %.1f  p10 %.1f  p50 %.1f  p90 %.1f  max %.1f m\n", pct(rs, 0), pct(rs, 0.1), pct(rs, 0.5), pct(rs, 0.9),
                pct(rs, 1.0 - 1e-12));
    std::printf("histogram (2 m bins; count, %% of trees, median crown r)\n");
    for (int b = 1; b < 32; ++b) {
        std::vector<float> rr;
        for (const Tree &t : trees) if (t.h >= 2 * b && t.h < 2 * b + 2) rr.push_back(t.r);
        if (rr.empty()) continue;
        std::printf("  %2d-%2d m %8zu %5.1f%%  r %.1f\n", 2 * b, 2 * b + 2, rr.size(), 100.0 * rr.size() / trees.size(), pct(rr, 0.5));
    }
    {
        long byCls[6] = {0};
        for (const Tree &t : trees) ++byCls[std::clamp(t.cls, 0, 5)];
        std::printf("on cover forest %ld  meadow %ld  rock %ld  snow %ld  unknown %ld\n", byCls[1], byCls[2], byCls[3], byCls[4], byCls[0]);
        std::vector<float> mf[6];
        for (const Tree &t : trees) mf[std::clamp(t.cls, 0, 5)].push_back(t.multi);
        std::printf("multi    multi-return share round a top, median / p10: forest %.2f/%.2f  meadow %.2f/%.2f  rock %.2f/%.2f\n",
                    pct(mf[1], 0.5), pct(mf[1], 0.1), pct(mf[2], 0.5), pct(mf[2], 0.1), pct(mf[3], 0.5), pct(mf[3], 0.1));
    }

    // -- 7. OUTPUT --------------------------------------------------------------
    {
        FILE *f = std::fopen(outPath.c_str(), "wb");
        if (!f) { std::fprintf(stderr, "cannot write %s\n", outPath.c_str()); return 1; }
        std::fwrite("VBTREE1", 8, 1, f);
        const int32_t c = int32_t(trees.size());
        std::fwrite(&c, 4, 1, f);
        for (const Tree &t : trees) {
            const float rec[4] = {float(t.gx + joinDx), t.gz, t.h, t.r};
            std::fwrite(rec, 4, 4, f);
        }
        std::fclose(f);
        std::printf("wrote    %s: %zu trees (x = block east + %.0f m)\n", outPath.c_str(), trees.size(), joinDx);
    }
    if (!csvPath.empty()) {
        FILE *f = std::fopen(csvPath.c_str(), "w");
        if (f) {
            std::fprintf(f, "utm_e,utm_n,lon,lat,block_x,block_z,joined_x,height_m,crown_r_m,ground_m,multi,cover,slope\n");
            for (const Tree &t : trees) {
                double e, n, lon, la;
                const double tx = t.gx - shiftX, tz = t.gz - shiftZ;   // true position
                X.toUtm(tx, tz, &e, &n);
                X.utm.inv(e, n, &lon, &la);
                std::fprintf(f, "%.2f,%.2f,%.7f,%.7f,%.2f,%.2f,%.2f,%.2f,%.2f,%.2f,%.3f,%d,%.2f\n", e, n, lon, la, t.gx, t.gz, t.gx + joinDx, t.h, t.r,
                             t.ground, t.multi, t.cls, slopeAt(tx, tz));
            }
            std::fclose(f);
            std::printf("wrote    %s\n", csvPath.c_str());
        }
    }
    return 0;
}
