// ---------------------------------------------------------------------------
// clipground.cpp -- see clipground.h. The column grids, built on a worker and
// uploaded a slice at a time.
// ---------------------------------------------------------------------------
#include "world/place.h"
#include "world/clipground.h"

#include "Core/API/NativeHandleTraits.h"   // the staging copies are native D3D12
#include <d3d12.h>

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <climits>
#include <filesystem>
#include <set>   // restoreEdits's tiles

namespace v2 {

namespace {

#pragma pack(push, 1)
struct DemHeader {
    char magic[8];   // "VBDEM01"
    int32_t w, h;
    double originLon, originLat, stepLon, stepLat;
    double metresPerSampleX, metresPerSampleY;
    float minM, maxM;
    int32_t pad[8];
};
struct CovHeader {
    char magic[8];   // "VBCOV03"
    int32_t w, h;
    double originLon, originLat, stepLon, stepLat;
    double metresPerSampleX, metresPerSampleY;
    int32_t rampCount;
    uint8_t ramp[30];
    int32_t pad[28];
};
#pragma pack(pop)
static_assert(sizeof(DemHeader) == 104, "vbdem header");
static_assert(sizeof(CovHeader) == 210, "vbcov header");

// the prototype's hashes (world/ground.cpp, b2aeb410): a column's own numbers,
// keyed on its WORLD 10 cm index, so a strand stands where it stood whatever
// slice it is rebuilt into
uint32_t hashVoxel(int x, int y, int z) {
    uint32_t h = uint32_t(x) * 374761393u + uint32_t(y) * 1103515245u + uint32_t(z) * 668265263u;
    h = (h ^ (h >> 13)) * 1274126177u;
    return h ^ (h >> 16);
}
// SCREE (the ecological floor's loose stones, user 2026-11-17): the stone a 10 cm column (its WORLD index) lies on -- the
// nearest of a jittered grid's points, four columns apart, so the stones are a hand to a foot across and no two alike --
// its hash, and `crack` on the seam between two. TraceGround.slang's screeStone is this, number for number (the bump
// here, the stone's colour there)
// (cell: the grid's spacing in columns -- 4 the scree's, 7 the talus's; crackW the seam's width in columns)
static int64_t stoneDiv(int64_t a, int64_t b) { return a >= 0 ? a / b : -((-a + b - 1) / b); }
uint32_t screeStone(int64_t ci, int64_t cj, bool &crack, int cell = 4, float crackW = 0.9f) {
    const int64_t gx = stoneDiv(ci, cell), gz = stoneDiv(cj, cell);
    float best = 1e9f, second = 1e9f;
    uint32_t id = 0;
    for (int dz = -1; dz <= 1; ++dz)
        for (int dx = -1; dx <= 1; ++dx) {
            const int64_t cx = gx + dx, cz = gz + dz;
            const uint32_t h = hashVoxel(int(cx), int(cz), 1951);
            const float fc = float(cell);
            const float ox = float(ci - cx * cell) + 0.5f - fc * (0.15f + 0.7f * float(h & 1023u) / 1023.0f);
            const float oz = float(cj - cz * cell) + 0.5f - fc * (0.15f + 0.7f * float((h >> 10) & 1023u) / 1023.0f);
            const float d = std::sqrt(ox * ox + oz * oz);
            if (d < best) second = best, best = d, id = h;
            else if (d < second) second = d;
        }
    crack = second - best < crackW;
    return id;
}
// ...AND IN THREE DIMENSIONS, FOR THE TALUS (user 2026-11-18, a cliff of talus drawn as long vertical streaks: "you seem
// to stretch the rock texture on the cliffs: dont do that. fix it"): the stones above are cells of the MAP, so on a wall
// one stone ran the whole height of the face. Here the jittered points stand in a 3D grid -- `cy` the column's height in
// voxels, the same spacing up as across -- so on level ground they are the same broken stones and up a cliff they break
// with height too. TraceGround.slang's screeStone3 is this, number for number (the bump here, the colour there)
// ...STONES OF MANY SIZES (user 2026-11-18: "anyway you could improve the talus texture?"): each point carries a weight
// (bits 27-31 of its hash) taken off its distance, up to 0.3 of a cell -- a heavy point's stone grows into its
// neighbours', a light one's shrinks to a chip -- so the field is blocks and gravel together, not one size; `edge` the
// distance to the nearest other stone (0 on a crack's middle), for the crown's raise and the rim's shade
// ONE ROCK FOR ALL THE GROUND (user 2026-11-19, the scree's small square stones beside the talus's round ones: "theres 2
// different types of patterns here: I need you to make a universal pattern of rock texture. the circles texture is closer
// to what we want... there is less dark grey in between the rocks. I also want you to add variation in rock sizes and make
// the rocks round like the bottom pattern"): the talus AND the soil's scree (floor kind 3) are these stones now -- round
// (screeStone3), sizes from a chip to a block (kRockWeight), a seam a voxel wide (kRockCrackW, was 1.2), each stone one
// or two voxels proud (was up to three: deep cracks drew dark). TraceGround.slang's kRock* are the same numbers
static constexpr int kRockCell = 7;
static constexpr float kRockCrackW = 0.8f, kRockWeight = 0.5f, kRockCrownE = 2.2f;
uint32_t screeStone3(int64_t ci, int64_t cy, int64_t cj, bool &crack, int cell, float crackW, float *edge = nullptr) {
    const int64_t gx = stoneDiv(ci, cell), gy = stoneDiv(cy, cell), gz = stoneDiv(cj, cell);
    float best = 1e9f, second = 1e9f;
    uint32_t id = 0;
    for (int dy = -1; dy <= 1; ++dy)
        for (int dz = -1; dz <= 1; ++dz)
            for (int dx = -1; dx <= 1; ++dx) {
                const int64_t cx = gx + dx, cyy = gy + dy, cz = gz + dz;
                const uint32_t h = hashVoxel(int(cx), int(cz), int(1951 + cyy * 7919));
                const float fc = float(cell);
                const float ox = float(ci - cx * cell) + 0.5f - fc * (0.15f + 0.7f * float(h & 1023u) / 1023.0f);
                const float oz = float(cj - cz * cell) + 0.5f - fc * (0.15f + 0.7f * float((h >> 10) & 1023u) / 1023.0f);
                const float oy = float(cy - cyy * cell) + 0.5f - fc * (0.15f + 0.7f * float((h >> 20) & 1023u) / 1023.0f);
                // (weight up to HALF a cell -- user 2026-11-19, "add variation in rock sizes": was 0.3)
                const float d = std::sqrt(ox * ox + oy * oy + oz * oz) - fc * kRockWeight * float((h >> 27) & 31u) / 31.0f;
                if (d < best) second = best, best = d, id = h;
                else if (d < second) second = d;
            }
    crack = second - best < crackW;
    if (edge) *edge = second - best;
    return id;
}
float warpNoise(int cx, int cz, uint32_t salt) {
    const int gx = int(std::floor(float(cx) / 5.0f)), gz = int(std::floor(float(cz) / 5.0f));
    const float fx = (float(cx) - float(gx) * 5.0f) / 5.0f, fz = (float(cz) - float(gz) * 5.0f) / 5.0f;
    const float sx = fx * fx * (3.0f - 2.0f * fx), sz = fz * fz * (3.0f - 2.0f * fz);
    const float a = float(hashVoxel(gx, gz, int(salt)) & 1023u);
    const float b = float(hashVoxel(gx + 1, gz, int(salt)) & 1023u);
    const float d = float(hashVoxel(gx, gz + 1, int(salt)) & 1023u);
    const float e = float(hashVoxel(gx + 1, gz + 1, int(salt)) & 1023u);
    const float ab = a + (b - a) * sx, de = d + (e - d) * sx;
    return (ab + (de - ab) * sz) * (1.0f / 1023.0f) - 0.5f;
}
// A SMOOTH NOISE IN WORLD METRES (-0.5..0.5) on a `cellM` lattice: the same patch
// whatever level asks, so the coarse rings and the 10 cm one agree where a dry
// meadow's dirt or a flower patch lies
// A SMOOTH 3D NOISE (-0.5..0.5) on a lattice of sx x sy x sz metres -- the cliffs' grooves (texelAt): anisotropic cells
// make features long one way and narrow the other, with no face direction needed
static float noise3(double x, double y, double z, double sxM, double syM, double szM, uint32_t salt) {
    const double X = x / sxM, Y = y / syM, Z = z / szM;
    const double x0 = std::floor(X), y0 = std::floor(Y), z0 = std::floor(Z);
    const int ix = int(x0), iy = int(y0), iz = int(z0);
    float fx = float(X - x0), fy = float(Y - y0), fz = float(Z - z0);
    fx = fx * fx * (3.0f - 2.0f * fx), fy = fy * fy * (3.0f - 2.0f * fy), fz = fz * fz * (3.0f - 2.0f * fz);
    const auto h = [&](int a, int b, int c) {
        return float(hashVoxel(ix + a, iz + c, (iy + b) * 92821 + int(salt)) & 1023u) * (1.0f / 1023.0f);
    };
    const float c00 = h(0, 0, 0) + (h(1, 0, 0) - h(0, 0, 0)) * fx, c10 = h(0, 1, 0) + (h(1, 1, 0) - h(0, 1, 0)) * fx;
    const float c01 = h(0, 0, 1) + (h(1, 0, 1) - h(0, 0, 1)) * fx, c11 = h(0, 1, 1) + (h(1, 1, 1) - h(0, 1, 1)) * fx;
    const float c0 = c00 + (c10 - c00) * fy, c1 = c01 + (c11 - c01) * fy;
    return c0 + (c1 - c0) * fz - 0.5f;
}

float patchNoise(double wx, double wz, double cellM, uint32_t salt) {
    const double x = wx / cellM, z = wz / cellM;
    const double fx0 = std::floor(x), fz0 = std::floor(z);
    const int gx = int(fx0), gz = int(fz0);
    const float fx = float(x - fx0), fz = float(z - fz0);
    const float sx = fx * fx * (3.0f - 2.0f * fx), sz = fz * fz * (3.0f - 2.0f * fz);
    const float a = float(hashVoxel(gx, gz, int(salt)) & 1023u);
    const float b = float(hashVoxel(gx + 1, gz, int(salt)) & 1023u);
    const float d = float(hashVoxel(gx, gz + 1, int(salt)) & 1023u);
    const float e = float(hashVoxel(gx + 1, gz + 1, int(salt)) & 1023u);
    const float ab = a + (b - a) * sx, de = d + (e - d) * sx;
    return (ab + (de - ab) * sz) * (1.0f / 1023.0f) - 0.5f;
}
// PATCH EDGES AT 10 cm (the prototype's, now on the host): the point a column
// reads the 1 m cover at, moved off its own by a smooth warp and a jitter
float warpOf(int cx, int cz, int axis) {
    const uint32_t jh = hashVoxel(cx, cz, 7919);
    const float jit = float(axis == 0 ? (jh & 255u) : ((jh >> 8) & 255u)) * (1.0f / 255.0f) - 0.5f;
    return warpNoise(cx, cz, axis == 0 ? 101u : 211u) * 12.0f + jit * 4.0f;
}

// THE PEAKS' OWN SNOW (user 2026-10-11: "add snow to the tops of mountains, similar to v1.6"):
// v1.6's peakSnowDepth (voxelworld.h at 32473a32), on the streamed DEM. Its line was the top 14% of
// its Tahoe window's relief -- 2,706 m -- kept here as an altitude (this block's relief runs from the
// Carson valley, which would put a relative line over every summit but two). Placed the way
// late-season snow lies: lower on a north face (the ground rising toward +z), down into the hollows
// and off the crests (the curvature over 20 m), shed off anything past a 0.9 grade, the lower edge
// moved tens of metres by a coarse noise so it is a ragged line of snowfields, never a contour.
// Depth up to 1.2 m, REAL: texelAt raises the column by it and nearColumn walks on it.
// h0: the bare ground here, metres above the datum. V2_SNOWLINE=<m asl> moves it; V2_PEAK_SNOW=0 off.
template <typename HeightFn>
float peakSnowM(const HeightFn &hM, double x, double z, float h0, float datum) {
    static const bool kOff = std::getenv("V2_PEAK_SNOW") && std::atoi(std::getenv("V2_PEAK_SNOW")) == 0;
    // (the place's line -- world/place.h: Tahoe's 2,706 m, the Elk Mountains' 3,800)
    static const char *kLineEnv = std::getenv("V2_SNOWLINE");
    const float kLine = kLineEnv ? float(std::atof(kLineEnv)) : place().snowLineAsl;
    constexpr float kFadeM = 45.0f, kAspectM = 140.0f, kHollowM = 900.0f, kDeepM = 1.2f;
    if (kOff) return 0.0f;
    // ANTARCTICA (place.h `arctic`, the island prototype): snow over ALL of it, at any height -- only the steep rock sheds
    // it, as the Dry Valleys' walls and the nunataks stand dark out of the ice
    if (const float aw = arcticWeight(x, z); aw > 0.0f) {
        constexpr double d = 6.0;
        const float vx = (hM(x + d, z) - hM(x - d, z)) / float(2.0 * d);
        const float vz = (hM(x, z + d) - hM(x, z - d)) / float(2.0 * d);
        const float grade = std::sqrt(vx * vx + vz * vz);
        const float shed = std::clamp((1.15f - grade) / 0.45f, 0.0f, 1.0f);
        const float deep = 1.2f * (0.55f + 0.45f * (patchNoise(x, z, 14.0, 1531u) + 0.5f));
        // ...IN PATCHES OVER ITS SEAM (user 2026-10-31: "the lines are pretty abrupt when transitioning between the
        // biomes"): any snow at all reads white, so a weight easing the depth still drew a hard edge -- the band is now
        // snowfields that grow and join as the weight rises (two scales of noise), whole snow past it
        float cover = 1.0f;
        if (aw < 1.0f) {
            const float p = 0.5f + 0.7f * patchNoise(x, z, 90.0, 1537u) + 0.3f * patchNoise(x, z, 23.0, 1543u);
            cover = std::clamp((aw * 1.35f - p) / 0.12f, 0.0f, 1.0f);
        }
        return cover * shed * deep;
    }
    // (in the Grand Canyon laid into the map, its OWN heights -- user 2026-10-31: raised 958 m to sit on the land, its
    //  rims stood over the snow line, which the real one never reaches)
    const float asl = datum + h0 - place().canyonShift * canyonWeight(x, z);
    if (asl < kLine - kAspectM - 60.0f - 35.0f - kFadeM) return 0.0f;   // the cheap exit (the whole lake basin)
    constexpr double d = 6.0, D = 20.0;
    const float vx = (hM(x + d, z) - hM(x - d, z)) / float(2.0 * d);
    const float vz = (hM(x, z + d) - hM(x, z - d)) / float(2.0 * d);
    const float grade = std::sqrt(vx * vx + vz * vz);
    const float northness = grade > 0.02f ? vz / grade : 0.0f;
    const float lap = (hM(x + D, z) + hM(x - D, z) + hM(x, z + D) + hM(x, z - D) - 4.0f * h0) / float(D * D);
    // concave pulls the line DOWN, a crest pushes it up -- clamped, so one cleft cannot drag snow down a mountainside
    const float hollow = std::clamp(lap * kHollowM, -60.0f, 60.0f);
    const float noise = patchNoise(x, z, 55.0, 1511u) * 70.0f;
    const float eff = kLine - kAspectM * northness * std::min(1.0f, grade / 0.3f) - hollow + noise;
    float t = std::clamp((asl - (eff - kFadeM)) / kFadeM, 0.0f, 1.0f);
    if (t <= 0.0f) return 0.0f;
    // steep rock sheds it -- past ~56 deg (a 1.5 grade), held whole to ~42 deg (user 2026-11-17: "make the tips of the
    // mountains snowy. they dont seem so on washington": the Cascades' summits run 0.9-1.4 grades, and the old fade, gone
    // by 0.9, left every tip bare whatever the line)
    t *= std::clamp((1.5f - grade) / 0.6f, 0.0f, 1.0f);
    if (t <= 0.0f) return 0.0f;
    // deeper in the hollows, thinner where it is only just holding on
    const float deep = kDeepM * (0.45f + 0.55f * (patchNoise(x, z, 9.0, 1523u) + 0.5f)) *
                       std::clamp(0.6f + hollow / 60.0f * 0.4f, 0.2f, 1.0f);
    return t * t * (3.0f - 2.0f * t) * deep;
}

template <typename Fn>
void parallelRows(int rows, int threads, Fn fn) {
    std::vector<std::thread> ts;
    for (int k = 0; k < threads; ++k) {
        const int a = rows * k / threads, b = rows * (k + 1) / threads;
        ts.emplace_back([=] { fn(a, b); });
    }
    for (auto &t : ts) t.join();
}


}  // namespace

ClipGround::~ClipGround() {
    if (nearPending_.valid()) nearPending_.wait();   // a window being built reads tiles_
    {
        std::lock_guard<std::mutex> l(mu_);
        quit_ = true;
    }
    cv_.notify_all();
    if (worker_.joinable()) worker_.join();
}

static const ClipGround *gClipActive = nullptr;   // (the ground easedGroundM asks -- the one loaded last)
// THE MAP'S .vbdry (see "THE WATERS TAKEN OUT"): beside the .vbdem named on the command line (--clip-dem), which a code
// swap does not forget as it does this file's statics. Empty with none
extern "C" __declspec(dllimport) char *__stdcall GetCommandLineA(void);
static std::string dryListPath() {
    const char *cl = GetCommandLineA();
    if (!cl) return std::string();
    const std::string s(cl);
    const size_t e = s.find(".vbdem");
    if (e == std::string::npos) return std::string();
    size_t b = s.rfind(' ', e);
    b = b == std::string::npos ? 0 : b + 1;
    if (b < s.size() && s[b] == '"') ++b;
    return s.substr(b, e - b) + ".vbdry";
}
// (the water rules changed in a running game: stamped when the walk's window built on the new rules is in -- waterRulesStamp)
static std::atomic<long long> gWaterStamp{0};
static std::atomic<bool> gWaterStampPending{false};
long long ClipGround::waterRulesStamp() { return gWaterStamp.load(std::memory_order_acquire); }
bool ClipGround::load(const std::string &demPath, const std::string &covPath, std::string *err) {
    ok = false;
    gClipActive = this;
    // THE TILES: baked beside the .vbdem the first time (or when the .vbdem is
    // newer), then only ever read a tile at a time
    std::string tp = demPath;
    if (tp.size() > 6 && tp.compare(tp.size() - 6, 6, ".vbdem") == 0) tp.replace(tp.size() - 6, 6, ".vbtile");
    else tp += ".vbtile";
    std::error_code ec;
    const bool have = std::filesystem::exists(tp, ec);
    const bool stale = have && std::filesystem::exists(demPath, ec) &&
                       std::filesystem::last_write_time(demPath, ec) > std::filesystem::last_write_time(tp, ec);
    if (!have || stale) {
        std::printf("  tiles    %s %s -- baking it from %s (once)\n", tp.c_str(), have ? "is stale" : "is missing",
                    demPath.c_str());
        if (!DemTiles::bake(demPath, covPath, tp, kFloorM, err)) return false;
    }
    if (!tiles_.open(tp, err)) return false;
    // AN ISLAND'S SEA (world/place.h): past the map's edge the ground eases to the sea's own height, the cover there the
    // edge's (the sea's) -- the water on to the horizon
    if (place().hasSea) tiles_.plainM = place().seaAsl - tiles_.datum;
    // ...AND A MERGED MAP'S OLD HORIZON (place.h `plain`): the canyon's river is far under Tahoe's lowest ground
    else if (place().plainAsl > 0.0f) tiles_.plainM = place().plainAsl - tiles_.datum;
    {   // THE LIDAR ROCKS, optional: <name>.vbrocks (tools/rock2tiles) -- or, when its boulders stand
        // as bodies (<name>.vbboulders, TreeStream), only its outcrops: <name>.vboutcrops (rock2boulders)
        std::string rp = tp.substr(0, tp.size() - 7) + ".vbrocks";
        const std::string op = tp.substr(0, tp.size() - 7) + ".vboutcrops", bp = tp.substr(0, tp.size() - 7) + ".vbboulders";
        if (bouldersOn() && std::filesystem::exists(op, ec) && std::filesystem::exists(bp, ec)) rp = op;
        std::string rerr;
        if (std::filesystem::exists(rp, ec) && rocks_.open(rp, &rerr))
            std::printf("  rocks    %s: %d x %d tiles of %.0f m, %zu with rock (lidar, levels 0..%d)\n", rp.c_str(),
                        rocks_.tilesX, rocks_.tilesY, double(rocks_.tc * rocks_.cell), rocks_.stored, kRockLevels - 1);
        else
            std::printf("  rocks    none (%s)\n", rerr.empty() ? (rp + " missing").c_str() : rerr.c_str());
    }
    {   // A LAKE'S SURVEYED BED, optional: <name>.vbbed (tools/geobake --bathy)
        std::string bp = tp.substr(0, tp.size() - 7) + ".vbbed";
        std::string berr;
        std::error_code bec;
        if (std::filesystem::exists(bp, bec) && bed_.open(bp, &berr)) {
            std::printf("  lake bed %s: %d x %d tiles of %.0f m, %zu with a surveyed bed\n", bp.c_str(), bed_.tilesX, bed_.tilesY,
                        double(bed_.tc * bed_.cell), bed_.stored);
            // ...AND ITS LAKE'S SURFACE: the DEM (hydro-flattened) under its surveyed cells, the median
            std::vector<float> lv;
            for (const auto &p : bed_.surveyedAt) lv.push_back(tiles_.heightM(p.first, p.second));
            if (lv.size() >= 5) {
                std::nth_element(lv.begin(), lv.begin() + lv.size() / 2, lv.end());
                bed_.levelM = lv[lv.size() / 2];
                std::printf("  lake bed its lake's surface %.1f m ASL -- other water keeps the shore rule\n",
                            double(bed_.levelM + tiles_.datum));
            }
            // ...OR THE LAKES' SURFACES, LISTED (<name>.vbbed.levels -- see BedTiles::levels): several reservoirs in one bed
            if (FILE *lf = std::fopen((bp + ".levels").c_str(), "r")) {
                double m = 0.0;
                while (bed_.nLevels < BedTiles::kMaxLevels && std::fscanf(lf, "%lf", &m) == 1)
                    bed_.levels[bed_.nLevels++] = float(m - tiles_.datum);
                std::fclose(lf);
                if (bed_.nLevels > 0) {
                    bed_.levelM = bed_.levels[0];
                    std::printf("  lake bed %d lakes' surfaces from %s.levels\n", bed_.nLevels, bp.c_str());
                }
            }
        }
    }
    buildLakeReach();
    {   // THE STANDS, optional: <name>.vbevt (tools/evt2raw.py) -- the floor's moss
        const std::string ep = tp.substr(0, tp.size() - 7) + ".vbevt";
        // the photograph's natural colours for the built land (devAt): greens and browns, not the roofs' and
        // roads' greys and whites, not the water's teal
        natPhotoN_ = 0;
        for (int q = 0; q < std::min(8, tiles_.rampCount); ++q) {
            const int pr = tiles_.ramp[q * 3], pg = tiles_.ramp[q * 3 + 1], pb = tiles_.ramp[q * 3 + 2];
            const int avg = (pr + pg + pb) / 3, mx = std::max(pr, std::max(pg, pb)), mn = std::min(pr, std::min(pg, pb));
            if (avg < 120 && pb <= pg && (mx - mn) >= 10) natPhoto_[natPhotoN_++] = uint8_t(q);
        }
        if (loadStands(ep))
            std::printf("  stands   %s: %d x %d at %.0f m (moss under the firs)\n", ep.c_str(), evtW_, evtH_, double(evtCell_));
    }
    {   // THE MOSS, SCANNED, optional: <name>.vbmoss (tools/moss_scan.py) -- in place of the stands' rule
        const std::string mp = tp.substr(0, tp.size() - 7) + ".vbmoss";
        std::error_code mec;
        if (std::filesystem::exists(mp, mec) && loadMoss(mp)) {
            size_t on = 0;
            for (const auto &t : moss_) on += !t.empty();
            std::printf("  moss     %s: %d x %d at %.0f m, %zu of %zu tiles with moss (scanned: the lidar's floor)\n", mp.c_str(),
                        mossW_, mossH_, double(mossCell_), on, moss_.size());
        }
    }
    {   // THE ROADS, optional: <name>.vbroads (tools/osm_roads.py) -- the ground tracer's asphalt and lines
        const std::string rp = tp.substr(0, tp.size() - 7) + ".vbroads";
        std::error_code rec;
        if (!std::getenv("V2_NO_ROADS") && std::filesystem::exists(rp, rec) && loadRoads(rp))   // (V2_NO_ROADS=1: the A/B)
            std::printf("  roads    %s: %zu segments, a %d x %d grid of %.0f m\n", rp.c_str(), roads.size(), roadGW, roadGH,
                        double(roadCellM));
    }
    {   // THE RIVERS' FLOW, optional: <name>.vbrivers (tools/osm_rivers.py, user 2026-11-15: "bring rivers") -- which way
        // and how fast the water runs (TraceGround's riverFlow, the floating bodies' current)
        const std::string vp = tp.substr(0, tp.size() - 7) + ".vbrivers";
        std::error_code vec;
        // ...OFF (user 2026-11-17: "remove rivers from the game. just restore those water bodies with just regular unflowing
        // water like it was before"): the channels osm_rivers.py stamped stay WATER (that is the cover map, class 5) but
        // nothing flows -- no current, no flow-mapped chop or foam streaks, a lake's still surface and waves.
        // V2_RIVERS=1 loads the flow again
        const char *rv = std::getenv("V2_RIVERS");
        if (rv && rv[0] == '1' && !std::getenv("V2_NO_RIVERS") && std::filesystem::exists(vp, vec) && loadRivers(vp))
            std::printf("  rivers   %s: %zu segments, a %d x %d grid of %.0f m\n", vp.c_str(), rivers.size(), riverGW, riverGH,
                        double(riverCellM));
    }
    {   // THE TUNNELS, optional: <name>.vbtunnels (tools/osm_tunnels.py) -- world/app_tunnel.cpp digs them
        const std::string tp2 = tp.substr(0, tp.size() - 7) + ".vbtunnels";
        std::error_code tec;
        tunnels.clear();
        if (std::filesystem::exists(tp2, tec) && loadTunnels(tp2))
            std::printf("  tunnels  %s: %zu road tunnel(s)\n", tp2.c_str(), tunnels.size());
    }
    datumY = 0.0f;   // world y = height above the datum
    rampCount = tiles_.rampCount;
    std::memcpy(ramp, tiles_.ramp, sizeof ramp);
    std::printf("  clip     %s: %dx%d at 1 m (%.1f x %.1f km), from disk in %d^2 tiles (cache %zu MB); %d levels of "
                "%d^2 (%.0f m .. %.1f km across)\n",
                tp.c_str(), tiles_.w0, tiles_.h0, tiles_.w0 / 1000.0, tiles_.h0 / 1000.0, DemTiles::kTile,
                DemTiles::kCacheBytes >> 20, kLevels, kN, double(kN * cellM(0)), double(kN * cellM(kLevels - 1)) / 1000.0);
    ok = true;
    return true;
}

float ClipGround::nearHeightM(double wx, double wz) const {
    const NearWin *w = nearRaw_.load(std::memory_order_acquire);
    if (w && std::abs(wx - w->x) < kNearHalfM - 2.0 && std::abs(wz - w->z) < kNearHalfM - 2.0) return w->v.heightM(wx, wz);
    return const_cast<DemTiles &>(tiles_).heightM(wx, wz);   // off the window: the cache, locked
}

// A BEACH (cover class 9 -- tahoe_ocean.py's sea beaches, the lakes' sand): what the life asks (user 2026-10-26: "get
// life off of the beaches and put crabs") -- the near window's cover, else the tile cache's (locked)
bool ClipGround::beachAt(double wx, double wz) const {
    const NearWin *w = nearRaw_.load(std::memory_order_acquire);
    if (w && std::abs(wx - w->x) < kNearHalfM - 2.0 && std::abs(wz - w->z) < kNearHalfM - 2.0) return (w->v.cover(wx, wz) >> 4) == 9;
    return (const_cast<DemTiles &>(tiles_).coverAt(wx, wz) >> 4) == 9;
}

// THE LIFE'S SNOW (user 2026-11-20: "put the white fox and white bunny where theres snow on the top of mountains"): the
// peaks' own rule, peakSnowM, off the DEM's level-0 heights -- the snow the ground draws, 20 cm or more of it. Far under
// the line it answers at once (one height), so the forest's spawns pay nothing for it.
bool ClipGround::snowAt(double wx, double wz) const {
    if (!ok || desertAt(wx, wz)) return false;
    DemTiles &t = const_cast<DemTiles &>(tiles_);
    const float h0 = t.heightM(wx, wz);
    static const char *kLineEnv = std::getenv("V2_SNOWLINE");
    const float line = kLineEnv ? float(std::atof(kLineEnv)) : place().snowLineAsl;
    if (h0 + tiles_.datum < line - 400.0f && arcticWeight(wx, wz) <= 0.0f) return false;
    // (>= 5 cm since 2026-11-21 -- user, a bear, deer and turkeys on a white ridge: "remove most of the life on the mountain
    //  peaks... there should only be the goat... white version of the current fox... and a white bunny": the ground draws
    //  snow from one voxel -- 5 cm, snowVox -- and the 20 cm the life asked left the thin white of every ridge to the
    //  forest's kinds)
    return peakSnowM([&t](double x, double z) { return t.heightM(x, z); }, wx, wz, h0, tiles_.datum) >= 0.05f;
}

int ClipGround::nearRockVox(double wx, double wz) const {
    const NearWin *w = nearRaw_.load(std::memory_order_acquire);
    if (!w || std::abs(wx - w->x) >= kNearHalfM - 2.0 || std::abs(wz - w->z) >= kNearHalfM - 2.0) return 0;
    const float r = w->r.raiseM(wx, wz);
    return r > 0.0f ? int(std::lround(r * roadRockKeep(wx, wz) / kCell0)) : 0;   // (none on a road's shoulder -- roadRockKeep)
}

RockTiles::View ClipGround::rockViewFor(int k, int64_t i0, int64_t j0, int64_t i1, int64_t j1) {
    if (k >= kRockLevels || !rocks_.ok()) return {};
    const double s = cellM(k);
    return rocks_.view(double(i0) * s - 1.0, double(j0) * s - 1.0, double(i1) * s + 1.0, double(j1) * s + 1.0);
}

std::function<float(double, double)> ClipGround::drainedDepthOver(const DemTiles::View &v, double x0, double z0,
                                                                  double x1, double z1) {
    auto view = std::make_shared<DemTiles::View>(v);
    auto sh = std::make_shared<Shore>(shoreOf(*view));
    if (!sh->any) return [](double, double) { return 0.0f; };
    if (bed_.ok()) {
        constexpr double m = 4.0 + 2.0 * BedTiles::View::kFillCells;
        sh->bed = bed_.view(x0 - m, z0 - m, x1 + m, z1 + m);
    }
    return [view, sh](double wx, double wz) { return waterDepthM(*sh, *view, wx, wz); };
}

BedTiles::View ClipGround::bedViewFor(int k, int64_t i0, int64_t j0, int64_t i1, int64_t j1) {
    if (!bed_.ok()) return {};
    const double s = cellM(k);
    // (the margin reaches the hole fill's 64 m: a hole by the strip's edge finds the survey past it)
    constexpr double m = 4.0 + 2.0 * BedTiles::View::kFillCells;
    return bed_.view(double(i0) * s - m, double(j0) * s - m, double(i1) * s + m, double(j1) * s + m);
}

std::shared_ptr<ClipGround::NearWin> ClipGround::buildNear(double ex, double ez) {
    auto w = std::make_shared<NearWin>();
    w->v = tiles_.view(0, ex - kNearHalfM, ez - kNearHalfM, ex + kNearHalfM, ez + kNearHalfM);
    w->r = rocks_.view(ex - kNearHalfM, ez - kNearHalfM, ex + kNearHalfM, ez + kNearHalfM);
    w->s = shoreOf(w->v);
    if (bed_.ok()) w->s.bed = bed_.view(ex - kNearHalfM, ez - kNearHalfM, ex + kNearHalfM, ez + kNearHalfM);
    w->x = ex, w->z = ez;
    return w;
}

void ClipGround::pinNear(double ex, double ez) { installNear(buildNear(ex, ez)); }

void ClipGround::installNear(std::shared_ptr<NearWin> w) {
    if (!w) return;
    if (nearOwn_) nearRetired_.push_back({nearOwn_, frame_});
    nearOwn_ = std::move(w);
    nearRaw_.store(nearOwn_.get(), std::memory_order_release);
    // (...AND EVERY NEW WINDOW WITH THE BANK CURVE ON -- user 2026-11-30, a fresh launch: "there are still floating plants and
    //  stick" and a boulder a metre over the cut: what was placed before the window was in, or out past its reach, stood on
    //  the lidar (easedGroundM answers only inside the window) -- placed again once the window is there)
    static const bool coneOn = std::getenv("V2_BANK_CONE") && std::atoi(std::getenv("V2_BANK_CONE")) != 0;
    if (gWaterStampPending.exchange(false) || coneOn)
        gWaterStamp.store(std::chrono::steady_clock::now().time_since_epoch().count(), std::memory_order_release);
    nearRetired_.erase(std::remove_if(nearRetired_.begin(), nearRetired_.end(),
                                      [&](const auto &r) { return frame_ > r.second + kNearRetireFrames; }),
                       nearRetired_.end());
}

int ClipGround::demLevel(int k) {
    int d = 0;
    while (d + 1 < DemTiles::kLevels && float(1 << (d + 1)) <= cellM(k)) ++d;
    return d;
}

namespace {
// how far from the shore a lake keeps getting deeper -- and how far the surveyed bed is held to the
// shore's slope (waterDepthM; 48 -> 128 m 2026-10-11, so the slope reaches ~77 m before it lets go)
constexpr float kShoreM = 128.0f;
// THE STEEPEST A BED FALLS FROM ITS SHORE (user 2026-10-11: "theres also a hard wall at the border of the
// water: fix. make the transition smooth and clean"): metres down a metre out, ~31 degrees
constexpr float kShoreSlope = 0.6f;
// (a BOWL to 30 m, 2026-10-12, user: "the lakes are just flat torqios" -- capped at 10 m every unsurveyed lake was
//  shallow, sunlit sand under clear water, one turquoise from shore to shore; now its middle goes the deep blue a real
//  alpine lake shows, and only the shelf round it stays turquoise)
[[maybe_unused]] float lakeDepthM(float shoreM) { return std::min(30.0f, 0.15f + 0.3f * shoreM); }   // (shelfDepthM's mul 1)

// -- THE TURQUOISE SHELF, FOUR TIMES WIDER AND AS WIDE AS ITS LAKE (user 2026-10-14: "the torqious line is much thinner
//    then it was. can you make the torqious 4x more surface area. but also make sure that the ratio also takes into
//    consideration the size of the body of water so its porportional") ---------------------------------------------
// A bed falls from its shore at `slope` (0.3 the unsurveyed rule, kShoreSlope the survey's) only once it is past a
// SHELF: down to kShelfDepthM it falls at slope * shelfMul, and shelfMul is kShelfRefM over the lake's REACH (the
// farthest any of its water lies from a shore -- half its width), held to [kShelfMinMul, 1]. A lake 200 m across
// (reach 100 m) gets a shelf four times the old width; a pond's shelf stays its old share of it; a big lake's stops
// at kShelfMaxReachM's. Past the shelf the old slope goes on, so the middles keep their deep blue.
constexpr float kShelfDepthM = 3.0f;
constexpr float kShelfRefM = 25.0f;
constexpr float kShelfMaxReachM = 128.0f;
constexpr float kShelfMinMul = kShelfRefM / kShelfMaxReachM;
// THE SHELF ENDS IN A DROP-OFF (user 2026-10-14: "the water artifact is still there"): widened four times its shelf
// ran past kShoreM (128 m, where the shore distance stops counting) -- a big lake was 2 m deep from bank to middle and
// the bed showed through the waves all over the near water. It ends by kShelfMaxEdgeM now, and falls from there at
// kDropSlope at least, so a lake's middle is deep blue again.
constexpr float kShelfMaxEdgeM = 96.0f;
constexpr float kDropSlope = 1.0f;
float shelfDepthM(float shoreM, float slope, float mul) {
    const float edge = std::min((kShelfDepthM - 0.15f) / (slope * mul), kShelfMaxEdgeM);
    const float s = (kShelfDepthM - 0.15f) / edge;
    return shoreM <= edge ? 0.15f + s * shoreM : kShelfDepthM + std::max(slope, kDropSlope) * (shoreM - edge);
}

// EACH LAKE'S REACH, ONCE, OVER THE WHOLE MAP (buildLakeReach, at load): the cover at 16 m, every 4-connected patch of
// water labelled, and each of its cells given the patch's largest distance to land. Whole-map, not per strip: a strip
// sees part of a big lake, and a reach measured in it would differ from its neighbour's -- a seam at the strip's edge.
struct LakeReach {
    int w = 0, h = 0;
    double x0 = 0.0, z0 = 0.0, cell = 16.0;
    std::vector<uint16_t> m;   // metres; 0 = land
    std::vector<uint16_t> d;   // ...and each cell's own distance to land, metres (the bowl past kShoreM)
    float distAt(double wx, double wz) const {   // bilinear, metres; 0 on land
        if (d.empty()) return 0.0f;
        const double fx = (wx - x0) / cell - 0.5, fz = (wz - z0) / cell - 0.5;
        const int ix = int(std::floor(fx)), iz = int(std::floor(fz));
        const float tx = float(fx - ix), tz = float(fz - iz);
        auto at = [&](int x, int z) {
            x = std::clamp(x, 0, w - 1), z = std::clamp(z, 0, h - 1);
            return float(d[size_t(z) * size_t(w) + size_t(x)]);
        };
        const float a = at(ix, iz) + (at(ix + 1, iz) - at(ix, iz)) * tx;
        const float b = at(ix, iz + 1) + (at(ix + 1, iz + 1) - at(ix, iz + 1)) * tx;
        return a + (b - a) * tz;
    }
    float cellAt(int ix, int iz) const {
        uint16_t r = 0;   // (the cell itself, or a 16 m cell's neighbours: water on its edge, a creek narrower than a cell)
        for (int dz = -1; dz <= 1; ++dz)
            for (int dx = -1; dx <= 1; ++dx) {
                const int x = ix + dx, z = iz + dz;
                if (x < 0 || z < 0 || x >= w || z >= h) continue;
                r = std::max(r, m[size_t(z) * size_t(w) + size_t(x)]);
                if (dx == 0 && dz == 0 && r) return float(r);
            }
        return float(r);
    }
    // BILINEAR between the cells' middles (user 2026-11-30, water.bat from above: "theres some shading issues in the water"
    // -- a lighter square in a pond, its corner on the 16 m grid): the underwater layers' tread is 2 m + 12% of the reach,
    // and read off one cell the reach jumped at a cell's edge -- every layer jumped with it, along the cell's straight side.
    // Now it eases across the cells, the layers bend instead of breaking
    float at(double wx, double wz) const {
        if (m.empty()) return 0.0f;
        const double fx = (wx - x0) / cell - 0.5, fz = (wz - z0) / cell - 0.5;
        const int ix = int(std::floor(fx)), iz = int(std::floor(fz));
        const float tx = float(fx - ix), tz = float(fz - iz);
        const float a = cellAt(ix, iz) + (cellAt(ix + 1, iz) - cellAt(ix, iz)) * tx;
        const float b = cellAt(ix, iz + 1) + (cellAt(ix + 1, iz + 1) - cellAt(ix, iz + 1)) * tx;
        return a + (b - a) * tz;
    }
    // ...AND EACH BODY'S ONE LEVEL (water.bat -- user 2026-11-28: "I want you to level out the water. just make it one y
    // level" -> "well one body of water is at one y level"): lab = the cell's body (-1 land), lvl = that body's lowest
    // water sample, metres over the datum -- its outlet, so it never stands over a bank. levelAt: the body under (wx, wz),
    // or a neighbour's for a creek narrower than a 16 m cell (the lowest of them); -1 where none
    std::vector<int32_t> lab;
    std::vector<float> lvl;
    std::vector<float> spanM;   // (how far its own water's samples rise over its lowest, metres -- a lake's little, a river's a lot)
    // ...AND ITS COMMONEST LEVEL, and the share of its cells there (earth.bat's one level a lake -- user 2026-11-29: "make the
    // water flat.. different lakes can be at different y levels... its just that one body of water is one y level"): a lake's
    // flat is most of its cells; a river's water is spread over its fall
    std::vector<float> modeM, modeShare;
    // the body under (wx, wz), or a neighbour's (the lowest), as levelAt; -1 none
    int bodyAt(double wx, double wz) const {
        if (lab.empty()) return -1;
        const int ix = int(std::floor((wx - x0) / cell)), iz = int(std::floor((wz - z0) / cell));
        int best = -1;
        for (int dz = -1; dz <= 1; ++dz)
            for (int dx = -1; dx <= 1; ++dx) {
                const int x = ix + dx, z = iz + dz;
                if (x < 0 || z < 0 || x >= w || z >= h) continue;
                const int32_t b = lab[size_t(z) * size_t(w) + size_t(x)];
                if (b < 0) continue;
                if (dx == 0 && dz == 0) return int(b);
                if (best < 0 || lvl[size_t(b)] < lvl[size_t(best)]) best = int(b);
            }
        return best;
    }
    float levelAt(double wx, double wz) const {
        if (lab.empty()) return -1.0f;
        const int ix = int(std::floor((wx - x0) / cell)), iz = int(std::floor((wz - z0) / cell));
        float best = -1.0f;
        for (int dz = -1; dz <= 1; ++dz)
            for (int dx = -1; dx <= 1; ++dx) {
                const int x = ix + dx, z = iz + dz;
                if (x < 0 || z < 0 || x >= w || z >= h) continue;
                const int32_t b = lab[size_t(z) * size_t(w) + size_t(x)];
                if (b < 0) continue;
                if (dx == 0 && dz == 0) return lvl[size_t(b)];
                best = best < 0.0f ? lvl[size_t(b)] : std::min(best, lvl[size_t(b)]);
            }
        return best;
    }
};
std::shared_ptr<const LakeReach> gLakeReach;
// ...AND THE BODIES AT THE FINE LEVEL (user 2026-11-29, a shot of a raised slab of the river standing on the rest: a creek
// narrower than 16 m reads as land in most of the 16 m cells, so long stretches had no body near and kept the old per-cell
// levels -- a step of water, with straight edges along the 16 m cells). Built with LakeReach where the map is small enough
// (1 m on water.bat's 1 km): every 4-connected stretch of water its own body, its level the lower of its water's low (3rd
// percentile) and its low bank's -- so no water stands over its own sand, and all of one water is one level
struct FineBodies {
    int w = 0, h = 0;
    double x0 = 0.0, z0 = 0.0, cell = 1.0;
    std::vector<int32_t> lab;   // (-1 land)
    std::vector<float> lvl;     // metres over the datum
    float levelAt(double wx, double wz, double reachM) const {
        const int ix = int(std::floor((wx - x0) / cell)), iz = int(std::floor((wz - z0) / cell));
        if (ix >= 0 && iz >= 0 && ix < w && iz < h) {
            const int32_t b = lab[size_t(iz) * size_t(w) + size_t(ix)];
            if (b >= 0) return lvl[size_t(b)];
        }
        const int r = std::max(1, int(std::ceil(reachM / cell)));
        float best = -1.0f;
        for (int dz = -r; dz <= r; ++dz)
            for (int dx = -r; dx <= r; ++dx) {
                const int x = ix + dx, z = iz + dz;
                if (x < 0 || z < 0 || x >= w || z >= h) continue;
                const int32_t b = lab[size_t(z) * size_t(w) + size_t(x)];
                if (b >= 0 && lvl[size_t(b)] >= 0.0f && (best < 0.0f || lvl[size_t(b)] < best)) best = lvl[size_t(b)];
            }
        return best;
    }
};
std::shared_ptr<const FineBodies> gFineBodies;
// ...AND TWICE THAT (user 2026-10-14, later: "I want you to double the torqious water edges surface area"): every
// lake's shelf twice as wide again, the same share of its size
constexpr float kShelfWiden = 4.0f;   // (and twice again: "double the torqious water surface area again")
float shelfMulAt(double wx, double wz) {
    const LakeReach *lr = gLakeReach.get();
    if (!lr) return 1.0f / kShelfWiden;
    const float r = lr->at(wx, wz);
    if (r <= 0.0f) return 1.0f / kShelfWiden;
    return std::clamp(kShelfRefM / std::min(r, kShelfMaxReachM), kShelfMinMul, 1.0f) / kShelfWiden;
}
bool isWater(uint8_t cover) { return (cover >> 4) == 5; }
static bool bankConeOn() {   // (water.bat's bank curve -- beachRampM)
    static const bool on = std::getenv("V2_BANK_CONE") && std::atoi(std::getenv("V2_BANK_CONE")) != 0;
    return on;
}
// THE SAND EASES INTO THE WATER (user 2026-11-29: "keep pursuing the river fixes in water.bat ... there should be a smooth
// transition between water and the sandy banks"): a beach column within kBeachRampM of water comes down to one voxel over
// that water's level along a smoothstep of its distance -- no lip, no wall of sand at the waterline. Sand only (trees stand
// on the lidar, and a bank under them is left as it is), and nothing that rises over 2 m there (a cliff keeps its face).
// The 1 m view only (level 0 and the walk's window); `S` is ClipGround::Shore. false: no water near, h stands
constexpr double kBeachRampM = 4.0;
// ...AND A LOW BANK OF ANYTHING ELSE AT THE WATER'S EDGE, SHORTER (2026-11-29, the shots: a dirt or grass bank cell at the
// waterline kept its lidar height while the sand and the made-dry cells round it came down -- a row of single columns
// standing up): within kBankRampM, when it rises no more than kBankRampRiseM over the water
constexpr double kBankRampM = 2.0;
constexpr float kBankFloorM = 2.0f;   // (see beachRampM: no ground within this of a water under that water)
constexpr float kBankRampRiseM = 1.0f;
// THE ROADS THE BANK CURVE LEAVES ALONE (user 2026-12-01, earth.bat: "bridge isnt connected" with the curve on, then walls on a
// lake's banks with it off -> "do 2": the curve back, but not under the roads): the map's road grid, set when it is loaded
// (loadRoads); beachRampM's cut fades out toward any road -- none on it or within kConeRoadKeepM of its edge, the whole cut
// from kConeRoadFullM out -- so a road and its embankment, and a bridge's ends, keep the lidar's ground
static const ClipGround *gRoadGround = nullptr;   // (...and taken again by waterDepthM after a blink reload resets it)
constexpr double kConeRoadKeepM = 4.0, kConeRoadFullM = 12.0;
template <class S> bool beachRampM(const S &sh, const DemTiles::View &v, double x, double z, float h, float *out,
                                   double rampM = kBeachRampM, float maxRiseM = 2.0f) {
    // (WATER.BAT'S, AND EARTH.BAT'S SAND -- user 2026-11-29: "apply those smoothed sand edges patches to earth.bat": under the
    //  new water's switch too; the low banks of anything else (rampM == kBankRampM) stay water.bat's -- earth.bat's forests
    //  come down to the water, and a bank lowered under a tree on the lidar would leave it floating)
    static const bool kWaterBat = std::getenv("V2_NEW_WATER") && std::atoi(std::getenv("V2_NEW_WATER")) != 0;
    const bool on = kWaterBat || (gPondTerraces.load(std::memory_order_relaxed) && rampM > kBankRampM + 0.01);
    if (!on || !sh.any || (v.d != 0 && !bankConeOn())) return false;   // (the curve: every ring -- see s below)
    // THE BANK AS ONE SMOOTH CURVE UP FROM THE WATER (water.bat's V2_BANK_CONE -- user 2026-11-30: "now can you smooth the banks
    // that go up against water. there are straight walls here" -> "figure out the math involved on making the banks do a
    // smooth transition from water to bank"). The old rule eased a bank toward the water along a smoothstep only when it rose
    // under 1 m (sand 2 m) -- anything taller kept the lidar's face: a wall of dirt out of the water. Now every bank is cut
    // down to a curve rising from the water, whatever its height:
    //     c(d) = L + v + f(d),   f(d) = m d^2 / (2a)        d < a   (flat at the water, bending up)
    //                                  = m (d - a/2)         d >= a  (then a steady slope m)
    //     m = max(m0, (h - L - v) / (Rc - a/2 - 1))           (steep enough to meet the bank a metre before the reach Rc
    //                                                        ends -- the cut never stops in a wall at its edge)
    // L the water's level, v a voxel, d the distance to that water's edge; the lowest curve of every water in reach, and the
    // ground the smooth minimum of it and the lidar (polynomial, k = kConeSoftM) -- no crease where the cut meets the land.
    // Land under the curve is untouched; only a cliff more than kConeCliffM over the water keeps its face. Sand lies at
    // m 0.35 (a beach), anything else at 0.7 (a bank of earth, ~35 degrees). Trees stand on the cut (easedGroundM)
    static const bool kCone = std::getenv("V2_BANK_CONE") && std::atoi(std::getenv("V2_BANK_CONE")) != 0;
    const bool coneSand = rampM > kBankRampM + 0.01;
    // (ONE CURVE FOR EVERY GROUND -- the live watcher's shot: sand cut at 0.35 beside earth cut at 0.7 stood a metre apart
    //  along the line where the cover changed, a wall of earth and rock over the beach. coneSand kept for the old rule)
    (void)coneSand;
    const float coneM = 0.3f, coneA = 3.0f;   // ("smooth out the beach more": 0.45 / 2 m before)
    constexpr float kConeReachM = 10.0f, kConeCliffM = 14.0f, kConeSoftM = 0.4f;   // (cliff 14, not 8 -- a river drawn at its foot stands its banks 7-8 m over it: "theres a cylinder wall and another wall behind it")
    if (kCone) maxRiseM = kConeCliffM;
    // (EVERY RING, NOT ONLY THE 1 m ONE, with the curve -- user 2026-11-30: "be sure to apply these changes everywhere to this
    //  water.bat map": the coarser rings round you read the DEM's coarser levels and drew their banks uncut, the cut coming
    //  in as you walked up. They search the same metres a sample of theirs at a time)
    const double s = kCone ? double(1 << v.d) : 1.0;
    const double gx = std::floor((x + 0.5 * double(v.w0)) / s), gz = std::floor((z + 0.5 * double(v.h0)) / s);
    // (LAND UNDER A LAKE'S LEVEL eases back down over kBermM -- see below -- so the search reaches that far)
    constexpr double kBermM = 8.0;
    if (kCone) rampM = kConeReachM;
    const int R = int(std::ceil(std::max(rampM, kBermM) / s)) + 1;
    // NO WATER IN REACH, NOTHING TO DO (2026-12-02, "the fps drops hard when near water": the sampler at Gorge Lake put the
    // animals' ground questions in this search -- ~380 cover reads each, nearly all with no water in reach). The same
    // samples the loop below reads (cover() clamps to the view; so does waterIn): none water -> got and bermM stay unset ->
    // false, exactly as the loop would end
    if (!sh.waterIn(v, int(gx) - R - v.a0, int(gx) + R - v.a0, int(gz) - R - v.b0, int(gz) + R - v.b0)) return false;
    // (EASED TOWARD EVERY WATER CELL IN REACH, THE LOWEST KEPT -- the first take eased toward the NEAREST one, and sand
    //  between two waters at different levels came down to the higher and stood as a wall over the lower)
    float got = 1.0e9f, floorM = -1.0e9f, bermM = -1.0e9f;
    float gotBase = 0.0f, gotD = 0.0f, floorBase = 0.0f, floorD = 0.0f;   // (which water each came from -- see kCone's end)
    for (int dz = -R; dz <= R; ++dz)
        for (int dx = -R; dx <= R; ++dx) {
            const double cx = (gx + double(dx) + 0.5) * s - 0.5 * double(v.w0), cz = (gz + double(dz) + 0.5) * s - 0.5 * double(v.h0);
            // (the distance to the cell's nearest EDGE, not its middle: the ramp meets the water where the water starts)
            const double ex = std::max(0.0, std::abs(cx - x) - 0.5 * s), ez = std::max(0.0, std::abs(cz - z) - 0.5 * s);
            const float d = float(std::sqrt(ex * ex + ez * ez));
            if (d > std::max(rampM, kBermM)) continue;
            if (!isWater(v.cover(cx, cz)) || sh.dryAt(v, cx, cz)) continue;
            const float l = sh.levelAt(v, cx, cz);
            // (FLUSH WITH THE WATER, not a voxel over it -- the shots showed that voxel as a lip all along the edge)
            // (...ONE VOXEL OVER IT after all: sand flush with the water's top is shaded as under it -- black in a shadow)
            const float base = (l >= 0.0f ? l : v.heightM(cx, cz)) + ClipGround::kCell0;
            // (NEVER UNDER A WATER BESIDE IT -- user 2026-11-29, a shot of a sandy bank in black steps: between two waters of
            //  different levels the sand eased toward the lower one sat under the higher one's surface, and sand under a
            //  water's surface is shaded as under it -- black. Within kBankFloorM of any water it stays over that water)
            // (...THE CURVE'S FLOOR SLOPES AWAY TOO -- V2_BANK_CONE, a strip of land between a pond and the river a metre
            //  under it: held at the pond's level for 2 m and then cut to the river's curve, a step of a metre. Now it may
            //  fall from a water's level at the curve's own slope past the first metre -- both sides one smooth bank)
            if (kCone) {
                const float fl = base - coneM * std::max(0.0f, d - 1.0f);
                if (fl > floorM) floorM = fl, floorBase = base, floorD = d;
            } else if (d <= kBankFloorM) floorM = std::max(floorM, base);
            if (h - base > maxRiseM) continue;   // (a cliff over this water keeps its face)
            float t = std::clamp(d / float(rampM), 0.0f, 1.0f);
            t = t * t * (3.0f - 2.0f * t);
            // (LAND UNDER THE WATER'S LEVEL SLOPES BACK DOWN TO ITSELF -- user 2026-11-29, earth.bat, a beach with a wall a metre
            //  high along it: "its still severely broken" / "the banks are carved odd". The lidar's sand behind a lake stood
            //  lower than the lake (628.7 m over 627.1-627.8), and every such cell in reach was raised flat to the water's
            //  level and then dropped back to the lidar where the reach ended -- the wall. Now it is held over the water only
            //  within kBankFloorM, then eases back down to the lidar by the reach's end: a berm, not a step)
            if (h < base) {
                float u = std::clamp((d - kBankFloorM) / (float(kBermM) - kBankFloorM), 0.0f, 1.0f);
                u = u * u * (3.0f - 2.0f * u);
                bermM = std::max(bermM, base + (h - base) * u);   // (the NEAREST water holds it up: the highest, not the lowest)
            } else if (kCone && d <= rampM) {   // (the curve -- see kCone above)
                // (...ITS SLOPE ENOUGH TO MEET THE LAND IN REACH -- user 2026-11-30, the live watcher's shot of a beach cut into a
                //  bowl with a dark wall at its back: the last 3 m's steep rise was a cliff wherever the bank stood taller than
                //  the slope could climb. Now the slope is the larger of m and what reaches the bank's height a metre before
                //  the reach ends -- a low bank gets its beach, a tall one a steeper even slope, and none ends in a wall)
                const float mEff = std::max(coneM, (h - base) / (float(kConeReachM) - 0.5f * coneA - 1.0f));
                const float f = d < coneA ? mEff * d * d / (2.0f * coneA) : mEff * (d - 0.5f * coneA);
                if (base + f < got) got = base + f, gotBase = base, gotD = d;
            } else if (d <= rampM) {
                got = std::min(got, base + (h - base) * t);
            }
        }
    if (got > 1.0e8f && bermM < -1.0e8f) return false;
    if (kCone && got < 1.0e8f) {   // (the smooth minimum of the curve and the lidar: no crease at the top of the cut)
        const float k = kConeSoftM, q = std::max(k - std::abs(h - got), 0.0f) / k;
        got = std::min(h, got) - q * q * k * 0.25f;
        // (...NEVER UNDER ITS WATER'S VOXEL -- user 2026-12-01, earth.bat, a camera shot of Ross Lake's beach: black blobs on the
        //  sand a few metres up from the waterline. The smooth minimum takes up to k/4 = 10 cm off where the curve and the lidar
        //  meet, and near the water that put the sand flush with the lake's top -- shaded as under it, black. gotBase is that
        //  water's level plus a voxel: the floor the curve itself never goes under)
        got = std::max(got, gotBase);
    }
    if (kCone) {   // (the cut, held up by the sloped floor of every water in reach -- which is the berm too: land under a
                   //  water's level beside it rises to it and falls away at the curve's slope. The old berm eased back to the
                   //  lidar by 8 m, and that lidar held a bank uncut beside a small water a few metres over it)
        const float cut = got > 1.0e8f ? h : got;
        float res = std::max(cut, floorM);
        // (...BUT LAND BETWEEN A WATER AND A LOWER ONE RAMPS FROM THE ONE TO THE OTHER -- the live watcher's shot: a strip of
        //  sand between the lake and a pond over it was held at the pond's floor all across and met the lake as a wall.
        //  Where the higher water's floor would hold the land over the lower water's cut, the land goes from the lower's
        //  level at its edge to the higher's at its own, in the share of the distances to the two)
        if (floorM > cut && got < 1.0e8f && floorBase > gotBase + 0.5f * ClipGround::kCell0) {
            const float share = gotD / std::max(gotD + floorD, 1.0e-3f);
            res = std::max(cut, std::min(floorM, gotBase + (floorBase - gotBase) * share));
        }
        // (...NOT UNDER A ROAD -- see gRoadGround: weighed by the nearest pad a road answers to, in 2 m steps)
        if (res != h && gRoadGround && gRoadGround->onRoad(x, z, kConeRoadFullM)) {
            // (within kConeRoadFullM of a road's edge: the tightest pad that still finds it is how near -- 0 at kConeRoadKeepM
            //  and under, the whole cut at kConeRoadFullM)
            float w = 1.0f;
            for (double pad = kConeRoadFullM - 2.0; pad >= kConeRoadKeepM - 1e-6; pad -= 2.0) {
                if (!gRoadGround->onRoad(x, z, pad)) break;
                w = float((pad - kConeRoadKeepM) / (kConeRoadFullM - kConeRoadKeepM));
            }
            res = h + (res - h) * w;
        }
        *out = res;
        return true;
    }
    *out = std::max(got > 1.0e8f ? bermM : std::max(got, bermM), floorM);
    return true;
}
// THE WATER'S LEVEL (shoreOf): a patch wholly in view whose banks span no more than this is a pond,
// one level; a river's cell takes the lowest bank within kRiverReachM (both banks of a creek); a
// window of water whose DEM spans no more than kFlatVox is hydro-flattened -- the DEM is its surface
constexpr int kPondRimVox = 10;
constexpr float kRiverReachM = 6.0f;
constexpr int kFlatVox = 2;
// ...AND NEVER FAR FROM THE WATER'S OWN HEIGHT (user 2026-11-17, Diablo Dam: "the river is still artifacting. it displays a
// flat png over it again and again" -> "it happens right at the dam"): "flush with the lowest bank" was taken whatever the
// bank's height -- at a coarse level a "bank" is the average of a canyon wall or a dam's face, tens of metres over or
// under the water, and the water went there: flat sheets in the air, a different set at every level. A level rule may
// now raise the water at most kLevelUpVox over its own DEM sample and lower it at most kLevelDownVox (the flush fit a
// creek needs at 1 m); past that the DEM is the water's surface. (With world/tilereduce.h -- water and land no longer
// averaged together in the pyramid -- a lake's samples are its level at every level.)
constexpr int kLevelUpVox = 6, kLevelDownVox = 10;
// THE LEVEL RULES' VERSION: a code swap (blink) that brings a new one repaints every level and
// re-pins the walk's window once (ClipGround::update), so the running game shows the new water
constexpr int kWaterRulesVer = 72;   // (72: what stands on a cut bank finds the cut outside the fine box and by rivers no body holds -- floating saplings and shells; 71: the mesh never over the drawn ground anywhere, water near or not; 70: ...and by any water the map knows, not only a fine body; 69: ...in the fine bodies' box too, to 20 m from a water; 68: the secondary rays' mesh never over the ground as drawn near water -- the canyon river's black square in the sand; 67: the beds eased under 45 m (tanh) -- the pale middle; 66: 65: the deep past the banks' first 10 steps one smooth bowl, no flat tread down a long lake's middle; 64: 63: one step rule for surveyed and unsurveyed lakes under the new water -- the rectangle on Ross Lake; 62: the secondary rays' ground mesh lowered under the bank curve outside the fine bodies' box too -- the black blobs; 61: the seaweed picked again on the new beds; 60: a lake held under its own water by its low bank no more than kHoldMaxM -- Ross Lake's black sand and walls; 58: lakes twice as deep past the banks' first 3 layers, the curve kept off roads, its sand never under its water's voxel; 57: the underwater layers' tread eased across the 16 m reach grid, no square seams; 56: water.bat's water at its own map height -- rivers follow the land; 55: water.bat's sand never stone on a grade; 54: the curve cuts banks to 14 m; trees placed again in place; 53: the coarser rings read the cover through the patch warp too; 52: litter on the cut at its corners, nothing standing on the curve's water, webs on trunks; 51: puddles cut with the banks; what stands placed again on every window; 50: waters taken out (.vbdry); the curve gentler, 0.3 over a 3 m foot; 49: land between two waters ramps from one to the other; the curve on every ring; 48: one bank curve for sand and earth alike; 47: no lidar rock standing within the bank curve's reach; litter, hives and webs on the cut; 46: the same, set off again for the running game; 45: the mesh under the whole bank curve, boulders on the cut, what stands placed again; 44: the bank curve steepens to meet the land in reach, no wall at its end; 43: one level a connected water again, the banks cut to the curve (V2_BANK_CONE); 42: 39: land under a lake's level a berm, the lake's edge at its level; 38: earth.bat under V2_NEW_WATER keeps its own lake levels, 0.3 m snap; 37: earth.bat's lakes one level each, the map agreeing)   // (36: earth.bat's sand eased into the water)   // (32: a surveyed lake's bank cells to its level; 31: earth.bat's lakes one level each; 30: the waterline smoothed over a voxel or two of level, at the lowest; 29: earth.bat's unsurveyed shores in water.bat's steps; 28: no bank under a water beside it; 27: low banks at the edge eased too; 26: the sand a voxel over the water again; 25: the bodies at the fine level; 24: one level where water touches, the sand flush; 23: ...toward the lowest water near; 22: the sand eased into the water; 21: no body over its own low bank, 2026-11-29; 2: the levels held to the water's own height, 2026-11-17; 3: the organic pond bed, 11-28; 4: smooth sand; 5: smooth waterline; 6: the bed unjittered; 7: 5 m treads; 8: treads by the water's size; 9: no smooth waterline on rivers; 10: earth.bat's new water, the beds over the survey; 11: the main lake 2x deep; 12: clean bands; 13: clean even steps; 14: the main lake's 5-6 layers; 15: smaller steps; 16: water.bat's smaller steps; 17: no smooth waterline at any level step; 18: river levels in bands; 19: one level a body of water)
int gWaterRulesSeen20261012 = 0;
std::atomic<bool> gPondTerraces{false};   // ClipGround::setPondTerraces -- read by waterDepthM on the strip workers
std::atomic<bool> gTerraceRepaint{false};
// THE NEW WATER'S BEACHES (user 2026-11-28, a shot of the pond's sand: "make the beaches have a smoother patterns, instead
// of this jagged pattern"): the sand's 10 cm steps ran along the 1 m lidar's own cells -- straight runs, sharp corners,
// zig-zags. On a beach cell (cover class 9) the height is the lidar's averaged over two rings (1.1 m and 2.2 m), so each
// step's edge is a curve. Only with the new water (or water.bat's V2_POND_TERRACES); texelAt and nearColumn alike, so
// what is drawn is what is walked.
// (water.bat's V2_NEW_WATER / V2_POND_TERRACES -- and since the same afternoon earth.bat's [L] "new water" switch again:
//  "I want you to impelement all of water.bats featured ... make the main lake on earth.bat have the same beach mechanics"
//  -- it was water.bat's alone for an hour, "make sure to only be effecting water.bat")
bool beachSmoothOn() {
    static const bool env = (std::getenv("V2_POND_TERRACES") && std::atoi(std::getenv("V2_POND_TERRACES")) != 0) ||
                            (std::getenv("V2_NEW_WATER") && std::atoi(std::getenv("V2_NEW_WATER")) != 0);
    return env || gPondTerraces.load(std::memory_order_relaxed);
}
template <class H> float smoothBeachM(H &&h, double x, double z) {
    float s = 4.0f * h(x, z);
    for (int q = 0; q < 6; ++q) {
        const double a = double(q) * 1.0471976;
        s += 1.5f * h(x + 1.1 * std::cos(a), z + 1.1 * std::sin(a));
    }
    for (int q = 0; q < 8; ++q) {
        const double a = double(q) * 0.7853982 + 0.3926991;
        s += h(x + 2.2 * std::cos(a), z + 2.2 * std::sin(a));
    }
    return s / 21.0f;   // (4 + 6 x 1.5 + 8)
}
// A SMOOTH VALUE NOISE in [-1, 1] at world (x, z) over cells of `cell` metres (water.bat's organic pond bed): fixed by the
// world point alone, so every level and the walk's window agree
float bedNoise(double x, double z, double cell, uint32_t salt) {
    const double fx = x / cell, fz = z / cell;
    const double ix = std::floor(fx), iz = std::floor(fz);
    const float tx = float(fx - ix), tz = float(fz - iz);
    auto h = [salt](int64_t a, int64_t b) {
        uint32_t k = uint32_t(a) * 0x8DA6B343u ^ uint32_t(b) * 0xD8163841u ^ salt;
        k ^= k >> 15, k *= 0x2C1B3C6Du, k ^= k >> 12, k *= 0x297A2D39u, k ^= k >> 15;
        return float(k & 0xFFFFFFu) / 8388607.5f - 1.0f;
    };
    const int64_t a = int64_t(ix), b = int64_t(iz);
    const float sx = tx * tx * (3.0f - 2.0f * tx), sz = tz * tz * (3.0f - 2.0f * tz);
    const float p = h(a, b) + (h(a + 1, b) - h(a, b)) * sx;
    const float q = h(a, b + 1) + (h(a + 1, b + 1) - h(a, b + 1)) * sx;
    return p + (q - p) * sz;
}
}  // namespace

float ClipGround::waterDepthHere(const Shore &sh, const DemTiles::View &v, double wx, double wz) const {
    if (!gRoadGround && !roads.empty()) gRoadGround = this;   // (a blink reload starts the file's statics over -- see gRoadGround)
    constexpr float kSeaDeepM = 40.0f;
    if (place().hasSea && std::fabs(v.heightM(wx, wz) - (place().seaAsl - tiles_.datum)) < 0.3f) {
        if (std::fabs(wx) > 0.5 * double(tiles_.w0) - 1.0 || std::fabs(wz) > 0.5 * double(tiles_.h0) - 1.0) return kSeaDeepM;
        return std::min(kSeaDeepM, 0.2f + 0.4f * sh.at(v, wx, wz));
    }
    return waterDepthM(sh, v, wx, wz);
}

float ClipGround::waterDepthM(const Shore &sh, const DemTiles::View &v, double wx, double wz) {
    const float shoreD = sh.at(v, wx, wz);
    const float mul = shelfMulAt(wx, wz);   // the lake's shelf (shelfDepthM)
    // THE UNSURVEYED BED IS A SMOOTH BOWL (user 2026-10-14: "can you smooth out the terrain under water? its flat, then
    // it drops off with jagged terrain, then is flat again"): the shore distance stops at kShoreM, so the bed ran flat on
    // the shelf, fell at 45 degrees to the cap and lay flat again -- a cliff of 10 cm columns between two floors. Past
    // the shelf it now eases (smoothstep) from the shelf's depth to the lake's own, reached at its middle (its REACH,
    // buildLakeReach), on the whole-map shore distance (16 m, bilinear) blended in where the fine one runs out. A lake's
    // depth: 0.2 x its reach, 6..30 m -- a 300 m-wide lake ~30 m, a pond its shelf and a little more.
    const LakeReach *lrp = gLakeReach.get();
    const float reach = lrp ? lrp->at(wx, wz) : 0.0f;
    float farD = shoreD;
    if (lrp && shoreD > 48.0f) {
        const float c = std::max(shoreD, lrp->distAt(wx, wz));
        const float t = std::clamp((shoreD - 48.0f) / (kShoreM - 48.0f), 0.0f, 1.0f);
        farD = shoreD + (c - shoreD) * t * t * (3.0f - 2.0f * t);
    }
    // V2_LAKE_MAX_DEPTH (m): no unsurveyed water deeper than this -- water.bat's pond (user 2026-11-28: "simulate a pond"):
    // a beaver pond is 1-2.5 m deep, where this rule takes a 470 m pond's middle to 60 m
    static const float kMaxDepthEnvM = std::getenv("V2_LAKE_MAX_DEPTH") ? std::max(0.3f, float(std::atof(std::getenv("V2_LAKE_MAX_DEPTH"))))
                                                                      : -1.0f;
    // (...and the NEW WATER's beds go no deeper than 10 m, every map alike -- [L], setPondTerraces; user 2026-11-28: "make
    //  sure they are exactly the same")
    constexpr float kNewWaterMaxDepthM = 10.0f;
    static const bool kNewWaterEnv = std::getenv("V2_NEW_WATER") && std::atoi(std::getenv("V2_NEW_WATER")) != 0;   // (water.bat)
    const float kMaxDepthM = kMaxDepthEnvM > 0.0f ? kMaxDepthEnvM
                           : kNewWaterEnv || gPondTerraces.load(std::memory_order_relaxed) ? kNewWaterMaxDepthM : 1.0e9f;
    // V2_POND_TERRACES=1 -- THE BED IN SMOOTH LAYERS DOWN INTO THE WATER (water.bat, user 2026-11-28: "smooth out the beaches
    // and create a smooth cascading layers downwards into the water. not a fan of the current beach design"): the rule's
    // straight shelf, its depth read off the cover's nearest 1 m shore distance, came out as rings of 10 cm steps cut along
    // the shoreline's pixel staircase. Here, where nothing was surveyed: the smoothed shore distance (Shore::atSmooth), and
    // the bed falls in even layers -- a flat tread of V2_TERRACE_W m (5), then a rounded drop of V2_TERRACE_H m (0.4) over
    // its last 40% -- from 0.15 m at the waterline, until V2_LAKE_MAX_DEPTH
    // (water.bat's V2_NEW_WATER holds them on too -- a blink reload's fresh gPondTerraces never drops them there)
    static const bool kTerracesEnv = (std::getenv("V2_POND_TERRACES") && std::atoi(std::getenv("V2_POND_TERRACES")) != 0) ||
                                     (std::getenv("V2_NEW_WATER") && std::atoi(std::getenv("V2_NEW_WATER")) != 0);
    const bool kTerraces = kTerracesEnv || gPondTerraces.load(std::memory_order_relaxed);   // (or the new water's switch)
    float terraceM = -1.0f;
    // (the main lake: twice the cap, 20 m -- see stepM below; its drops 0.5 m, not 2 x 0.4 -- "I only see 2 layers. I want to
    //  see atleast 5-6": six layers inside the ~3 m the jade shows the bed through, still deeper than ever by the middle)
    const float kDeepMul = sh.bed.any ? 2.0f : 1.0f;
    // (water.bat's own: 0.3 m drops on its unsurveyed water -- user 2026-11-28: "on water.bat. can you create smaller steps...
    //  some of the cascading steps are too flat"; earth.bat's new water keeps its 0.4)
    // (EARTH.BAT'S SHORES AS WATER.BAT'S -- user 2026-11-29: "make the shore water beds match water.bat": an unsurveyed lake's
    //  steps under the new water switch too, not only water.bat's env -- the surveyed reservoirs keep theirs)
    const bool kWaterBatSteps = kNewWaterEnv || gPondTerraces.load(std::memory_order_relaxed);
    // (ONE RULE UNDER THE NEW WATER, SURVEYED OR NOT -- user 2026-12-01, from over Ross Lake: "notice this patterin in the middle
    //  of the lake ... smooth this out/remove it": sh.bed.any is the VIEW's -- whether a ground tile's window touches the bed
    //  survey -- so tiles over the reservoir took the surveyed lakes' narrower treads and deeper drops and their neighbours
    //  did not: a pale rectangle with straight sides down the lake. Under the new water every lake now steps alike)
    const float kDropMul = kWaterBatSteps ? 0.75f : sh.bed.any ? 0.875f : 1.0f;   // (0.35 m drops -- "MAKE THE STEPS SMALLER"; was 0.5 m)
    {   // (once: which way the pond's bed goes -- the user: "the beaches are still uneffected")
        static bool said = false;
        if (kTerraces && !said) {
            said = true;
            std::printf("water: terraces on, survey bed %s (levels %d, level %.2f)\n", sh.bed.any ? "present (the layers over it -- the new water)" : "none",
                        int(sh.bed.nLevels), double(sh.bed.levelM));
            std::fflush(stdout);
        }
    }
    // (...OVER THE SURVEYED BEDS TOO since 2026-11-28 -- user: "make the main lake on earth.bat have the same beach mechanics
    //  ... along with the same cascading beach steps. ignore the real water data for the under water bed": with the new water
    //  a reservoir's reconstructed bed (.levels) and Tahoe's survey give way to the layers like any unsurveyed lake)
    if (kTerraces) {
        // THE TREAD WEIGHTED BY THE WATER'S SIZE (user 2026-11-28: "can you extend the edges out more underwater: do 2x" -> "but
        // also weight the shallow band against the size of the body of water. rivers should have these extended underwater
        // edges for example" -> "double it again"): 2 m + 12% of its REACH (the farthest any of it lies from a bank -- the lake
        // map's, 16 m cells), 3..18 m -- a creek's ~3 m layers, the pond's ~10 m, a big lake's 18 m. A river too narrow for the
        // 16 m map to see counts as 8 m to its middle. V2_TERRACE_W (m) sets one width for all
        static const float kTreadEnvM = std::getenv("V2_TERRACE_W") ? std::max(0.5f, float(std::atof(std::getenv("V2_TERRACE_W")))) : -1.0f;
        const float reachR = reach > 0.0f ? reach : 8.0f;
        // (the MAIN LAKE's half as wide -- user 2026-11-28, a shot of Diablo's shelf: "I only see 2 layers. I want to see atleast
        //  5-6": its 18 m treads and 0.8 m drops put the third layer under more water than the jade lets the bed through)
        const float kTreadM = kTreadEnvM > 0.0f ? kTreadEnvM : std::clamp(2.0f + 0.12f * reachR, 3.0f, 18.0f) * (kWaterBatSteps ? 0.4f : sh.bed.any ? 0.35f : 1.0f);   // (water.bat: 0.4 -- "too flat")   // ("MAKE THE STEPS SMALLER": 0.35, was 0.5)
        static const float kStepM = std::getenv("V2_TERRACE_H") ? std::max(0.1f, float(std::atof(std::getenv("V2_TERRACE_H")))) : 0.4f;
        // CLEAN CASCADING STEPS (user 2026-11-28, a shot of Diablo's shelf: "can you clean up this water pattern?" -> "it should
        // be clean cascading steps"): no wander and no per-place drop any more -- they were the "organic" pass of the same
        // morning ("make the beaches more organic, less of the weird patterns"), and grown with the 10-18 m treads they folded
        // the layers into blobs, islands of shallow in the deep and pinched eyes. Now the shore distance averaged over a radius
        // that grows with the tread (0.4 x, 3..8 m -- two rings of taps), and every layer the same width and the same drop:
        // even bands following the shore down
        const double smoothR = std::clamp(0.4 * double(kTreadM), 3.0, 8.0);
        const float d = std::max(0.0f, sh.atSmooth(v, wx, wz, smoothR));
        // THE MAIN LAKE TWICE AS DEEP (user 2026-11-28: "double the depth on earth.bat. the main lake again..we're focusing on
        // the main lake, then we'll do the whole map"): a lake with a surveyed bed -- Diablo, and Ross and Gorge with it, the
        // reservoirs' .levels beds -- goes to 2x the cap (20 m), its drops 1.25x and its treads half (5-6 layers in sight)
        const float stepM = kDropMul * kStepM;
        // THE SAME STEPS ALL THE WAY DOWN (user 2026-11-28 night, a shot from above of a North Cascades shore: "make the steps
        // match the initial cascading steps from the beach: keep these cascading steps all the way down consistently under
        // the waterbed as well. the waterbed still has very flat areas"): the fine shore distance stops counting at kShoreM
        // (128 m), so every layer past it was one flat floor. Past 30 m out it hands over (by 60 m) to the whole-map distance
        // (LakeReach::distAt, 16 m cells), averaged over a 24 m ring so the deep contours run smooth, not in the map's
        // straight runs and corners -- and the beach's own tread and drop go on unchanged to the middle
        float dd = d;
        if (lrp) {
            const float tFar = std::clamp((d - 30.0f) / 30.0f, 0.0f, 1.0f);
            if (tFar > 0.0f) {
                float farAvg = 2.0f * lrp->distAt(wx, wz);
                for (int q = 0; q < 8; ++q)
                    farAvg += lrp->distAt(wx + 24.0 * std::cos(0.7853982 * q), wz + 24.0 * std::sin(0.7853982 * q));
                farAvg /= 10.0f;
                dd = d + (std::max(d, farAvg) - d) * tFar * tFar * (3.0f - 2.0f * tFar);
            }
        }
        const float k = std::floor(dd / kTreadM), f = dd / kTreadM - k;   // (which layer; how far across it, 0..1)
        const float u = std::clamp((f - 0.6f) / 0.4f, 0.0f, 1.0f);        // (the drop: the last 40% of the tread)
        // TWICE AS DEEP, THE BANKS' STEPS AS THEY WERE (user 2026-12-01, earth.bat: "can you also make the lakes twice as deep
        // while keeping the banks the same stepping pattern. the lakes floor is very flat"): the first kDeepFrom layers off the
        // shore drop stepM each, as before; past them each drop grows, to kDeepMax x stepM by kDeepFrom + kDeepOver layers, and
        // stays there -- the same treads, the middle ~twice as deep, falling all the way in. V2_LAKE_DEEPEN (default 2; 1: as before)
        static const float kDeepMax = std::getenv("V2_LAKE_DEEPEN") ? std::max(1.0f, float(std::atof(std::getenv("V2_LAKE_DEEPEN")))) : 2.0f;
        constexpr float kDeepFrom = 3.0f, kDeepOver = 6.0f;
        const auto dropAt = [&](float i) { return 1.0f + (kDeepMax - 1.0f) * std::clamp((i - kDeepFrom) / kDeepOver, 0.0f, 1.0f); };
        const auto dropsBefore = [&](float kk) {   // (the sum of the drops of layers 0 .. kk-1, closed form)
            const float a = std::min(kk, kDeepFrom);
            const float n = std::clamp(kk - kDeepFrom, 0.0f, kDeepOver);   // (layers on the ramp: drop 1 + (m-1) j / over, j = 0..n-1)
            const float b = n + (kDeepMax - 1.0f) * (n * (n - 1.0f) * 0.5f) / kDeepOver;
            const float c = std::max(0.0f, kk - kDeepFrom - kDeepOver) * kDeepMax;
            return a + b + c;
        };
        terraceM = 0.15f + stepM * (dropsBefore(k) + dropAt(k) * u * u * (3.0f - 2.0f * u));
        // ...AND PAST kSmoothFrom LAYERS ONE SMOOTH BOWL (user 2026-12-01, from over Ross Lake: "there is still a pattern in the
        // middle of the lake that is noticable"): a long lake's middle line is nearly one distance from its shores for
        // kilometres, so its last tread was one huge flat -- seen from above, a pale shape edged by the drops round it. Past
        // the banks' steps the bed now falls on as a continuous slope (the same drops, spread across each tread), meeting the
        // stepped bed exactly at kSmoothFrom: no treads, no edges, out in the deep
        constexpr float kSmoothFrom = 10.0f;
        if (const float kk = dd / kTreadM; kk > kSmoothFrom) terraceM = 0.15f + stepM * dropsBefore(kk);
        // ...EASED UNDER kSoftMaxM, NEVER CUT (the same hour: a bed past ~47 m drew pale from the air -- Ross Lake's deepest
        // strip, and a flat 48 m cap's floor alike, edged on that contour): depth = M tanh(depth / M) -- a 10 m shelf keeps
        // 9.8, a 30 m one ~26, and the deepest middle runs on toward M in a smooth bowl, under the pale band's depth
        constexpr float kSoftMaxM = 45.0f;
        terraceM = kSoftMaxM * std::tanh(terraceM / kSoftMaxM);
    }
    auto ruleRaw = [&](float d) {
        // (the shelf NO WIDER THAN 45% OF THE WAY TO THE MIDDLE, 2026-10-25: widened to 96 m it was the whole of a 200 m
        //  lake bar its last few metres -- 3 m deep from bank to middle, no room for a fish; a pond keeps its old shelf)
        const float wide = std::min((kShelfDepthM - 0.15f) / (0.3f * mul), kShelfMaxEdgeM);
        // (...and 25%, the same evening -- a screenshot of its lakes: "I need you to make lakes deeper")
        const float edge = reach > wide + 1.0f ? std::min(wide, std::max(6.0f, 0.25f * reach)) : wide;
        if (reach <= edge + 1.0f) return std::min(30.0f, shelfDepthM(d, 0.3f, mul));
        if (d <= edge) return 0.15f + (kShelfDepthM - 0.15f) * d / edge;   // (the shelf, down to its 3 m at its edge)
        // ...DEEPER ON AVERAGE (user 2026-10-25: "can you make the water in lakes deeper on average, they seem to shallow.
        // I dont see any fish currently" -- a fish needs 3 m of open water, ai/lake.cpp kOpenFishMinDepthM): the middle
        // 0.35 x its reach, 10..40 m (was 0.2, 6..30), and past the shelf the bed falls away FIRST and eases into the
        // middle (an ease-out, was a smoothstep that stayed near the shelf's 3 m for the first stretch) -- the turquoise
        // shelf before it as wide as it was, up to 45% of the way in (above)
        // (...deeper again the same evening: 0.5 x the reach, 15..60 m -- the drop past the shelf kept the quadratic ease-out,
        //  a cubic's first stretch is a 60 degree wall in a 200 m lake)
        const float deep = std::clamp(0.5f * reach, std::max(15.0f, kShelfDepthM + 1.0f), 60.0f);
        const float t = std::clamp((farD - edge) / std::max(reach - edge, 1.0f), 0.0f, 1.0f);
        const float u = 1.0f - (1.0f - t) * (1.0f - t);
        return kShelfDepthM + (deep - kShelfDepthM) * u;
    };
    auto rule = [&](float d) { return std::min(ruleRaw(d), kMaxDepthM); };
    // (the terraces ALL THE WAY DOWN -- user 2026-11-28: "keep the beaches cascading under water, the bottom is very flat":
    //  layer after layer to the lake's own middle depth (the bowl's: 0.5 x its reach, 15..60 m) or V2_LAKE_MAX_DEPTH,
    //  where it was the shelf's 3 m and a flat bottom past it)
    // (...NO FLOOR UNDER THEM -- the same night: the 10 m new-water cap (20 m on a surveyed lake) and the bowl's 0.5 x reach
    //  were the flat bottoms the steps ran into. The steps alone now, to the lake's middle -- where the shore distance stops
    //  growing -- under a 90 m backstop; V2_LAKE_MAX_DEPTH, where a launcher sets it, still caps them)
    if (terraceM >= 0.0f) {
        (void)kDeepMul;
        // (48 m, not 90, since 2026-12-01 -- user, from over Ross Lake after the lakes were made twice as deep: "there is still a
        //  pattern in the middle of the lake that is noticable": the strip past ~51 m deep down its middle drew pale, edged on
        //  that depth's contour. The steps stop at 48 m -- still twice the old middle -- and nothing is that deep)
        constexpr float kStepsBackstopM = 90.0f;   // (48 for an hour -- a flat floor of its own; the bowl past kSmoothFrom instead)
        return std::min(terraceM, kMaxDepthEnvM > 0.0f ? kMaxDepthEnvM : kStepsBackstopM);
    }
    auto held = [&](float d) { return shelfDepthM(d, kShoreSlope, mul); };             // the survey's shore slope
    // NOT THE SURVEYED LAKE (its surface is not the survey's lake's: Fallen Leaf, a pond, a creek): its own rule
    // ...WITHIN HALF A METRE, NOT TWO (user 2026-10-14: "theres square artifacts in the water"): the lagoons behind the
    // south shore (Pope marsh, round (-1417, 16721)) stand 0.7..1.9 m over Tahoe's hydro-flattened 1897.89 and read
    // the survey's 512 m tiles -- junk 0.3..3.7 m depths in some cells, the coarse fill in the rest: turquoise blots
    // cut off square at the tile edges. Tahoe's own DEM is flat to the centimetre; a lagoon is not Tahoe.
    if (sh.bed.nLevels > 0 ? !sh.bed.levelNear(v.heightM(wx, wz), 0.5f)
                           : sh.bed.levelM > -1.0e8f && std::fabs(v.heightM(wx, wz) - sh.bed.levelM) > 0.5f)
        return rule(shoreD);
    // A RECONSTRUCTED RESERVOIR BED IS TAKEN AS IT IS (user 2026-11-27 late: "can you smooth out the terrain under the
    // water. it is very jagged"): a .levels bed (tools/reservoir_bed.py, the soap-film shape) already shoals smoothly to
    // its bank -- the survey rules below cut a 3 m shelf, a 45 degree wall and a step at kShoreM into it, all off the 1 m
    // cover's chamfer distance, creased along every stair of the pixel shoreline. Only a waterline guard is kept (no
    // steeper than 45 degrees from the 1 m bank, where the 4 m bed and the 1 m cover disagree by a cell).
    // (put back 2026-11-27 night after the restore to f12b2c7c -- user: "whats wrong with the water?": the smooth bed
    //  data stayed, this reader went with the restore, and the old rules stepped it into rings again)
    if (sh.bed.any && sh.bed.nLevels > 0) {
        // (the guard only on the fine levels, cells of 4 m or less -- the user 2026-11-27 night, from the air: "the water is
        //  still doing it": a far level's shore distance is its own cells' chamfer, nearest-sampled, so on a 16 m level it
        //  stepped 16, 32, 48 m and the 45 degree cap turned the bed into nested terraces of turquoise; there the bed's own
        //  4 m cells are finer than the level, nothing to guard)
        const float guard = (shoreD < kShoreM && v.d <= 2) ? 0.15f + shoreD : 1.0e9f;   // (shoreD stops at kShoreM: no cap past it)
        if (const float d = sh.bed.depthM(wx, wz); d > 0.0f) return std::min(d, guard);
        if (const float n = sh.bed.nearDepthM(wx, wz); n > 0.0f) return std::min(n, guard);
        if (const float c = sh.bed.coarseDepthM(wx, wz); c > 0.0f) return std::min(c, guard);
        return rule(shoreD);
    }
    if (sh.bed.any) {
        float d = sh.bed.depthM(wx, wz);
        // THE SURVEY MEETS THE SHORE ON A SLOPE: its 2 m cells carry their depth right up to the waterline
        // (bilinear among the cells that have one), so where the 1998 survey's nearest cell is a few metres
        // deep the lake stood against its bank as a sheer wall from bed to surface. Within kShoreM of the
        // shore the bed is held to kShoreSlope below the waterline; past it the survey is the bed as it was.
        if (d > 0.0f) return shoreD < kShoreM ? std::min(d, held(shoreD)) : d;
        // ...AND WHERE IT HAS NO DEPTH, THE SHORE RULE GOES NO DEEPER THAN THE SURVEY ROUND IT: the
        // survey's holes along the shore were dug to the rule's 10 m beside cells a few decimetres deep
        // -- the floor fell away from the beach and met the surveyed shelf as a wall to the surface
        const float n = sh.bed.nearDepthM(wx, wz);
        // (past the shore band the hole takes the survey round it -- the rule's 10 m cap stood every hole in deep
        //  water up as a pillar from the floor, user 2026-10-12: "underwater has these weird pillar artifacts")
        if (n > 0.0f) return shoreD < kShoreM ? std::min(rule(shoreD), n) : n;
    }
    // ...AND A HOLE FARTHER FROM THE SURVEY (or a whole tile without one): the whole lake's filled depth
    // (BedTiles::Coarse), held to the shore slope near the bank as the survey is
    if (const float c = sh.bed.coarseDepthM(wx, wz); c > 0.0f)
        return shoreD < kShoreM ? std::min(c, held(shoreD)) : c;
    return rule(shoreD);
}

DemTiles::View ClipGround::viewFor(int k, int64_t i0, int64_t j0, int64_t i1, int64_t j1) {
    const int d = demLevel(k);
    // the slope's samples and the patch warp -- and the shore distance (kShoreM)
    const double s = cellM(k), margin = std::max(3.0 * double(1 << d) + 1.0, double(kShoreM) + double(1 << d));
    return tiles_.view(d, double(i0) * s - margin, double(j0) * s - margin, double(i1) * s + margin,
                       double(j1) * s + margin);
}

// LOCAL voxel column (i, j) as level 0's texel has it: the solid top (under a
// lake, its BED) and the water over it, voxels -- the same rules as texelAt, off
// the player's window, so the body stands, swims and sinks where the eye sees
float ClipGround::peakSnowAt(const DemTiles::View &v, double wx, double wz) const {
    if (desertAt(wx, wz)) return 0.0f;   // (no peak snow in the desert -- see texelAt)
    return peakSnowM([&v](double x, double z) { return v.heightM(x, z); }, wx, wz, v.heightM(wx, wz), tiles_.datum);
}

void ClipGround::nearColumn(int i, int j, int *top, int *water, bool bodies) const {
    const double x = originX + (double(i) + 0.5) * kCell0, z = originZ + (double(j) + 0.5) * kCell0;
    const bool builtHere = !evt_.empty() && builtAt(x, z);   // (texelAt's rule: no building-rocks, no pools)
    int rock = builtHere ? 0 : nearRockVox(x, z), wv = 0;
    if (rock && (const_cast<DemTiles &>(tiles_).coverAt(x, z) >> 4) == 9) rock = 0;   // (none on a beach -- texelAt's rule)
    float pondL = -1.0f;
    float madeWetL = -1.0f, madeDryL = -1.0f;   // (the new water's smooth waterline -- smoothShoreAt)
    const NearWin *w = nearRaw_.load(std::memory_order_acquire);
    if (w && w->s.any && std::abs(x - w->x) < kNearHalfM - 2.0 && std::abs(z - w->z) < kNearHalfM - 2.0) {
        const int64_t ci = int64_t(i) + std::llround(originX / kCell0), cj = int64_t(j) + std::llround(originZ / kCell0);
        const double fx = (double(ci) + 0.5 + warpOf(int(ci), int(cj), 0)) * kCell0;
        const double fz = (double(cj) + 0.5 + warpOf(int(ci), int(cj), 1)) * kCell0;
        const bool cw = isWater(w->v.cover(fx, fz)) && !w->s.dryAt(w->v, fx, fz) &&
                        !(builtHere && builtWaterGone(x, z, w->v.heightM(x, z)));   // (a puddle is ground -- Shore::dryAt; a pool too)
        bool wet = cw;
        if (!builtHere && beachSmoothOn()) {   // (the new water's smooth waterline -- smoothShoreAt, as texelAt)
            float L = -1.0f;
            const bool s2 = smoothShoreAt(w->s, w->v, x, z, cw, &L);
            if (s2 != cw) wet = s2, (s2 ? madeWetL : madeDryL) = L;
        }
        if (wet) {
            // (water.bat: the bed read at the column's own middle, not through the patch warp's jitter -- the layers' edges under
            //  the water as smooth as the waterline; user 2026-11-28: "on water.bat, smooth the edges under water as well")
            const bool sm = beachSmoothOn();
            wv = int(std::clamp(std::lround(waterDepthHere(w->s, w->v, sm ? x : fx, sm ? z : fz) / kCell0), 1L, long(kMaxWaterVox)));
            rock = 0;
            pondL = madeWetL >= 0.0f ? madeWetL : w->s.levelAt(w->v, fx, fz);   // the water's level there, as texelAt
        }
    } else if (isWater(const_cast<DemTiles &>(tiles_).coverAt(x, z)) &&
               !(builtHere && builtWaterGone(x, z, const_cast<DemTiles &>(tiles_).heightM(x, z)))) {
        // ...AND PAST THE NEAR WINDOW A LAKE IS STILL A LAKE (user 2026-10-11: "there are elk on the
        // water"): it read as dry ground at the hydro-flattened DEM -- the water's surface -- so the
        // land animals spawned and walked out on it. The cover says water (the tile cache, locked, as
        // the height is); the depth is a nominal kFarLakeVox, the shore rule needing the window's view.
        wv = kFarLakeVox;
        rock = 0;
    }

    // the water's level IS its surface, flush with the bank, even over a DEM dipping under it
    float hM = pondL >= 0.0f ? pondL : nearHeightM(x, z);
    if (wv == 0 && pondL < 0.0f && beachSmoothOn() && (beachAt(x, z) || madeDryL >= 0.0f))   // (the new water's smooth sand)
        hM = smoothBeachM([this](double px, double pz) { return nearHeightM(px, pz); }, x, z);
    if (madeDryL >= 0.0f) hM = std::max(hM, madeDryL + kCell0);   // (sand made of a water cell: just over the water, as texelAt)
    if (wv == 0 && pondL < 0.0f && beachSmoothOn() && (beachAt(x, z) || madeDryL >= 0.0f) && w &&
        std::abs(x - w->x) < kNearHalfM - 6.0 && std::abs(z - w->z) < kNearHalfM - 6.0) {   // (down to the water -- beachRampM)
        float rm = 0.0f;
        if (beachRampM(w->s, w->v, x, z, std::round(hM / kCell0) * kCell0, &rm)) hM = rm;
    } else if (wv == 0 && pondL < 0.0f && beachSmoothOn() && !builtHere && w && std::abs(x - w->x) < kNearHalfM - 6.0 &&
               std::abs(z - w->z) < kNearHalfM - 6.0) {   // (a low bank of anything else -- as texelAt)
        float rm = 0.0f;
        if (beachRampM(w->s, w->v, x, z, std::round(hM / kCell0) * kCell0, &rm, kBankRampM, kBankRampRiseM) && (rm < hM || bankConeOn())) hM = std::min(hM, rm), rock = 0;   // (the curve on: no rock standing on it either -- "smooth the rocks out")
    }
    *top = int(std::lround(hM / kCell0)) + rock - wv;
    // THE PEAKS' SNOW, walked on (texelAt adds the same)
    if (wv == 0 && !desertAt(x, z) && !beachAt(x, z))   // (none in the desert, nor on a beach -- see texelAt)
        *top += int(std::lround(peakSnowM([this](double px, double pz) { return nearHeightM(px, pz); }, x, z, hM, tiles_.datum) / kCell0));
    *water = showWater ? wv : 0;   // (the WORLD box's water off: the dry bed, walked on)
    // UNDER A BOULDER THE GROUND IS ITS GROUND LINE (bodyBaseVox), never the lidar's lump -- which is the rock itself,
    // seen from above -- for the walk and a body alike (user 2026-10-13: "clean up the physics on the rocks")
    // ...BUT ONLY WHERE THE BOULDER STANDS (user 2026-10-18: "its still falling through sometimes ... and the terrain isnt
    // updating properly"): the ground line reached out past the stone, over the ring the bare-earth lump spreads to,
    // so round a boulder there was DRAWN stone that nothing stood on -- a chunk the pick dug out of it fell to the
    // ground line through the stone you could see, and the dig (which reads this) found the column's top under its
    // bite and took nothing, or took it at the wrong height. Now clamped only over the boulder itself (bodyTopVox, the
    // walk's own test of a boulder under a point): its body and the window's voxels hold what is there; past it, the
    // drawn lump is the ground.
    if (const auto &base = bodies ? walkBaseVox : bodyBaseVox; base && wv == 0) {
        const int b = base(x, z);
        // (a body's floor asks the column's four corners, as bodyBaseVox does -- a boulder stands off the 10 cm grid)
        const auto onStone = [&]() {
            if (!bodyTopVox) return true;
            if (bodies) return bodyTopVox(x, z) != INT_MIN;
            constexpr double e = 0.049;
            return bodyTopVox(x - e, z - e) != INT_MIN || bodyTopVox(x + e, z - e) != INT_MIN || bodyTopVox(x - e, z + e) != INT_MIN ||
                   bodyTopVox(x + e, z + e) != INT_MIN;
        };
        if (b != INT_MAX && b < *top && onStone()) *top = b;
    }
    // ...and A BOULDER'S BODY over it (bodyTopVox): its top, where the rock stands -- the walk's only; a loose body
    // has the boulder itself, voxel for voxel, in its window
    if (bodies && bodyTopVox && wv == 0) {
        const int b = bodyTopVox(x, z);
        if (b != INT_MIN && b > *top) *top = b;
    }
    // WHAT WAS DUG: the column's new height (never under water -- the dig refuses lakes)
    if (editsMain_ && !editsMain_->empty() && wv == 0) {
        const int64_t ci = int64_t(i) + std::llround(originX / kCell0), cj = int64_t(j) + std::llround(originZ / kCell0);
        const auto it = editsMain_->find(editKey(ci, cj));
        if (it != editsMain_->end()) *top = std::min(*top, int(editTop(it->second)));
    }
    // ...AND A CAVE UNDER IT, to the walk: its own voxels stand there instead (setWalkCut)
    if (walkCut_ && walkCutOn && wv == 0) {
        const int64_t ci = int64_t(i) + std::llround(originX / kCell0), cj = int64_t(j) + std::llround(originZ / kCell0);
        const auto it = walkCut_->find(editKey(ci, cj));
        if (it != walkCut_->end()) *top = std::min(*top, int(it->second));
    }
}

bool ClipGround::loadTunnels(const std::string &path) {
    FILE *f = std::fopen(path.c_str(), "rb");
    if (!f) return false;
    char magic[8] = {};
    int32_t n = 0;
    bool good = std::fread(magic, 1, 8, f) == 8 && std::memcmp(magic, "VBTUNL1", 7) == 0 && std::fread(&n, 4, 1, f) == 1 && n >= 0 && n < 100000;
    for (int32_t k = 0; good && k < n; ++k) {
        int32_t pts = 0;
        TunnelLine t;
        good = std::fread(&pts, 4, 1, f) == 1 && pts >= 2 && pts < 100000 && std::fread(&t.width, 4, 1, f) == 1 && std::fread(&t.height, 4, 1, f) == 1;
        if (!good) break;
        t.xz.resize(size_t(pts) * 2);
        good = std::fread(t.xz.data(), 4, t.xz.size(), f) == t.xz.size();
        if (good) tunnels.push_back(std::move(t));
    }
    std::fclose(f);
    if (!good) tunnels.clear();
    return good && !tunnels.empty();
}

bool ClipGround::loadRoads(const std::string &path) {
    roads.clear(), roadCell.clear(), roadIdx.clear(), roadGW = roadGH = 0;
    FILE *f = std::fopen(path.c_str(), "rb");
    if (!f) return false;
    char magic[8] = {};
    int32_t n = 0;
    bool good = std::fread(magic, 8, 1, f) == 1 && std::memcmp(magic, "VBROADS1", 8) == 0 && std::fread(&n, 4, 1, f) == 1 &&
                n > 0 && n < (1 << 22);
    if (good) {
        roads.resize(size_t(n));
        good = std::fread(roads.data(), sizeof(RoadSeg), roads.size(), f) == roads.size();
    }
    std::fclose(f);
    if (!good) {
        roads.clear();
        std::printf("  roads    %s: not a VBROADS1 -- no roads drawn\n", path.c_str());
        return false;
    }
    static_assert(sizeof(RoadSeg) == 32, "VBROADS1 segment is 8 floats");
    // THE BENDS ROUNDED (user 2026-11-17, a shot of a road's white edge line kinked at every joint: "smooth out the road
    // turns ... they just look like peices connected to each other"): OSM's ways are straight pieces, and the paint was
    // drawn off them as they are. Each run of a way's segments (each starting where the last ended, the same road) has
    // its corners replaced by a quadratic curve -- cut back at most kBendCutM along either side, one piece per ~4 degrees
    // of turn -- and the dashes' phase carried along the new length. The grade and the cover were baked off the straight
    // pieces; a bend's curve lies within a metre or so of them.
    {
        constexpr float kBendCutM = 6.0f, kBendMinDeg = 1.5f, kBendStepDeg = 4.0f;
        std::vector<RoadSeg> out;
        out.reserve(roads.size() * 2);
        size_t a = 0;
        size_t bends = 0;
        while (a < roads.size()) {
            size_t b = a + 1;   // the run [a, b): joined end to start, the same road
            while (b < roads.size() && roads[b].road == roads[a].road && std::fabs(roads[b].x0 - roads[b - 1].x1) < 0.01f &&
                   std::fabs(roads[b].z0 - roads[b - 1].z1) < 0.01f)
                ++b;
            // its points
            std::vector<float> px, pz;
            px.push_back(roads[a].x0), pz.push_back(roads[a].z0);
            for (size_t k = a; k < b; ++k) px.push_back(roads[k].x1), pz.push_back(roads[k].z1);
            const size_t np = px.size();
            std::vector<float> qx, qz;
            qx.push_back(px[0]), qz.push_back(pz[0]);
            for (size_t i = 1; i + 1 < np; ++i) {
                const float ax = px[i] - px[i - 1], az = pz[i] - pz[i - 1], bx = px[i + 1] - px[i], bz = pz[i + 1] - pz[i];
                const float la = std::sqrt(ax * ax + az * az), lb = std::sqrt(bx * bx + bz * bz);
                if (la < 1e-3f || lb < 1e-3f) continue;
                const float cosT = std::clamp((ax * bx + az * bz) / (la * lb), -1.0f, 1.0f);
                const float deg = std::acos(cosT) * 57.29578f;
                if (deg < kBendMinDeg || deg > 120.0f) {   // (straight on -- or a hairpin, left as drawn)
                    qx.push_back(px[i]), qz.push_back(pz[i]);
                    continue;
                }
                const float d = std::min(kBendCutM, 0.45f * std::min(la, lb));
                const float sx = px[i] - ax / la * d, sz = pz[i] - az / la * d, ex = px[i] + bx / lb * d, ez = pz[i] + bz / lb * d;
                const int m = std::clamp(int(std::ceil(deg / kBendStepDeg)), 2, 12);
                for (int j = 0; j <= m; ++j) {
                    const float t = float(j) / float(m), u = 1.0f - t;
                    qx.push_back(u * u * sx + 2.0f * u * t * px[i] + t * t * ex);
                    qz.push_back(u * u * sz + 2.0f * u * t * pz[i] + t * t * ez);
                }
                ++bends;
            }
            qx.push_back(px[np - 1]), qz.push_back(pz[np - 1]);
            const RoadSeg &first = roads[a], &last = roads[b - 1];
            const uint32_t lines = uint32_t(first.flags) & 3u;
            float along = first.dash0;
            const size_t m0 = out.size();
            for (size_t i = 0; i + 1 < qx.size(); ++i) {
                const float L = std::hypot(qx[i + 1] - qx[i], qz[i + 1] - qz[i]);
                if (L < 0.01f) continue;
                RoadSeg s = first;
                s.x0 = qx[i], s.z0 = qz[i], s.x1 = qx[i + 1], s.z1 = qz[i + 1];
                s.dash0 = along;
                s.flags = float(lines | 4u | 8u);
                out.push_back(s);
                along += L;
            }
            if (out.size() > m0) {   // (the run's own ends keep whether they meet more road)
                out[m0].flags = float((uint32_t(out[m0].flags) & ~4u) | (uint32_t(first.flags) & 4u));
                out.back().flags = float((uint32_t(out.back().flags) & ~8u) | (uint32_t(last.flags) & 8u));
            }
            a = b;
        }
        std::printf("  roads    %zu bends rounded: %zu segments -> %zu\n", bends, roads.size(), out.size());
        roads.swap(out);
    }
    // THE GRID: every segment listed in each cell its band (half width + kRoadNearM -- was + 1 m; roadRockKeep asks
    // further out than that, 2026-11-17) touches
    float x0 = 1e30f, z0 = 1e30f, x1 = -1e30f, z1 = -1e30f;
    for (const RoadSeg &s : roads) {
        const float p = s.half + kRoadNearM;
        x0 = std::min(x0, std::min(s.x0, s.x1) - p), x1 = std::max(x1, std::max(s.x0, s.x1) + p);
        z0 = std::min(z0, std::min(s.z0, s.z1) - p), z1 = std::max(z1, std::max(s.z0, s.z1) + p);
    }
    roadX0 = x0, roadZ0 = z0;
    roadGW = std::max(1, int(std::ceil((x1 - x0) / roadCellM))), roadGH = std::max(1, int(std::ceil((z1 - z0) / roadCellM)));
    std::vector<std::vector<uint32_t>> cells(size_t(roadGW) * size_t(roadGH));
    for (size_t k = 0; k < roads.size(); ++k) {
        const RoadSeg &s = roads[k];
        const float p = s.half + kRoadNearM;
        const int i0 = std::max(0, int(std::floor((std::min(s.x0, s.x1) - p - x0) / roadCellM)));
        const int i1 = std::min(roadGW - 1, int(std::floor((std::max(s.x0, s.x1) + p - x0) / roadCellM)));
        const int j0 = std::max(0, int(std::floor((std::min(s.z0, s.z1) - p - z0) / roadCellM)));
        const int j1 = std::min(roadGH - 1, int(std::floor((std::max(s.z0, s.z1) + p - z0) / roadCellM)));
        const float dx = s.x1 - s.x0, dz = s.z1 - s.z0, l2 = std::max(dx * dx + dz * dz, 1e-6f);
        for (int j = j0; j <= j1; ++j)
            for (int i = i0; i <= i1; ++i) {   // (only a cell the band really reaches: its middle within band + half a diagonal)
                const float cx = x0 + (i + 0.5f) * roadCellM, cz = z0 + (j + 0.5f) * roadCellM;
                const float t = std::clamp(((cx - s.x0) * dx + (cz - s.z0) * dz) / l2, 0.0f, 1.0f);
                const float ex = cx - (s.x0 + dx * t), ez = cz - (s.z0 + dz * t);
                if (std::sqrt(ex * ex + ez * ez) <= p + roadCellM * 0.7072f) cells[size_t(j) * size_t(roadGW) + size_t(i)].push_back(uint32_t(k));
            }
    }
    roadCell.assign(size_t(roadGW) * size_t(roadGH) * 2, 0u);
    for (size_t c = 0; c < cells.size(); ++c) {
        roadCell[c * 2] = uint32_t(roadIdx.size()), roadCell[c * 2 + 1] = uint32_t(cells[c].size());
        roadIdx.insert(roadIdx.end(), cells[c].begin(), cells[c].end());
    }
    if (roadIdx.empty()) roadIdx.push_back(0u);
    ++roadVer;
    gRoadGround = this;   // (the bank curve keeps off them -- beachRampM)
    return true;
}

bool ClipGround::loadRivers(const std::string &path) {
    rivers.clear(), riverCell.clear(), riverIdx.clear(), riverGW = riverGH = 0;
    FILE *f = std::fopen(path.c_str(), "rb");
    if (!f) return false;
    char magic[8] = {};
    int32_t n = 0;
    bool good = std::fread(magic, 8, 1, f) == 1 && std::memcmp(magic, "VBRIVER1", 8) == 0 && std::fread(&n, 4, 1, f) == 1 &&
                n > 0 && n < (1 << 23);
    if (good) {
        rivers.resize(size_t(n));
        good = std::fread(rivers.data(), sizeof(RiverSeg), rivers.size(), f) == rivers.size();
    }
    std::fclose(f);
    if (!good) {
        rivers.clear();
        std::printf("  rivers   %s: not a VBRIVER1 -- no flow\n", path.c_str());
        return false;
    }
    static_assert(sizeof(RiverSeg) == 32, "VBRIVER1 segment is 8 floats");
    // THE GRID, as the roads': every segment listed in each cell its band (half width + 2 m) touches
    float x0 = 1e30f, z0 = 1e30f, x1 = -1e30f, z1 = -1e30f;
    for (const RiverSeg &s : rivers) {
        const float p = s.half + 2.0f;
        x0 = std::min(x0, std::min(s.x0, s.x1) - p), x1 = std::max(x1, std::max(s.x0, s.x1) + p);
        z0 = std::min(z0, std::min(s.z0, s.z1) - p), z1 = std::max(z1, std::max(s.z0, s.z1) + p);
    }
    riverX0 = x0, riverZ0 = z0;
    riverGW = std::max(1, int(std::ceil((x1 - x0) / riverCellM))), riverGH = std::max(1, int(std::ceil((z1 - z0) / riverCellM)));
    std::vector<std::vector<uint32_t>> cells(size_t(riverGW) * size_t(riverGH));
    for (size_t k = 0; k < rivers.size(); ++k) {
        const RiverSeg &s = rivers[k];
        const float p = s.half + 2.0f;
        const int i0 = std::max(0, int(std::floor((std::min(s.x0, s.x1) - p - x0) / riverCellM)));
        const int i1 = std::min(riverGW - 1, int(std::floor((std::max(s.x0, s.x1) + p - x0) / riverCellM)));
        const int j0 = std::max(0, int(std::floor((std::min(s.z0, s.z1) - p - z0) / riverCellM)));
        const int j1 = std::min(riverGH - 1, int(std::floor((std::max(s.z0, s.z1) + p - z0) / riverCellM)));
        const float dx = s.x1 - s.x0, dz = s.z1 - s.z0, l2 = std::max(dx * dx + dz * dz, 1e-6f);
        for (int j = j0; j <= j1; ++j)
            for (int i = i0; i <= i1; ++i) {
                const float cx = x0 + (i + 0.5f) * riverCellM, cz = z0 + (j + 0.5f) * riverCellM;
                const float t = std::clamp(((cx - s.x0) * dx + (cz - s.z0) * dz) / l2, 0.0f, 1.0f);
                const float ex = cx - (s.x0 + dx * t), ez = cz - (s.z0 + dz * t);
                if (std::sqrt(ex * ex + ez * ez) <= p + riverCellM * 0.7072f) cells[size_t(j) * size_t(riverGW) + size_t(i)].push_back(uint32_t(k));
            }
    }
    riverCell.assign(size_t(riverGW) * size_t(riverGH) * 2, 0u);
    for (size_t c = 0; c < cells.size(); ++c) {
        riverCell[c * 2] = uint32_t(riverIdx.size()), riverCell[c * 2 + 1] = uint32_t(cells[c].size());
        riverIdx.insert(riverIdx.end(), cells[c].begin(), cells[c].end());
    }
    if (riverIdx.empty()) riverIdx.push_back(0u);
    ++riverVer;
    return true;
}

// THE CURRENT at a WORLD point: the nearest segment whose band (half width + 1 m) holds it, its speed along it, easing to
// a third at the banks (the water drags on them). false: no river here (a still lake segment counts as none)
bool ClipGround::riverFlowAt(double wx, double wz, float *vx, float *vz) const {
    *vx = *vz = 0.0f;
    if (rivers.empty()) return false;
    const int i = int(std::floor((wx - riverX0) / riverCellM)), j = int(std::floor((wz - riverZ0) / riverCellM));
    if (i < 0 || j < 0 || i >= riverGW || j >= riverGH) return false;
    const size_t c = (size_t(j) * size_t(riverGW) + size_t(i)) * 2;
    double best = 1e30;
    const RiverSeg *bs = nullptr;
    for (uint32_t k = 0; k < riverCell[c + 1] && k < 64; ++k) {
        const RiverSeg &s = rivers[riverIdx[riverCell[c] + k]];
        const double dx = s.x1 - s.x0, dz = s.z1 - s.z0, l2 = std::max(dx * dx + dz * dz, 1e-6);
        const double t = std::clamp(((wx - s.x0) * dx + (wz - s.z0) * dz) / l2, 0.0, 1.0);
        const double ex = wx - (s.x0 + dx * t), ez = wz - (s.z0 + dz * t);
        const double d = std::sqrt(ex * ex + ez * ez);
        if (d <= s.half + 1.0 && d < best) best = d, bs = &s;
    }
    if (!bs || bs->speed <= 0.0f) return false;
    const float dx = bs->x1 - bs->x0, dz = bs->z1 - bs->z0, l = std::max(std::sqrt(dx * dx + dz * dz), 1e-4f);
    const float edge = 1.0f - std::min(1.0f, float(best) / std::max(bs->half, 0.5f));
    const float sp = bs->speed * (0.33f + 0.67f * std::sqrt(std::max(edge, 0.0f)));
    *vx = dx / l * sp, *vz = dz / l * sp;
    return true;
}

float ClipGround::roadRockKeep(double wx, double wz) const {
    if (roads.empty()) return 1.0f;
    if (onRoad(wx, wz, kRoadRockClearM)) return 0.0f;
    if (onRoad(wx, wz, kRoadRockClearM + kRoadRockFadeM / 3.0f)) return 0.33f;
    if (onRoad(wx, wz, kRoadRockClearM + kRoadRockFadeM * 2.0f / 3.0f)) return 0.66f;
    if (onRoad(wx, wz, kRoadRockClearM + kRoadRockFadeM)) return 0.85f;
    return 1.0f;
}

bool ClipGround::nearestRoad(double wx, double wz, double maxM, double *px, double *pz, float *dirX, float *dirZ,
                             float *half) const {
    double best = maxM * maxM;
    bool found = false;
    for (const RoadSeg &s : roads) {   // (every segment: once a /car, a few hundred thousand at most)
        const double dx = s.x1 - s.x0, dz = s.z1 - s.z0, l2 = dx * dx + dz * dz;
        if (l2 < 1e-4) continue;
        const double t = std::clamp(((wx - s.x0) * dx + (wz - s.z0) * dz) / l2, 0.0, 1.0);
        const double qx = s.x0 + dx * t, qz = s.z0 + dz * t;
        const double d2 = (wx - qx) * (wx - qx) + (wz - qz) * (wz - qz);
        if (d2 >= best) continue;
        best = d2, found = true;
        const double l = std::sqrt(l2);
        *px = qx, *pz = qz, *dirX = float(dx / l), *dirZ = float(dz / l), *half = s.half;
    }
    return found;
}

bool ClipGround::onRoad(double wx, double wz, double pad) const {
    if (roads.empty()) return false;
    const int i = int(std::floor((wx - roadX0) / roadCellM)), j = int(std::floor((wz - roadZ0) / roadCellM));
    if (i < 0 || j < 0 || i >= roadGW || j >= roadGH) return false;
    const size_t c = (size_t(j) * size_t(roadGW) + size_t(i)) * 2;
    for (uint32_t k = 0; k < roadCell[c + 1]; ++k) {
        const RoadSeg &s = roads[roadIdx[roadCell[c] + k]];
        const double dx = s.x1 - s.x0, dz = s.z1 - s.z0, l2 = std::max(dx * dx + dz * dz, 1e-6);
        const double t = std::clamp(((wx - s.x0) * dx + (wz - s.z0) * dz) / l2, 0.0, 1.0);
        const double ex = wx - (s.x0 + dx * t), ez = wz - (s.z0 + dz * t);
        if (ex * ex + ez * ez <= (s.half + pad) * (s.half + pad)) return true;
    }
    return false;
}

void ClipGround::setWalkCut(const std::vector<std::pair<int64_t, int64_t>> &cols, int topVox) {
    walkCut_ = buildWalkCut(walkCut_, cols, topVox);
}

std::shared_ptr<const ClipGround::EditMap> ClipGround::buildWalkCut(std::shared_ptr<const EditMap> base,
                                                                    const std::vector<std::pair<int64_t, int64_t>> &cols, int topVox) {
    auto m = base ? std::make_shared<EditMap>(*base) : std::make_shared<EditMap>();
    m->reserve(m->size() + cols.size());   // (no rehash on the way: one sizing for the ~680k)
    for (const auto &c : cols) {   // (one lookup a column: the lower of what was there and topVox)
        const auto r = m->try_emplace(editKey(c.first, c.second), int32_t(topVox));
        if (!r.second) r.first->second = std::min(r.first->second, int32_t(topVox));
    }
    return m;
}

size_t ClipGround::dig(const Vec3 &p, int radiusVox) {
    if (!ok || radiusVox <= 0) return 0;
    const int64_t oi = std::llround(originX / kCell0), oj = std::llround(originZ / kCell0);
    const int li = int(std::floor(p.x / kCell0)), lj = int(std::floor(p.z / kCell0));
    const double cy = double(p.y - datumY) / kCell0;   // the sphere's middle, voxels above the datum
    const int r = radiusVox;
    auto m = editsMain_ ? std::make_shared<EditMap>(*editsMain_) : std::make_shared<EditMap>();
    size_t removed = 0;
    for (int dj = -r; dj <= r; ++dj)
        for (int di = -r; di <= r; ++di) {
            const int d2 = di * di + dj * dj;
            if (d2 > r * r) continue;
            int top = 0, water = 0;
            nearColumn(li + di, lj + dj, &top, &water);
            if (water > 0) continue;   // a lake is not dug (the arrow's rule: a hole in water is a black square)
            const double h = std::sqrt(double(r * r - d2));
            const long bottom = std::max(0L, long(std::floor(cy - h)));
            // the column's top must be IN the sphere: below it nothing is reached, above
            // it the dig would leave a hole inside the column, which a column cannot hold
            if (top <= bottom || double(top) > cy + h + 1.0) continue;
            removed += size_t(top - bottom);
            (*m)[editKey(oi + li + di, oj + lj + dj)] = int32_t(bottom);   // (a dig through turned earth un-turns it)
        }
    if (!removed) return 0;
    publishEdits(m, oi + li - r, oj + lj - r, oi + li + r + 1, oj + lj + r + 1);
    return removed;
}

int ClipGround::groundTopVox(int64_t ci, int64_t cj) const {
    int top = 0, water = 0;
    nearColumn(int(ci - std::llround(originX / kCell0)), int(cj - std::llround(originZ / kCell0)), &top, &water, /*bodies=*/false);
    return water > 0 ? INT_MIN : top;
}

int ClipGround::groundTopVoxRock(int64_t ci, int64_t cj, const RockTiles::View &rv) const {
    const int t = groundTopVox(ci, cj);
    if (t == INT_MIN) return t;
    const double x = (double(ci) + 0.5) * kCell0, z = (double(cj) + 0.5) * kCell0;
    const NearWin *w = nearRaw_.load(std::memory_order_acquire);
    if (w && std::abs(x - w->x) < kNearHalfM - 2.0 && std::abs(z - w->z) < kNearHalfM - 2.0) return t;   // (counted already)
    if (!evt_.empty() && builtAt(x, z)) return t;   // (texelAt's rule: no building-rocks)
    const float r = rv.raiseM(x, z);
    return t + (r > 0.0f ? int(std::lround(r * roadRockKeep(x, z) / kCell0)) : 0);   // (roadRockKeep: none on a road's shoulder)
}

void ClipGround::carveColumns(const std::vector<std::pair<int64_t, int64_t>> &cols, int topVox, int64_t i0, int64_t j0,
                              int64_t i1, int64_t j1, std::vector<std::pair<uint64_t, int64_t>> *undo) {
    if (!ok || cols.empty()) return;
    auto m = editsMain_ ? std::make_shared<EditMap>(*editsMain_) : std::make_shared<EditMap>();
    if (undo) undo->clear(), undo->reserve(cols.size());
    for (const auto &c : cols) {
        int32_t v = int32_t(topVox);
        const auto it = m->find(editKey(c.first, c.second));
        if (undo) undo->push_back({editKey(c.first, c.second), it != m->end() ? int64_t(it->second) : kNoEdit});
        if (it != m->end()) v = std::min(v, editTop(it->second));
        (*m)[editKey(c.first, c.second)] = v;
    }
    // ...AND SEEN FROM AFAR (user 2026-10-27: "at a distance the cave entrance dissapears ... the cave wall should appear
    // at any render distance"): a player's dig is level 0's alone, but a cave's mouth is metres across -- every coarser
    // level reads these columns (texelAt) and is repainted once now, so the hill does not close over it with distance
    caveDugRect_[0] = i0, caveDugRect_[1] = j0, caveDugRect_[2] = i1, caveDugRect_[3] = j1;
    refreshMask_ |= ((1u << kLevels) - 1u) & ~1u;
    publishEdits(m, i0, j0, i1, j1);
}

void ClipGround::uncarveColumns(const std::vector<std::pair<uint64_t, int64_t>> &undo, int64_t i0, int64_t j0, int64_t i1,
                                int64_t j1) {
    if (!ok) return;
    auto m = editsMain_ ? std::make_shared<EditMap>(*editsMain_) : std::make_shared<EditMap>();
    for (const auto &u : undo) {
        if (u.second == kNoEdit) m->erase(u.first);
        else (*m)[u.first] = int32_t(u.second);
    }
    caveDugRect_[0] = caveDugRect_[1] = caveDugRect_[2] = caveDugRect_[3] = 0;
    refreshMask_ |= ((1u << kLevels) - 1u) & ~1u;   // (the coarse levels drawn over it again: the hill whole)
    publishEdits(m, i0, j0, i1, j1);
}

void ClipGround::publishEdits(std::shared_ptr<EditMap> m, int64_t i0, int64_t j0, int64_t i1, int64_t j1) {
    editsMain_ = m;
    {
        std::lock_guard<std::mutex> l(editMu_);
        editsShared_ = m;
        editRects_.push_back({i0, j0, i1, j1});
    }
    if (onEdit) onEdit(double(i0) * kCell0, double(j0) * kCell0, double(i1) * kCell0, double(j1) * kCell0);
}

// THE HOE (v1.6's World::till, on the streamed ground): v1 took the surface voxel and turned the one under it -- here
// the column drops one and is marked turned (kEditTilled); texelAt draws it as turned earth with no grass on it
size_t ClipGround::till(const Vec3 &p, int radiusVox) {
    if (!ok || radiusVox <= 0) return 0;
    const int64_t oi = std::llround(originX / kCell0), oj = std::llround(originZ / kCell0);
    const int li = int(std::floor(p.x / kCell0)), lj = int(std::floor(p.z / kCell0));
    const int r = radiusVox;
    auto m = editsMain_ ? std::make_shared<EditMap>(*editsMain_) : std::make_shared<EditMap>();
    size_t turned = 0;
    for (int dj = -r; dj <= r; ++dj)
        for (int di = -r; di <= r; ++di) {
            if (di * di + dj * dj > r * r) continue;
            const uint64_t key = editKey(oi + li + di, oj + lj + dj);
            const auto it = m->find(key);
            if (it != m->end() && (it->second & kEditTilled)) continue;   // ONE LAYER ONLY: turned is not turned again
            int top = 0, water = 0;
            nearColumn(li + di, lj + dj, &top, &water, /*bodies=*/false);
            if (water > 0 || top < 2) continue;   // a lake is not a seed bed
            // ONLY GRASS AND EARTH TURN (user 2026-10-30: "the hoe is tilling stone to dirt ... the hoe should only till
            // grass/dirt"): the column's own ground -- grass, moss, soil, the forest's duff over its soil -- and never its
            // granite, its sand or its snow (nor a column whose ground is not known yet)
            {
                uint32_t v = 0;
                if (!texel0(oi + li + di, oj + lj + dj, &v) || texelSnow(v) || texelWet(v)) continue;
                const uint32_t fam = (v >> 19) & 7u;
                if (fam != Grass && fam != Moss && fam != Soil && fam != Litter) continue;
            }
            // (on a boulder's top -- the walk's ground there is the stone -- nothing turns)
            int withBody = 0, w2 = 0;
            nearColumn(li + di, lj + dj, &withBody, &w2, /*bodies=*/true);
            if (withBody > top) continue;
            TillRec rec;
            rec.key = key, rec.t = tillClockS();
            if (it != m->end()) rec.prev = it->second, rec.hadPrev = true;
            tills_.push_back(rec);
            (*m)[key] = int32_t(top - 1) | kEditTilled;
            ++turned;
        }
    if (!turned) return 0;
    publishEdits(m, oi + li - r, oj + lj - r, oi + li + r + 1, oj + lj + r + 1);
    return turned;
}

// THE SEEDS (v1.6's World::plantAt): THREE seeds on the bed, a quarter, a half and three quarters of the way through
// its columns in scan order (spread, not piled), each a different one of the held model's greens -- found first,
// written after, so a bed is sown whole or not at all
double ClipGround::tillClockS() {
    static const auto t0 = std::chrono::steady_clock::now();
    return std::chrono::duration<double>(std::chrono::steady_clock::now() - t0).count();
}

size_t ClipGround::plant(const Vec3 &p, int radiusVox, bool keep) {
    if (!ok || radiusVox <= 0 || !editsMain_) return 0;
    const int64_t oi = std::llround(originX / kCell0), oj = std::llround(originZ / kCell0);
    const int li = int(std::floor(p.x / kCell0)), lj = int(std::floor(p.z / kCell0));
    const int r = radiusVox;
    std::vector<uint64_t> bed;
    for (int dj = -r; dj <= r; ++dj)
        for (int di = -r; di <= r; ++di) {
            if (di * di + dj * dj > r * r) continue;
            const uint64_t key = editKey(oi + li + di, oj + lj + dj);
            const auto it = editsMain_->find(key);
            if (it == editsMain_->end() || !(it->second & kEditTilled)) continue;
            if ((it->second >> kEditSeedShift) & 3) return 0;   // ALREADY SOWN IS NOT SOWN AGAIN
            bed.push_back(key);
        }
    if (bed.empty()) return 0;
    auto m = std::make_shared<EditMap>(*editsMain_);
    for (int k = 1; k <= 3; ++k) {
        const uint64_t key = bed[(bed.size() * size_t(k)) / 4u % bed.size()];
        (*m)[key] = ((*m)[key] & ~(3 << kEditSeedShift)) | (k << kEditSeedShift);
        sown_.push_back({key, tillClockS()});   // (its clock to wheat -- growSeeds)
        if (k == 1)   // (the bed's one seed owed back if it grows over)
            for (TillRec &tr : tills_)
                if (tr.key == key) tr.owed = true;
    }
    // WATER IN REACH KEEPS THE BED (v1.6: "a planted bed does not grow back")
    if (keep)
        for (TillRec &tr : tills_)
            if (std::find(bed.begin(), bed.end(), tr.key) != bed.end()) tr.keep = true;
    publishEdits(m, oi + li - r, oj + lj - r, oi + li + r + 1, oj + lj + r + 1);
    return bed.size();
}

void ClipGround::tillRevert(std::vector<Vec3> *seedsBack, std::vector<uint64_t> *keysBack) {
    if (tills_.empty() || !editsMain_) return;
    const double now = tillClockS();
    if (tills_.front().t + kTillSec > now) return;
    const int64_t oi = std::llround(originX / kCell0), oj = std::llround(originZ / kCell0);
    auto m = std::make_shared<EditMap>(*editsMain_);
    int64_t i0 = INT64_MAX, j0 = INT64_MAX, i1 = INT64_MIN, j1 = INT64_MIN;
    size_t n = 0, back = 0;
    while (n < tills_.size() && tills_[n].t + kTillSec <= now) {
        const TillRec r = tills_[n++];
        if (r.keep) continue;
        const auto it = m->find(r.key);
        if (it == m->end() || !(it->second & kEditTilled)) continue;   // dug since: the dig's ground stands
        const int64_t ci = int64_t(int32_t(uint32_t(r.key >> 32))), cj = int64_t(int32_t(uint32_t(r.key)));
        if (r.owed && seedsBack)   // the seed that did not take comes back out, over the bed
            seedsBack->push_back(Vec3(float(double(ci - oi) + 0.5) * kCell0, datumY + float(editTop(it->second) + 1) * kCell0,
                                      float(double(cj - oj) + 0.5) * kCell0));
        if (r.hadPrev) it->second = r.prev;
        else m->erase(it);
        if (keysBack) keysBack->push_back(r.key);
        i0 = std::min(i0, ci), j0 = std::min(j0, cj), i1 = std::max(i1, ci + 1), j1 = std::max(j1, cj + 1);
        ++back;
    }
    tills_.erase(tills_.begin(), tills_.begin() + std::ptrdiff_t(n));
    if (back) publishEdits(m, i0, j0, i1, j1);
}

void ClipGround::growSeeds(std::vector<Vec3> *grown, bool all) {
    if (sown_.empty() || !editsMain_) return;
    const double now = tillClockS();
    if (!all && sown_.front().t + kGrowSec > now) return;
    const int64_t oi = std::llround(originX / kCell0), oj = std::llround(originZ / kCell0);
    std::shared_ptr<EditMap> m;
    int64_t i0 = INT64_MAX, j0 = INT64_MAX, i1 = INT64_MIN, j1 = INT64_MIN;
    size_t n = 0;
    while (n < sown_.size() && (all || sown_[n].t + kGrowSec <= now)) {
        const SownRec r = sown_[n++];
        const auto was = editsMain_->find(r.key);
        // (grown back over since, or dug: the seed is not there to grow)
        if (was == editsMain_->end() || !(was->second & kEditTilled) || !((was->second >> kEditSeedShift) & 3)) continue;
        if (!m) m = std::make_shared<EditMap>(*editsMain_);
        (*m)[r.key] &= ~(3 << kEditSeedShift);   // the seed leaves the bed; the bed stays turned
        const int64_t ci = int64_t(int32_t(uint32_t(r.key >> 32))), cj = int64_t(int32_t(uint32_t(r.key)));
        if (grown) grown->push_back(Vec3(float(double(ci - oi) + 0.5) * kCell0, 0.0f, float(double(cj - oj) + 0.5) * kCell0));
        i0 = std::min(i0, ci), j0 = std::min(j0, cj), i1 = std::max(i1, ci + 1), j1 = std::max(j1, cj + 1);
    }
    sown_.erase(sown_.begin(), sown_.begin() + std::ptrdiff_t(n));
    if (m) publishEdits(m, i0, j0, i1, j1);
}

bool ClipGround::tilledAt(float x, float z) const {
    if (!ok || !editsMain_) return false;
    const int64_t ci = int64_t(std::floor(x / kCell0)) + std::llround(originX / kCell0);
    const int64_t cj = int64_t(std::floor(z / kCell0)) + std::llround(originZ / kCell0);
    const auto it = editsMain_->find(editKey(ci, cj));
    return it != editsMain_->end() && (it->second & kEditTilled);
}

void ClipGround::restoreEdits(EditMap &&em) {
    if (em.empty()) return;
    auto m = std::make_shared<EditMap>(std::move(em));
    std::set<std::pair<int64_t, int64_t>> tiles;   // 256-column tiles touched
    // (turned, unsown earth from the last session grows back kTillSec after this one starts; sown stays -- and its seeds
    // grow into wheat kGrowSec after this one starts)
    for (const auto &kv : *m)
        if ((kv.second & kEditTilled) && !((kv.second >> kEditSeedShift) & 3)) {
            TillRec r;
            r.key = kv.first, r.t = tillClockS();
            tills_.push_back(r);
        } else if ((kv.second & kEditTilled) && ((kv.second >> kEditSeedShift) & 3)) {
            sown_.push_back({kv.first, tillClockS()});
        }
    for (const auto &kv : *m) {
        const int64_t ci = int64_t(int32_t(uint32_t(kv.first >> 32))), cj = int64_t(int32_t(uint32_t(kv.first)));
        tiles.insert({ci >> 8, cj >> 8});
    }
    editsMain_ = m;
    {
        std::lock_guard<std::mutex> l(editMu_);
        editsShared_ = m;
        for (const auto &t : tiles) editRects_.push_back({t.first << 8, t.second << 8, (t.first + 1) << 8, (t.second + 1) << 8});
    }
    if (onEdit)
        for (const auto &t : tiles)
            onEdit(double(t.first << 8) * kCell0, double(t.second << 8) * kCell0, double((t.first + 1) << 8) * kCell0,
                   double((t.second + 1) << 8) * kCell0);
}

void ClipGround::clearEdits() {
    tills_.clear();
    sown_.clear();
    if (!editsMain_ || editsMain_->empty()) return;
    std::set<std::pair<int64_t, int64_t>> tiles;   // 256-column tiles touched
    for (const auto &kv : *editsMain_) {
        const int64_t ci = int64_t(int32_t(uint32_t(kv.first >> 32))), cj = int64_t(int32_t(uint32_t(kv.first)));
        tiles.insert({ci >> 8, cj >> 8});
    }
    auto m = std::make_shared<EditMap>();
    editsMain_ = m;
    {
        std::lock_guard<std::mutex> l(editMu_);
        editsShared_ = m;
        for (const auto &t : tiles) editRects_.push_back({t.first << 8, t.second << 8, (t.first + 1) << 8, (t.second + 1) << 8});
    }
    if (onEdit)
        for (const auto &t : tiles)
            onEdit(double(t.first << 8) * kCell0, double(t.second << 8) * kCell0, double((t.first + 1) << 8) * kCell0,
                   double((t.second + 1) << 8) * kCell0);
}

// THE MESH UNDER THE EASED SAND (user 2026-11-29, a shot of black slots in the sand a few metres from the lake): the ground
// MESH the bounces and the sun's far shadows trace (groundmesh.h) sits a vertex 15 cm under the lowest LIDAR round it --
// and beachRampM brings water.bat's sand down to a voxel over the water, up to 2 m under the lidar; the mesh stood over
// that sand as a lid, every light ray from it started inside the mesh, and it drew black. Within the ramp's reach (+ the
// rectangle's own half size) of a fine body of water, the vertex goes no higher than that water. water.bat only
// THE GROUND AS DRAWN, ITS LOWEST TOP OVER A RECTANGLE, less a step (shoreLowM -- the canyon river's black notch, user
// 2026-12-01: "theres the black artifact again in the sand"): a 5 x 5 read of the levels' columns (texelAny: what the GPU
// draws, whatever rule cut it -- the bank curve took the sand 2..13 m under the DEM there), metres over the datum as the
// DEM's heights are; 1e30 where no level holds it yet. Any thread (the levels' mirror, read only)
float ClipGround::drawnLowM(double x0, double z0, double x1, double z1) const {
    const double pad = 0.5;
    const double ax = x0 - pad, az = z0 - pad, bx = x1 + pad, bz = z1 + pad;
    float lowTop = 1.0e30f;
    for (int j = 0; j < 5; ++j)
        for (int i = 0; i < 5; ++i) {
            uint32_t tv = 0;
            if (texelAny(ax + (bx - ax) * double(i) / 4.0, az + (bz - az) * double(j) / 4.0, &tv))
                lowTop = std::min(lowTop, float(tv & 0xFFFFu) * kCell0);
        }
    return lowTop < 1.0e29f ? lowTop - 0.15f : 1.0e30f;
}

// THE SHORE'S CAP, THEN NEVER OVER THE GROUND AS DRAWN, ANYWHERE (user 2026-12-01, the canyon river's black square --
// measured with the watcher's meshvx: ring 0's vertex stood 0.65..0.8 m OVER the drawn sand, no shore cap at all: neither the
// fine bodies nor the map's 16 m bodies held that river, so every "near water" test said none): the drawn ground's own
// lowest top caps every vertex, water or not -- a 5 x 5 read of the levels, no DEM view
float ClipGround::shoreLowM(double x0, double z0, double x1, double z1) const {
    return std::min(shoreCapM(x0, z0, x1, z1), drawnLowM(x0, z0, x1, z1));
}

float ClipGround::shoreCapM(double x0, double z0, double x1, double z1) const {
    static const bool kWaterBat = std::getenv("V2_NEW_WATER") && std::atoi(std::getenv("V2_NEW_WATER")) != 0;
    const FineBodies *fb = gFineBodies.get();
    // (EARTH.BAT -- its sand eased too, under the new water's switch, and no fine bodies on a 100 km map: the lowest WATER
    //  sample of the DEM round the rectangle, within the ramp's reach)
    // (EVERY RING, NOT ONLY THE 1 m ONE -- user 2026-11-29, earth.bat from the air: "getting black sandbanks": the eased sand
    //  runs as far as the 1 m DEM's columns do, but only rectangles up to 6 m were lowered -- the mesh's 4 m ring and out
    //  kept their lid over the sand and the sandbars just under the water, black bands along every shore seen from up high.
    //  A bigger rectangle reads a coarser level of the DEM, a handful of samples a side, its step added to the reach)
    // (...AND EARTH.BAT UNDER WATER.BAT'S RULES -- user 2026-11-29: "I want you to apply water.bat across earth.bats map":
    //  V2_NEW_WATER=1 there too, but a 100 km map has no fine bodies -- without this the mesh stood over all its eased sand)
    // (...AND OUTSIDE THE FINE BODIES' BOX -- user 2026-12-01, earth.bat's Ross Lake, black blobs on its beach that "KEEP COMING
    //  BACK": since V2_FINE_BOX gave earth.bat fine bodies over one lake, every rectangle on the map took the fine-bodies path
    //  below, found no body outside the box and lowered nothing -- the mesh a lid over the bank curve's cut everywhere else,
    //  black where the cut went over ~1 m. A rectangle the box does not wholly hold takes this, the map-wide path; and its
    //  reach is the curve's 10.5 m when the curve is on, not the old ramp's 4.5 -- the cut runs that far)
    static const bool kConeMapWide = std::getenv("V2_BANK_CONE") && std::atoi(std::getenv("V2_BANK_CONE")) != 0;
    const bool fbHolds = fb && x0 >= fb->x0 && z0 >= fb->z0 && x1 <= fb->x0 + double(fb->w) * fb->cell &&
                         z1 <= fb->z0 + double(fb->h) * fb->cell;
    if ((!kWaterBat || !fbHolds) && (gPondTerraces.load(std::memory_order_relaxed) || kWaterBat)) {
        const double span = std::max(x1 - x0, z1 - z0);
        const int d = span <= 10.0 ? 0 : (span <= 40.0 ? 2 : 4);
        const double r = (kConeMapWide ? 10.5 : kBeachRampM + 0.5) + double(1 << d);
        // (NO WATER NEAR, NO READ -- user 2026-11-29, "at a distance, the terrain is missing": every vertex of every ring now
        //  came here, and each made a DEM view -- millions of them, on the tiles' lock the far ground streams through. The
        //  whole map's 16 m bodies (LakeReach) say first whether any water is within reach; most of the map has none)
        if (const LakeReach *lr = gLakeReach.get(); lr && !lr->lab.empty()) {
            const double m = r + lr->cell;
            const int ia = std::max(0, int(std::floor((x0 - m - lr->x0) / lr->cell))), ib = std::min(lr->w - 1, int(std::floor((x1 + m - lr->x0) / lr->cell)));
            const int ja = std::max(0, int(std::floor((z0 - m - lr->z0) / lr->cell))), jb = std::min(lr->h - 1, int(std::floor((z1 + m - lr->z0) / lr->cell)));
            bool any = false;
            for (int j = ja; j <= jb && !any; ++j)
                for (int i = ia; i <= ib; ++i)
                    if (lr->lab[size_t(j) * size_t(lr->w) + size_t(i)] >= 0) { any = true; break; }
            if (!any) return 1.0e30f;
        }
        const DemTiles::View v = const_cast<DemTiles &>(tiles_).view(d, x0 - r, z0 - r, x1 + r, z1 + r);
        if (v.cs.size() != size_t(v.w) * size_t(v.h) || v.hs.size() != v.cs.size()) return 1.0e30f;
        uint16_t lo = 0xFFFFu;
        for (size_t c = 0; c < v.cs.size(); ++c)
            if (isWater(v.cs[c])) lo = std::min(lo, v.hs[c]);
        // (...AND kSnapMarginM UNDER IT -- user 2026-11-29, black still, at (-1935, -114): a lake's one level (shoreOf) stands
        //  up to 1.5 m UNDER its lidar water, the sand eased down to that level, and the mesh held at the lidar's water was
        //  still a lid over it)
        constexpr float kSnapMarginM = 1.6f;
        float cap = lo != 0xFFFFu ? float(lo) * kCell0 - kSnapMarginM : 1.0e30f;
        // (...AND NEVER OVER THE GROUND AS DRAWN -- user 2026-12-01, earth.bat over a canyon river at (-2098, -65): "theres
        //  the black artifact again in the sand": a river's level is its lowest bank within kRiverReachM, metres under the
        //  DEM's own water beside it, and the bank curve cut the sand down to that -- colgrid read cuts of 2..12 m -- while the
        //  mesh stood at the lidar's water less 1.6 m: a lid over the cut, a square black patch. So the vertex goes no higher
        //  than the lowest column top the levels hold over its rectangle (texelAny: what the GPU draws, whatever cut it),
        //  less a step -- a 5 x 5 read, near water only. A rectangle no level holds yet keeps the water's cap)
        if (cap < 1.0e29f || lo != 0xFFFFu) cap = std::min(cap, drawnLowM(x0, z0, x1, z1));
        return cap;
    }
    if (!kWaterBat || !fb) return 1.0e30f;
    const double cx = 0.5 * (x0 + x1), cz = 0.5 * (z0 + z1), half = 0.5 * std::max(x1 - x0, z1 - z0);
    // (...UNDER THE WHOLE BANK CURVE -- V2_BANK_CONE, user 2026-11-30: "black is still there ... on the right side": the
    //  curve cuts banks down as far as 10 m from the water, the mesh was lowered only within the old ramp's 4.5 m -- a lid
    //  over the rest of the cut, its shadow black on it. Under the curve's gentlest slope from every water in reach, so it
    //  never stands over the columns; a big rectangle -- the far rings -- the lowest water in the whole reach)
    static const bool kCone = std::getenv("V2_BANK_CONE") && std::atoi(std::getenv("V2_BANK_CONE")) != 0;
    if (kCone) {
        constexpr double kReach = 10.5;
        if (2.0 * half > 40.0) {
            const float L = fb->levelAt(cx, cz, kReach + half);
            return L >= 0.0f ? L : 1.0e30f;
        }
        // (...and every water within kNearM -- the curve cuts past kReach (14 m since rules 54) -- takes the drawn ground's cap
        //  too: drawnLowM. The canyon river's black notch, user 2026-12-01: cut 13 m under the DEM at the wall's foot)
        constexpr double kNearM = 20.0;
        const int ia = std::max(0, int(std::floor((x0 - kNearM - fb->x0) / fb->cell))), ib = std::min(fb->w - 1, int(std::floor((x1 + kNearM - fb->x0) / fb->cell)));
        const int ja = std::max(0, int(std::floor((z0 - kNearM - fb->z0) / fb->cell))), jb = std::min(fb->h - 1, int(std::floor((z1 + kNearM - fb->z0) / fb->cell)));
        float cap = 1.0e30f;
        bool nearW = false;   // (not `near`: a Windows macro)
        for (int j = ja; j <= jb; ++j)
            for (int i = ia; i <= ib; ++i) {
                const int32_t b = fb->lab[size_t(j) * size_t(fb->w) + size_t(i)];
                if (b < 0 || fb->lvl[size_t(b)] < 0.0f) continue;   // (land, or a water taken out)
                const double wx = fb->x0 + (double(i) + 0.5) * fb->cell, wz = fb->z0 + (double(j) + 0.5) * fb->cell;
                const double ex = std::max({0.0, x0 - wx, wx - x1}), ez = std::max({0.0, z0 - wz, wz - z1});
                const double dd = std::sqrt(ex * ex + ez * ez) - 0.5 * fb->cell;
                if (dd > kNearM) continue;
                nearW = true;
                if (dd > kReach) continue;
                cap = std::min(cap, fb->lvl[size_t(b)] + float(kCell0) + 0.35f * float(std::max(0.0, dd - 1.5)));
            }
        // (...OR ANY WATER the whole map's 16 m bodies know within kNearM -- a river the fine pass took out or never held still
        //  has its banks cut by the curve: the canyon river at (-2095, -68), a 2..4 m bowl under a mesh with no fine body near)
        if (!nearW)
            if (const LakeReach *lr = gLakeReach.get(); lr && !lr->lab.empty()) {
                const double mm = kNearM + lr->cell;
                const int la = std::max(0, int(std::floor((x0 - mm - lr->x0) / lr->cell))), lb = std::min(lr->w - 1, int(std::floor((x1 + mm - lr->x0) / lr->cell)));
                const int ka = std::max(0, int(std::floor((z0 - mm - lr->z0) / lr->cell))), kb = std::min(lr->h - 1, int(std::floor((z1 + mm - lr->z0) / lr->cell)));
                for (int j = ka; j <= kb && !nearW; ++j)
                    for (int i = la; i <= lb; ++i)
                        if (lr->lab[size_t(j) * size_t(lr->w) + size_t(i)] >= 0) { nearW = true; break; }
            }
        if (nearW) cap = std::min(cap, drawnLowM(x0, z0, x1, z1));
        return cap;
    }
    const float L = fb->levelAt(cx, cz, kBeachRampM + 0.5 + half);
    return L >= 0.0f ? L : 1.0e30f;
}

float ClipGround::editLowM(double x0, double z0, double x1, double z1) const {
    std::shared_ptr<const EditMap> m;
    {
        std::lock_guard<std::mutex> l(editMu_);
        m = editsShared_;
    }
    if (!m || m->empty()) return 1e30f;
    const int64_t i0 = int64_t(std::floor(x0 / kCell0)), i1 = int64_t(std::floor(x1 / kCell0));
    const int64_t j0 = int64_t(std::floor(z0 / kCell0)), j1 = int64_t(std::floor(z1 / kCell0));
    float lo = 1e30f;
    if ((i1 - i0 + 1) * (j1 - j0 + 1) > int64_t(m->size())) {   // few edits, a big box: walk the edits
        for (const auto &kv : *m) {
            const int64_t ci = int64_t(int32_t(uint32_t(kv.first >> 32))), cj = int64_t(int32_t(uint32_t(kv.first)));
            if (ci >= i0 && ci <= i1 && cj >= j0 && cj <= j1) lo = std::min(lo, float(editTop(kv.second)) * kCell0);
        }
    } else {
        for (int64_t cj = j0; cj <= j1; ++cj)
            for (int64_t ci = i0; ci <= i1; ++ci) {
                const auto it = m->find(editKey(ci, cj));
                if (it != m->end()) lo = std::min(lo, float(editTop(it->second)) * kCell0);
            }
    }
    return lo;
}

float ClipGround::topAt(float x, float z) const {
    if (!ok) return -1e30f;
    return datumY + float(topVox(int(std::floor(x / kCell0)), int(std::floor(z / kCell0))) + 1) * kCell0;
}

int ClipGround::topVox(int i, int j) const {
    if (!ok) return -100000;
    int top = 0, water = 0;
    nearColumn(i, j, &top, &water);
    return top - 1;
}

int ClipGround::bareTopVox(int i, int j) const {
    if (!ok) return -100000;
    int top = 0, water = 0;
    nearColumn(i, j, &top, &water, /*bodies=*/false);
    return top - 1;
}

float ClipGround::easedGroundM(double x, double z) {
    static const bool kCone = std::getenv("V2_BANK_CONE") && std::atoi(std::getenv("V2_BANK_CONE")) != 0;
    const ClipGround *g = gClipActive;
    if (!kCone || !g || !g->ok || !beachSmoothOn()) return 1.0e30f;
    // (WATER NEAR: the 1 m bodies where there are -- user 2026-11-30, a fresh launch: plants and a boulder still stood on the
    //  lidar over the cut by a strip of water narrower than the 16 m bodies see, so this said "no water near" and kept the lidar)
    // (...EACH TEST IN TURN, NOT ONE OR THE OTHER -- user 2026-12-01, earth.bat: "im seeing floating sapling and floating
    //  seashells": with V2_FINE_BOX the fine bodies EXIST, so every point on the map took their branch -- outside the box it
    //  found nothing and said "no water", the 16 m bodies never asked: everything on a cut bank outside the box stood on the
    //  lidar, floating. Now: the fine bodies where their box holds the point; then the map's 16 m bodies; then the water the
    //  levels DRAW within kReach (a river neither holds -- the canyon river at (-2095, -68))
    constexpr double kReach = 11.0;
    bool any = false;
    if (const FineBodies *fb = gFineBodies.get();
        fb && x >= fb->x0 && z >= fb->z0 && x < fb->x0 + double(fb->w) * fb->cell && z < fb->z0 + double(fb->h) * fb->cell) {
        const int ia = std::max(0, int(std::floor((x - kReach - fb->x0) / fb->cell))), ib = std::min(fb->w - 1, int(std::floor((x + kReach - fb->x0) / fb->cell)));
        const int ja = std::max(0, int(std::floor((z - kReach - fb->z0) / fb->cell))), jb = std::min(fb->h - 1, int(std::floor((z + kReach - fb->z0) / fb->cell)));
        for (int j = ja; j <= jb && !any; ++j)
            for (int i = ia; i <= ib; ++i) {
                const int32_t b = fb->lab[size_t(j) * size_t(fb->w) + size_t(i)];
                if (b >= 0 && fb->lvl[size_t(b)] >= 0.0f) { any = true; break; }
            }
    }
    if (!any)
        if (const LakeReach *lr = gLakeReach.get(); lr && !lr->lab.empty()) {
            const int ix = int(std::floor((x - lr->x0) / lr->cell)), iz = int(std::floor((z - lr->z0) / lr->cell));
            for (int dz = -1; dz <= 1 && !any; ++dz)
                for (int dx = -1; dx <= 1; ++dx) {
                    const int qx = ix + dx, qz = iz + dz;
                    if (qx >= 0 && qz >= 0 && qx < lr->w && qz < lr->h && lr->lab[size_t(qz) * size_t(lr->w) + size_t(qx)] >= 0) {
                        any = true;
                        break;
                    }
                }
        }
    if (!any)
        for (int j = -2; j <= 2 && !any; ++j)
            for (int i = -2; i <= 2; ++i) {
                uint32_t tv = 0;
                if (g->texelAny(x + 0.5 * kReach * i, z + 0.5 * kReach * j, &tv) && texelWet(tv)) { any = true; break; }
            }
    if (!any) return 1.0e30f;   // (no water within reach: the lidar is the ground)
    const NearWin *w = g->nearRaw_.load(std::memory_order_acquire);
    if (!w || std::abs(x - w->x) > kNearHalfM - 12.0 || std::abs(z - w->z) > kNearHalfM - 12.0) return 1.0e30f;
    int top = 0, water = 0;
    g->nearColumn(int(std::floor((x - g->originX) / kCell0)), int(std::floor((z - g->originZ) / kCell0)), &top, &water, false);
    return water > 0 ? 1.0e30f : float(top) * kCell0;
}

int ClipGround::lakeTopVox(int i, int j) const {
    if (!ok) return kNoLake;
    int top = 0, water = 0;
    nearColumn(i, j, &top, &water);
    return water > 0 ? top + water - 1 : kNoLake;
}

// ONE COLUMN of level k at world column (ci, cj), packed: its height off the
// DEM, its family off the cover (at 10 cm through the patch warp on level 0)
// and the slope, and on level 0 a grass strand by the column's world index.
// -- THE LAKES (user 2026-10-09: "theres areas of flat sand" -> "fix") ---------
// The DEM is HYDRO-FLATTENED: every lake is a flat at its water level, and the
// cover (naip2cov's NDWI) calls it water. Those flats were drawn as a dry sand
// bed. Now a water column keeps the DEM's height as its SURFACE and is dug down
// by a depth that grows with the distance to the shore (on the cover's own
// grid, a chamfer distance transform over the view) -- texel bits 22..31, in
// 10 cm voxels; bits 0..15 are the BED. TraceGround.slang draws the surface as
// a sheet of water over the bed.
void ClipGround::buildLakeReach() {
    const auto t0 = std::chrono::steady_clock::now();
    constexpr int kD = 4;   // 16 m samples
    const DemTiles::View v = tiles_.view(kD, -0.5 * tiles_.w0, -0.5 * tiles_.h0, 0.5 * tiles_.w0, 0.5 * tiles_.h0);
    const int w = v.w, h = v.h;
    if (w <= 0 || h <= 0 || v.cs.size() != size_t(w) * size_t(h)) return;
    const size_t n = size_t(w) * size_t(h);
    // the distance to land, chamfer (3-4) in thirds of a cell
    std::vector<uint32_t> d(n);
    for (size_t q = 0; q < n; ++q) d[q] = isWater(v.cs[q]) ? 0xFFFFFFFu : 0u;
    auto relax = [&](size_t q, size_t p, uint32_t step) { if (d[p] + step < d[q]) d[q] = d[p] + step; };
    for (int y = 0; y < h; ++y)
        for (int x = 0; x < w; ++x) {
            const size_t q = size_t(y) * w + x;
            if (!d[q]) continue;
            if (x > 0) relax(q, q - 1, 3);
            if (y > 0) {
                relax(q, q - w, 3);
                if (x > 0) relax(q, q - w - 1, 4);
                if (x + 1 < w) relax(q, q - w + 1, 4);
            }
        }
    for (int y = h - 1; y >= 0; --y)
        for (int x = w - 1; x >= 0; --x) {
            const size_t q = size_t(y) * w + x;
            if (!d[q]) continue;
            if (x + 1 < w) relax(q, q + 1, 3);
            if (y + 1 < h) {
                relax(q, q + w, 3);
                if (x + 1 < w) relax(q, q + w + 1, 4);
                if (x > 0) relax(q, q + w - 1, 4);
            }
        }
    // each patch: its largest distance, given to all its cells
    auto lr = std::make_shared<LakeReach>();
    lr->w = w, lr->h = h, lr->cell = double(1 << kD);
    lr->x0 = double(v.a0) * lr->cell - 0.5 * double(v.w0);
    lr->z0 = double(v.b0) * lr->cell - 0.5 * double(v.h0);
    lr->m.assign(n, 0);
    lr->d.assign(n, 0);
    for (size_t q = 0; q < n; ++q) lr->d[q] = uint16_t(std::clamp(double(d[q]) / 3.0 * lr->cell, 0.0, 65535.0));
    std::vector<uint8_t> seen(n, 0);
    std::vector<int> q, cells;
    int lakes = 0;
    lr->lab.assign(n, -1);   // (each body's one level -- LakeReach::levelAt)
    const bool hasHs = v.hs.size() == n;
    for (int start = 0; start < w * h; ++start) {
        if (seen[size_t(start)] || !d[size_t(start)]) continue;
        q.assign(1, start), cells.clear();
        seen[size_t(start)] = 1;
        uint32_t most = 0;
        uint16_t low = 0xFFFFu, high = 0u;   // (its lowest water sample, voxels over the datum -- and its highest)
        while (!q.empty()) {
            const int c = q.back();
            q.pop_back();
            cells.push_back(c);
            most = std::max(most, d[size_t(c)]);
            if (hasHs) low = std::min(low, v.hs[size_t(c)]), high = std::max(high, v.hs[size_t(c)]);
            const int x = c % w, y = c / w;
            const int nb[4][2] = {{x - 1, y}, {x + 1, y}, {x, y - 1}, {x, y + 1}};
            for (const auto &nn : nb) {
                if (nn[0] < 0 || nn[1] < 0 || nn[0] >= w || nn[1] >= h) continue;
                const int ni = nn[1] * w + nn[0];
                if (!seen[size_t(ni)] && d[size_t(ni)]) seen[size_t(ni)] = 1, q.push_back(ni);
            }
        }
        const uint16_t r = uint16_t(std::clamp(double(most) / 3.0 * lr->cell, 1.0, 65535.0));
        for (int c : cells) lr->m[size_t(c)] = r, lr->lab[size_t(c)] = int32_t(lr->lvl.size());
        lr->lvl.push_back(low != 0xFFFFu ? float(low) * kCell0 : -1.0f);
        lr->spanM.push_back(low != 0xFFFFu ? float(high - low) * kCell0 : 1.0e9f);
        {
            float mode = -1.0f, share = 0.0f;
            if (hasHs && !cells.empty()) {
                std::unordered_map<uint16_t, int> hist;
                for (int c : cells) ++hist[v.hs[size_t(c)]];
                int bestN = 0;
                uint16_t bestV = 0;
                for (const auto &kv : hist)
                    if (kv.second > bestN || (kv.second == bestN && kv.first < bestV)) bestN = kv.second, bestV = kv.first;
                mode = float(bestV) * kCell0, share = float(bestN) / float(cells.size());
            }
            lr->modeM.push_back(mode), lr->modeShare.push_back(share);
        }
        ++lakes;
    }
    // NEVER OVER ITS OWN BANK (user 2026-11-29, water.bat's river edged in posts of sand -- "the river is breaking" / "river
    // is still not fixed"): the level above is the lowest 16 m sample, and a 16 m sample is coarse -- the river stood at
    // 21.9 m beside a beach whose 1 m lidar is 21.2 m, water 0.7 m over the sand at its side, and every cell the smooth
    // waterline turned dry (lifted just over the water) stood up as a post. Here every dry cell touching a body's water,
    // on the finest level that keeps the map under ~4 M cells (1 m on water.bat's 1 km), is one of its banks, and the body
    // stands no higher than its low bank -- the 3rd percentile of them, so one bad lidar pixel does not drain a lake
    int banksCut = 0, banksJoined = 0, fineN = 0;
    if (!lr->lvl.empty()) {
        int dF = 0;
        while (dF < kD && (double(tiles_.w0) / double(1 << dF)) * (double(tiles_.h0) / double(1 << dF)) > 4.0e6) ++dF;
        // (V2_EARTH_WATER=1 -- water.bat on its 1 km cut, user 2026-11-30: "why does water.bat not look exactly like our 1km area on
        //  earth.bat?" -> "yes" to earth.bat's rules there: a small map takes no fine pass either, as earth.bat's 100 km cannot --
        //  its bodies, levels and banks then come from the 16 m bodies alone, the very path earth.bat's water takes)
        if (const char *ew = std::getenv("V2_EARTH_WATER"); ew && std::atoi(ew) != 0) dF = kD;
        // ...OR IN A BOX OF A BIG MAP (V2_FINE_BOX="x0 z0 x1 z1", world metres in the DEM's frame -- user 2026-12-01, earth.bat's
        // main lake: "did you make earth.bat have water.bat same settings? the wall issue is still occuring"): earth.bat's
        // 100 km takes no fine pass (the 4 M-cell cap puts it past the 16 m bodies), so its lakes stand in per-cell steps
        // along the 16 m cells -- water.bat's walls. In the box the pass runs as water.bat's does, at the finest level that
        // keeps the box under 16 M cells; outside it nothing changes (FineBodies::levelAt finds no body there)
        double fx0 = -0.5 * tiles_.w0, fz0 = -0.5 * tiles_.h0, fx1 = 0.5 * tiles_.w0, fz1 = 0.5 * tiles_.h0;
        if (const char *fbx = std::getenv("V2_FINE_BOX"); fbx && dF >= kD) {
            double b[4];
            if (std::sscanf(fbx, "%lf %lf %lf %lf", &b[0], &b[1], &b[2], &b[3]) == 4 && b[2] > b[0] && b[3] > b[1]) {
                fx0 = std::max(fx0, b[0]), fz0 = std::max(fz0, b[1]), fx1 = std::min(fx1, b[2]), fz1 = std::min(fz1, b[3]);
                dF = 0;
                while (dF < kD && ((fx1 - fx0) / double(1 << dF)) * ((fz1 - fz0) / double(1 << dF)) > 16.0e6) ++dF;
                std::printf("  water    the fine bodies in the box %.0f %.0f .. %.0f %.0f at %d m (V2_FINE_BOX)\n", fx0, fz0, fx1, fz1, 1 << dF);
            }
        }
        const DemTiles::View f = dF < kD ? tiles_.view(dF, fx0, fz0, fx1, fz1) : DemTiles::View{};
        const size_t fn = size_t(std::max(0, f.w)) * size_t(std::max(0, f.h));
        if (dF < kD && fn > 0 && f.cs.size() == fn && f.hs.size() == fn) {
            const double fs = double(1 << dF);
            std::vector<std::vector<uint16_t>> banks(lr->lvl.size());
            const auto bodyAt = [&](double wx, double wz) {   // (as LakeReach::levelAt: the cell's body, else a neighbour's)
                const int ix = int(std::floor((wx - lr->x0) / lr->cell)), iz = int(std::floor((wz - lr->z0) / lr->cell));
                int best = -1;
                for (int dz = -1; dz <= 1; ++dz)
                    for (int dx = -1; dx <= 1; ++dx) {
                        const int x = ix + dx, z = iz + dz;
                        if (x < 0 || z < 0 || x >= lr->w || z >= lr->h) continue;
                        const int32_t b = lr->lab[size_t(z) * size_t(lr->w) + size_t(x)];
                        if (b < 0) continue;
                        if (dx == 0 && dz == 0) return int(b);
                        if (best < 0 || lr->lvl[size_t(b)] < lr->lvl[size_t(best)]) best = int(b);
                    }
                return best;
            };
            // (ONE WATER, ONE LEVEL -- user 2026-11-29, a shot of a step in the river's own water, a wall of it: two bodies
            //  apart at 16 m but one water at 1 m -- a creek's neck narrower than a cell -- each held its own level, and the
            //  bank cap made the step taller. Bodies whose water touches here are one: the lowest level of them, and the
            //  low bank of them all)
            std::vector<int> root(lr->lvl.size());
            for (size_t b = 0; b < root.size(); ++b) root[b] = int(b);
            const std::function<int(int)> find = [&](int a) { while (root[size_t(a)] != a) a = root[size_t(a)] = root[size_t(root[size_t(a)])]; return a; };
            const auto cellBody = [&](int x, int y) {
                const double wx = (double(x + f.a0) + 0.5) * fs - 0.5 * double(f.w0), wz = (double(y + f.b0) + 0.5) * fs - 0.5 * double(f.h0);
                return bodyAt(wx, wz);
            };
            int joined = 0;
            for (int y = 0; y < f.h; ++y)
                for (int x = 0; x < f.w; ++x) {
                    if (!isWater(f.cs[size_t(y) * size_t(f.w) + size_t(x)])) continue;
                    const int a = cellBody(x, y);
                    if (a < 0) continue;
                    const int nb[2][2] = {{x + 1, y}, {x, y + 1}};
                    for (const auto &nn : nb) {
                        if (nn[0] >= f.w || nn[1] >= f.h || !isWater(f.cs[size_t(nn[1]) * size_t(f.w) + size_t(nn[0])])) continue;
                        const int b = cellBody(nn[0], nn[1]);
                        if (b < 0) continue;
                        const int ra = find(a), rb = find(b);
                        if (ra != rb) root[size_t(std::max(ra, rb))] = std::min(ra, rb), ++joined;
                    }
                }
            for (size_t b = 0; b < root.size(); ++b) {   // (each group's level: its lowest)
                const int r = find(int(b));
                if (lr->lvl[b] >= 0.0f && (lr->lvl[size_t(r)] < 0.0f || lr->lvl[b] < lr->lvl[size_t(r)])) lr->lvl[size_t(r)] = lr->lvl[b];
            }
            banksJoined = joined;
            for (int y = 0; y < f.h; ++y)
                for (int x = 0; x < f.w; ++x) {
                    const size_t c = size_t(y) * size_t(f.w) + size_t(x);
                    if (isWater(f.cs[c])) continue;
                    const int nb[4][2] = {{x - 1, y}, {x + 1, y}, {x, y - 1}, {x, y + 1}};
                    for (const auto &nn : nb) {
                        if (nn[0] < 0 || nn[1] < 0 || nn[0] >= f.w || nn[1] >= f.h) continue;
                        if (!isWater(f.cs[size_t(nn[1]) * size_t(f.w) + size_t(nn[0])])) continue;
                        const double wx = (double(nn[0] + f.a0) + 0.5) * fs - 0.5 * double(f.w0);
                        const double wz = (double(nn[1] + f.b0) + 0.5) * fs - 0.5 * double(f.h0);
                        const int b = bodyAt(wx, wz);
                        if (b >= 0) banks[size_t(find(b))].push_back(f.hs[c]);
                        break;
                    }
                }
            for (size_t b = 0; b < banks.size(); ++b) {
                std::vector<uint16_t> &bk = banks[b];
                if (bk.size() < 8 || lr->lvl[b] < 0.0f) continue;
                const size_t k = bk.size() * 3 / 100;
                std::nth_element(bk.begin(), bk.begin() + ptrdiff_t(k), bk.end());
                const float bankM = float(bk[k]) * kCell0;
                // (...BY NO MORE THAN kHoldMaxM -- user 2026-12-01, earth.bat's Ross Lake: black sand on its beach with the bank curve
                //  on, walls round it with the curve off. Its 3rd-percentile bank is the dam's face and the road cells at its edge,
                //  under its full pool: the whole lake was held below its own 488.4 m, the curve cut the beach under the real water
                //  (shaded as under it, black), and with no curve the banks stood over the lowered water. A real low bank is a few
                //  decimetres: past that, the lake keeps its water)
                constexpr float kHoldMaxM = 0.3f;
                if (bankM < lr->lvl[b]) lr->lvl[b] = std::max(bankM, lr->lvl[b] - kHoldMaxM), ++banksCut;
            }
            for (size_t b = 0; b < root.size(); ++b) lr->lvl[b] = lr->lvl[size_t(find(int(b)))];   // (every body its group's)
            // THE FINE BODIES (see FineBodies)
            auto fb = std::make_shared<FineBodies>();
            fb->w = f.w, fb->h = f.h, fb->cell = fs;
            fb->x0 = double(f.a0) * fs - 0.5 * double(f.w0), fb->z0 = double(f.b0) * fs - 0.5 * double(f.h0);
            fb->lab.assign(fn, -1);
            std::vector<int> stack;
            std::vector<uint16_t> wat, bnk;
            const auto pct = [](std::vector<uint16_t> &a) {
                const size_t k = a.size() * 3 / 100;
                std::nth_element(a.begin(), a.begin() + ptrdiff_t(k), a.end());
                return a[k];
            };
            // ONE BODY OF WATER, ONE LEVEL (user 2026-11-30, after a pass that split water at different lidar heights into
            // bodies of their own and left walls of water across open water where they met: "the water still has walls" /
            // "adjust the sandy banks/terrain to correct one body of water being flat"): every 4-connected stretch of water is
            // one body at its low end (3rd percentile, never over its own low bank). The ground round it comes down to it --
            // beachRampM's curve (V2_BANK_CONE), and what stands on it with it (easedGroundM)
            for (size_t c0 = 0; c0 < fn; ++c0) {
                if (fb->lab[c0] >= 0 || !isWater(f.cs[c0])) continue;
                const int32_t id = int32_t(fb->lvl.size());
                stack.assign(1, int(c0)), wat.clear(), bnk.clear();
                fb->lab[c0] = id;
                while (!stack.empty()) {
                    const int c = stack.back();
                    stack.pop_back();
                    wat.push_back(f.hs[size_t(c)]);
                    const int x = c % f.w, y = c / f.w;
                    const int nb[4][2] = {{x - 1, y}, {x + 1, y}, {x, y - 1}, {x, y + 1}};
                    for (const auto &nn : nb) {
                        if (nn[0] < 0 || nn[1] < 0 || nn[0] >= f.w || nn[1] >= f.h) continue;
                        const size_t ni = size_t(nn[1]) * size_t(f.w) + size_t(nn[0]);
                        if (!isWater(f.cs[ni])) bnk.push_back(f.hs[ni]);
                        else if (fb->lab[ni] < 0) fb->lab[ni] = id, stack.push_back(int(ni));
                    }
                }
                uint16_t L = pct(wat);
                if (bnk.size() >= 4) L = std::max(std::min(L, pct(bnk)), uint16_t(L > 3 ? L - 3 : 0));   // (held by its low bank at most 0.3 m -- kHoldMaxM above)
                fb->lvl.push_back(float(L) * kCell0);
            }
            fineN = int(fb->lvl.size());
            // THE WATERS TAKEN OUT (user 2026-11-30, a pond circled from the air: "remove this body of water"): <map>.vbdry
            // beside the map's .vbdem, a line a water -- "x z", world metres in the DEM's frame, of a point in it (# a
            // comment). That whole body is dry ground: its cells draw and walk as the land, and the banks round it are
            // no longer cut to it. Read whenever the bodies are made (a load, or new water rules in a running game)
            if (const std::string dryPath = dryListPath(); !dryPath.empty())
                if (FILE *fp = std::fopen(dryPath.c_str(), "rb")) {
                    char ln[256];
                    int nDry = 0;
                    while (std::fgets(ln, sizeof ln, fp)) {
                        double px = 0.0, pz = 0.0;
                        if (ln[0] == '#' || std::sscanf(ln, "%lf %lf", &px, &pz) != 2) continue;
                        const int ix = int(std::floor((px - fb->x0) / fb->cell)), iz = int(std::floor((pz - fb->z0) / fb->cell));
                        if (ix < 0 || iz < 0 || ix >= fb->w || iz >= fb->h) continue;
                        const int32_t b = fb->lab[size_t(iz) * size_t(fb->w) + size_t(ix)];
                        if (b >= 0) fb->lvl[size_t(b)] = kDryLevel, ++nDry;
                    }
                    std::fclose(fp);
                    std::printf("  water    %d bod%s taken out (%s)\n", nDry, nDry == 1 ? "y" : "ies", dryPath.c_str());
                }
            { static std::vector<std::shared_ptr<const FineBodies>> retired; if (gFineBodies) retired.push_back(gFineBodies); }   // (kept: a worker may still read the old)
            gFineBodies = fb;
        }
    }
    { static std::vector<std::shared_ptr<const LakeReach>> retired; if (gLakeReach) retired.push_back(gLakeReach); }   // (kept: a worker may still read the old)
    gLakeReach = lr;
    std::printf("  lakes    %d water bodies measured for their shelves (%dx%d at %.0f m, %.0f ms), %d held to their low bank, %d joined, %d fine bodies\n", lakes, w, h, lr->cell,
                std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count(), banksCut, banksJoined, fineN);
}

ClipGround::Shore ClipGround::shoreOf(const DemTiles::View &v) {
    Shore sh;
    const int w = v.w, h = v.h;
    if (w <= 0 || h <= 0) return sh;
    bool any = false;
    for (uint8_t c : v.cs) if (isWater(c)) { any = true; break; }
    if (!any) return sh;
    // two-pass chamfer (3-4), in samples, then metres
    const float big = 1e9f;
    std::vector<float> d(size_t(w) * h);
    for (size_t q = 0; q < d.size(); ++q) d[q] = isWater(v.cs[q]) ? big : 0.0f;
    for (int y = 0; y < h; ++y)
        for (int x = 0; x < w; ++x) {
            float &c = d[size_t(y) * w + x];
            if (c == 0.0f) continue;
            if (x > 0) c = std::min(c, d[size_t(y) * w + x - 1] + 1.0f);
            if (y > 0) {
                c = std::min(c, d[size_t(y - 1) * w + x] + 1.0f);
                if (x > 0) c = std::min(c, d[size_t(y - 1) * w + x - 1] + 1.4142f);
                if (x + 1 < w) c = std::min(c, d[size_t(y - 1) * w + x + 1] + 1.4142f);
            }
        }
    for (int y = h - 1; y >= 0; --y)
        for (int x = w - 1; x >= 0; --x) {
            float &c = d[size_t(y) * w + x];
            if (c == 0.0f) continue;
            if (x + 1 < w) c = std::min(c, d[size_t(y) * w + x + 1] + 1.0f);
            if (y + 1 < h) {
                c = std::min(c, d[size_t(y + 1) * w + x] + 1.0f);
                if (x + 1 < w) c = std::min(c, d[size_t(y + 1) * w + x + 1] + 1.4142f);
                if (x > 0) c = std::min(c, d[size_t(y + 1) * w + x - 1] + 1.4142f);
            }
        }
    const float s = float(1 << v.d);
    for (float &c : d) c = std::min(c * s, kShoreM);   // a view with no shore in it: as deep as it goes
    sh.m = std::move(d);
    sh.any = true;
    {   // the water cells' summed-area table (Shore::waterIn -- beachRampM's "no water in reach" in four reads)
        const size_t W1 = size_t(w) + 1;
        sh.wsat.assign(W1 * (size_t(h) + 1), 0u);
        for (int y = 0; y < h; ++y) {
            uint32_t row = 0;
            for (int x = 0; x < w; ++x) {
                row += isWater(v.cs[size_t(y) * w + x]) ? 1u : 0u;
                sh.wsat[size_t(y + 1) * W1 + size_t(x + 1)] = sh.wsat[size_t(y) * W1 + size_t(x + 1)] + row;
            }
        }
    }
    // -- ONE LEVEL PER POND (see Shore::level): each 4-connected water patch, flooded once; one
    //    that never reaches the view's border and whose banks stand level takes its LOWEST BANK
    // -- A RIVER IS NOT A POND (user 2026-10-12: "you have walls next to rivers ... the water should
    //    be flush"): a creek is one long patch falling downhill, and the pond rule cut the whole reach
    //    down to its lowest sample -- metres under its banks upstream, a sheer wall each side. A patch
    //    whose banks are not level (or that runs out of the view) is levelled CELL BY CELL: the lowest
    //    bank within kRiverReachM, so both banks of a creek are in reach and the water lies flush with
    //    the lower of them, stepping down with the river. Cells the DEM already holds flat (a big
    //    hydro-flattened lake) keep the DEM where the patch runs out of the view, as before.
    if (v.hs.size() == size_t(w) * size_t(h)) {
        const size_t n = size_t(w) * size_t(h);
        sh.level.assign(n, -1.0f);
        std::vector<uint8_t> seen(n, 0), local(n, 0);   // local: levelled cell by cell, below
        std::vector<int> q, cells;
        bool anyLocal = false;
        static const bool kProbe = std::getenv("V2_WATER_PROBE") != nullptr;
        std::vector<float> oldS;   // (the probe) the surface the one-level-per-patch rule gave
        if (kProbe && v.d == 0) oldS.assign(n, -1.0f);
        for (int start = 0; start < w * h; ++start) {
            if (seen[size_t(start)] || !isWater(v.cs[size_t(start)])) continue;
            q.assign(1, start), cells.clear();
            seen[size_t(start)] = 1;
            bool edge = false;
            uint16_t rimLo = 0xFFFFu, rimHi = 0;
            while (!q.empty()) {
                const int c = q.back();
                q.pop_back();
                cells.push_back(c);
                const int x = c % w, y = c / w;
                if (x == 0 || y == 0 || x == w - 1 || y == h - 1) edge = true;
                const int nb[4][2] = {{x - 1, y}, {x + 1, y}, {x, y - 1}, {x, y + 1}};
                for (const auto &nn : nb) {
                    if (nn[0] < 0 || nn[1] < 0 || nn[0] >= w || nn[1] >= h) continue;
                    const int ni = nn[1] * w + nn[0];
                    if (!isWater(v.cs[size_t(ni)])) {
                        rimLo = std::min(rimLo, v.hs[size_t(ni)]);   // the rim: no water stands above its own bank
                        rimHi = std::max(rimHi, v.hs[size_t(ni)]);
                        continue;
                    }
                    if (!seen[size_t(ni)]) seen[size_t(ni)] = 1, q.push_back(ni);
                }
            }
            // ITS SIZE: a puddle (wholly inside, under kPuddleM2) holds no water -- see Shore::dryAt
            const float s2 = float(1 << v.d) * float(1 << v.d);
            if (!edge && float(cells.size()) * s2 < kPuddleM2) {
                for (int c : cells) sh.level[size_t(c)] = kDryLevel;
                continue;
            }
            if (!oldS.empty()) {
                uint16_t lo = rimLo;
                for (int c : cells) lo = std::min(lo, v.hs[size_t(c)]);
                for (int c : cells) oldS[size_t(c)] = (edge ? float(v.hs[size_t(c)]) : float(std::min(lo, v.hs[size_t(c)]))) * kCell0;
            }
            if (!edge && rimLo != 0xFFFFu && int(rimHi) - int(rimLo) <= kPondRimVox) {
                // (a pond the DEM already holds flat keeps the DEM -- as a lake's flat does, below: one answer whether
                //  or not the patch runs out of the view; else one level, flush with its lowest bank but never far
                //  from its own lowest sample -- kLevelUpVox / kLevelDownVox)
                uint16_t ownLo = 0xFFFFu, ownHi = 0;
                for (int c : cells) ownLo = std::min(ownLo, v.hs[size_t(c)]), ownHi = std::max(ownHi, v.hs[size_t(c)]);
                if (int(ownHi) - int(ownLo) <= kFlatVox) continue;   // (level stays -1: the DEM)
                const int Lv = std::clamp(int(rimLo), int(ownLo) - kLevelDownVox, int(ownLo) + kLevelUpVox);
                const float L = float(Lv) * kCell0;
                for (int c : cells) sh.level[size_t(c)] = L;
                continue;
            }
            for (int c : cells) local[size_t(c)] = 1;
            anyLocal = true;
        }
        if (anyLocal) {
            // THE WINDOWS, separable (a square kRiverReachM each way): the lowest bank, and the
            // water's own DEM range (flat = hydro-flattened: the DEM is already the surface)
            const int r = std::max(1, int(std::lround(kRiverReachM / float(1 << v.d))));
            auto filter = [&](std::vector<uint16_t> &a, bool takeMin) {
                std::vector<uint16_t> t(n);
                for (int pass = 0; pass < 2; ++pass) {
                    const std::vector<uint16_t> &src = pass == 0 ? a : t;
                    std::vector<uint16_t> &dst = pass == 0 ? t : a;
                    for (int y = 0; y < h; ++y)
                        for (int x = 0; x < w; ++x) {
                            uint16_t m = src[size_t(y) * w + x];
                            for (int o = -r; o <= r; ++o) {
                                const int xx = pass == 0 ? x + o : x, yy = pass == 0 ? y : y + o;
                                if (xx < 0 || yy < 0 || xx >= w || yy >= h) continue;
                                const uint16_t sv = src[size_t(yy) * w + xx];
                                m = takeMin ? std::min(m, sv) : std::max(m, sv);
                            }
                            dst[size_t(y) * w + x] = m;
                        }
                }
            };
            std::vector<uint16_t> bank(n, 0xFFFFu), wLo(n, 0xFFFFu), wHi(n, 0);
            for (int y = 0; y < h; ++y)
                for (int x = 0; x < w; ++x) {
                    const size_t c = size_t(y) * w + x;
                    if (isWater(v.cs[c])) {
                        wLo[c] = wHi[c] = v.hs[c];
                        continue;
                    }
                    const bool rim = (x > 0 && isWater(v.cs[c - 1])) || (x + 1 < w && isWater(v.cs[c + 1])) ||
                                     (y > 0 && isWater(v.cs[c - size_t(w)])) || (y + 1 < h && isWater(v.cs[c + size_t(w)]));
                    if (rim) bank[c] = v.hs[c];
                }
            filter(bank, true);
            filter(wLo, true);
            filter(wHi, false);
            // each local cell: the flat keeps the DEM; else the lowest bank in reach; else (a wide
            // river's middle, no bank in reach) the nearest levelled cell's, carried in (chamfer)
            std::vector<float> dist(n, 0.0f);
            for (size_t c = 0; c < n; ++c) {
                if (!local[c]) continue;
                if (int(wHi[c]) - int(wLo[c]) <= kFlatVox) {
                    sh.level[c] = -1.0f;   // hydro-flattened: its own flat (the DEM)
                    local[c] = 0;
                } else if (bank[c] != 0xFFFFu) {
                    // (held to the water's own height -- kLevelUpVox / kLevelDownVox)
                    sh.level[c] = float(std::clamp(int(bank[c]), int(v.hs[c]) - kLevelDownVox, int(v.hs[c]) + kLevelUpVox)) * kCell0;
                } else {
                    dist[c] = 1e9f;   // to be carried
                }
            }
            for (int sweep = 0; sweep < 2; ++sweep) {
                const int dy = sweep == 0 ? 1 : -1;
                for (int y = sweep == 0 ? 0 : h - 1; y >= 0 && y < h; y += dy)
                    for (int x = sweep == 0 ? 0 : w - 1; x >= 0 && x < w; x -= sweep == 0 ? -1 : 1) {
                        const size_t c = size_t(y) * w + x;
                        if (!local[c] || dist[c] == 0.0f) continue;
                        const int nb[4][3] = {{-dy, 0, 10}, {0, -dy, 10}, {-dy, -dy, 14}, {dy, -dy, 14}};
                        for (const auto &o : nb) {
                            const int xx = x + o[0], yy = y + o[1];
                            if (xx < 0 || yy < 0 || xx >= w || yy >= h) continue;
                            const size_t nc = size_t(yy) * w + xx;
                            if (!local[nc] || dist[nc] >= 1e9f) continue;
                            const float dd = dist[nc] + float(o[2]);
                            if (dd < dist[c]) dist[c] = dd, sh.level[c] = sh.level[nc];
                        }
                    }
            }
            for (size_t c = 0; c < n; ++c) {
                if (local[c] && dist[c] >= 1e9f) sh.level[c] = -1.0f;   // unreached: the DEM
                // (a carried level -- a wide river's middle -- held to the water's own height too)
                else if (local[c] && dist[c] > 0.0f && sh.level[c] >= 0.0f)
                    sh.level[c] = std::clamp(sh.level[c], float(int(v.hs[c]) - kLevelDownVox) * kCell0, float(int(v.hs[c]) + kLevelUpVox) * kCell0);
            }
            // THE NEW WATER'S LEVELS IN BANDS, NOT SPECKLE (user 2026-11-28, a shot of a creek's edge in scattered 10 cm steps:
            // "make the water y level changes smoothed out. not scattered"): each cell above took the lowest bank within
            // kRiverReachM -- and the lidar's bank wanders a voxel up and down from cell to cell, so neighbours took levels a
            // voxel apart in a speckle, every one of them a little step with its edge lit. With the new water the levels set
            // cell by cell are averaged over ~4 m (separable, over those cells only) and put back on whole voxels: the level
            // falls in bands along the water. Never over the lowest bank in reach (bank[], filtered above) -- no water stands
            // over the land beside it -- and still held to the water's own height
            if (beachSmoothOn()) {
                const int rb = std::max(1, int(std::lround(4.0 / double(1 << v.d))));
                std::vector<float> sum(n, 0.0f), cnt(n, 0.0f), s2(n, 0.0f), c2(n, 0.0f);
                for (size_t c = 0; c < n; ++c)
                    if (local[c] && sh.level[c] >= 0.0f) sum[c] = sh.level[c], cnt[c] = 1.0f;
                for (int y = 0; y < h; ++y)   // (along x)
                    for (int x = 0; x < w; ++x) {
                        float a = 0.0f, k = 0.0f;
                        for (int o = std::max(0, x - rb); o <= std::min(w - 1, x + rb); ++o)
                            a += sum[size_t(y) * w + o], k += cnt[size_t(y) * w + o];
                        s2[size_t(y) * w + x] = a, c2[size_t(y) * w + x] = k;
                    }
                for (int y = 0; y < h; ++y)   // (along z)
                    for (int x = 0; x < w; ++x) {
                        const size_t c = size_t(y) * w + x;
                        if (!local[c] || sh.level[c] < 0.0f) continue;
                        float a = 0.0f, k = 0.0f;
                        for (int o = std::max(0, y - rb); o <= std::min(h - 1, y + rb); ++o)
                            a += s2[size_t(o) * w + x], k += c2[size_t(o) * w + x];
                        if (k <= 0.0f) continue;
                        float L = std::round(a / k / kCell0) * kCell0;
                        if (bank[c] != 0xFFFFu) L = std::min(L, float(bank[c]) * kCell0);
                        sh.level[c] = std::clamp(L, float(int(v.hs[c]) - kLevelDownVox) * kCell0,
                                                 float(int(v.hs[c]) + kLevelUpVox) * kCell0);
                    }
            }
        }
        // ONE BODY OF WATER, ONE LEVEL (water.bat's V2_NEW_WATER -- user 2026-11-28: "I want you to level out the water.
        // just make it one y level" -> "well one body of water is at one y level"): every water cell -- a pond's, a creek's,
        // one cut off at this view's edge -- takes its whole body's level, the lowest of its water (buildLakeReach, the
        // whole map at once, so every view and level agrees). A creek's upper reach lies in a cut channel under its banks
        // rather than stepping down them. NOT earth.bat: its rivers join the big lakes for kilometres -- one level there
        // would cut canyons
        static const bool kOneLevel = std::getenv("V2_NEW_WATER") && std::atoi(std::getenv("V2_NEW_WATER")) != 0;
        // (...WITH ITS FINE BODIES ONLY -- user 2026-11-29, earth.bat under water.bat's V2_NEW_WATER: a 100 km map has none, and
        //  the 16 m bodies' LOWEST water took a lake down to where its water ran out far downstream -- a lake several metres
        //  under its own sand, a cliff all round it. Without fine bodies, earth.bat's own lake rule below)
        const bool kFineLevels = kOneLevel && gFineBodies != nullptr;
        if (kFineLevels && gLakeReach) {
            const double cellS = double(1 << v.d);
            for (int y = 0; y < h; ++y)
                for (int x = 0; x < w; ++x) {
                    const size_t c = size_t(y) * w + x;
                    if (!isWater(v.cs[c]) || sh.level[c] == kDryLevel) continue;
                    const double wx = (double(x + v.a0) + 0.5) * cellS - 0.5 * double(v.w0);
                    const double wz = (double(y + v.b0) + 0.5) * cellS - 0.5 * double(v.h0);
                    const FineBodies *fbp = gFineBodies.get();   // (the fine bodies first -- see FineBodies)
                    float L = fbp ? fbp->levelAt(wx, wz, std::max(2.0, cellS)) : -1.0f;
                    if (L < 0.0f && L != kDryLevel) L = gLakeReach->levelAt(wx, wz);
                    if (L >= 0.0f || L == kDryLevel) sh.level[c] = L;   // (a water taken out -- .vbdry -- is dry ground)
                }
        }
        // ...AND EARTH.BAT'S LAKES, ONE LEVEL EACH (user 2026-11-29: "yes" -- the light stripes along earth.bat's lake banks, the
        // water's own cells a few voxels apart in level): under the new water's switch (not water.bat's env), a body whose own
        // water spans no more than kLakeSpanM is a lake -- its cells take its one level, the lowest of its water. A river (it
        // falls further) keeps its steps; a cell more than kLakeSnapM off that level is left as it was; a view with a
        // surveyed bed (Diablo, Ross, Gorge: their .levels) is not touched
        // (...ONE LEVEL A LAKE, THE WHOLE MAP AGREEING -- user 2026-11-29: "just like it is in water.bat. make the water flat..
        //  different lakes can be at different y levels for example. its just that one body of water is one y level": the
        //  lakes kLakeSpanM held were only the small ones; a lake a river runs into was left to each view's own stretch (the
        //  snap below), and views that saw different parts of it disagreed. Now a body whose commonest level holds kLakeShare
        //  of its 16 m cells (buildLakeReach -- the whole map at once, so every view and level agrees) is a lake: its water
        //  within kLakeUnderM under and kLakeSnapM over that level IS that level. A river's own fall, further from it, keeps
        //  its steps: one level over kilometres of river would cut canyons. A surveyed bed's view is still not touched)
        else if (gPondTerraces.load(std::memory_order_relaxed) && gLakeReach && !sh.bed.any && !gLakeReach->modeM.empty()) {
            // (kLakeSnapM 0.3, not 1.5 -- user 2026-11-29, a wall a metre high along a beach: a body's water up to 1.5 m over
            //  its commonest level -- a river's last reach into the lake -- came down to it and left its sand standing. The
            //  per-view snap below still brings a flat's bank cells down)
            // (kLakeUnderM 1.0 -- user 2026-11-29, "the water is still not on the same y level": the waterline's smoothing
            //  held a lake's edge cells under the low sand behind them, up to 0.9 m under the lake -- they are the lake's)
            constexpr float kLakeShare = 0.08f, kLakeUnderM = 1.0f, kLakeSnapM = 0.3f;   // (share 0.08, not 0.3 -- a lake a river runs through: 11% of its 16 m cells at the lake's level (local -1930, -148), a river's spread over its fall far thinner)
            const double cellS = double(1 << v.d);
            for (int y = 0; y < h; ++y)
                for (int x = 0; x < w; ++x) {
                    const size_t c = size_t(y) * w + x;
                    if (!isWater(v.cs[c]) || sh.level[c] == kDryLevel) continue;
                    const double wx = (double(x + v.a0) + 0.5) * cellS - 0.5 * double(v.w0);
                    const double wz = (double(y + v.b0) + 0.5) * cellS - 0.5 * double(v.h0);
                    const int b = gLakeReach->bodyAt(wx, wz);
                    if (b < 0 || gLakeReach->modeShare[size_t(b)] < kLakeShare) continue;
                    const float L = gLakeReach->modeM[size_t(b)];
                    if (L < 0.0f) continue;
                    const float now = sh.level[c] >= 0.0f ? sh.level[c] : float(v.hs[c]) * kCell0;
                    if (now >= L - kLakeUnderM && now - L <= kLakeSnapM) sh.level[c] = L;
                }
        }
        // ...AND A SURVEYED LAKE'S BANK CELLS DOWN TO ITS LEVEL (user 2026-11-29: the stripes on Ross Lake's rocky bank -- a dump
        // there: 33 thousand cells at the lake's level and a thousand by the bank stepping up as far as 1.1 m, each held to its
        // own lidar). In this view every 4-connected stretch of water takes its lowest level wherever it stands no more than
        // kLakeSnapM over it: the survey's level stays as it was, the bank's cells come down to it; a river joining it that
        // climbs further keeps its own
        // (ANY VIEW, NOT ONLY ONE WITH THE SURVEY -- the first take asked sh.bed.any, and the bank's views had none: a stretch
        //  whose cells stand MOSTLY at its lowest level -- a lake's flat -- is snapped; a river's, spread over its fall, is not)
        if (gPondTerraces.load(std::memory_order_relaxed) && !kFineLevels) {
            constexpr float kLakeSnapM = 1.5f;
            std::vector<int32_t> comp(n, -1);
            std::vector<float> compLow;
            std::vector<int> compN, compFlat;
            std::vector<int> stack;
            auto levelOf = [&](size_t c) { return sh.level[c] >= 0.0f ? sh.level[c] : float(v.hs[c]) * kCell0; };
            auto wetC = [&](size_t c) { return isWater(v.cs[c]) && sh.level[c] != kDryLevel; };
            for (size_t c0 = 0; c0 < n; ++c0) {
                if (comp[c0] >= 0 || !wetC(c0)) continue;
                const int32_t id = int32_t(compLow.size());
                float low = 1.0e30f;
                stack.assign(1, int(c0));
                comp[c0] = id;
                while (!stack.empty()) {
                    const int c = stack.back();
                    stack.pop_back();
                    low = std::min(low, levelOf(size_t(c)));
                    const int x = c % w, y = c / w;
                    const int nb[4][2] = {{x - 1, y}, {x + 1, y}, {x, y - 1}, {x, y + 1}};
                    for (const auto &nn : nb) {
                        if (nn[0] < 0 || nn[1] < 0 || nn[0] >= w || nn[1] >= h) continue;
                        const size_t ni = size_t(nn[1]) * size_t(w) + size_t(nn[0]);
                        if (comp[ni] < 0 && wetC(ni)) comp[ni] = id, stack.push_back(int(ni));
                    }
                }
                compLow.push_back(low);
                compN.push_back(0), compFlat.push_back(0);
            }
            // (THE COMMONEST LEVEL, NOT THE LOWEST -- a dump of Ross Lake: a few lidar cells a voxel or two under the lake's
            //  flat made "the lowest" an outlier and no stretch read as flat. Each stretch's level is its MODE, on whole voxels)
            {
                std::vector<std::unordered_map<int, int>> hist(compLow.size());
                for (size_t c = 0; c < n; ++c)
                    if (comp[c] >= 0) ++compN[size_t(comp[c])], ++hist[size_t(comp[c])][int(std::lround(levelOf(c) / kCell0))];
                for (size_t k = 0; k < hist.size(); ++k) {
                    int bestV = 0, bestN = 0;
                    for (const auto &kv : hist[k])
                        if (kv.second > bestN) bestN = kv.second, bestV = kv.first;
                    compLow[k] = float(bestV) * kCell0, compFlat[k] = bestN;
                }
            }
            for (size_t c = 0; c < n; ++c)
                if (comp[c] >= 0 && 10 * compFlat[size_t(comp[c])] >= 3 * compN[size_t(comp[c])]) {   // (30% at the mode: a lake)
                    const float low = compLow[size_t(comp[c])], now = levelOf(c);
                    // (...AND UP FROM kLakeRaiseM UNDER IT -- user 2026-11-29, "the water is still not on the same y level": a lake's
                    //  edge was held under the low sand behind it, up to 0.9 m under the lake. The lake is one level; the sand
                    //  is a berm over it -- beachRampM)
                    constexpr float kLakeRaiseM = 1.0f;
                    if (now >= low - kLakeRaiseM && now - low <= kLakeSnapM && sh.level[c] != low) sh.level[c] = low;   // (EVERY cell of the flat EXPLICITLY at its level -- the bank's stripes came from level -1 cells: texelAt then takes the DEM's bilinear height at the 10 cm column, which climbs the bank)
                }
        }
        // WATER.BAT: EVERY WATER AT ITS OWN MAP HEIGHT (V2_BANK_CONE -- user 2026-11-30: "Lakes flat, rivers follow land"):
        // the map's water (tools/smoothshore.py) is already each water's smoothed lidar surface -- a lake level, a river a
        // smooth fall -- so a water column is drawn at the DEM's own height there, not at one level a connected body (which
        // held a falling river flat at its foot and cut trenches into the land beside it)
        if (bankConeOn())
            for (size_t c = 0; c < n; ++c)
                if (isWater(v.cs[c]) && sh.level[c] != kDryLevel) sh.level[c] = float(v.hs[c]) * kCell0;
        // V2_WATER_PROBE: how far each view's levels stand over the DEM under them (the walls' fix)
        if (!oldS.empty()) {
            size_t nLocal = 0, nPond = 0, up1 = 0, up3 = 0, dn1 = 0, was1 = 0, was3 = 0;
            float upMax = 0.0f, wasMax = 0.0f;
            size_t wasAt = 0;
            for (size_t c = 0; c < n; ++c) {
                if (sh.level[c] == kDryLevel || oldS[c] < 0.0f) continue;
                const float dem = float(v.hs[c]) * kCell0, now = sh.level[c] >= 0.0f ? sh.level[c] : dem;
                if (sh.level[c] >= 0.0f) (local[c] ? nLocal : nPond)++;
                const float dz = now - dem;
                upMax = std::max(upMax, dz);
                up1 += dz > 1.0f, up3 += dz > 3.0f, dn1 += dz < -1.0f;
                const float rise = now - oldS[c];   // how much higher than the old rule's surface
                if (rise > wasMax) wasMax = rise, wasAt = c;
                was1 += rise > 1.0f, was3 += rise > 3.0f;
            }
            if (nLocal + nPond)
                std::printf("waterprobe: view %dx%d  river %zu  pond %zu  over DEM >1 m %zu, >3 m %zu (max %.1f), under DEM >1 m %zu"
                            " | over the OLD surface >1 m %zu, >3 m %zu (max %.1f at world %.0f %.0f)\n",
                            w, h, nLocal, nPond, up1, up3, double(upMax), dn1, was1, was3, double(wasMax),
                            double(int(wasAt % size_t(w)) + v.a0) + 0.5 - v.w0 * 0.5, double(int(wasAt / size_t(w)) + v.b0) + 0.5 - v.h0 * 0.5);
        }
    }
    return sh;
}

float ClipGround::Shore::at(const DemTiles::View &v, double wx, double wz) const {
    if (!any) return 0.0f;
    const double s = double(1 << v.d);
    const int ix = std::clamp(int(std::lround((wx + v.w0 * 0.5) / s - 0.5)) - v.a0, 0, v.w - 1);
    const int iy = std::clamp(int(std::lround((wz + v.h0 * 0.5) / s - 0.5)) - v.b0, 0, v.h - 1);
    return m[size_t(iy) * v.w + ix];
}

void ClipGround::setPondTerraces(bool on, bool repaint) {
    const bool was = gPondTerraces.exchange(on);
    if (repaint && was != on) gTerraceRepaint = true;
}

// THE NEW WATER'S SMOOTH WATERLINE (user 2026-11-28, a shot of the pond's edge: "I want you to smooth the edges of the
// sand"): the waterline was the 1 m cover's own -- each cell water or not, read through the patch warp's jitter (warpOf),
// so the sand met the water in a frayed fringe of single voxels and stray squares. Here it is the cover's water smoothed:
// bilinear between the cells' centres, averaged over a cross of +-0.8 cell, and wet past 0.5 -- give or take a slow noise
// (+-0.1 over ~3 m) so the line wanders a little rather than tracing the cells' diagonals. A point it makes wet takes the
// water's level from the water cells round it (their pond level, else their DEM -- a big lake's flat); a water cell it makes
// dry stands just over that level (texelAt / nearColumn lift it), so no dry pit opens beside the water.
bool ClipGround::smoothShoreAt(const Shore &sh, const DemTiles::View &v, double x, double z, bool coverWet, float *levelM) {
    *levelM = -1.0f;
    const double s = double(1 << v.d);
    auto wetCell = [&](double cx, double cz) { return isWater(v.cover(cx, cz)) && !sh.dryAt(v, cx, cz); };
    auto bil = [&](double px, double pz) {
        const double fx = (px + v.w0 * 0.5) / s - 0.5, fz = (pz + v.h0 * 0.5) / s - 0.5;
        const double ix = std::floor(fx), iz = std::floor(fz);
        const float tx = float(fx - ix), tz = float(fz - iz);
        const double x0 = (ix + 0.5) * s - v.w0 * 0.5, z0 = (iz + 0.5) * s - v.h0 * 0.5;
        const float a = wetCell(x0, z0) ? 1.0f : 0.0f, b = wetCell(x0 + s, z0) ? 1.0f : 0.0f;
        const float c = wetCell(x0, z0 + s) ? 1.0f : 0.0f, d = wetCell(x0 + s, z0 + s) ? 1.0f : 0.0f;
        return (a + (b - a) * tx) + ((c + (d - c) * tx) - (a + (b - a) * tx)) * tz;
    };
    const double r = 0.8 * s;
    const float m = 0.2f * (bil(x, z) + bil(x + r, z) + bil(x - r, z) + bil(x, z + r) + bil(x, z - r));
    const bool wet = m > 0.5f + 0.1f * bedNoise(x, z, 3.0 * s, 0x6C1Fu);
    if (wet == coverWet) return wet;
    // the level: the highest of the water cells' round the point (a pond's one level, else their DEM -- the lake's flat)
    float L = -1.0f, Llo = 1.0e30f;
    for (int q = 0; q < 9; ++q) {
        const double cx = x + double(q % 3 - 1) * s, cz = z + double(q / 3 - 1) * s;
        if (!wetCell(cx, cz)) continue;
        const float l = sh.levelAt(v, cx, cz), lv = l >= 0.0f ? l : v.heightM(cx, cz);
        L = std::max(L, lv), Llo = std::min(Llo, lv);
    }
    if (L < 0.0f) return coverWet;   // (no water cell beside it to take a level from: as the cover says)
    // ...NOT ON A RIVER (user 2026-11-28, a shot of a creek: "can you you patch up the rivers: some areas are lifted up and
    // theres transparency"): a river's level steps down cell by cell, so a point made wet took the HIGHEST step beside it --
    // water standing over its own stretch -- and a cell made dry was lifted over the step, a sand bar showing through the
    // water. Where the water round the point is not one level (more than a voxel apart), the cover's own line stands
    // (ANY step, not only past one voxel -- user 2026-11-28, a shot of white lines across a creek: "the water is artifacting..
    //  must be an issue with water changing y levels": a single 10 cm step still lifted sand over the lower stretch)
    // (...BUT A VOXEL OR TWO APART SMOOTHS TOO, AT THE LOWEST -- user 2026-11-29, earth.bat's frayed lake edges: "yes" to letting
    //  them smooth -- earth.bat's water levels differ a voxel or two from cell to cell, so the guard above kept nearly every
    //  shore on the cover's pixels. Within kSmoothStepM the line is smoothed and its level is the LOWEST round it: a point
    //  made wet does not stand over the lower stretch, a cell made dry is lifted over the lower water only. A real step,
    //  further apart, keeps the cover's line)
    constexpr float kSmoothStepM = 0.21f;
    if (L - Llo > kSmoothStepM) return coverWet;
    *levelM = Llo;
    return wet;
}

float ClipGround::Shore::atSmooth(const DemTiles::View &v, double wx, double wz, double radiusM) const {
    if (!any) return 0.0f;
    const double s = double(1 << v.d);
    auto cell = [&](int x, int y) {
        x = std::clamp(x, 0, v.w - 1), y = std::clamp(y, 0, v.h - 1);
        return m[size_t(y) * v.w + x];
    };
    auto bil = [&](double x, double z) {   // (cell (i, j)'s middle is at ((i + a0 + 0.5) s - w0 / 2) -- see at)
        const double fx = (x + v.w0 * 0.5) / s - 0.5 - double(v.a0), fz = (z + v.h0 * 0.5) / s - 0.5 - double(v.b0);
        const int ix = int(std::floor(fx)), iz = int(std::floor(fz));
        const float tx = float(fx - ix), tz = float(fz - iz);
        const float a = cell(ix, iz) + (cell(ix + 1, iz) - cell(ix, iz)) * tx;
        const float b = cell(ix, iz + 1) + (cell(ix + 1, iz + 1) - cell(ix, iz + 1)) * tx;
        return a + (b - a) * tz;
    };
    if (radiusM <= 0.0) {
        const double r = 1.5 * s;
        return 0.2f * (bil(wx, wz) + bil(wx + r, wz) + bil(wx - r, wz) + bil(wx, wz + r) + bil(wx, wz - r));
    }
    // (the middle, six taps at half the radius and six at all of it, the rings turned 30 degrees apart)
    const double r = std::max(radiusM, 1.5 * s);
    float sum = 2.0f * bil(wx, wz);
    for (int q = 0; q < 6; ++q) {
        const double a = double(q) * 1.0471976, b = a + 0.5235988;
        sum += bil(wx + 0.5 * r * std::cos(a), wz + 0.5 * r * std::sin(a)) + bil(wx + r * std::cos(b), wz + r * std::sin(b));
    }
    return sum / 14.0f;
}

float ClipGround::Shore::levelAt(const DemTiles::View &v, double wx, double wz) const {
    if (!any || level.empty()) return -1.0f;
    const double s = double(1 << v.d);
    const int ix = std::clamp(int(std::lround((wx + v.w0 * 0.5) / s - 0.5)) - v.a0, 0, v.w - 1);
    const int iy = std::clamp(int(std::lround((wz + v.h0 * 0.5) / s - 0.5)) - v.b0, 0, v.h - 1);
    return level[size_t(iy) * v.w + ix];
}

bool ClipGround::loadStands(const std::string &path) {
    FILE *f = std::fopen(path.c_str(), "rb");
    if (!f) return false;
    char magic[8] = {};
    int32_t wh[2] = {};
    float g[3] = {};
    bool good = std::fread(magic, 8, 1, f) == 1 && std::memcmp(magic, "VBEVT1", 6) == 0 && std::fread(wh, 4, 2, f) == 2 &&
                std::fread(g, 4, 3, f) == 3 && wh[0] > 0 && wh[1] > 0;
    if (good) {
        evt_.resize(size_t(wh[0]) * size_t(wh[1]));
        good = std::fread(evt_.data(), 2, evt_.size(), f) == evt_.size();
    }
    std::fclose(f);
    if (!good) { evt_.clear(); return false; }
    evtW_ = wh[0], evtH_ = wh[1], evtX0_ = g[0], evtZ0_ = g[1], evtCell_ = g[2];
    return true;
}

// RED FIR AND HEMLOCK'S SHARE of the stand (TreeStream::speciesAt's own weights for
// that EVT, LF2025 by name), bilinear over the cells so the moss has no cell edge to
// stop on (v1.6, 2026-10-01: "moss on the ground is still showing up as square patches")
float ClipGround::firAt(double x, double z) const {
    if (evt_.empty()) return 0.0f;
    auto share = [&](int i, int j) -> float {
        if (i < 0 || j < 0 || i >= evtW_ || j >= evtH_) return 0.0f;
        switch (evt_[size_t(j) * size_t(evtW_) + size_t(i)]) {
        case 7032: return 0.75f;               // red fir forest
        case 7044: return 0.70f;               // mesic subalpine (mountain hemlock)
        case 7028: return 0.45f;               // mesic mixed conifer
        case 7027: return 0.30f;               // dry-mesic mixed conifer
        case 7033: return 0.25f;               // subalpine woodland
        case 7055: case 7056: return 0.90f;    // the Rockies' spruce-fir
        case 7051: case 7052: return 0.55f;    // the Rockies' mixed conifer
        case 7061: return 0.60f;               // aspen-mixed conifer
        default: return 0.0f;                  // Jeffrey, lodgepole, the open types: needles, not moss
        }
    };
    const double fx = (x - evtX0_) / evtCell_ - 0.5, fz = (z - evtZ0_) / evtCell_ - 0.5;
    const int bx = int(std::floor(fx)), bz = int(std::floor(fz));
    const float tx = float(fx - bx), tz = float(fz - bz);
    return (share(bx, bz) * (1.0f - tx) + share(bx + 1, bz) * tx) * (1.0f - tz) +
           (share(bx, bz + 1) * (1.0f - tx) + share(bx + 1, bz + 1) * tx) * tz;
}

bool ClipGround::loadMoss(const std::string &path) {
    FILE *f = std::fopen(path.c_str(), "rb");
    if (!f) return false;
    char magic[8] = {};
    int32_t wh[2] = {}, t3[3] = {};
    double xz[2] = {};
    float cell = 0.0f;
    bool good = std::fread(magic, 1, 8, f) == 8 && std::memcmp(magic, "VBMOSS1", 7) == 0 && std::fread(wh, 4, 2, f) == 2 &&
              std::fread(xz, 8, 2, f) == 2 && std::fread(&cell, 4, 1, f) == 1 && std::fread(t3, 4, 3, f) == 3 &&
              t3[0] > 0 && t3[1] > 0 && t3[2] > 0 && cell > 0.0f;
    std::vector<uint64_t> offs;
    if (good) {
        offs.resize(size_t(t3[1]) * size_t(t3[2]));
        good = std::fread(offs.data(), 8, offs.size(), f) == offs.size();
    }
    std::vector<std::vector<uint8_t>> tiles(offs.size());
    const size_t tb = size_t(t3[0]) * size_t(t3[0]);
    for (size_t q = 0; good && q < offs.size(); ++q) {
        if (!offs[q]) continue;
        tiles[q].resize(tb);
        good = _fseeki64(f, int64_t(offs[q]), SEEK_SET) == 0 && std::fread(tiles[q].data(), 1, tb, f) == tb;
    }
    std::fclose(f);
    if (!good) return false;
    moss_.swap(tiles);
    mossW_ = wh[0], mossH_ = wh[1], mossX0_ = xz[0], mossZ0_ = xz[1], mossCell_ = cell;
    mossTile_ = t3[0], mossTX_ = t3[1], mossTY_ = t3[2];
    return true;
}

float ClipGround::mossAt(double x, double z) const {
    if (moss_.empty()) return 0.0f;
    auto at = [&](int i, int j) -> float {
        if (i < 0 || j < 0 || i >= mossW_ || j >= mossH_) return 0.0f;
        const std::vector<uint8_t> &t = moss_[size_t(j / mossTile_) * size_t(mossTX_) + size_t(i / mossTile_)];
        return t.empty() ? 0.0f : float(t[size_t(j % mossTile_) * size_t(mossTile_) + size_t(i % mossTile_)]) * (1.0f / 255.0f);
    };
    const double fx = (x - mossX0_) / mossCell_ - 0.5, fz = (z - mossZ0_) / mossCell_ - 0.5;
    const int bx = int(std::floor(fx)), bz = int(std::floor(fz));
    const float tx = float(fx - bx), tz = float(fz - bz);
    return (at(bx, bz) * (1.0f - tx) + at(bx + 1, bz) * tx) * (1.0f - tz) + (at(bx, bz + 1) * (1.0f - tx) + at(bx + 1, bz + 1) * tx) * tz;
}

void ClipGround::buildCrownCover() {
    crownCover_.clear();
    crownW_ = crownH_ = 0;
    if (!canopyCrowns || tiles_.w0 <= 0 || tiles_.h0 <= 0 || std::getenv("V2_NO_ECO_FLOOR")) return;
    const auto t0 = std::chrono::steady_clock::now();
    const int w = int(std::ceil(double(tiles_.w0) / kCrownCellM)) + 2, h = int(std::ceil(double(tiles_.h0) / kCrownCellM)) + 2;
    crownX0_ = -0.5 * double(tiles_.w0) - kCrownCellM, crownZ0_ = -0.5 * double(tiles_.h0) - kCrownCellM;
    // each crown's disc area (quarter square metres, saturating) split over the four cells round its trunk, bilinear
    std::vector<uint16_t> area(size_t(w) * size_t(h), 0);
    auto add = [&](int i, int j, float a) {
        if (i < 0 || j < 0 || i >= w || j >= h) return;
        uint16_t &c = area[size_t(j) * size_t(w) + size_t(i)];
        c = uint16_t(std::min(65535.0f, float(c) + a * 4.0f));
    };
    constexpr double kBlockM = 2048.0;
    std::vector<CanopyCrown> cs;
    size_t n = 0;
    for (double z0 = crownZ0_; z0 < crownZ0_ + h * kCrownCellM; z0 += kBlockM)
        for (double x0 = crownX0_; x0 < crownX0_ + w * kCrownCellM; x0 += kBlockM) {
            canopyCrowns(x0, z0, x0 + kBlockM, z0 + kBlockM, &cs);
            for (const CanopyCrown &c : cs) {
                if (c.h < 2.0f) continue;
                const float r = std::clamp(c.r, 0.8f, 8.0f);
                const float a = 3.14159265f * r * r;
                const double fx = (double(c.x) - crownX0_) / kCrownCellM - 0.5, fz = (double(c.z) - crownZ0_) / kCrownCellM - 0.5;
                const int i = int(std::floor(fx)), j = int(std::floor(fz));
                const float tx = float(fx - i), tz = float(fz - j);
                add(i, j, a * (1.0f - tx) * (1.0f - tz)), add(i + 1, j, a * tx * (1.0f - tz));
                add(i, j + 1, a * (1.0f - tx) * tz), add(i + 1, j + 1, a * tx * tz);
                ++n;
            }
        }
    if (n == 0) return;
    // (a closed canopy: crowns over ~60% of the square -- as TreeStream's far-ground cover)
    const float full = 0.6f * float(kCrownCellM * kCrownCellM) * 4.0f;
    crownCover_.resize(area.size());
    for (size_t q = 0; q < area.size(); ++q) crownCover_[q] = uint8_t(std::min(255.0f, 255.0f * float(area[q]) / full));
    crownW_ = w, crownH_ = h;
    std::printf("  floor    the crowns' cover: %zu crowns over %d x %d cells of %.0f m (%.1f MB) in %.2f s\n", n, w, h, kCrownCellM,
                double(crownCover_.size()) / 1048576.0,
                std::chrono::duration<double>(std::chrono::steady_clock::now() - t0).count());
}

float ClipGround::floorWetAt(const DemTiles::View &v, double x, double z) const {
    constexpr double kRingM = 12.0;
    const float asl = v.heightM(x, z);
    const float ring = 0.25f * float(v.heightM(x + kRingM, z) + v.heightM(x - kRingM, z) + v.heightM(x, z + kRingM) +
                                     v.heightM(x, z - kRingM));
    const float sx = float((v.heightM(x + 1.0, z) - v.heightM(x - 1.0, z)) * 0.5);
    const float sz = float((v.heightM(x, z + 1.0) - v.heightM(x, z - 1.0)) * 0.5);
    const float sl = std::sqrt(sx * sx + sz * sz);
    const float north = sl > 0.05f ? (sz / sl) * std::min(1.0f, sl / 0.3f) : 0.0f;
    return std::clamp(-(asl - ring) / 1.5f, -1.2f, 1.2f) + 0.35f * north + 0.5f * patchNoise(x, z, 9.0, 1901u) +
           0.25f * patchNoise(x, z, 2.5, 1907u);
}

float ClipGround::crownCoverAt(double x, double z) const {
    if (crownCover_.empty()) return 0.0f;
    auto at = [&](int i, int j) -> float {
        if (i < 0 || j < 0 || i >= crownW_ || j >= crownH_) return 0.0f;
        return float(crownCover_[size_t(j) * size_t(crownW_) + size_t(i)]) * (1.0f / 255.0f);
    };
    const double fx = (x - crownX0_) / kCrownCellM - 0.5, fz = (z - crownZ0_) / kCrownCellM - 0.5;
    const int bx = int(std::floor(fx)), bz = int(std::floor(fz));
    const float tx = float(fx - bx), tz = float(fz - bz);
    return (at(bx, bz) * (1.0f - tx) + at(bx + 1, bz) * tx) * (1.0f - tz) + (at(bx, bz + 1) * (1.0f - tx) + at(bx + 1, bz + 1) * tx) * tz;
}

float ClipGround::devAt(double x, double z) const {
    if (evt_.empty() || place().city || place().town) return 0.0f;   // (a CITY's / TOWN's streets and blocks stay its own ground -- place.h city, town)
    auto dev = [&](int i, int j) -> float {
        if (i < 0 || j < 0 || i >= evtW_ || j >= evtH_) return 0.0f;
        return isDevelopedEvt(evt_[size_t(j) * size_t(evtW_) + size_t(i)]) ? 1.0f : 0.0f;
    };
    const double fx = (x - evtX0_) / evtCell_ - 0.5, fz = (z - evtZ0_) / evtCell_ - 0.5;
    const int bx = int(std::floor(fx)), bz = int(std::floor(fz));
    const float tx = float(fx - bx), tz = float(fz - bz);
    return (dev(bx, bz) * (1.0f - tx) + dev(bx + 1, bz) * tx) * (1.0f - tz) +
           (dev(bx, bz + 1) * (1.0f - tx) + dev(bx + 1, bz + 1) * tx) * tz;
}

namespace {
std::atomic<uint64_t> gMossProbe[2];   // V2_MOSS_PROBE: level-0 columns in a fir stand, and moss
}

bool ClipGround::desertAt(double x, double z) const {
    if (evt_.empty()) return false;
    const int i = int(std::floor((x - evtX0_) / evtCell_)), j = int(std::floor((z - evtZ0_) / evtCell_));
    if (i < 0 || j < 0 || i >= evtW_ || j >= evtH_) return false;
    return isDesertEvt(evt_[size_t(j) * size_t(evtW_) + size_t(i)], x);
}

uint32_t ClipGround::texelAt(int k, int64_t ci, int64_t cj, const DemTiles::View &v, const RockTiles::View *r,
                             const Shore *sh, bool edits) const {
    const double s = double(cellM(k));
    const double wx = (double(ci) + 0.5) * s, wz = (double(cj) + 0.5) * s;
    const float asl = v.heightM(wx, wz);
    // A LIDAR ROCK stands the column that much taller (the walk's topVox adds the same) -- not on built land, where
    // the "rocks" are buildings (builtAt)
    const bool builtHere = !evt_.empty() && builtAt(wx, wz);
    int rock = 0;
    if (r && !builtHere) {   // (none on a road's shoulder: its barriers and cut faces -- roadRockKeep)
        const float rm = r->raiseM(wx, wz);
        if (rm > 0.0f) rock = int(std::lround(rm * roadRockKeep(wx, wz) / kCell0));
    }
    long top = std::lround(asl / kCell0);
    double fx = wx, fz = wz;
    if (k == 0) {
        fx = (double(ci) + 0.5 + warpOf(int(ci), int(cj), 0)) * kCell0;
        fz = (double(cj) + 0.5 + warpOf(int(ci), int(cj), 1)) * kCell0;
    } else if (beachSmoothOn()) {
        // ...AND THE RINGS FURTHER OUT TOO (user 2026-11-30, water.bat from afar: "notice the distance dirt patches ... it
        // must be the terrain LODs.. smooth this out"): a coarser column read the 1 m cover at its own middle, so dirt,
        // stone and sand stood in the cover's metre squares round every shore out there -- and changed shape as the ring
        // came in. It reads it through the same warp as the 10 cm column under its middle (so its edges are the near
        // ground's), the warp's reach grown with the DEM's own sample past the 1 m one
        const int64_t c0i = int64_t(std::floor(wx / kCell0)), c0j = int64_t(std::floor(wz / kCell0));
        const double grow = double(1 << v.d);
        fx = wx + warpOf(int(c0i), int(c0j), 0) * kCell0 * grow;
        fz = wz + warpOf(int(c0i), int(c0j), 1) * kCell0 * grow;
    }
    uint8_t cv = v.cover(fx, fz);
    // THE NEW WATER'S SMOOTH WATERLINE (smoothShoreAt -- nearColumn decides the same): wet or dry off the cover's water
    // smoothed into a curve; a point made wet is water (its level edgeL), a water cell made dry is sand standing over it
    float edgeL = -1.0f;
    bool madeWet = false, madeDry = false;
    if (sh && sh->any && !builtHere && beachSmoothOn()) {
        const bool cw = isWater(cv) && !sh->dryAt(v, fx, fz);
        float L = -1.0f;
        const bool w = smoothShoreAt(*sh, v, wx, wz, cw, &L);
        if (w != cw) {
            edgeL = L;
            if (w) madeWet = true, cv = uint8_t((5u << 4) | (cv & 0x0Fu));
            else madeDry = true, cv = uint8_t((9u << 4) | (cv & 0x0Fu));
        }
    }
    // (NO STONE ON THE SAND -- user 2026-11-12: "get the stone off the sandy beaches": a beach cell (class 9) takes no lidar
    //  rock raise; tools/beaches.py takes the loose boulders off it too)
    if ((cv >> 4) == 9) rock = 0;
    // (the new water's smooth sand -- smoothBeachM; nearColumn walks the same)
    if ((cv >> 4) == 9 && beachSmoothOn()) top = std::lround(smoothBeachM([&v](double px, double pz) { return v.heightM(px, pz); }, wx, wz) / kCell0);
    if (madeDry) top = std::max(top, std::lround(edgeL / kCell0) + 1);   // (sand made of a water cell: just over the water)
    if ((cv >> 4) == 9 && beachSmoothOn() && sh) {   // (...and down to the water's edge -- beachRampM; nearColumn the same)
        float rm = 0.0f;
        if (beachRampM(*sh, v, wx, wz, float(top) * kCell0, &rm)) top = std::lround(rm / kCell0);
    } else if ((!isWater(cv) || (bankConeOn() && sh && sh->any && sh->dryAt(v, fx, fz))) && beachSmoothOn() && sh && !builtHere) {
        // (a low bank of anything else: kBankRampM -- and with the curve, a PUDDLE too, a water cell too small to hold water:
        //  drawn as ground, it was left at its lidar with its rock on it while the land round it came down -- a pillar of
        //  sand a metre over the cut, user 2026-11-30: "notice this out of place wall". nearColumn's branch takes it already)
        float rm = 0.0f;
        if (beachRampM(*sh, v, wx, wz, float(top) * kCell0, &rm, kBankRampM, kBankRampRiseM) && (rm < float(top) * kCell0 || bankConeOn()))
            top = std::min(top, std::lround(rm / kCell0)), rock = 0;   // (the curve on: no rock standing on it either)
    }
    // A LAKE: the DEM's flat is the surface; the bed lies a shore-distance depth under it
    uint32_t water = 0, dryBed = 0;
    // too small to hold water -- or a pool on built land (builtWaterGone): ground
    const bool puddle = sh && sh->any && isWater(cv) && (sh->dryAt(v, fx, fz) || (builtHere && builtWaterGone(wx, wz, asl)));
    if (sh && sh->any && isWater(cv) && !puddle) {
        // (water.bat: the bed at the column's own middle, not the warp's jittered point -- nearColumn reads the same)
        const bool sm = beachSmoothOn();
        const uint32_t d = uint32_t(std::clamp(std::lround(waterDepthHere(*sh, v, sm ? wx : fx, sm ? wz : fz) / kCell0), 1L, long(kMaxWaterVox)));
        if (showWater) water = d;
        else dryBed = d;   // the WORLD box's water off: the lake's bed, dry (a Sand column -- its class is water)
        rock = 0;
        // ...AT ITS LEVEL (see Shore::level and shoreOf): flush with the bank, even where the DEM
        // under the water dips below it (the creek's own bed -- under that the shore rule digs on)
        const float L = madeWet ? edgeL : sh->levelAt(v, fx, fz);   // (made wet: the level of the water beside it)
        if (L >= 0.0f) top = std::lround(L / kCell0);
    }
    top += long(rock) - long(water) - long(dryBed);
    // THE PEAKS' SNOW (peakSnowM): the column stands that much taller -- before the dig, so a dig goes into it
    uint32_t snowVox = 0;
    const long bareTop = top;
    // ...NOT IN THE DESERT (user 2026-10-25, a desert mountain white on top: "get the snow off of mountains in the
    // desert"): Organ Pipe's ranges stand over Tahoe's snow line where the east's ground rose to them; the desert's
    // squares (desertAt) hold none -- drawn, walked on (nearColumn) and asked (peakSnowAt) alike
    // (...nor on a beach -- the island's Antarctica keeps its sand, user 2026-10-31: "make the other biomes match")
    if (water == 0 && dryBed == 0 && !desertAt(wx, wz) && (cv >> 4) != 9) {
        const float sm = peakSnowM([&](double x, double z) { return v.heightM(x, z); }, wx, wz, asl, tiles_.datum);
        snowVox = uint32_t(std::lround(sm / kCell0));
        top += long(snowVox);
    }
    // WHAT WAS DUG (level 0 only: a dig is a few columns, which the coarser levels do not resolve)
    int32_t editMark = 0;   // kEditTilled and the seed over it (ClipGround::till / plant)
    bool dug = false;       // DUG below its own ground (not turned): bit 28, the shader's subsoil (texelDug)
    if (k == 0 && edits && buildEdits_ && water == 0) {
        const auto it = buildEdits_->find(editKey(ci, cj));
        if (it != buildEdits_->end()) {
            // (...MORE THAN TWO VOXELS DOWN -- user 2026-11-19: "when the bullet hits the dirt, the dirt changes colors": a
            //  round's crater is a scrape of a voxel or two, and every column it touched turned the subsoil's dark brown;
            //  the top 20 cm keep the surface's own colour, a shovel's hole shows the subsoil below that)
            constexpr long kTopsoilVox = 2;
            dug = long(editTop(it->second)) < top - kTopsoilVox && !(it->second & kEditTilled);
            top = std::min(top, long(editTop(it->second)));
            editMark = it->second & ~kEditTop;
        }
    } else if (k > 0 && edits && buildEdits_ && water == 0 && caveDugRect_[2] > caveDugRect_[0]) {
        // (a cave's mouth at a coarse level: the column under the cell's middle -- carveColumns)
        const int64_t fi = int64_t(std::floor(wx / kCell0)), fj = int64_t(std::floor(wz / kCell0));
        if (fi >= caveDugRect_[0] && fi < caveDugRect_[2] && fj >= caveDugRect_[1] && fj < caveDugRect_[3]) {
            const auto it = buildEdits_->find(editKey(fi, fj));
            if (it != buildEdits_->end() && long(editTop(it->second)) < top) dug = true, top = long(editTop(it->second));
        }
    }
    const uint32_t H = uint32_t(std::clamp(top, 0L, 65535L));
    uint32_t fam = Soil;
    // the cover's class (geobake): 1 conifer forest, 2 green meadow, 3 rock, 4 snow,
    // 5 water, 6 BARE ground, 7 DRY meadow, 8 an ASPEN stand's floor (NAIP's NDVI and
    // LANDFIRE, 2026-10-10)
    uint32_t cls = cv >> 4;
    // THE BUILT LAND IS THE WOOD'S FLOOR (devAt): read at a point wandered ~10 m on a noise, its share cut against a
    // 6 m noise and (at 10 cm) each column's own hash, so its edge frays into the wild ground round it instead of
    // tracing LANDFIRE's 30 m squares. Not under water.
    bool onBuilt = false;
    if (!evt_.empty() && cls != 12 && (puddle || (cls != 5 && !(sh && sh->any && isWater(cv))))) {   // (a paved road stays one)
        const double dx = wx + 10.0 * patchNoise(wx, wz, 40.0, 1601u), dz = wz + 10.0 * patchNoise(wx, wz, 40.0, 1607u);
        const float dv = devAt(dx, dz);
        if (dv > 0.0f) {
            const float cut = 0.5f + 0.35f * patchNoise(fx, fz, 6.0, 1613u) +
                              (k == 0 ? 0.15f * (float(hashVoxel(int(ci), int(cj), 1619) & 1023u) / 1023.0f - 0.5f) : 0.0f);
            if (dv > cut) onBuilt = true, cls = 1;
        }
    }
    switch (cls) {
    case 1: fam = Litter; break;   // forest: the needle duff
    case 2: case 7: case 8: fam = Grass; break;   // meadow, dry meadow, the grass and forbs under aspens
    case 3: case 4: fam = Rock; break;
    case 5: fam = Sand; break;     // water: a dry bed (no water here yet)
    case 9: fam = Sand; break;     // a BEACH (tools/tahoe_ocean.py, user 2026-10-24: "add beaches to the east side")
    // THE DESERT'S FLOOR (tools/tahoe_desert_east.py, user 2026-10-24: "no gRASS" / "remove the grass in the desert in
    // the east"): sand and bare earth by ~12 m patches -- no blade, no moss, no litter. A class of the GROUND's own, a
    // metre a cell, so the desert's ragged edge against the forest (user 2026-10-25: "make the transition much more
    // smoother") is the grass's edge too -- it was the 30 m species grid's (desertAt), squares in a clumpy edge.
    // ...SAND WHERE ORGAN PIPE'S PHOTOGRAPH IS PALE, EARTH WHERE IT IS DARK (user 2026-10-25, v1.5's desert as the
    // picture: pale sand flats, brown hills): its colour index (TraceGround.slang's kDesertPhoto) -- 3, 5 and 7 are its
    // darker browns and olives, 2 the middle, split by a ~12 m patch
    // ...AND THE OASIS'S FLOOR (tools/tahoe_oasis.py, user 2026-10-25: "in the oasis dont change the terrain color. keep it
    // the desert terrain. just add grass on top"): class 11 -- the desert's own sand and earth, as 10, with a sward of
    // blades standing on it (the strands, below)
    case 10: case 11: {
        const uint32_t pi = uint32_t(cv & 7u);
        const bool darkPhoto = pi == 3u || pi == 5u || pi == 7u ||
                               (pi == 2u && patchNoise(fx, fz, 12.0, 1451u) + 0.4f * patchNoise(fx, fz, 3.0, 1453u) < 0.0f);
        // ...THE TWO SWAPPED (user 2026-10-25: "reverse the sand color and the gravel color. make the sand the more
        // dominant color in the desert"): the photograph's browns (TraceGround's Soil block) on its pale ~70%, the pale
        // pavement on the darker ~30%
        fam = darkPhoto ? Sand : Soil;
        // ...THE OASIS'S SWARD FROM AFAR (user 2026-10-25: "at a distance the grass seeems to be uncolored in the oasis"):
        // the blades stand on level 0 alone, so past it a class-11 column showed its bare desert floor; a coarser level
        // draws it as the grass it is covered in, as a meadow's far columns are
        if (cls == 11 && k > 0) fam = Grass;
        break;
    }
    // A PAVED ROAD (tools/osm_roads.py, 2026-11-12: "use actual roads ... darker grey concrete"): class 12 -- plain and
    // level, no clump, stone, moss, tuft or blade (class 6's rough bare earth stood lumps on the asphalt); its colour
    // and lines are TraceGround.slang's roadPaint
    case 12: fam = Soil; break;
    // THE HOT GROUND (tools/thermal_paint.py, user 2026-11-17, Yellowstone: "will there be orange colors in the terrain?"
    // -> "implement 1 and 2"): class 13 -- a geyser basin's bare ground inside the USGS / NPS thermal-area map -- is the
    // sand family with its kind in bits 22..23 (the cover's low two bits: 1 sinter, 2 orange mats, 3 brown mats),
    // TraceGround.slang's colours. Smooth (no ripple, no stone), no grass, moss or talus on it
    case 13: fam = Sand; break;
    default: fam = Soil; break;    // bare: dirt, trails, the road
    }
    // A DRAINED LAKE'S BED (the WORLD box's water off) is the slopes' own decomposed granite, not the
    // pale beach sand a lake's family is -- that read as a white salt flat (2026-10-11)
    if (dryBed || puddle) fam = Soil;
    // THE GROUND'S OWN VARIETY (the Kebler prototype, 2026-10-10, user: "the dirt is
    // very stale. can you improve the terrain?"): within a class, in WORLD-metre
    // patches every level agrees on -- the dirt between a dry meadow's tufts, a
    // sunny opening's grass in the duff, a few tufts on bare ground
    if (water == 0 && fam != Rock && fam != Sand && cls != 12) {
        // SCATTERED EDGES, NOT SMOOTH CURVES (user 2026-10-10: "can we make the edges of the
        // terrain scattered instead of smooth edges? this was done earlier"): at 10 cm the
        // patches are read at the column's WARPED point (fx, fz -- the cover's own patch-edge
        // warp) and each column's cut moves by its own hash, so a border frays into single
        // voxels of grass in the dirt and dirt in the grass across ~0.5 m. Coarser levels keep
        // the smooth patch (a voxel there is wider than the fray).
        const float p3 = patchNoise(fx, fz, 3.0, 601u) + 0.5f * patchNoise(fx, fz, 1.1, 607u);
        const float p12 = patchNoise(fx, fz, 12.0, 613u);
        // HALF AND HALF (user 2026-10-10: "make the dirt to grass ratio 50%/50"): both
        // noises are symmetric about 0, so a cut at 0 parts a dry meadow's dirt from its
        // tufts, and a forest floor's duff from its grass openings, one to one.
        // ...AS A BAND, NOT A LINE (user, same day: "scatter the grass terrain/strands into
        // the dirt more. make it look more natural"): at 10 cm a column is grass with the
        // chance smoothstep(-0.25, 0.25) of how far into the grass side it lies, drawn
        // against its own hash -- tufts thin out into the dirt over a metre or two and specks
        // of dirt reach into the grass; still half and half (the ramp is symmetric). Coarser
        // levels keep the plain cut.
        const float u = float(hashVoxel(int(ci), int(cj), 919) & 1023u) * (1.0f / 1023.0f);
        auto grassSide = [&](float v) {
            if (k != 0) return v > 0.0f;
            const float s = std::clamp((v + 0.25f) / 0.5f, 0.0f, 1.0f);
            return u < s * s * (3.0f - 2.0f * s);
        };
        if (cls == 7 && !grassSide(p3)) fam = Soil;
        // ...BUT A LUSH FLOOR HAS NO DIRT (tools/ground_layers.py, user 2026-11-14: "the bare patches of grass and dirt
        // dont look great"): the cover byte's bit 3 (free: the photo index is bits 0..2) -- the lidar's understory, the
        // fuel model's timber litter, RAP's bare percent and Sentinel-2's peak green all say the floor is duff, needles
        // and herbs here, not bare earth, so its dirt specks are litter
        const bool lushFloor = (cv & 8u) != 0u;
        if (cls == 1) {
            if (grassSide(p12 + 0.6f * p3)) fam = Grass;
            else if (p3 < -0.40f && !lushFloor) fam = Soil;
        }
        if (cls == 6 && p3 > 0.28f && p12 > 0.12f) fam = Grass;
        if (cls == 8 && p3 < -0.45f) fam = Litter;   // the aspens' own fallen leaves
    }
    // MOSS UNDER THE FIRS (user 2026-10-10: "can you also create areas of moss like seen
    // in v1.6 in the pine forest" -- "the moss grass"): v1.6's floor moss, by its rules
    // (voxelworld.h at 32473a32, "THE MOSS IS THE ROCKS' MOSS"). In the shaded woods --
    // red fir and hemlock, LANDFIRE's stand, not the open Jeffrey and lodgepole -- the
    // floor goes to moss in patches a few metres across, the outline wandering on a warped
    // noise, never solid: ~40 cm clumps and single-voxel holes. Each voxel is one of the
    // wood's grass greens at random (TraceGround.slang: family 5 wears the grass ramp with
    // no blades -- no grass grows on moss). Coarser levels keep the patches' middles.
    // ...ON THE STAND'S WHOLE FLOOR, not only under the crowns: the photograph calls a
    // pixel forest (class 1) where it sees CANOPY, so the floor between the firs -- what
    // the eye sees -- is classed meadow, dry or bare, and the first cut grew moss only
    // under the crowns (2026-10-10 shot: none to be seen). The open floor of a fir stand
    // takes it too, a little thinner the more open it is.
    const float mossCls = cls == 1 ? 1.0f : (cls == 2 || cls == 8) ? 0.85f : cls == 7 ? 0.7f : cls == 6 ? 0.5f : 0.0f;
    static const bool kNoMoss = std::getenv("V2_NO_MOSS") != nullptr;   // the A/B
    // ...OR WHERE THE LIDAR SAW IT (moss_, tools/moss_scan.py): the scan's own outline -- its 2 m cells broken up only
    // at the edge and into the same clumps and single-voxel holes, never moved or patterned (no stand, no noise patch)
    if (water == 0 && fam != Rock && fam != Sand && cls != 12 && !moss_.empty() && !kNoMoss) {
        const float scan = mossAt(wx + 0.8 * patchNoise(wx, wz, 3.0, 811u), wz + 0.8 * patchNoise(wx, wz, 3.0, 821u));
        if (k == 0) gMossProbe[0].fetch_add(scan > 0.0f ? 1u : 0u, std::memory_order_relaxed);
        const float inside = std::clamp((scan + 0.15f * patchNoise(fx, fz, 1.4, 853u) - 0.45f) / 0.12f, 0.0f, 1.0f);
        if (k == 0) {
            const float clump = 0.5f + patchNoise(fx, fz, 0.4, 857u);
            const float fine = float(hashVoxel(int(ci), int(cj), 863) & 1023u) * (1.0f / 1023.0f);
            if (inside > 0.0f && clump < 0.45f + 0.35f * inside && fine < 0.82f * inside + 0.05f) {
                fam = Moss;
                gMossProbe[1].fetch_add(1u, std::memory_order_relaxed);
            }
        } else if (inside > 0.6f) {
            fam = Moss;
        }
    } else if (water == 0 && mossCls > 0.0f && fam != Rock && !evt_.empty() && !kNoMoss) {
        const double jx = wx + 7.0 * patchNoise(wx, wz, 22.0, 811u), jz = wz + 7.0 * patchNoise(wx, wz, 22.0, 821u);
        const float fir = firAt(jx, jz);
        const float mossW = mossCls * (fir > 0.35f ? [](float t) { return t * t * (3.0f - 2.0f * t); }(std::min(1.0f, (fir - 0.35f) / 0.3f)) : 0.0f);
        if (k == 0) gMossProbe[0].fetch_add(mossW > 0.0f ? 1u : 0u, std::memory_order_relaxed);
        if (mossW > 0.0f) {
            const double px = fx + 5.0 * patchNoise(fx, fz, 14.0, 831u), pz = fz + 5.0 * patchNoise(fx, fz, 14.0, 839u);
            const float patch = 0.5f + 0.6f * patchNoise(px, pz, 4.5, 843u) + 0.4f * patchNoise(px, pz, 1.4, 853u);
            const float line = 0.49f + 0.6f * (1.0f - mossW);   // past 1 at mossW 0: none
            const float inside = std::clamp((patch - line) / 0.12f, 0.0f, 1.0f);
            if (k == 0) {
                const float clump = 0.5f + patchNoise(fx, fz, 0.4, 857u);
                const float fine = float(hashVoxel(int(ci), int(cj), 863) & 1023u) * (1.0f / 1023.0f);
                if (inside > 0.0f && clump < 0.45f + 0.35f * inside && fine < 0.82f * inside + 0.05f) {
                    fam = Moss;
                    gMossProbe[1].fetch_add(1u, std::memory_order_relaxed);
                }
            } else if (inside > 0.6f) {
                fam = Moss;
            }
        }
    }
    // the slope over the DEM level's own sample (1 m near the eye, coarser out)
    const double sp = double(1 << v.d);
    const float sx = float((v.heightM(wx + sp, wz) - v.heightM(wx - sp, wz)) / (2.0 * sp));
    const float sz = float((v.heightM(wx, wz + sp) - v.heightM(wx, wz - sp)) / (2.0 * sp));
    // TOO STEEP TO HOLD SOIL: rock past 40 degrees -- but where the photograph's
    // infrared says it is growing (a meadow, the woods' floor) only past 50: a 45
    // degree meadow is still grass, and was drawn as cream "rock" (2026-10-10)
    const bool leafy = cls == 1 || cls == 2 || cls == 7 || cls == 8;
    const float steep = leafy ? 1.19f : 0.84f;
    if (sx * sx + sz * sz > steep * steep && cls != 12 && !(cls == 9 && bankConeOn())) fam = Rock;   // (a paved road stays the road on a grade; water.bat's beaches stay sand -- user 2026-11-30: "theres a odd rock texture in the sand")
    if (rock > 0) fam = Rock;   // a boulder: granite, no grass on it

    // THE FLOOR BY ITS PLACE IN THE LAND (user 2026-11-17: "we need better terrain then just simply green and brown
    // patches" -> the ecological floor, "yes. continue everything"): a real floor follows the water and the sun. A WETNESS
    // from the ground itself -- how far the column lies under the ground 12 m round it (a hollow, a swale, a draw: water
    // gathers there) or over it (a rise, a crest: it drains), the slope's facing (a north face keeps its damp, a south one
    // bakes; +z is south), and a ~9 m and ~2.5 m wander so no edge is ruled -- picks the floor's KIND:
    //   * the woods' litter: damp dark HUMUS in the hollows, the fresh rusty NEEDLE MAT in patches, plain duff, CONES AND
    //     TWIGS on the dry rises -- and the forest's old "dirt specks" are that debris now, not bare earth;
    //   * bare earth: dark MOIST earth in a hollow, pale GRITTY soil and gravel on a rise, SCREE (screeStone) on a slope too
    //     steep to hold soil but not yet a cliff;
    //   * grass: a lush or blue-green SEDGE green in the wet, the OLIVE of cured grass on the dry (its green, below); a dry
    //     meadow's floor between its tufts is that cured grass (thatch, no blade) -- bare earth only on its driest crests.
    // Bits 22..23 of a bladeless litter or soil column (TraceGround.slang's floor kinds). Every level reads the same.
    // V2_NO_ECO_FLOOR=1: the floor as it was (the A/B)
    uint32_t floorVar = 0;
    int grassWet = 0;      // -1 a dry rise, 0 between, 1 damp, 2 a wet hollow
    bool thatch = false;   // cured grass on a dry meadow's floor: no blade
    static const bool kNoEco = std::getenv("V2_NO_ECO_FLOOR") != nullptr;
    if (!kNoEco && water == 0 && dryBed == 0 && !puddle && !onBuilt && cls != 9 && cls != 10 && cls != 11 && cls != 12 &&
        (fam == Litter || fam == Soil || fam == Grass)) {
        constexpr double kRingM = 12.0;
        const float ring = 0.25f * float(v.heightM(wx + kRingM, wz) + v.heightM(wx - kRingM, wz) +
                                         v.heightM(wx, wz + kRingM) + v.heightM(wx, wz - kRingM));
        const float tpi = asl - ring;   // + a rise, - a hollow
        const float sl = std::sqrt(sx * sx + sz * sz);
        const float north = sl > 0.05f ? (sz / sl) * std::min(1.0f, sl / 0.3f) : 0.0f;
        const float wet = std::clamp(-tpi / 1.5f, -1.2f, 1.2f) + 0.35f * north +
                          0.5f * patchNoise(fx, fz, 9.0, 1901u) + 0.25f * patchNoise(fx, fz, 2.5, 1907u);
        if (fam == Soil && cls == 1 && wet > -0.45f) fam = Litter, floorVar = 3u;
        // ...LITTER WHERE THE CROWNS ARE, MEADOW WHERE THEY ARE NOT (the first renders, same day: the photograph's "forest"
        // class takes in whole treeless slopes -- a duff floor there was brown blotches on a meadow -- while under a real
        // wood half the floor was the meadow's bright green): with the lidar crowns' cover (buildCrownCover), read at a
        // point wandered ~3 m and cut against a 3 m noise and each 10 cm column's own hash, so the edge is ragged. Under
        // the crowns: the woods' litter, whatever the class says (an aspen stand's floor keeps its grass and forbs); the
        // drip line's ring the fresh needle mat. In the open, the "forest" class is a meadow: grass, half of it cured thatch,
        // gritty earth only on the driest crests. (No cover -- no trees, or a map in sections: the class decides.)
        if (!crownCover_.empty() && (cls == 1 || cls == 2 || cls == 6 || cls == 7) && fam != Moss) {
            const double cx = wx + 3.0 * patchNoise(wx, wz, 10.0, 1941u), cz = wz + 3.0 * patchNoise(wx, wz, 10.0, 1943u);
            const float fray = k == 0 ? 0.2f * (float(hashVoxel(int(ci), int(cj), 1921) & 1023u) / 1023.0f - 0.5f) : 0.0f;
            const float cov = crownCoverAt(cx, cz) + 0.25f * patchNoise(fx, fz, 3.0, 1947u) + fray;
            if (cov > 0.42f) {
                if (fam == Grass || fam == Soil) fam = Litter, floorVar = 0u;
                if (cov < 0.62f) floorVar = 1u;   // (the drip line)
            } else if (cls == 1 && cov < 0.3f) {
                const float p3 = patchNoise(fx, fz, 3.0, 601u) + 0.5f * patchNoise(fx, fz, 1.1, 607u);
                fam = wet < -0.8f ? Soil : Grass;
                floorVar = 0u;
                thatch = fam == Grass && p3 + fray < -0.05f;
            }
        }
        else if (fam == Soil && cls == 7 && wet > -0.5f) fam = Grass, thatch = true;
        if (fam == Litter && floorVar == 0u) {
            if (wet > 0.55f) floorVar = 2u;
            else if (wet < -0.45f) floorVar = 3u;
            else if (patchNoise(fx, fz, 16.0, 1913u) + 0.5f * patchNoise(fx, fz, 5.0, 1917u) > 0.16f) floorVar = 1u;
        } else if (fam == Soil) {
            if (sl > 0.6f) floorVar = 3u;   // (under the rock cut: past it the column is Rock already)
            else if (wet > 0.5f) floorVar = 1u;
            else if (wet < -0.35f) floorVar = 2u;
        } else if (fam == Grass) {
            grassWet = wet > 0.8f ? 2 : wet > 0.35f ? 1 : wet < -0.4f ? -1 : 0;
        }
    }

    // THE MOUNTAIN'S BARE GROUND IS TALUS, NOT SHEET ROCK (user 2026-11-17, a North Cascades slope of pale grey: "Im still
    // not happy with the look of the bare patches"): a fifth of Diablo's land is drawn as rock, and over half of that is not
    // a cliff -- the photograph's "rock" class on slopes under 40 degrees (talus fields, fell-fields) and the steep cut's
    // 40..50 degree slopes -- yet it wore one smooth pale stone, and on a pale even colour the 10 cm steps of a slope read
    // as dune ripples. Under 50 degrees it is TALUS now: broken stones ~0.7 m across (screeStone, cell 7), each its own
    // shade with dark cracks between and a voxel to three proud near the eye (TraceGround.slang's floor kind 1 on rock);
    // and where the water gathers (a gully, a hollow, a north face's damp) alpine grass and heather grow through it. A
    // true cliff (past 50 degrees) and a lidar boulder keep their own rock. Every map one rule; V2_NO_ECO_FLOOR=1: as was
    // ...AND EVERY ROCK IS TALUS NOW, THE CLIFFS AND THE OUTCROPS TOO (user 2026-11-18, two shots side by side: "IT SEEMS
    // YOUR USING 2 different rocky sets for the terrain?" -- the talus's broken stones, "this is what we want everywhere",
    // and the cliffs' fluted ribs, "not this"): no slope limit (was under 50 degrees) and the lidar's outcrops wear it as
    // well (was `rock <= 0`), so the cliff relief below never runs on rock (V2_NO_ECO_FLOOR=1 brings it back with the
    // rest). The grass and heather through it stay the gentler bare ground's only
    bool talus = false;
    if (!kNoEco && fam == Rock && water == 0 && dryBed == 0 && !puddle && snowVox == 0 && cls != 4 && cls != 9 &&
        cls != 10 && cls != 11 && cls != 12) {
        const float sl = std::sqrt(sx * sx + sz * sz);
        {
            const float wet = floorWetAt(v, wx, wz);
            const float fray = k == 0 ? 0.3f * (float(hashVoxel(int(ci), int(cj), 1963) & 1023u) / 1023.0f - 0.5f) : 0.0f;
            const float veg = wet + 0.45f * patchNoise(fx, fz, 6.0, 1961u) + 0.2f * patchNoise(fx, fz, 1.5, 1967u) + fray;
            // ...A MIXTURE, NOT A SHEET (user, the same day, a forested slope with grey rock all through it: "it looks good
            // when stone is in the mixture"): grass and heather through ~40% of it in ragged patches, the wetter the more
            if (veg > 0.25f && sl < 1.0f && rock <= 0) fam = Grass, grassWet = wet > 0.6f ? 2 : 1;
            else talus = true;
        }
    }
    // ...AND THE OPEN BARE GROUND IS STONE AND GRASS, NOT PALE GRIT (the first render of the talus, the same evening: a
    // meadow's "bare" patches -- the photograph's class 6 -- still read as pale grey-white blots): bare earth in the open
    // (not under the crowns, not a road) is grass where the water gathers and talus where it is dry, by ragged ~4 m
    // patches, a little earth left between
    if (!kNoEco && fam == Soil && cls == 6 && rock <= 0 && water == 0 && dryBed == 0 && !puddle && snowVox == 0 &&
        (crownCover_.empty() || crownCoverAt(wx, wz) < 0.3f)) {
        const float wet = floorWetAt(v, wx, wz);
        const float fray = k == 0 ? 0.3f * (float(hashVoxel(int(ci), int(cj), 1989) & 1023u) / 1023.0f - 0.5f) : 0.0f;
        const float pn = patchNoise(fx, fz, 4.0, 1983u) + 0.5f * patchNoise(fx, fz, 1.3, 1987u) + fray;
        if (pn + 0.4f * wet > 0.05f) fam = Grass, grassWet = wet > 0.6f ? 2 : 1, floorVar = 0u;
        else if (pn > -0.35f) fam = Rock, talus = true, floorVar = 0u;
    }
    // ...AND STONE THROUGH THE OPEN SLOPES' GRASS (the same ask, the other way round): a bare meadow on a mountainside was
    // one green sheet beside the grey -- now talus breaks through it in patches, more the steeper it gets (none on the
    // level, about a third by 45 degrees), fewest in the wet. Not under the crowns' cover, not a road or the desert
    // (the rock or bare ground near: 8 cover reads 15 m out and 4 at 30 m -- the flat floor's stone below asks it too)
    const auto rockyNear = [&]() {
        constexpr double kD1 = 15.0, kD2 = 30.0, kDiag = 0.7071;
        const double off[12][2] = {{kD1, 0}, {-kD1, 0}, {0, kD1}, {0, -kD1}, {kD1 * kDiag, kD1 * kDiag}, {-kD1 * kDiag, kD1 * kDiag},
                                   {kD1 * kDiag, -kD1 * kDiag}, {-kD1 * kDiag, -kD1 * kDiag}, {kD2, 0}, {-kD2, 0}, {0, kD2}, {0, -kD2}};
        // (ROCKY GROUND, NOT A SPECK OF IT -- user 2026-11-20, a speckled wood by the Skagit: "im not seeing stone scattered
        //  at all here": the photo's single bare cells dot every wood, and ONE of them among the twelve reads switched the
        //  stone off for 30 m round it -- so nearly everywhere. Now three of the twelve: a real rocky patch near, as meant)
        int rocky = 0;
        for (const auto &o : off) {
            const uint32_t c = uint32_t(v.cover(wx + o[0], wz + o[1])) >> 4;
            if ((c == 3u || c == 6u) && ++rocky >= 3) return true;
        }
        return false;
    };
    // ...NEVER ON STONE ALREADY THERE (user 2026-11-20, a sparse-treed slope above Diablo Lake: "you added stone everywhere?
    // even where there was already stone?" -- yes: this rule's grass was the rocky ground's (class 3 rock, 6 bare, whose
    // grass and heather are part of their stone mix) as well as the open slopes', so it laid stone on stone; the 11-19
    // fix had limited only the flat floor's rule below): now only the meadows (2, 7) and the thin-crowned forest (1),
    // and none within ~30 m of rock or bare ground (rockyNear) -- as the flat floor's
    if (!kNoEco && fam == Grass && !thatch && rock <= 0 && water == 0 && dryBed == 0 && !puddle && snowVox == 0 &&
        (cls == 2 || cls == 7 || (cls == 1 && crownCoverAt(wx, wz) < 0.2f && !crownCover_.empty()))) {
        const float sl = std::sqrt(sx * sx + sz * sz);
        if (sl > 0.45f) {
            const float fray = k == 0 ? 0.3f * (float(hashVoxel(int(ci), int(cj), 1971) & 1023u) / 1023.0f - 0.5f) : 0.0f;
            // (IN A MEADOW, SCREE IN CLUMPS -- user 2026-11-20, an open meadow freckled with pale flecks: "gather the
            //  scattered flecks into a few scree patches": the 18 m noise and a higher cut -- fewer, bigger patches)
            const bool clump = cls == 2 || cls == 7;
            const float st = clump ? patchNoise(fx, fz, 18.0, 2011u) + 0.3f * patchNoise(fx, fz, 5.0, 2017u) + 0.4f * fray - 0.15f * float(grassWet) + 0.08f
                                   : patchNoise(fx, fz, 5.0, 1973u) + 0.5f * patchNoise(fx, fz, 1.6, 1979u) + fray - 0.15f * float(grassWet);
            if (st > 0.42f - 0.35f * std::min(1.0f, (sl - 0.45f) / 0.55f) && !rockyNear()) fam = Rock, talus = true;
        }
    }
    // ...AND STONE THROUGH THE FLAT FLOOR TOO (user 2026-11-19, a North Cascades wood from the air -- brown duff and green
    // grass between the trunks, nothing else: "can you increase the amount of stone in the terrain ... dont worry about the
    // mountains and cliffs ... places where its just dirt and grass... mix in some more stone"): the woods' litter, bare
    // earth and grass, on ANY slope, wear the same round talus stones in ragged ~7 m patches with ~2 m edges -- about a
    // fifth of the floor (kFloorStone: the patch noise's cut), fewer where the water gathers (wet: a hollow keeps its
    // soil). Not a road, the built land, a beach, the desert, water or snow. Every map one rule; V2_NO_ECO_FLOOR=1 as was
    // ...ONLY WHERE THERE WAS NO STONE (user, the same day: "now it seems that where there were areas that already had
    // stone... you added more stone to those areas... which is wrong... I only wanted stone added to areas that had no
    // stone,,, areas where there were just grass and dirt"): the rule took every grass and dirt column, and the rocky
    // ground is a MIXTURE -- the rock class's grass and heather, the bare ground's grass, the open slopes' grass between
    // their stones -- so it turned that grass to stone too. Now only the forest, the meadows and the aspens' floor (class
    // 1, 2, 7, 8 -- never 3 rock or 6 bare), under kStoneSlope (the steeper open slopes have their own stones), and with
    // no rock or bare ground within ~30 m round (the cover read at 8 points 15 m out and 4 at 30 m)
    constexpr float kStoneSlope = 0.45f;   // (rise over run: ~24 degrees)
    static const bool kNoFloorStone = std::getenv("V2_NO_FLOOR_STONE") != nullptr;   // (this rule alone off: the A/B)
    if (!kNoEco && !kNoFloorStone && (fam == Litter || fam == Soil || fam == Grass) && (cls == 1 || cls == 2 || cls == 7 || cls == 8) && rock <= 0 &&
        water == 0 && dryBed == 0 && !puddle && snowVox == 0 && !onBuilt && !dug &&
        std::sqrt(sx * sx + sz * sz) < kStoneSlope) {
        constexpr float kFloorStone = 0.24f;   // (~19% of the floor where it is neither wet nor dry)
        const float fray = k == 0 ? 0.3f * (float(hashVoxel(int(ci), int(cj), 2003) & 1023u) / 1023.0f - 0.5f) : 0.0f;
        // (a meadow's: in clumps, as the slopes' above -- the 18 m noise, a higher cut: a few scree patches, not flecks)
        const bool clump = cls == 2 || cls == 7;
        const float st = clump ? patchNoise(fx, fz, 18.0, 2021u) + 0.3f * patchNoise(fx, fz, 5.0, 2027u) + 0.4f * fray - 0.14f
                               : patchNoise(fx, fz, 7.0, 1997u) + 0.5f * patchNoise(fx, fz, 2.2, 1999u) + fray;
        if (st > kFloorStone - 0.2f && !rockyNear()) {   // (only a column near the cut asks its wetness and its neighbours)
            const float wet = floorWetAt(v, wx, wz);
            if (st > kFloorStone + 0.12f * std::clamp(wet, -1.0f, 1.5f)) fam = Rock, talus = true, floorVar = 0u, thatch = false;
        }
    }

    uint32_t strand = 0;
    static const bool kNoStrands = std::getenv("V2_NO_STRANDS") != nullptr;   // a MEASURING switch (2026-10-10)
    // THE PHOTOGRAPH'S COLOUR here (geobake's 8-colour palette, the cover's low bits)
    // (a drained bed's photograph is the WATER: it takes the palette's most neutral colour instead)
    uint32_t photo = uint32_t(cv & 7u);
    // (the built land's photograph is roofs and asphalt: one of the natural colours instead, by patches)
    if (onBuilt && natPhotoN_ > 0) {
        const float pn = patchNoise(fx, fz, 5.0, 1627u) + 0.5f;
        photo = natPhoto_[std::min(natPhotoN_ - 1, int(std::clamp(pn, 0.0f, 0.999f) * float(natPhotoN_)))];
    }
    if ((dryBed || puddle) && rampCount >= 8) {
        int best = 0;
        float bestS = 1e30f;
        for (int q = 0; q < 8; ++q) {
            const float qr = ramp[q * 3], qg = ramp[q * 3 + 1], qb = ramp[q * 3 + 2];
            const float mx = std::max(qr, std::max(qg, qb)), mn = std::min(qr, std::min(qg, qb));
            const float sat = (mx - mn) + std::fabs((qr + qg + qb) / 3.0f - 85.0f);   // grey, and darkish (wet-sediment brown)
            if (sat < bestS) bestS = sat, best = q;
        }
        photo = uint32_t(best);
    }
    // (NO BLADES ON A ROAD -- user 2026-11-12: "dont grow wheat on the roads": the drawn road (its segments' half width, the
    //  paint TraceGround lays) is wider than the paved cells under it, so the dry meadow's tall straw stood in its edges)
    // ...AND ON THE NEXT TWO RINGS TOO (user 2026-11-22, recordings/v2_edit_008 from the air: "the shadow on the grass
    // strands are not far at all. can you 3x the distance for shadow grass strands?"): only level 0's 10 cm columns had
    // blades, so the grass's shadows -- the blades' own, nothing else casts them -- ended with that ring, ~100 m out.
    // Levels 1 and 2 (20 and 40 cm, ~205 and ~410 m) stand theirs as well, a pixel or two across at that range: the
    // shadowed sward reaches ~4x as far. V2_STRAND_RINGS=<n> sets how many rings carry them (1: level 0 alone, as before)
    static const int kStrandRingsEnv = std::getenv("V2_STRAND_RINGS") ? std::clamp(std::atoi(std::getenv("V2_STRAND_RINGS")), 1, 4) : 0;
    const int kStrandRings = kStrandRingsEnv > 0 ? kStrandRingsEnv : strandRings;   // ([L]'s SHADOWS box -- strandRings)
    // (NONE IN THE SUPERSTITIONS -- user 2026-11-23, the Sonoran place's first look: green blades over the bajada; its
    //  floor is the desert's (desert_floor.py, class 10) but blades still stood -- a 'life sonoran' place grows no grass)
    if (k < kStrandRings && (fam == Grass || cls == 11) && !thatch && !kNoStrands && showStrands && !onRoad(wx, wz, 0.5) &&
        !place().sonoranLife) {
        float p = 0.15f + 0.55f * (warpNoise(int(ci), int(cj), 307u) + 0.5f);
        if (cls == 7) p *= 0.6f;          // a dry meadow: thin
        else if (cls == 8) p *= 1.25f;    // under aspens: thick
        else if (cls == 11) p *= 1.3f;    // the oasis: a full sward (its floor's photograph is the desert's tan -- not asked)
        // ...AND THE GRASS AS GREEN AS THE PHOTOGRAPH IS: a lush swale thick with
        // blades, a dry tan slope thin (the colour's green over its red and blue)
        if (rampCount >= 8 && cls != 11) {
            const float pr = ramp[photo * 3], pg = ramp[photo * 3 + 1], pb = ramp[photo * 3 + 2];
            const float green = (pg - 0.5f * (pr + pb)) / 255.0f;
            p *= std::clamp(0.35f + green * 9.0f, 0.15f, 1.35f);
        }
        // ...AND THICK AND THIN BY PATCHES (user 2026-10-11: "make the grass sparser in some areas
        // to add variation. its pretty much the same density everywhere"): an ~18 m patch with a
        // 6 m wobble, read at the column's warped point so its edge frays like every other -- where
        // it is low the blades thin to scattered tufts over the earth (x0.2), where it is high the
        // sward is fuller than before (x1.35). The swaying blades read these same columns.
        {
            const float d = patchNoise(fx, fz, 18.0, 1409u) + 0.5f * patchNoise(fx, fz, 6.0, 1423u);
            const float t = std::clamp((d + 0.35f) / 0.7f, 0.0f, 1.0f);
            p *= 0.2f + 1.15f * (t * t * (3.0f - 2.0f * t));
        }
        const uint32_t hh = hashVoxel(int(ci), int(cj), 401);
        if (float(hh & 1023u) * (1.0f / 1023.0f) < p) strand = 2u + ((hh >> 10) % 4u);
        // THE FLOWERS (user 2026-10-10: "I need flowers as well"). The lidar cannot
        // see a flower and the photograph is September's, so they go where they
        // grow: the green meadows thickest, the aspens' floor (larkspur, lupine,
        // columbine), the dry meadows thin (mule's ears, paintbrush) -- in patches,
        // as a meadow's species are. A strand of 6 or 7 is a stalk with its head
        // on top; TraceGround.slang picks the species by the same patches.
        static const bool kStrandFlowers = std::getenv("V2_STRAND_FLOWERS") != nullptr;   // 10-10: v1.6's models instead (TreeStream)
        if (kStrandFlowers && (cls == 2 || cls == 7 || cls == 8)) {
            const float patch = patchNoise(wx, wz, 7.0, 701u) + 0.5f * patchNoise(wx, wz, 2.3, 709u) + 0.25f;
            float fp = (cls == 2 ? 0.032f : cls == 8 ? 0.02f : 0.012f) * std::clamp((patch - 0.05f) * 2.2f, 0.0f, 1.6f);
            const uint32_t fh = hashVoxel(int(ci), int(cj), 733);
            if (float(fh & 4095u) * (1.0f / 4095.0f) < fp) strand = 6u + ((fh >> 12) & 1u);
        }
    }
    // A STONE now and then at 10 cm, by the class: gravel on bare ground and the
    // road, a pebble in a dry meadow, the odd stone in the duff (colour only: the
    // walk and the column keep one height)
    // ...AND THE DESERT'S PAVEMENT (user 2026-10-25: "the desert seems to be missing rocks"): its floor (class 10, sand
    // and earth alike) a tenth stones -- the bajada's angular gravel, in the volcanic colours (TraceGround.slang)
    bool pebble = false;   // (a desert pavement stone: it stands a voxel proud -- the bump below)
    if (k == 0 && water == 0 && strand == 0 && fam != Rock && (fam != Sand || cls == 10) && cls != 12) {
        const float stoneP = cls == 10 ? 0.09f : cls == 6 ? 0.07f : cls == 7 ? 0.02f : cls == 1 ? 0.012f : 0.004f;
        if (float(hashVoxel(int(ci), int(cj), 907) & 1023u) * (1.0f / 1023.0f) < stoneP) fam = Rock, pebble = cls == 10;
    }
    // A WATER COLUMN: family 7, a 13-bit depth (see texelTop), the bed's own family lost
    // (a lake's bed is sand)
    if (water > 0) return H | (((water >> 10) & 7u) << 16) | (kWaterFam << 19) | ((water & 1023u) << 22);
    // TURNED EARTH (the hoe, ClipGround::till): soil, no blade, stone, bump or snow on it -- bit 25 says turned
    // (TraceGround.slang draws it v1's tilled brown), 26..27 a seed lying on it, one voxel over the bed
    if (editMark & kEditTilled) {
        const uint32_t seed = uint32_t(editMark >> kEditSeedShift) & 3u;
        return std::min(H + (seed ? 1u : 0u), 65535u) | (uint32_t(Soil) << 19) | (1u << 25) | (seed << 26) | (photo << 29);
    }
    // A SNOW COLUMN (bit 24, texelSnow): white all through (TraceGround.slang), no blade, stone or bump --
    // its family rock, so nothing that reads the family grows on it; one dug to the ground shows the ground
    if (snowVox > 0 && long(H) > bareTop)
        return H | (uint32_t(Rock) << 19) | (1u << 24) | (photo << 29);
    // SCATTERED RELIEF, v1.6's beaches (user 2026-10-10: "look to the tropical beaches in
    // v1.6. how the terrain is scattered"): at 10 cm, single voxels of sand and dirt stand
    // one higher than the ground round them -- on sand in streaks along a wind ripple (a
    // ~0.6 m wavelength bent by a 6 m noise), on dirt in small clumps and the odd lone
    // grain -- so bare ground is a rough surface, not a smooth sheet. Not where it was
    // dug. (The walk reads the DEM's own height: it does not feel the 10 cm.)
    // ...THE DESERT'S FLOOR AS THE WOOD'S DIRT (user 2026-10-25: "smooth out the desert terrain. make the terrain pattern
    // match that of the dirt in the pine forest. no jittery noise in the terrain"): its sand and earth take the dirt's
    // soft clumps, not the beach's wind ripples and lone grains, and its pebbles lie flat (colour only, as the wood's)
    (void)pebble;
    uint32_t bump = 0;
    if (k == 0 && strand == 0 && (fam == Sand || fam == Soil || ((fam == Litter || fam == Moss) && !kNoEco) || (fam == Rock && talus)) &&
        !(edits && buildEdits_ && buildEdits_->count(editKey(ci, cj)))) {
        const float u = float(hashVoxel(int(ci), int(cj), 941) & 1023u) * (1.0f / 1023.0f);
        // ...BUT A BEACH LIES SMOOTH (user 2026-10-26: "make the sandy beaches smooth terrain, you seem to have voxels
        // scattered everywhere causing alot of noise in the terrain. apply this to the east side as well"): class 9 --
        // the lakes' and the east sea's beaches alike -- has no ripple and no lone grain
        // THE ECOLOGICAL FLOOR'S RELIEF (2026-11-17, the floor kinds above): the duff drifts into low heaps ~0.5 m across and
        // a dry rise's cones lie a voxel proud; moss stands in cushions; scree's stones a voxel or two over the cracks between
        // them; damp earth lies smooth
        if (cls == 9 || cls == 12 || cls == 13) {   // (and a paved road, and the hot ground's crust: level)
            bump = 0;
        } else if (fam == Rock || (fam == Soil && floorVar == 3u)) {   // TALUS (and the scree, since 2026-11-19: one rock -- kRockCell)
            // ...ITS STONE ASKED AT ITS OWN TOP (user 2026-11-18: "carve out the rocks one voxel deep" -> "now theres too much
            // dark grey on the talus texture"): the raise b (0 a crack, 1-3 a stone) is the one whose own top's stone gives
            // it -- screeStone3 at H + b says crack for b 0, or a stone raised b -- so TraceGround reads the stone straight off
            // the column's top and its colour IS its relief, crack for crack. (It had been asked at H and the shader had to
            // guess the raise back; its guess took many stones for cracks: dark everywhere.) None of 0-3 agreeing (rare):
            // level, a stone's colour on it
            bump = 0u;
            // (...A STONE'S CROWN OVER ITS RIM -- user 2026-11-18, "improve the talus texture": one or two voxels at the rim
            //  by the stone's hash, one more where it is over 2.6 voxels in from its edge -- a big stone domes, a chip lies flat)
            // (ONE OR TWO -- user 2026-11-19, "less dark grey in between the rocks": a stone 1, its crown 2 where it is over
            //  kRockCrownE in from its edge; was 1-3 by the hash as well, the cracks deep and dark)
            // (...AND AS DEEP ON A CLIFF AS ON THE LEVEL -- user 2026-11-19, a cliff's talus beside the flat's: "on cliffs the
            //  rocky texture appears flat with no rocks popping out ... the rocks should have more depth": a stone is a
            //  column RAISED, and on a face of slope s (rise over run) a raise of b stands it only b / s out of the face -- 2
            //  voxels up a 1:5 cliff is 4 cm. So the raise is the stone's 1 or 2 TIMES the slope (kRockDepthMax at most): it
            //  stands a voxel or two out of a cliff as it stands a voxel or two over the flat. Still asked at its own top)
            // (...UNDONE the same day -- the user, the cliff in thin vertical ribs: "the texture is wrong ... should show the rocks
            //  coming out of the cliff side": a column only rises, so each one raised by a different b x s stood as its own
            //  tall strip down the face. 1 = the flat's raise everywhere; the cliff's stones are shaped by their light instead
            //  -- TraceGround.slang's talus block)
            constexpr float kRockDepthMax = 1.0f;
            const float slopeRun = std::clamp(std::sqrt(sx * sx + sz * sz), 1.0f, kRockDepthMax);
            for (uint32_t t = 0; t <= 2u; ++t) {
                const uint32_t b = uint32_t(std::lround(float(t) * slopeRun));
                bool cr = false;
                float e = 0.0f;
                (void)screeStone3(ci, int64_t(H) + int64_t(b), cj, cr, kRockCell, kRockCrackW, &e);   // (3D: not streaked up a cliff)
                if ((cr ? 0u : (e > kRockCrownE ? 2u : 1u)) == t) {
                    bump = b;
                    break;
                }
            }
        } else if (fam == Litter) {
            const float cl = patchNoise(fx, fz, 0.7, 1931u) + 0.5f * patchNoise(fx, fz, 2.4, 1933u);
            bump = (cl > 0.30f && u < 0.5f) || (floorVar == 3u && u < 0.10f) ? 1u : 0u;
        } else if (fam == Moss) {
            const float cu = patchNoise(fx, fz, 0.45, 1937u) + 0.4f * patchNoise(fx, fz, 1.3, 1939u);
            bump = cu > 0.14f ? 1u : 0u;
        } else if (fam == Soil && floorVar == 3u) {
            bool crack = false;
            const uint32_t st = (screeStone(ci, cj, crack) >> 20) & 3u;
            bump = crack ? 0u : st == 3u ? 2u : st != 0u ? 1u : 0u;
        } else if (fam == Soil && floorVar == 1u) {
            bump = u < 0.02f ? 1u : 0u;
        } else if (fam == Sand && cls != 10 && cls != 11) {
            const double ph = (fx * 0.83 + fz * 0.56) / 0.6 + 3.0 * patchNoise(fx, fz, 6.0, 947u);
            const float rip = float(ph - std::floor(ph));
            bump = (rip < 0.2f && u < 0.55f) || u < 0.03f ? 1u : 0u;
        } else {
            const float cl = patchNoise(fx, fz, 0.5, 953u) + 0.6f * patchNoise(fx, fz, 2.0, 967u);
            bump = (cl > 0.28f && u < 0.6f) || u < 0.035f ? 1u : 0u;
        }
    }
    // PATCHES OF OTHER GREENS (user 2026-10-11: "keep the current green color, but add multiple
    // color patches of different green shades"): a blade's GREEN (bits 22..23) -- 0 the wood's
    // own (about half the grass), 1 a lush green, 2 a deep blue-green, 3 an olive -- by ~9 m
    // patches with a 3 m wobble, read at the column's warped point with its own jitter so a
    // border frays over a few voxels like every other patch edge. The shader (groundHit) and
    // the swaying blades (TreeStream::loadGrassModels) both tint by it: one blade, one colour.
    // ...AND BY THE WATER (the ecological floor, 2026-11-17): a damp swale leans lush, a wet hollow to the sedges'
    // blue-green, a dry rise to the cured olive; and the BLADELESS grass ground takes its patch's green too (at every level
    // -- TraceGround.slang tints it a little under a blade's), so a meadow far off keeps its swales and dry knolls
    uint32_t green = 0;
    if ((strand >= 2u && strand <= 5u) || (fam == Grass && strand == 0u && !kNoEco)) {
        const float jit = k == 0 ? float(hashVoxel(int(ci), int(cj), 1297) & 1023u) * (0.12f / 1023.0f) - 0.06f : 0.0f;
        const float g = patchNoise(fx, fz, 9.0, 1301u) + 0.4f * patchNoise(fx, fz, 3.0, 1307u) + jit + 0.25f * float(grassWet);
        // (NO OLIVE any more -- user 2026-11-17: "get rid of the yellowish grass strand. it looks like dead grass": the
        //  dry rises and a meadow's thatch keep the wood's own green, 0; the swales still lush or blue-green)
        if (thatch) green = 0u;
        else if (g > 0.12f) green = (grassWet >= 2 || patchNoise(fx, fz, 14.0, 1319u) <= 0.0f) ? 2u : 1u;
        else if (g < -0.22f && kNoEco) green = 3u;
    }
    // (bits 22..23: a blade's -- or grass ground's -- green; a bladeless litter or soil column's floor kind)
    const uint32_t bits22 = (strand != 0u || fam == Grass) ? green : (fam == Litter || fam == Soil) ? floorVar
                            : (fam == Rock && talus) ? 1u   // (a rock column's 1: talus)
                            : (fam == Sand && cls == 13) ? uint32_t(cv & 3u) : 0u;   // (the hot ground's kind)
    // DUG (user 2026-10-18: "when digging into the ground with a shovel, the dirt turns much lighter"): bit 28 -- the
    // shader draws the column, and the walls round it that the dig laid open, as the earth under the ground (its
    // subsoil), not its surface's grass or sun-bleached dirt all the way down; and no blade stands on it: the turf
    // went with the bite
    // NO SNOW ON THE DESERT'S SHRUB LAND (user 2026-10-24: "dont let it snow in the shrubland"): bit 27 (free off the
    // turned earth, where it is a seed's) -- TraceGround.slang's snowPileRows lays no pile on it
    // ...AT EVERY LEVEL (2026-10-25): the desert's rock wears its own volcanic colours far off too (TraceGround.slang)
    const uint32_t noSnow = desertAt(wx, wz) ? (1u << 27) : 0u;
    // THE CLIFFS' RIBS (user 2026-11-12, a North Cascades face beside a climbing photo: "make the cliffs and edges look more
    // rocky"): the 1 m ground makes a cliff one smooth sheet. On rock past the rock cut (slope 0.84), its columns rise by a
    // noise drawn NARROW ACROSS the face (~1.8 m) and LONG DOWN it (~7 m) -- buttresses and gullies down the fall line --
    // to ~1.1 m, fading in with the slope; never lowered, never on water, a dug column, a road or a boulder. Every level
    // reads the same noise (no pop). The walk keeps the DEM's own height.
    // (A BROKEN-BLOCK / STAIRCASE version was tried 2026-11-12 evening -- user: "cliffs look terrible. restore them" --
    //  and taken out.)
    // ...THE GROOVES DEEPER, VARIED, AND ACROSS TOO (same evening: "just ingroove the [cliffs] like before. make the grooves
    // deeper. make them have more variation in the shapes. let the grooves run horizontal too"): no face direction any more
    // (on the 1 m DEM it wobbles a degree or two column to column, and turned world positions by it -- streaks). Grooves
    // are where a 3D noise in (x, height, z) crosses zero -- V-shaped, wandering lines:
    //   * down the face: cells narrow across (1.3 m, and 3.2 m by patches) and tall (9 m) -- the fall line's gullies;
    //   * across the face: cells wide (9 m) and short (1.5 m) -- ledges and bedding;
    // the face stands out between them by up to ~1.2 m (deeper by ~40 m patches), a fine set of narrower gullies on top.
    // The outward depth rises x the slope, so a steep face is as grooved as a gentler one. Now on the lidar's outcrops too
    // (they are Diablo's cliffs); a boulder on level ground has no slope, so none. The walk keeps the DEM's own height.
    uint32_t rib = 0;
    static const bool kNoRelief = std::getenv("V2_NO_CLIFF_RELIEF") != nullptr;   // (a measuring switch: the grooves' cost)
    if (!kNoRelief && fam == Rock && !talus && water == 0 && !dug && cls != 12 && !(snowVox > 0)) {
        const float s2 = sx * sx + sz * sz;
        if (s2 > 0.84f * 0.84f) {
            const float sl = std::sqrt(s2);
            const float w = std::clamp((sl - 0.84f) / 0.8f, 0.0f, 1.0f);
            const double y = double(asl);
            // (a little warp, so no groove is a ruled line)
            const double qx = wx + 1.2 * noise3(wx, y, wz, 5.0, 6.0, 5.0, 1801u);
            const double qz = wz + 1.2 * noise3(wx, y, wz, 5.0, 6.0, 5.0, 1803u);
            const double qy = y + 1.0 * noise3(wx, y, wz, 6.0, 5.0, 6.0, 1805u);
            // (a groove: 0 where the noise crosses zero, 1 a little away -- the noise's own spread is small, ~0.1, so the
            //  sharpness is high: narrow V grooves between broad faces, not a face that is all groove)
            const auto groove = [](float n, float sharp) { return std::min(1.0f, std::fabs(n) * sharp); };
            // MANY SHAPES, NOT ONE (user, same evening: "the shapes are all exactly the same. needs way more variety"):
            // three widths of gully down the face and two of ledge across it, each weighted by its own ~20-35 m patch, so
            // one stretch of cliff is fine-fluted, the next cut by a few wide gullies, the next banded by ledges
            const auto wgt = [&](uint32_t salt, double cell) {
                return std::clamp(patchNoise(wx, wz, cell, salt) * 3.0f + 0.5f, 0.0f, 1.0f);
            };
            const float vF = groove(noise3(qx, qy, qz, 0.7, 5.0, 0.7, 1813u), 9.0f);    // fine flutes
            const float vM = groove(noise3(qx, qy, qz, 1.6, 10.0, 1.6, 1817u), 8.0f);   // gullies
            const float vW = groove(noise3(qx, qy, qz, 4.0, 16.0, 4.0, 1821u), 7.0f);   // wide chutes
            // NO PILLARS ON A SLOPE THAT IS NOT A WALL (user 2026-11-18, a rock slope over a road stood up as a field of
            // 1-2 m needles: "again... clean up these spikes generated by the rocky cliffs" -- the fourth time): a rib is a
            // rib only on a near-vertical face. On a 45-55 degree slope a metre of height is a metre of ground, so the
            // LEDGES (a groove every 1-2.6 m of height) chopped each rib into metre-long pieces and the FINE FLUTES (0.7 m
            // across) made the pieces narrow -- pillars, seen from above. `wallK` is 0 at slope 1.5 (56 degrees), 1 at 2.7
            // (70): under it no ledges and no fine flutes -- the ribs run unbroken down the fall line, 1.6 m and 4 m
            // across -- and the push outward is 40% of a wall's; a wall keeps everything it had
            const float wallK = std::clamp((sl - 1.5f) / 1.2f, 0.0f, 1.0f);
            const float wF = wgt(1831u, 22.0) * wallK, wM = 0.4f + 0.6f * wgt(1833u, 30.0), wW = wgt(1835u, 35.0);
            const float vg = 1.0f - (wF * (1.0f - vF) + wM * (1.0f - vM) + wW * (1.0f - vW)) / (wF + wM + wW);
            const float hN = groove(noise3(qx, qy, qz, 7.0, 1.0, 7.0, 1819u), 8.0f);    // thin ledges
            const float hW = groove(noise3(qx, qy, qz, 12.0, 2.6, 12.0, 1825u), 7.0f);  // broad benches
            const float wH = wgt(1837u, 28.0), wB = wgt(1839u, 33.0);
            const float hz = 1.0f - wallK * std::max(wH * (1.0f - hN), wB * (1.0f - hW));
            const float f = groove(noise3(qx, qy, qz, 0.35, 1.2, 0.35, 1823u), 6.0f);   // the stone's own roughness
            const float depth = 0.4f + 1.4f * (patchNoise(wx, wz, 30.0, 1829u) + 0.5f);   // 0.4..1.8 m out, by patches
            const float out = depth * std::min(vg, hz) * (0.8f + 0.2f * f) * (0.4f + 0.6f * wallK);
            float riseM = out * std::min(sl, 3.0f) * w;
            // ...AND NEVER OVER THE GROUND ABOVE IT (user 2026-11-13, pillars standing over a meadow's edge and over a
            // road's shoulder: "the cliffs seem to go past the terrain ... round out the tops of cliffs and blend it in
            // better with the terrain"): the rise is the face pushed OUT `reach` metres, which is the ground's own height
            // that far UPHILL -- out x slope only while the slope goes on. At a cliff's top the ground above is level, and
            // the line ran on up past it: ribs metres over the crest. Now no column rises past the highest ground within
            // its reach uphill, so the relief closes into the crest and the top edge is the terrain's own, rounded
            // (...AND A LITTLE UNDER IT -- user 2026-11-18, a cliff's top row standing as a palisade of pillars: "the spikes are
            //  still coming up on the cliff caused by the new stones ... smooth out the spikes": a column could rise to the
            //  ground's full height uphill, so each flute's top met the crest line on its own and the top edge was a row of
            //  posts; 70% of it leaves a rounded lip under the crest. capM is applied again after the stones)
            float capM = 1e9f;
            {
                const float ux = sx / sl, uz = sz / sl;   // uphill
                const float reach = out * w * std::min(1.0f, 3.0f / sl);
                float above = 0.0f;
                for (const float t : {0.5f, 1.0f, 1.6f})
                    above = std::max(above, float(v.heightM(wx + double(ux * reach * t), wz + double(uz * reach * t))) - asl);
                capM = 0.7f * above;
                riseM = std::min(riseM, capM);
            }
            // (THE CLIFF MOSS / VINES IN THE GROUND went the same evening -- user: "make the moss look like vines instead" +
            //  "make sure they sway in the wind": they are swaying models now, ForestApp::tickCliffVines)
            // ...BROKEN INTO STONES, AS THE TALUS IS (user 2026-11-17, a smooth grooved cliff over a road beside the talus he
            // liked: "make the cliffs have the same rocky texture"): near the eye each ~0.6 m block of the face (screeStone,
            // cell 6) stands out by its own one to three voxels and its seams lie a voxel back, over the grooves' flow --
            // the face reads as stacked, broken rock rather than one smooth carved sheet. (TraceGround.slang colours the
            // same blocks.) Not over the crest: the cap above still holds the top edge
            // (...GENTLER, ON WALLS ONLY, AND UNDER THE CAP -- user 2026-11-18, the stones stood as spikes on a rocky slope and
            //  over a cliff's top: "the spikes are still coming up on the cliff caused by the new stones ... smooth out the
            //  spikes": a block stood out one to three voxels, on any rock past the cut and AFTER the cap above, so on a
            //  45-60 degree slope each 0.6 m block was its own step and at the crest they stood over the edge. Now a block
            //  stands out ONE voxel and a seam lies one back, both x wallK -- none on a slope that is not a wall -- and the cap
            //  holds them too)
            if (k == 0 && !kNoEco && wallK > 0.0f) {
                bool crack = false;
                const uint32_t st = screeStone(ci, cj, crack, 6, 1.0f);
                const float block = crack ? 0.0f : float((st >> 20) & 1u) * kCell0;
                riseM = std::max(0.0f, riseM + (block * std::min(1.0f, 2.0f * w) - (crack ? kCell0 : 0.0f)) * wallK);
                riseM = std::min(riseM, capM);
            }
            // ...AND FADED OUT TOWARD THE CREST (user 2026-11-17, a row of rock pillars standing up out of the earth along a
            // cliff's top: "smooth the cliffs into the terrain better. it shouldnt be sticking up like that"): the cap above
            // lets a column rise to the ground's height a metre or two uphill -- but past the crest that ground is a slope of
            // earth that is NOT pushed out, so the cliff's top row stood over the earth beside it as a lip of pillars. The
            // relief (and its stone blocks) now fades by how much of the ground just uphill is still cliff: the slope 0.7 m
            // and 1.5 m up the fall line against the rock cut -- none where it is earth, all where it is still the face
            {
                const float ux = sx / sl, uz = sz / sl;   // uphill
                float stillCliff = 1.0f;
                for (const float t : {0.7f, 1.5f}) {
                    const double px = wx + double(ux * t), pz = wz + double(uz * t);
                    const float gx = float((v.heightM(px + sp, pz) - v.heightM(px - sp, pz)) / (2.0 * sp));
                    const float gz = float((v.heightM(px, pz + sp) - v.heightM(px, pz - sp)) / (2.0 * sp));
                    stillCliff = std::min(stillCliff, std::clamp((std::sqrt(gx * gx + gz * gz) - 0.84f) / 0.5f, 0.0f, 1.0f));
                }
                riseM *= stillCliff;
            }
            // ...AND NONE BESIDE A ROAD (user 2026-11-17, pillars along a highway's edge: "theres spikes off the cliff edges
            // STILL"): a road's cut and fill slopes are the graded ground beside it, not a cliff to carve
            if (riseM > 0.0f) riseM *= roadRockKeep(wx, wz);
            rib = uint32_t(std::max(0.0f, riseM / kCell0));
        }
    }
    if (dug) return std::min(H + bump, 65535u) | (fam << 19) | noSnow | (1u << 28) | (photo << 29);
    return std::min(H + bump + rib, 65535u) | (strand << 16) | (fam << 19) | (bits22 << 22) | noSnow | (photo << 29);
}

// A MIP BLOCK, PACKED (2026-10-10, user: "the water is extrememly laggy underwater"): the
// tallest TOP in the block (water's surface included) in bits 0..15, as before, and the
// tallest SOLID top -- the lake's bed, or the ground -- in bits 16..31. With only the first,
// a ray under a lake's surface was never above a block, so the walk could not skip and went
// column by column (10 cm) to its step cap at every level: 57 ms of camera trace under water,
// against v1.6's meshed bed. Over the beds and under the surface, a block is now skipped whole.
// ...AND THE FAR FOREST BESIDE THE GROUND, NOT IN IT (2026-10-11): both tops are the GROUND's
// (and water's) alone, under 2^15 voxels (3.2 km), and the two spare top bits (15 and 31) carry the
// block's tallest CANOPY as a class -- 0 none, 1 to 21 m, 2 to 42 m, 3 to 63 m. Where the tree
// models are drawn the walk reads the block as bare ground, exactly as it did before the far
// forest (measured: the canopy counted in the tops cost the trees' own 1.6 km +2.3 ms of camera
// trace, every ray over the near wood unable to skip); past them it adds the class's reach.
uint32_t ClipGround::mipOfTexel(uint32_t t) {
    const uint32_t c = texelCanopy(t) / 10u;   // metres
    const uint32_t cls = c == 0 ? 0u : c <= 21 ? 1u : c <= 42 ? 2u : 3u;
    const uint32_t ground = texelTop(t) - texelCanopy(t);
    const uint32_t top = std::min(ground, 0x7FFFu), bed = std::min(ground - texelWater(t), 0x7FFFu);
    return ((bed | ((cls >> 1) << 15)) << 16) | top | ((cls & 1u) << 15);
}
uint32_t ClipGround::mipMax(uint32_t a, uint32_t b) {
    auto cls = [](uint32_t v) { return ((v >> 31) << 1) | ((v >> 15) & 1u); };
    const uint32_t c = std::max(cls(a), cls(b));
    const uint32_t hi = std::max((a >> 16) & 0x7FFFu, (b >> 16) & 0x7FFFu) | ((c >> 1) << 15);
    return (hi << 16) | std::max(a & 0x7FFFu, b & 0x7FFFu) | ((c & 1u) << 15);
}

// THE FAR FOREST (2026-10-11, user: "go ahead and pursue this"): the lidar crowns stood up as
// columns of the coarse levels, so past where the tree models are drawn (~1.6 km) a wood is a
// wood -- its own trees' heights, gaps and stands, out to the dome -- for no instance, no
// slot and no top-level rebuild: the camera's walk already steps these columns.
//   A crown at least a column across stamps the columns whose middles it covers, each as
// tall as the crown is there: a CONIFER a cone from its top to ~45% of its height at the
// rim, an ASPEN a dome. A smaller crown (the coarse levels: a 25.6 m column holds dozens)
// adds its AREA to its trunk's column instead, and the column stands -- at those crowns'
// mean height -- with the chance of the share of it they cover, drawn against the
// column's own hash: a thick wood solid, an open one broken into clumps and gaps.
void ClipGround::canopyOf(int k, int64_t i0, int64_t j0, int64_t i1, int64_t j1, std::vector<uint8_t> *out) const {
    out->clear();
    // OFF BY DEFAULT (user 2026-10-11: "turn off the far forest" -- the trace was rough while
    // playing): V2_CANOPY=1 turns it on
    static const bool kOff = [] { const char *e = std::getenv("V2_CANOPY"); return !(e && std::atoi(e) == 1); }();
    // V2_CANOPY_LEVEL=<k>: a MEASURING switch -- the far forest from level k out
    static const int kFirst = [] { const char *e = std::getenv("V2_CANOPY_LEVEL"); return e ? std::atoi(e) : int(kCanopyLevel); }();
    if (kOff || k < kFirst || !canopyCrowns || i1 <= i0 || j1 <= j0) return;
    const double s = double(cellM(k));
    const size_t w = size_t(i1 - i0), h = size_t(j1 - j0);
    constexpr double kMarginM = 16.0;   // the widest crown's reach
    std::vector<CanopyCrown> cs;
    canopyCrowns(double(i0) * s - kMarginM, double(j0) * s - kMarginM, double(i1) * s + kMarginM, double(j1) * s + kMarginM, &cs);
    if (cs.empty()) return;
    std::vector<float> top(w * h, 0.0f), cover(w * h, 0.0f), hArea(w * h, 0.0f), aspenA(w * h, 0.0f);
    std::vector<uint16_t> trees(w * h, 0);   // the crowns whose trunks are in the column (the area path)
    auto at = [&](int64_t ci, int64_t cj) -> int64_t {
        return ci < i0 || cj < j0 || ci >= i1 || cj >= j1 ? -1 : int64_t(cj - j0) * int64_t(w) + int64_t(ci - i0);
    };
    for (const CanopyCrown &c : cs) {
        if (c.h < 2.0f) continue;
        const double r = std::max(0.5, double(c.r));
        bool stamped = false;
        if (r >= 0.5 * s) {
            const int64_t a0 = int64_t(std::floor((c.x - r) / s)), a1 = int64_t(std::floor((c.x + r) / s));
            const int64_t b0 = int64_t(std::floor((c.z - r) / s)), b1 = int64_t(std::floor((c.z + r) / s));
            for (int64_t cj = b0; cj <= b1; ++cj)
                for (int64_t ci = a0; ci <= a1; ++ci) {
                    const double dx = (double(ci) + 0.5) * s - c.x, dz = (double(cj) + 0.5) * s - c.z;
                    const double q = std::sqrt(dx * dx + dz * dz) / r;
                    if (q > 1.0) continue;
                    stamped = true;
                    const int64_t o = at(ci, cj);
                    if (o < 0) continue;
                    // (a conifer TAPERS nearly to its edge -- 0.85 since 2026-10-30, was 0.55: neighbouring crowns met high
                    //  up and the far forest read as "green blobs"; each its own point now)
                    const float ht = c.aspen ? c.h * float(1.0 - 0.25 * q * q) : c.h * float(1.0 - 0.85 * q);
                    if (ht > top[size_t(o)]) top[size_t(o)] = ht;
                    if (c.aspen) aspenA[size_t(o)] += float(s * s);
                    cover[size_t(o)] = 2.0f;   // stamped: always stands
                }
        }
        if (!stamped) {
            const int64_t o = at(int64_t(std::floor(c.x / s)), int64_t(std::floor(c.z / s)));
            if (o < 0) continue;
            const float a = float(3.14159265 * r * r);
            cover[size_t(o)] += a;
            hArea[size_t(o)] += c.h * a;
            if (c.aspen) aspenA[size_t(o)] += a;
            if (trees[size_t(o)] < 65535) ++trees[size_t(o)];
        }
    }
    // THE OUTER RING'S COLUMNS ARE 3.2 m AND WIDER (user 2026-10-31: "you need to pursue fixes on the tree lod rings.
    // they are not loading correctly. mainly issues with the outer ring"): past the models (4.6 km) the band is level 6,
    // 6.4 m columns, where nearly every crown is the area path -- and a column stood, by the hash against its crowns'
    // share, at their full mean height, rounded to whole 6.4 m cubes: scattered towers 6.4 m across and 13-19 m tall,
    // nothing like the trees on the near side. Here instead every column with a trunk in it stands (the lidar's own
    // trees, where they are), as tall as a crown's SILHOUETTE fills it -- a lone tree's cone is under half its box, a
    // closed stand nearly all of it -- in the near ring's 1.6 m cubes. V2_CANOPY_OLD=1: the rule before (a comparison).
    static const bool kOld = std::getenv("V2_CANOPY_OLD") != nullptr;
    const bool coarse = !kOld && s >= 3.2;
    const float cube = coarse ? cellM(4) : float(s);
    out->assign(w * h, 0u);
    const float cellA = float(s * s);
    bool any = false;
    for (size_t j = 0; j < h; ++j)
        for (size_t i = 0; i < w; ++i) {
            const size_t o = j * w + i;
            float m = top[o];
            float area = cover[o] >= 2.0f ? cellA : cover[o];
            if (cover[o] > 0.0f && cover[o] < 2.0f) {
                // (a crown's mean height, a little under its top: the clump is mostly crown)
                const float share = std::min(1.0f, cover[o] / cellA);
                if (coarse) {
                    // (each column its own height round that -- a stand's neighbours at one height read as a flat-topped
                    //  block; a real canopy's top is ragged)
                    const float u = float(hashVoxel(int(i0 + int64_t(i)), int(j0 + int64_t(j)), 2711 + k) & 1023u) * (1.0f / 1023.0f);
                    if (trees[o]) m = std::max(m, hArea[o] / cover[o] * (0.45f + 0.4f * share) * (0.55f + 0.6f * u));
                } else {
                    const float u = float(hashVoxel(int(i0 + int64_t(i)), int(j0 + int64_t(j)), 1543 + k) & 1023u) * (1.0f / 1023.0f);
                    if (u < share) m = std::max(m, 0.85f * hArea[o] / cover[o]);
                }
            }
            if (m < 1.5f) continue;
            // ...IN WHOLE CUBES (user 2026-10-30: "the LODs are not voxels, they are more rectangular. could we make the
            // LODs, larger cubes?"): the height a whole number of this level's own column widths, so a crown stands as a
            // stepped pyramid of s-metre cubes -- a voxel tree at the level's scale -- not a column of any height (the
            // coarse levels: the near ring's 1.6 m -- above)
            m = std::max(cube, std::round(m / cube) * cube);
            const uint8_t mm = uint8_t(std::min(63L, std::lround(m)));
            (*out)[o] = uint8_t(mm | (aspenA[o] > 0.5f * area ? 64u : 0u));
            any = true;
        }
    if (!any) out->clear();
}

// a texel with the far forest's column over it (c: canopyOf's byte) -- not on a lake
uint32_t ClipGround::withCanopy(uint32_t v, uint8_t c) {
    if (c == 0 || texelWet(v)) return v;
    const uint32_t fam = (v >> 19) & 7u;
    return (v & 0xFFFFu) | (fam << 16) | (kCanopyFam << 19) | (uint32_t(c & 63u) << 22) | (uint32_t((c >> 6) & 1u) << 28) |
           (v & 0xE0000000u);
}

size_t ClipGround::mipOff(int m) {
    size_t o = 0;
    for (int l = 0; l < m; ++l) o += size_t(kN >> l) * size_t(kN >> l);
    return o;
}

namespace {
int64_t floorDivI(int64_t a, int64_t b) { return a >= 0 ? a / b : -((-a + b - 1) / b); }
int64_t ceilDivI(int64_t a, int64_t b) { return -floorDivI(-a, b); }
constexpr int kWholeMip = 4;   // mips from this one (128 x 128 and smaller) are sent whole
struct WRect {   // a rectangle of WORLD columns (or world blocks, at a mip), half-open
    int64_t x0, y0, x1, y1;
};
}  // namespace

// ON THE WORKER: the columns the move uncovered (or the whole level, the first
// time or after a jump), into the mirror; every mip block over them refreshed
// from the mirror's finer level; and the changed rectangles, split where the
// slice wraps, copied out for the main thread to send.
void ClipGround::build(Job &j) { build(j, nullptr); }

ClipGround::Prep ClipGround::prepLevel(int k, int64_t ci, int64_t cj) {
    Prep p;
    const int64_t x0 = ci, y0 = cj, x1 = ci + kN, y1 = cj + kN;   // (a whole level: build's own first rectangle)
    p.view = viewFor(k, x0, y0, x1, y1);
    p.rv = rockViewFor(k, x0, y0, x1, y1);
    p.shore = shoreOf(p.view);
    if (p.shore.any) p.shore.bed = bedViewFor(k, x0, y0, x1, y1);
    canopyOf(k, x0, y0, x1, y1, &p.canopy);
    p.ok = true;
    return p;
}

void ClipGround::build(Job &j, Prep *pre) {
    const auto t0 = std::chrono::steady_clock::now();
    const int k = j.level;
    std::vector<uint32_t> &mir = mirror_[k];
    if (mir.empty()) mir.assign(mipOff(kMips), 0u);
    // -- THE CHANGED COLUMNS
    std::vector<WRect> changed;
    buildEdits_ = j.edits ? j.edits.get() : nullptr;
    const int64_t di = j.ci - j.oi, dj = j.cj - j.oj;
    if (!j.force.empty()) {   // AN EDIT: its columns, where the level stands, clipped to its square
        for (const auto &f : j.force) {
            const WRect w{std::max(f[0], j.ci), std::max(f[1], j.cj), std::min(f[2], j.ci + kN), std::min(f[3], j.cj + kN)};
            if (w.x0 < w.x1 && w.y0 < w.y1) changed.push_back(w);
        }
    } else if (!j.hadOld || std::llabs(di) >= kN || std::llabs(dj) >= kN) {
        changed.push_back({j.ci, j.cj, j.ci + kN, j.cj + kN});
    } else {
        if (di > 0) changed.push_back({j.oi + kN, j.cj, j.ci + kN, j.cj + kN});
        if (di < 0) changed.push_back({j.ci, j.cj, j.oi, j.cj + kN});
        const int64_t i0 = std::max(j.ci, j.oi), i1 = std::min(j.ci, j.oi) + kN;   // the columns both cover
        if (dj > 0) changed.push_back({i0, j.oj + kN, i1, j.cj + kN});
        if (dj < 0) changed.push_back({i0, j.cj, i1, j.oj});
    }
    // (three quarters of the cores, 2026-10-10: flying fast, a level-0 build was ~120 ms and
    //  the fine levels fell behind -- "chunks seem to go missing")
    const int threads = std::max(2, int(std::thread::hardware_concurrency()) * 3 / 4);
    std::vector<uint32_t> rowMax(size_t(threads), 0u);
    viewMs_ = texMs_ = mipMs_ = 0.0;
    for (const WRect &r : changed) {
        const auto tv = std::chrono::steady_clock::now();
        // ...READ AHEAD when the caller has (a whole level's square, start's): the same inputs, already in hand
        const bool usePre = pre && pre->ok && changed.size() == 1 && r.x0 == j.ci && r.y0 == j.cj && r.x1 == j.ci + kN &&
                            r.y1 == j.cj + kN;
        Prep own;
        if (!usePre) {   // (its own rectangle, as ever -- a strip as it streams, or a square)
            own.view = viewFor(k, r.x0, r.y0, r.x1, r.y1);
            own.rv = rockViewFor(k, r.x0, r.y0, r.x1, r.y1);
            own.shore = shoreOf(own.view);
            if (own.shore.any) own.shore.bed = bedViewFor(k, r.x0, r.y0, r.x1, r.y1);
            canopyOf(k, r.x0, r.y0, r.x1, r.y1, &own.canopy);
        }
        Prep &in = usePre ? *pre : own;
        const DemTiles::View &view = in.view;   // the tiles it reads, pinned
        const RockTiles::View *rp = in.rv.any ? &in.rv : nullptr;
        Shore &shore = in.shore;
        // THE FAR FOREST over it (levels kCanopyLevel and out), one byte a column
        const std::vector<uint8_t> &canopy = in.canopy;
        const size_t cw = size_t(r.x1 - r.x0);
        const auto tg = std::chrono::steady_clock::now();
        viewMs_ += std::chrono::duration<double, std::milli>(tg - tv).count();
        const int rows = int(r.y1 - r.y0);
        std::vector<std::thread> ts;
        for (int t = 0; t < threads; ++t) {
            const int a = rows * t / threads, b = rows * (t + 1) / threads;
            ts.emplace_back([&, a, b, t] {
                uint32_t mx = 0;
                for (int64_t cj = r.y0 + a; cj < r.y0 + b; ++cj) {
                    uint32_t *row = &mir[size_t(wrapN(cj)) * kN];
                    for (int64_t ci = r.x0; ci < r.x1; ++ci) {
                        uint32_t v = texelAt(k, ci, cj, view, rp, &shore);
                        if (!canopy.empty()) v = withCanopy(v, canopy[size_t(cj - r.y0) * cw + size_t(ci - r.x0)]);
                        row[wrapN(ci)] = v;
                        mx = std::max(mx, texelTop(v));
                    }
                }
                rowMax[size_t(t)] = std::max(rowMax[size_t(t)], mx);
            });
        }
        for (auto &t : ts) t.join();
        texMs_ += std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - tg).count();
    }
    const auto tm = std::chrono::steady_clock::now();
    j.maxH = 0;
    for (uint32_t v : rowMax) j.maxH = std::max(j.maxH, v);
    // -- THE MIPS over the changed rectangles, and what to send of every level
    j.rects.clear();
    j.data.clear();
    uint64_t used = 0;   // bytes of the staging slot written so far
    // ONE RECTANGLE OUT: rows of `src` (a mip `dim` wide) at (rc.x, rc.y), into the
    // staging slot pitched as D3D12 wants it, or into j.data when there is no slot
    // (the load's full slices) or the slot is full (a jump)
    auto put = [&](Rect rc, const uint32_t *src, int dim) {
        const uint32_t pitch = (uint32_t(rc.w) * 4u + 255u) & ~255u;
        const uint64_t at = (used + 511u) & ~uint64_t(511u);
        if (j.stage && at + uint64_t(pitch) * rc.h <= kSlot) {
            rc.at = size_t(at), rc.pitch = pitch;
            for (int yy = 0; yy < rc.h; ++yy)
                std::memcpy(j.stage + at + size_t(yy) * pitch, src + size_t(rc.y + yy) * dim + rc.x, size_t(rc.w) * 4u);
            used = at + uint64_t(pitch) * rc.h;
        } else {
            if (j.stage) {   // the slot is full: everything goes the slow way
                for (Rect &old : j.rects)
                    if (old.pitch) {
                        const size_t a = j.data.size();
                        for (int yy = 0; yy < old.h; ++yy) {
                            const uint32_t *row = reinterpret_cast<const uint32_t *>(j.stage + old.at + size_t(yy) * old.pitch);
                            j.data.insert(j.data.end(), row, row + old.w);
                        }
                        old.at = a, old.pitch = 0;
                    }
                j.stage = nullptr;
            }
            rc.at = j.data.size(), rc.pitch = 0;
            for (int yy = 0; yy < rc.h; ++yy)
                j.data.insert(j.data.end(), src + size_t(rc.y + yy) * dim + rc.x, src + size_t(rc.y + yy) * dim + rc.x + rc.w);
        }
        j.rects.push_back(rc);
    };
    auto emit = [&](int m, const WRect &b) {   // b in WORLD blocks of mip m: split where the slice wraps
        const int dim = kN >> m;
        for (int64_t y = b.y0; y < b.y1;) {
            const int ty = int(((y % dim) + dim) % dim);
            const int64_t yh = std::min<int64_t>(b.y1, y + (dim - ty));
            for (int64_t x = b.x0; x < b.x1;) {
                const int tx = int(((x % dim) + dim) % dim);
                const int64_t xh = std::min<int64_t>(b.x1, x + (dim - tx));
                Rect rc;
                rc.mip = m, rc.x = tx, rc.y = ty, rc.w = int(xh - x), rc.h = int(yh - y);
                put(rc, &mir[mipOff(m)], dim);
                x = xh;
            }
            y = yh;
        }
    };
    for (const WRect &r : changed) emit(0, r);
    for (int m = 1; m < kMips; ++m) {
        const int dim = kN >> m, sd = dim * 2;
        const uint32_t *sp = &mir[mipOff(m - 1)];
        uint32_t *dp = &mir[mipOff(m)];
        const bool fromTexel = m == 1;
        for (const WRect &r : changed) {
            const int64_t s = int64_t(1) << m;
            const WRect b{floorDivI(r.x0, s), floorDivI(r.y0, s), ceilDivI(r.x1, s), ceilDivI(r.y1, s)};
            // ON EVERY CORE the build's columns use (2026-10-10: the mips were ~45 ms of a ~120 ms
            // level-0 build, on one thread); a small rectangle stays on this one
            auto rowsOf = [&](int a, int e) {
                for (int64_t by = b.y0 + a; by < b.y0 + e; ++by)
                    for (int64_t bx = b.x0; bx < b.x1; ++bx) {
                        const int tx = int(((bx % dim) + dim) % dim), ty = int(((by % dim) + dim) % dim);
                        auto v = [&](int dx, int dy) {
                            const uint32_t t = sp[size_t((2 * ty + dy) % sd) * sd + size_t((2 * tx + dx) % sd)];
                            return fromTexel ? mipOfTexel(t) : t;
                        };
                        dp[size_t(ty) * dim + tx] = mipMax(mipMax(v(0, 0), v(1, 0)), mipMax(v(0, 1), v(1, 1)));
                    }
            };
            const int nRows = int(b.y1 - b.y0);
            if (int64_t(nRows) * (b.x1 - b.x0) > 32768 && threads > 1) parallelRows(nRows, threads, rowsOf);
            else rowsOf(0, nRows);
            // the fine mips by their changed rectangles; the small ones whole, below
            if (m < kWholeMip) emit(m, b);
        }
        // A SMALL MIP GOES WHOLE, in one call: Falcor's upload costs per CALL,
        // not per byte (measured: ~100 rectangle uploads a strip took 2.8 ms,
        // as long as the 22 MB slice had) -- and 128 x 128 is 64 KB
        if (m >= kWholeMip) {
            Rect rc;
            rc.mip = m, rc.x = 0, rc.y = 0, rc.w = dim, rc.h = dim;
            put(rc, dp, dim);
        }
    }
    j.ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count();
    mipMs_ = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - tm).count();
    static const bool kBuildProf = std::getenv("V2_CLIP_UPPROF") != nullptr;
    if (kBuildProf)
        std::printf("clipbuild: level %d  %zu rect(s)  view %.1f  columns %.1f  mips+rects %.1f  = %.1f ms\n", k,
                    changed.size(), viewMs_, texMs_, mipMs_, j.ms);
    // V2_CLIP_VERIFY=1 (a TEST, slow): the whole level built again from scratch
    // and every column and every mip block INSIDE the level compared with the
    // mirror the strips keep -- the wrap, the strips and the mips proved alike
    static const bool kVerify = std::getenv("V2_CLIP_VERIFY") != nullptr;
    if (kVerify && j.hadOld) {
        size_t bad = 0, checked = 0;
        std::vector<uint32_t> fresh(size_t(kN) * kN);
        const DemTiles::View whole = viewFor(k, j.ci, j.cj, j.ci + kN, j.cj + kN);
        const RockTiles::View wr = rockViewFor(k, j.ci, j.cj, j.ci + kN, j.cj + kN);
        Shore wsh = shoreOf(whole);
        if (wsh.any) wsh.bed = bedViewFor(k, j.ci, j.cj, j.ci + kN, j.cj + kN);
        std::vector<uint8_t> wcan;
        canopyOf(k, j.ci, j.cj, j.ci + kN, j.cj + kN, &wcan);
        for (int jj = 0; jj < kN; ++jj)
            for (int ii = 0; ii < kN; ++ii) {
                uint32_t v = texelAt(k, j.ci + ii, j.cj + jj, whole, wr.any ? &wr : nullptr, &wsh);
                if (!wcan.empty()) v = withCanopy(v, wcan[size_t(jj) * kN + size_t(ii)]);
                fresh[size_t(jj) * kN + ii] = v;
                ++checked;
                if (mir[size_t(wrapN(j.cj + jj)) * kN + size_t(wrapN(j.ci + ii))] != v) ++bad;
            }
        // the mips: a block wholly inside the level must equal the fresh max
        std::vector<uint32_t> cur(fresh.size());
        for (size_t q = 0; q < fresh.size(); ++q) cur[q] = mipOfTexel(fresh[q]);
        int cd = kN;
        for (int m = 1; m < kMips; ++m) {
            const int nd = cd / 2;
            std::vector<uint32_t> nx(size_t(nd) * nd);
            for (int y = 0; y < nd; ++y)
                for (int x = 0; x < nd; ++x)
                    nx[size_t(y) * nd + x] = mipMax(mipMax(cur[size_t(2 * y) * cd + 2 * x], cur[size_t(2 * y) * cd + 2 * x + 1]),
                                                    mipMax(cur[size_t(2 * y + 1) * cd + 2 * x], cur[size_t(2 * y + 1) * cd + 2 * x + 1]));
            // the level's blocks at mip m whose 2^m columns all lie inside it
            const int64_t s = int64_t(1) << m, dim = kN >> m;
            const int64_t b0i = ceilDivI(j.ci, s), b1i = floorDivI(j.ci + kN, s);
            const int64_t b0j = ceilDivI(j.cj, s), b1j = floorDivI(j.cj + kN, s);
            for (int64_t by = b0j; by < b1j; ++by)
                for (int64_t bx = b0i; bx < b1i; ++bx) {
                    // the fresh pyramid is in the level's own frame: only aligned blocks match it
                    if ((j.ci % s) != 0 || (j.cj % s) != 0) continue;
                    const int64_t lx = bx - j.ci / s, ly = by - j.cj / s;
                    if (lx < 0 || ly < 0 || lx >= nd || ly >= nd) continue;
                    ++checked;
                    const uint32_t got = mir[mipOff(m) + size_t(((by % dim) + dim) % dim) * dim + size_t(((bx % dim) + dim) % dim)];
                    if (got != nx[size_t(ly) * nd + size_t(lx)]) ++bad;
                }
            cur.swap(nx);
            cd = nd;
        }
        std::printf("clipverify: level %d corner (%lld, %lld): %zu of %zu texels and blocks wrong\n", k,
                    (long long)j.ci, (long long)j.cj, bad, checked);
        std::fflush(stdout);
    }
}

// ON THE MAIN THREAD: the changed rectangles only, then the level's new corner
// -- in the same frame, so the walk never reads a corner its texels are not at.
// VULKAN: every rectangle by the compute copy, from the staging slot or -- a rectangle of Job::data -- from a
// buffer of the job's own (Falcor keeps it alive until the GPU is done with it). The same texels, the same mips.
void ClipGround::uploadVk(Falcor::RenderContext *ctx, const Job &j) {
    if (!vkCopy_) vkCopy_ = Falcor::ComputePass::create(device_, "v1/shaders/ClipUpload.cs.slang", "main");
    Falcor::ref<Falcor::Buffer> cpu;
    if (!j.data.empty())
        cpu = device_->createBuffer(j.data.size() * sizeof(uint32_t), Falcor::ResourceBindFlags::ShaderResource,
                                    Falcor::MemoryType::DeviceLocal, j.data.data());
    auto var = vkCopy_->getRootVar();
    for (const Rect &rc : j.rects) {
        if (rc.w <= 0 || rc.h <= 0) continue;
        const bool staged = rc.pitch != 0;
        if (!staged && !cpu) continue;
        var["gSrc"] = staged ? stageBuf_ : cpu;
        var["gDst"].setUav(tex->getUAV(uint32_t(rc.mip), uint32_t(j.level), 1));
        var["gClipUploadCB"]["gOffset"] = staged ? uint32_t(j.stageOff + rc.at) : uint32_t(rc.at * sizeof(uint32_t));
        var["gClipUploadCB"]["gPitch"] = staged ? rc.pitch : uint32_t(rc.w) * uint32_t(sizeof(uint32_t));
        var["gClipUploadCB"]["gAt"] = Falcor::uint2(uint32_t(rc.x), uint32_t(rc.y));
        var["gClipUploadCB"]["gSize"] = Falcor::uint2(uint32_t(rc.w), uint32_t(rc.h));
        vkCopy_->execute(ctx, uint32_t(rc.w), uint32_t(rc.h), 1);
    }
}

void ClipGround::upload(Falcor::RenderContext *ctx, const Job &j) {
    const auto t0 = std::chrono::steady_clock::now();
    double firstMs = 0.0;
    bool barrier = false;
    if (vk_) uploadVk(ctx, j);
    // -- THE SLOW WAY'S RECTANGLES THROUGH AN UPLOAD BUFFER OF OUR OWN (user 2026-11-13: "earth.bat just crashed....
    //    investigate" -- ACCESS_VIOLATION in gfx.dll + 0x24043, inside Falcor's updateSubresourceData -> gfx's
    //    uploadTextureData, from this function at 21:13 and the same address at 17:26, both a few seconds after a re-base
    //    in fast flight, when the staging slot was taken or full and the job went the slow way). Those rows now go into one
    //    Upload-heap buffer, pitched as D3D12 wants, and are copied by CopyTextureRegion exactly as a staged rectangle is;
    //    gfx's transient upload heap is no longer in the path. (Falcor releases the buffer after the GPU is done with it.)
    //    V2_CLIP_GFX_UPLOAD=1: the old way, for an A/B.
    static const bool kGfxUpload = std::getenv("V2_CLIP_GFX_UPLOAD") != nullptr;
    Falcor::ref<Falcor::Buffer> own;
    std::vector<uint64_t> ownAt(j.rects.size(), 0);
    if (!vk_ && !kGfxUpload) {
        uint64_t need = 0;
        for (size_t q = 0; q < j.rects.size(); ++q) {
            const Rect &rc = j.rects[q];
            if (rc.pitch || rc.w <= 0 || rc.h <= 0) continue;
            ownAt[q] = (need + 511u) & ~uint64_t(511u);
            need = ownAt[q] + uint64_t((uint32_t(rc.w) * 4u + 255u) & ~255u) * uint64_t(rc.h);
        }
        if (need > 0) {
            own = device_->createBuffer(size_t(need), Falcor::ResourceBindFlags::None, Falcor::MemoryType::Upload);
            uint8_t *p = own ? static_cast<uint8_t *>(own->map()) : nullptr;
            if (p) {
                for (size_t q = 0; q < j.rects.size(); ++q) {
                    const Rect &rc = j.rects[q];
                    if (rc.pitch || rc.w <= 0 || rc.h <= 0) continue;
                    const size_t pitch = (size_t(rc.w) * 4u + 255u) & ~size_t(255u);
                    for (int yy = 0; yy < rc.h; ++yy)
                        std::memcpy(p + ownAt[q] + size_t(yy) * pitch, &j.data[rc.at + size_t(yy) * size_t(rc.w)], size_t(rc.w) * 4u);
                }
                own->unmap();
            } else {
                own = nullptr;   // (could not map: the old way below)
            }
        }
    }
    for (size_t q = 0; q < j.rects.size() && !vk_; ++q) {
        const Rect &rc = j.rects[q];
        if (rc.w <= 0 || rc.h <= 0) continue;   // (nothing to send -- and a zero size is no copy to record)
        if (!rc.pitch && own) {
            if (!barrier) ctx->resourceBarrier(tex.get(), Falcor::Resource::State::CopyDest), barrier = true;
            ID3D12GraphicsCommandList *cmd = ctx->getLowLevelData()->getCommandBufferNativeHandle().as<ID3D12GraphicsCommandList *>();
            D3D12_TEXTURE_COPY_LOCATION dst = {};
            dst.pResource = tex->getNativeHandle().as<ID3D12Resource *>();
            dst.Type = D3D12_TEXTURE_COPY_TYPE_SUBRESOURCE_INDEX;
            dst.SubresourceIndex = uint32_t(rc.mip) + uint32_t(j.level) * uint32_t(kMips);
            D3D12_TEXTURE_COPY_LOCATION src = {};
            src.pResource = own->getNativeHandle().as<ID3D12Resource *>();
            src.Type = D3D12_TEXTURE_COPY_TYPE_PLACED_FOOTPRINT;
            src.PlacedFootprint.Offset = ownAt[q];
            src.PlacedFootprint.Footprint.Format = DXGI_FORMAT_R32_UINT;
            src.PlacedFootprint.Footprint.Width = uint32_t(rc.w);
            src.PlacedFootprint.Footprint.Height = uint32_t(rc.h);
            src.PlacedFootprint.Footprint.Depth = 1;
            src.PlacedFootprint.Footprint.RowPitch = (uint32_t(rc.w) * 4u + 255u) & ~255u;
            cmd->CopyTextureRegion(&dst, uint32_t(rc.x), uint32_t(rc.y), 0, &src, nullptr);
        } else if (rc.pitch) {
            // FROM THE STAGING SLOT: a copy recorded, nothing copied here
            if (!barrier) ctx->resourceBarrier(tex.get(), Falcor::Resource::State::CopyDest), barrier = true;
            ID3D12GraphicsCommandList *cmd = ctx->getLowLevelData()->getCommandBufferNativeHandle().as<ID3D12GraphicsCommandList *>();
            D3D12_TEXTURE_COPY_LOCATION dst = {};
            dst.pResource = tex->getNativeHandle().as<ID3D12Resource *>();
            dst.Type = D3D12_TEXTURE_COPY_TYPE_SUBRESOURCE_INDEX;
            dst.SubresourceIndex = uint32_t(rc.mip) + uint32_t(j.level) * uint32_t(kMips);
            D3D12_TEXTURE_COPY_LOCATION src = {};
            src.pResource = stageBuf_->getNativeHandle().as<ID3D12Resource *>();
            src.Type = D3D12_TEXTURE_COPY_TYPE_PLACED_FOOTPRINT;
            src.PlacedFootprint.Offset = j.stageOff + rc.at;
            src.PlacedFootprint.Footprint.Format = DXGI_FORMAT_R32_UINT;
            src.PlacedFootprint.Footprint.Width = uint32_t(rc.w);
            src.PlacedFootprint.Footprint.Height = uint32_t(rc.h);
            src.PlacedFootprint.Footprint.Depth = 1;
            src.PlacedFootprint.Footprint.RowPitch = rc.pitch;
            cmd->CopyTextureRegion(&dst, uint32_t(rc.x), uint32_t(rc.y), 0, &src, nullptr);
        } else {
            ctx->updateSubresourceData(tex.get(), tex->getSubresourceIndex(uint32_t(j.level), uint32_t(rc.mip)),
                                       &j.data[rc.at], Falcor::uint3(uint32_t(rc.x), uint32_t(rc.y), 0u),
                                       Falcor::uint3(uint32_t(rc.w), uint32_t(rc.h), 1u));
        }
        if (q == 0) firstMs = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count();
    }
    static const bool kUpProf = std::getenv("V2_CLIP_UPPROF") != nullptr;
    if (kUpProf) {
        std::printf("clipup: level %d  %zu rects  %.0f KB  first %.2f ms  all %.2f ms\n", j.level, j.rects.size(),
                    j.data.size() * 4.0 / 1024.0, firstMs,
                    std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count());
    }
    cornerI[j.level] = j.ci;
    cornerJ[j.level] = j.cj;
    built[j.level] = true;
    if (j.level == 0) ++level0Gen;   // (new 10 cm columns: the swaying grass picks again -- TreeStream::grassUpdate)
    maxH = std::max(maxH, j.maxH);
    const double ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count();
    uploadMs += ms;
    uploadWorstMs = std::max(uploadWorstMs, ms);
    for (const Rect &rc : j.rects) uploadBytes += size_t(rc.w) * size_t(rc.h) * 4u;
    ++uploads;
    ++regens;
    genMs += j.ms;
    genWorstMs = std::max(genWorstMs, j.ms);
}

// WHERE LEVEL k SHOULD BE: its corner on kStep columns of the world grid, the
// eye in the middle; asked for once the eye is 1.25 steps off the middle (the
// quarter is the hysteresis: walking to and fro over a line moves nothing).
bool ClipGround::wantCorner(int k, const Vec3 &eye, int64_t *ci, int64_t *cj) const {
    const double s = cellM(k);
    const double ex = (originX + eye.x) / s, ez = (originZ + eye.z) / s;
    if (built[k]) {
        const double cx = double(cornerI[k]) + kN * 0.5, cz = double(cornerJ[k]) + kN * 0.5;
        if (std::abs(ex - cx) < kStep * 1.25 && std::abs(ez - cz) < kStep * 1.25) return false;
    }
    *ci = int64_t(std::floor((ex - kN * 0.5) / kStep + 0.5)) * kStep;
    *cj = int64_t(std::floor((ez - kN * 0.5) / kStep + 0.5)) * kStep;
    return !built[k] || *ci != cornerI[k] || *cj != cornerJ[k];
}

void ClipGround::start(const Falcor::ref<Falcor::Device> &device, Falcor::RenderContext *ctx, const Vec3 &eye) {
    beginStart(device, eye);
    finishStart(ctx);
}

void ClipGround::beginStart(const Falcor::ref<Falcor::Device> &device, const Vec3 &eye) {
    if (!ok) return;
    tiles_.prefetchWait(originX + eye.x, originZ + eye.z, 30.0);   // (a streamed map: the spawn's tiles all at once first)
    device_ = device;
    vk_ = device->getType() == Falcor::Device::Type::Vulkan;   // ...the compute copy, see uploadVk
    tex = device->createTexture2D(kN, kN, Falcor::ResourceFormat::R32Uint, kLevels, kMips, nullptr,
                                  vk_ ? Falcor::ResourceBindFlags::ShaderResource | Falcor::ResourceBindFlags::UnorderedAccess
                                      : Falcor::ResourceBindFlags::ShaderResource);
    tex->setName("v2::clipGround");
    stageBuf_ = device->createBuffer(kSlot * kSlots,
                                     vk_ ? Falcor::ResourceBindFlags::ShaderResource : Falcor::ResourceBindFlags::None,
                                     Falcor::MemoryType::Upload);
    if (stageBuf_) {
        stageBuf_->setName("v2::clipStaging");
        stagePtr_ = static_cast<uint8_t *>(stageBuf_->map());
    }
    {
        pinNear(originX + eye.x, originZ + eye.z);
    }
    // EVERY LEVEL BEFORE THE FIRST FRAME -- each level's inputs read on a task of its own, all at once (the boot pass,
    // 2026-10-14: the tiles, the shore and the bed were 3.0 of the 4.4 s, one level after another on one core), the
    // columns filled level by level as they arrive (build's own threads) -- all of it on a task, while the load does
    // other work; finishStart uploads them in order
    startT0_ = std::chrono::steady_clock::now();
    startEye_ = eye;
    startJobs_ = std::async(std::launch::async, [this, eye] {
        std::vector<Job> jobs(kLevels);
        std::future<Prep> preps[kLevels];
        for (int k = 0; k < kLevels; ++k) {
            jobs[size_t(k)].level = k;
            wantCorner(k, eye, &jobs[size_t(k)].ci, &jobs[size_t(k)].cj);
            preps[k] = std::async(std::launch::async, [this, k, ci = jobs[size_t(k)].ci, cj = jobs[size_t(k)].cj] { return prepLevel(k, ci, cj); });
        }
        for (int k = 0; k < kLevels; ++k) {
            Prep p = preps[k].get();
            build(jobs[size_t(k)], &p);
        }
        return jobs;
    });
}

void ClipGround::finishStart(Falcor::RenderContext *ctx) {
    if (!ok || !startJobs_.valid()) return;
    const auto t0 = startT0_;
    const Vec3 eye = startEye_;
    {
        std::vector<Job> jobs = startJobs_.get();
        for (Job &j : jobs) upload(ctx, j);
    }
    std::printf("  clip     %d levels built in %.2f s (tallest %.1f m); then %d-column steps, the strip only\n",
                kLevels, std::chrono::duration<double>(std::chrono::steady_clock::now() - t0).count(), maxH * kCell0,
                kStep);
    // V2_TEXEL_PROBE=x0,z0,x1,z1,step (a MEASURING switch, WORLD m): every level's STORED column top (its mirror) beside a
    // fresh texelAt of the same column and the DEM's own height, on a grid -- where a level's data is wrong, and which
    // (the flat sheet at Diablo Dam, 2026-11-18)
    if (const char *tp = std::getenv("V2_TEXEL_PROBE")) {
        double x0 = 0, z0 = 0, x1 = 0, z1 = 0, st = 50;
        if (std::sscanf(tp, "%lf,%lf,%lf,%lf,%lf", &x0, &z0, &x1, &z1, &st) == 5)
            for (double z = z0; z <= z1 + 1e-6; z += st)
                for (double x = x0; x <= x1 + 1e-6; x += st) {
                    std::printf("probe (%7.1f, %7.1f) dem %7.2f |", x, z, double(nearHeightM(x, z)));
                    for (int k = 0; k < 5; ++k) {
                        const int64_t ci = int64_t(std::floor(x / double(cellM(k)))), cj = int64_t(std::floor(z / double(cellM(k))));
                        if (mirror_[k].empty() || ci < cornerI[k] || cj < cornerJ[k] || ci >= cornerI[k] + kN || cj >= cornerJ[k] + kN) {
                            std::printf("  L%d --", k);
                            continue;
                        }
                        const uint32_t mv = mirror_[k][size_t(wrapN(cj)) * kN + size_t(wrapN(ci))];
                        const DemTiles::View v = viewFor(k, ci - 64, cj - 64, ci + 64, cj + 64);
                        Shore sh = shoreOf(v);
                        if (sh.any) sh.bed = bedViewFor(k, ci - 64, cj - 64, ci + 64, cj + 64);
                        const uint32_t fv = texelAt(k, ci, cj, v, nullptr, &sh);
                        std::printf("  L%d %7.2f/%7.2f%s", k, double(texelTop(mv)) * kCell0, double(texelTop(fv)) * kCell0,
                                    texelWet(mv) ? "w" : " ");
                    }
                    std::printf("\n");
                }
        std::fflush(stdout);
    }
    if (std::getenv("V2_MOSS_PROBE"))
        std::printf("  moss     fir share at the eye %.2f; level 0: %llu columns in a fir stand, %llu moss\n",
                    double(firAt(originX + eye.x, originZ + eye.z)), (unsigned long long)gMossProbe[0].load(),
                    (unsigned long long)gMossProbe[1].load());
    regens = 0, uploads = 0, uploadBytes = 0;
    genMs = genWorstMs = uploadMs = uploadWorstMs = 0.0;
    worker_ = std::thread([this] { workerLoop(); });
}

void ClipGround::workerLoop() {
    for (;;) {
        Job j;
        {
            std::unique_lock<std::mutex> l(mu_);
            cv_.wait(l, [&] { return quit_ || ask_.level >= 0; });
            if (quit_) return;
            j.level = ask_.level, j.hadOld = ask_.hadOld;
            j.oi = ask_.oi, j.oj = ask_.oj, j.ci = ask_.ci, j.cj = ask_.cj;
            j.stage = ask_.stage, j.stageOff = ask_.stageOff;
            j.force = std::move(ask_.force);
            j.edits = ask_.edits;
            ask_.force.clear();
            ask_.level = -1;
        }
        build(j);
        std::lock_guard<std::mutex> l(mu_);
        done_ = std::move(j);
    }
}

void ClipGround::update(Falcor::RenderContext *ctx, const Vec3 &eye) {
    if (!ok || !tex) return;
    ++frame_;
    settled = false;
    {   // THE PLAYER'S WINDOW, re-pinned as the eye nears its edge -- on a worker
        const double ex = originX + eye.x, ez = originZ + eye.z;
        tiles_.prefetch(ex, ez);   // (a streamed map's tiles round the eye and ahead of it, fetched in the background)
        tiles_.setEye(ex, ez);     // (...and a map on disk's warming, nearest the eye first -- DemTiles::setEye)
        if (nearPending_.valid() && nearPending_.wait_for(std::chrono::seconds(0)) == std::future_status::ready)
            installNear(nearPending_.get());
        const NearWin *w = nearRaw_.load(std::memory_order_acquire);
        if (!w) {
            pinNear(ex, ez);   // none yet: there is nothing to walk on until there is
        } else if (!nearPending_.valid() &&
                   (std::abs(ex - w->x) > kNearHalfM - kNearEdgeM || std::abs(ez - w->z) > kNearHalfM - kNearEdgeM)) {
            nearPending_ = std::async(std::launch::async, [this, ex, ez] { return buildNear(ex, ez); });
        }
    }
    Job fin;
    {
        std::lock_guard<std::mutex> l(mu_);
        if (done_.level >= 0) {
            fin = std::move(done_);
            done_ = Job{};
            busy_ = false;
            doneSlot_ = askSlot_;
        }
    }
    if (fin.level >= 0) {
        upload(ctx, fin);
        if (doneSlot_ >= 0) slotFrame_[doneSlot_] = frame_;   // its copies are recorded now
    }
    // THE MOST OVERDUE LEVEL GOES FIRST -- how far off its centre the eye is, as
    // a share of the level's width. Finest-first starved the middle levels at
    // speed (the fine ones are always stale at 300 m/s): the eye ran off a
    // 3 km level and the sky showed through the gap.
    // NEW TEXEL RULES REACH A RUNNING GAME (blink): this function swapped in
    // mid-run (frame_ already past the start) rebuilds every level once, whole,
    // where it stands -- a fresh launch builds them all with the new rules anyway
    if (!refreshInit_) {   // (the first update: a code swap mid-run repaints all, as it always did)
        refreshInit_ = true;
        if (frame_ > 2) refreshMask_ |= (1u << kLevels) - 1u;
    }
    // THE WHOLE-MAP LAKES, AGAIN AFTER A CODE SWAP (2026-11-28): gLakeReach is this file's static, and a blink reload brings a
    // fresh, empty one -- every reach, tread and one-level rule then fell back to its default until the next launch. Made
    // again here the frame it is missing (a few ms, once); the repaint below follows the new rules' version as before
    gClipActive = this;   // (easedGroundM's ground -- a code swap brings a fresh, empty file static)
    bool lakesNew = false;
    if (!gLakeReach && ok) buildLakeReach(), lakesNew = true;
    // THE MAP ITSELF, LIVE (user 2026-11-30: "cant you figure out how we can compile changes to map data live in blink"):
    // with V2_MAP_WATCH (or the live watcher's V2_SHOT_WATCH) the .vbdem and .vbcov named on the command line are looked
    // at once a second; changed, and the same a second later (done being written), they are baked on a worker to a NEW
    // tile file (.vbtile.live1 / .live2 in turn -- the one in use is open), which then takes the old one's place
    // (DemTiles::reopenLocal) and everything is made again from it as for new water rules below: the bodies, every level,
    // the walk's window, the ground mesh, what stands on the ground. A changed size or datum is refused (a relaunch).
    // The next launch bakes the .vbtile itself again (the .vbdem is newer), as ever
    bool mapNew = false;
    {
        static const bool kMapWatch = std::getenv("V2_MAP_WATCH") || std::getenv("V2_SHOT_WATCH");
        static std::string base;
        static std::filesystem::file_time_type seen{}, pending{};
        static bool init = false;
        static int tick = 0, gen = 0;
        static std::future<std::string> job;
        if (kMapWatch && ok && !tiles_.remote()) {
            // (THE MAP --clip-dem NAMES -- 2026-12-02: dryListPath takes the command line's FIRST ".vbdem", and earth.bat's
            //  --places "north cascades=C:\...\dia100.vbdem" comes first: "cascades=C:\..." -- the watch never saw a change)
            if (base.empty() || base.find('=') != std::string::npos) {
                const char *cl = GetCommandLineA();
                const std::string s = cl ? cl : "";
                const size_t k = s.find("--clip-dem ");
                if (k != std::string::npos) {
                    size_t b = k + 11;
                    while (b < s.size() && (s[b] == ' ' || s[b] == '"')) ++b;
                    const size_t e = s.find(".vbdem", b);
                    if (e != std::string::npos) base = s.substr(b, e - b);
                } else {
                    const std::string dry = dryListPath();
                    if (dry.size() > 6) base = dry.substr(0, dry.size() - 6);
                }
            }
            if (!base.empty() && !job.valid() && ++tick >= 60) {
                tick = 0;
                std::error_code e1, e2;
                const auto td = std::filesystem::last_write_time(base + ".vbdem", e1), tc = std::filesystem::last_write_time(base + ".vbcov", e2);
                std::error_code e3;   // (...and <map>.vbtile.patch, tools/vbtpatch's one square made again: it is taken as it is)
                const auto tp = std::filesystem::last_write_time(base + ".vbtile.patch", e3);
                const auto t = std::max(e2 ? td : std::max(td, tc), e3 ? td : tp);
                if (!e1) {
                    if (!init) seen = pending = t, init = true;
                    else if (t != seen && t == pending) {
                        seen = t;
                        const std::string dem = base + ".vbdem", cov = base + ".vbcov", out = base + ((++gen & 1) ? ".vbtile.live1" : ".vbtile.live2");
                        std::printf("  map      %s changed -- baking it again (live)\n", dem.c_str());
                        std::fflush(stdout);
                        const std::string patch = base + ".vbtile.patch";
                        job = std::async(std::launch::async, [dem, cov, out, patch] {
                            std::error_code pe;
                            if (std::filesystem::exists(patch, pe)) return patch;   // (made by tools/vbtpatch: no bake)
                            // (NEVER THE WHOLE 100 km HERE -- DemTiles::bake holds the map in RAM twice over, ~80 GB: past
                            //  ~4 GB of .vbdem the change goes in through tools/vbtpatch, one square)
                            if (std::filesystem::file_size(dem, pe) > (4ull << 30)) return std::string("!too big to bake live -- use tools/vbtpatch (one square)");
                            std::string e;
                            return DemTiles::bake(dem, cov, out, kFloorM, &e) ? out : std::string("!") + e;
                        });
                    } else pending = t;
                }
            }
            if (job.valid() && job.wait_for(std::chrono::seconds(0)) == std::future_status::ready) {
                const std::string out = job.get();
                std::string e;
                if (!out.empty() && out[0] == '!') std::printf("  map      the live bake failed: %s\n", out.c_str() + 1);
                else if (!tiles_.reopenLocal(out, &e)) std::printf("  map      not taken live: %s\n", e.c_str());
                else {
                    buildLakeReach();
                    lakesNew = mapNew = true;
                    std::printf("  map      %s taken live -- the ground, the water and what stands on it made again\n", out.c_str());
                }
                std::fflush(stdout);
            }
        }
    }
    // (...or the new water's beds switched mid-game -- setPondTerraces)
    if (gWaterRulesSeen20261012 != kWaterRulesVer || gTerraceRepaint.exchange(false) || mapNew) {   // new water rules swapped in: repaint, re-pin
        gWaterRulesSeen20261012 = kWaterRulesVer;
        // (...THE BODIES AND THEIR LEVELS MADE AGAIN TOO -- the live watcher, user 2026-11-30: a change to how water is
        //  grouped or levelled shows in the running game, not only at the next launch)
        if (ok && !lakesNew && frame_ > 2) buildLakeReach();
        if (frame_ > 2) gWaterStampPending = true;   // (see waterRulesStamp)
        if (frame_ > 2) {
            refreshMask_ |= (1u << kLevels) - 1u;
            const double ex = originX + eye.x, ez = originZ + eye.z;
            if (!nearPending_.valid())
                nearPending_ = std::async(std::launch::async, [this, ex, ez] { return buildNear(ex, ez); });
        }
    }
    uint32_t &refresh = refreshMask_;   // ...and repaintAll asks the same (the WORLD box's grass and water)
    // AN EDIT FIRST: the dug columns rebuilt where level 0 stands (a few columns,
    // through the same worker, mirror and mips as any strip)
    if (!busy_ && built[0]) {
        std::vector<std::array<int64_t, 4>> rects;
        std::shared_ptr<const EditMap> snap;
        {
            std::lock_guard<std::mutex> l(editMu_);
            rects.swap(editRects_);
            snap = editsShared_;
        }
        if (!rects.empty()) {
            std::lock_guard<std::mutex> l(mu_);
            ask_.level = 0, ask_.ci = cornerI[0], ask_.cj = cornerJ[0];
            ask_.hadOld = true, ask_.oi = cornerI[0], ask_.oj = cornerJ[0];
            ask_.force = std::move(rects);
            ask_.edits = snap;
            ask_.stage = nullptr;   // a few columns: the slow path's copy is nothing
            askSlot_ = -1;
            busy_ = true;
            cv_.notify_one();
        }
    }
    // -- AHEAD OF THE EYE (2026-10-10, user: "when flying really fast over the terrain, chunks
    //    seem to go missing briefly"): a level-0 build takes ~100 ms, and at 600 m/s the eye
    //    left its fine levels before they caught up -- the coarse ground showed through,
    //    blurred and blocky. Each level is centred where the eye will be: its move a frame,
    //    eased, times 15 frames, at most 30% of the level across (so the eye stays well in).
    {
        const double dx = double(eye.x) - lastEyeX_, dz = double(eye.z) - lastEyeZ_;
        if (haveEye_ && dx * dx + dz * dz < 500.0 * 500.0)   // (a re-base moves the eye kRebaseM: not motion)
            leadX_ += (dx - leadX_) * 0.2, leadZ_ += (dz - leadZ_) * 0.2;
        lastEyeX_ = eye.x, lastEyeZ_ = eye.z, haveEye_ = true;
        // V2_CLIP_UPPROF: how far off its levels' middles the eye is (0 middle, 0.5 the edge)
        static const bool kProf = std::getenv("V2_CLIP_UPPROF") != nullptr;
        if (kProf && frame_ % 60 == 0) {
            double off[3] = {};
            for (int k = 0; k < 3; ++k)
                if (built[k]) {
                    const double s = cellM(k);
                    off[k] = std::max(std::abs((originX + eye.x) / s - (double(cornerI[k]) + kN * 0.5)),
                                      std::abs((originZ + eye.z) / s - (double(cornerJ[k]) + kN * 0.5))) / kN;
                }
            std::printf("cliplag: level 0 %.2f  1 %.2f  2 %.2f%c", off[0], off[1], off[2], 10);
        }
    }
    if (!busy_) {
        int best = -1, edge = -1;
        double worst = 0.0;
        int64_t bi = 0, bj = 0, ei = 0, ej = 0;
        for (int k = 0; k < kLevels; ++k) {
            int64_t ci = 0, cj = 0;
            Vec3 ahead = eye;
            {
                static const bool kLead = !(std::getenv("V2_CLIP_LEAD") && std::atoi(std::getenv("V2_CLIP_LEAD")) == 0);   // the A/B
                double lx = kLead ? leadX_ * 15.0 : 0.0, lz = kLead ? leadZ_ * 15.0 : 0.0;
                const double cap = 0.3 * double(kN) * double(cellM(k)), l = std::sqrt(lx * lx + lz * lz);
                if (l > cap) lx *= cap / l, lz *= cap / l;
                ahead.x += float(lx), ahead.z += float(lz);
            }
            if (!wantCorner(k, ahead, &ci, &cj)) continue;
            double off = 1e9;   // never built: first of all
            if (built[k]) {
                const double s = cellM(k);
                const double ex = (originX + eye.x) / s - (double(cornerI[k]) + kN * 0.5);
                const double ez = (originZ + eye.z) / s - (double(cornerJ[k]) + kN * 0.5);
                off = std::max(std::abs(ex), std::abs(ez)) / kN;
            }
            if (best < 0 || off > worst) best = k, worst = off, bi = ci, bj = cj;
            // ...BUT A LEVEL THE EYE IS AT THE EDGE OF, OR OUT OF, GOES COARSEST FIRST (2026-10-10,
            // flying at 600 m/s): "most off-centre" was always level 0, the one that can never
            // catch up at that speed (a ~130 ms build for every ~13 m), so levels 1 and 2 starved
            // too and the eye stood in level 3's 80 cm columns. Re-centring the coarsest stranded
            // level first keeps the eye inside a fine level, and the finer ones follow as it slows.
            if (off > 0.45 && off < 1e8 && (edge < 0 || k > edge)) edge = k, ei = ci, ej = cj;
        }
        if (edge >= 0) best = edge, bi = ei, bj = ej;
        if (best < 0 && !refresh && !nearPending_.valid()) {
            std::lock_guard<std::mutex> le(editMu_);
            settled = editRects_.empty();
        }
        if (best < 0 && refresh) {   // nothing overdue: one level repainted whole, where it is
            for (int k = 0; k < kLevels; ++k)
                if ((refresh >> k) & 1u) {
                    if (built[k]) best = k, bi = cornerI[k], bj = cornerJ[k];
                    else refresh &= ~(1u << k);
                    break;
                }
        }
        if (best >= 0) {
            const bool whole = (refresh >> best) & 1u;
            refresh &= ~(1u << best);
            std::lock_guard<std::mutex> l(mu_);
            ask_.level = best, ask_.ci = bi, ask_.cj = bj;
            {
                std::lock_guard<std::mutex> le(editMu_);
                ask_.edits = editsShared_;   // a strip built later still holds what was dug
            }
            ask_.hadOld = built[best] && !whole, ask_.oi = cornerI[best], ask_.oj = cornerJ[best];
            // A STAGING SLOT for it, if the oldest is free (its copies kSlotLagFrames behind)
            ask_.stage = nullptr;
            const int sl = nextSlot_;
            // (V2_CLIP_NOSTAGE=1, a TEST knob: no slot ever -- every job the slow way, through upload()'s own buffer)
            static const bool kNoStage = std::getenv("V2_CLIP_NOSTAGE") != nullptr;
            if (stagePtr_ && !kNoStage && frame_ >= slotFrame_[sl] + kSlotLagFrames) {
                ask_.stage = stagePtr_ + uint64_t(sl) * kSlot;
                ask_.stageOff = uint64_t(sl) * kSlot;
                slotFrame_[sl] = ~0ull >> 1;   // in use until its copies are recorded
                askSlot_ = sl;
                nextSlot_ = (nextSlot_ + 1) % kSlots;
            } else {
                askSlot_ = -1;
            }
            busy_ = true;
            cv_.notify_one();
        }
    }
    // GROUND MISSING: a level whose square no longer holds the eye (it outran the worker)
    lagLevels = 0;
    for (int k = 0; k < kLevels; ++k) {
        const double s = cellM(k);
        const double ex = (originX + eye.x) / s - double(cornerI[k]), ez = (originZ + eye.z) / s - double(cornerJ[k]);
        if (ex < 0.0 || ez < 0.0 || ex >= kN || ez >= kN) ++lagLevels;
    }
}

void ClipGround::rebase(double dx, double dz) {
    originX += dx;
    originZ += dz;
}

}  // namespace v2
