// ---------------------------------------------------------------------------
// clipground.cpp -- see clipground.h. The column grids, built on a worker and
// uploaded a slice at a time.
// ---------------------------------------------------------------------------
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

bool ClipGround::load(const std::string &demPath, const std::string &covPath, std::string *err) {
    ok = false;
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
        if (std::filesystem::exists(bp, bec) && bed_.open(bp, &berr))
            std::printf("  lake bed %s: %d x %d tiles of %.0f m, %zu with a surveyed bed\n", bp.c_str(), bed_.tilesX, bed_.tilesY,
                        double(bed_.tc * bed_.cell), bed_.stored);
    }
    {   // THE STANDS, optional: <name>.vbevt (tools/evt2raw.py) -- the floor's moss
        const std::string ep = tp.substr(0, tp.size() - 7) + ".vbevt";
        if (loadStands(ep))
            std::printf("  stands   %s: %d x %d at %.0f m (moss under the firs)\n", ep.c_str(), evtW_, evtH_, double(evtCell_));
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

int ClipGround::nearRockVox(double wx, double wz) const {
    const NearWin *w = nearRaw_.load(std::memory_order_acquire);
    if (!w || std::abs(wx - w->x) >= kNearHalfM - 2.0 || std::abs(wz - w->z) >= kNearHalfM - 2.0) return 0;
    return int(std::lround(w->r.raiseM(wx, wz) / kCell0));
}

RockTiles::View ClipGround::rockViewFor(int k, int64_t i0, int64_t j0, int64_t i1, int64_t j1) {
    if (k >= kRockLevels || !rocks_.ok()) return {};
    const double s = cellM(k);
    return rocks_.view(double(i0) * s - 1.0, double(j0) * s - 1.0, double(i1) * s + 1.0, double(j1) * s + 1.0);
}

BedTiles::View ClipGround::bedViewFor(int k, int64_t i0, int64_t j0, int64_t i1, int64_t j1) {
    if (!bed_.ok()) return {};
    const double s = cellM(k);
    return bed_.view(double(i0) * s - 4.0, double(j0) * s - 4.0, double(i1) * s + 4.0, double(j1) * s + 4.0);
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
constexpr float kShoreM = 48.0f;   // how far from the shore a lake keeps getting deeper
float lakeDepthM(float shoreM) { return std::min(10.0f, 0.15f + 0.22f * shoreM); }
bool isWater(uint8_t cover) { return (cover >> 4) == 5; }
}  // namespace

float ClipGround::waterDepthM(const Shore &sh, const DemTiles::View &v, double wx, double wz) {
    if (sh.bed.any) {
        const float d = sh.bed.depthM(wx, wz);
        if (d > 0.0f) return d;
    }
    return lakeDepthM(sh.at(v, wx, wz));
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
void ClipGround::nearColumn(int i, int j, int *top, int *water) const {
    const double x = originX + (double(i) + 0.5) * kCell0, z = originZ + (double(j) + 0.5) * kCell0;
    int rock = nearRockVox(x, z), wv = 0;
    float pondL = -1.0f;
    const NearWin *w = nearRaw_.load(std::memory_order_acquire);
    if (w && w->s.any && std::abs(x - w->x) < kNearHalfM - 2.0 && std::abs(z - w->z) < kNearHalfM - 2.0) {
        const int64_t ci = int64_t(i) + std::llround(originX / kCell0), cj = int64_t(j) + std::llround(originZ / kCell0);
        const double fx = (double(ci) + 0.5 + warpOf(int(ci), int(cj), 0)) * kCell0;
        const double fz = (double(cj) + 0.5 + warpOf(int(ci), int(cj), 1)) * kCell0;
        if (isWater(w->v.cover(fx, fz))) {
            wv = int(std::clamp(std::lround(waterDepthM(w->s, w->v, fx, fz) / kCell0), 1L, long(kMaxWaterVox)));
            rock = 0;
            pondL = w->s.levelAt(w->v, fx, fz);   // the pond's one level, as texelAt
        }
    } else if (isWater(const_cast<DemTiles &>(tiles_).coverAt(x, z))) {
        // ...AND PAST THE NEAR WINDOW A LAKE IS STILL A LAKE (user 2026-10-11: "there are elk on the
        // water"): it read as dry ground at the hydro-flattened DEM -- the water's surface -- so the
        // land animals spawned and walked out on it. The cover says water (the tile cache, locked, as
        // the height is); the depth is a nominal kFarLakeVox, the shore rule needing the window's view.
        wv = kFarLakeVox;
        rock = 0;
    }

    const float hM = pondL >= 0.0f ? std::min(nearHeightM(x, z), pondL) : nearHeightM(x, z);
    *top = int(std::lround(hM / kCell0)) + rock - wv;
    *water = showWater ? wv : 0;   // (the WORLD box's water off: the dry bed, walked on)
    // A BOULDER'S BODY over it (bodyTopVox): its top, where the rock stands taller than the ground
    if (bodyTopVox && wv == 0) {
        const int b = bodyTopVox(x, z);
        if (b != INT_MIN && b > *top) *top = b;
    }
    // WHAT WAS DUG: the column's new height (never under water -- the dig refuses lakes)
    if (editsMain_ && !editsMain_->empty() && wv == 0) {
        const int64_t ci = int64_t(i) + std::llround(originX / kCell0), cj = int64_t(j) + std::llround(originZ / kCell0);
        const auto it = editsMain_->find(editKey(ci, cj));
        if (it != editsMain_->end()) *top = std::min(*top, int(it->second));
    }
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
            (*m)[editKey(oi + li + di, oj + lj + dj)] = int32_t(bottom);
        }
    if (!removed) return 0;
    editsMain_ = m;
    {
        std::lock_guard<std::mutex> l(editMu_);
        editsShared_ = m;
        editRects_.push_back({oi + li - r, oj + lj - r, oi + li + r + 1, oj + lj + r + 1});
    }
    if (onEdit)
        onEdit(double(oi + li - r) * kCell0, double(oj + lj - r) * kCell0, double(oi + li + r + 1) * kCell0,
               double(oj + lj + r + 1) * kCell0);
    return removed;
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
            if (ci >= i0 && ci <= i1 && cj >= j0 && cj <= j1) lo = std::min(lo, float(kv.second) * kCell0);
        }
    } else {
        for (int64_t cj = j0; cj <= j1; ++cj)
            for (int64_t ci = i0; ci <= i1; ++ci) {
                const auto it = m->find(editKey(ci, cj));
                if (it != m->end()) lo = std::min(lo, float(it->second) * kCell0);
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
    // -- ONE LEVEL PER POND (see Shore::level): each 4-connected water patch, flooded once; one
    //    that never reaches the view's border takes the lowest sample over itself and its rim
    if (v.hs.size() == size_t(w) * size_t(h)) {
        sh.level.assign(size_t(w) * size_t(h), -1.0f);
        std::vector<uint8_t> seen(size_t(w) * size_t(h), 0);
        std::vector<int> q, cells;
        for (int start = 0; start < w * h; ++start) {
            if (seen[size_t(start)] || !isWater(v.cs[size_t(start)])) continue;
            q.assign(1, start), cells.clear();
            seen[size_t(start)] = 1;
            bool edge = false;
            uint16_t lo = 0xFFFFu;
            while (!q.empty()) {
                const int c = q.back();
                q.pop_back();
                cells.push_back(c);
                const int x = c % w, y = c / w;
                lo = std::min(lo, v.hs[size_t(c)]);
                if (x == 0 || y == 0 || x == w - 1 || y == h - 1) edge = true;
                const int nb[4][2] = {{x - 1, y}, {x + 1, y}, {x, y - 1}, {x, y + 1}};
                for (const auto &n : nb) {
                    if (n[0] < 0 || n[1] < 0 || n[0] >= w || n[1] >= h) continue;
                    const int ni = n[1] * w + n[0];
                    if (!isWater(v.cs[size_t(ni)])) {
                        lo = std::min(lo, v.hs[size_t(ni)]);   // the rim: no water stands above its own bank
                        continue;
                    }
                    if (!seen[size_t(ni)]) seen[size_t(ni)] = 1, q.push_back(ni);
                }
            }
            if (edge) continue;   // reaches the view's edge: a big (hydro-flattened) lake, its own flat
            const float L = float(lo) * kCell0;
            for (int c : cells) sh.level[size_t(c)] = L;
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

namespace {
std::atomic<uint64_t> gMossProbe[2];   // V2_MOSS_PROBE: level-0 columns in a fir stand, and moss
}

uint32_t ClipGround::texelAt(int k, int64_t ci, int64_t cj, const DemTiles::View &v, const RockTiles::View *r,
                             const Shore *sh, bool edits) const {
    const double s = double(cellM(k));
    const double wx = (double(ci) + 0.5) * s, wz = (double(cj) + 0.5) * s;
    const float asl = v.heightM(wx, wz);
    // A LIDAR ROCK stands the column that much taller (the walk's topVox adds the same)
    int rock = r ? int(std::lround(r->raiseM(wx, wz) / kCell0)) : 0;
    long top = std::lround(asl / kCell0);
    double fx = wx, fz = wz;
    if (k == 0) {
        fx = (double(ci) + 0.5 + warpOf(int(ci), int(cj), 0)) * kCell0;
        fz = (double(cj) + 0.5 + warpOf(int(ci), int(cj), 1)) * kCell0;
    }
    const uint8_t cv = v.cover(fx, fz);
    // A LAKE: the DEM's flat is the surface; the bed lies a shore-distance depth under it
    uint32_t water = 0, dryBed = 0;
    if (sh && sh->any && isWater(cv)) {
        const uint32_t d = uint32_t(std::clamp(std::lround(waterDepthM(*sh, v, fx, fz) / kCell0), 1L, long(kMaxWaterVox)));
        if (showWater) water = d;
        else dryBed = d;   // the WORLD box's water off: the lake's bed, dry (a Sand column -- its class is water)
        rock = 0;
        // ...AT ITS POND'S ONE LEVEL, never above it (see Shore::level)
        const float L = sh->levelAt(v, fx, fz);
        if (L >= 0.0f) top = std::lround(std::min(asl, L) / kCell0);
    }
    top += long(rock) - long(water) - long(dryBed);
    // WHAT WAS DUG (level 0 only: a dig is a few columns, which the coarser levels do not resolve)
    if (k == 0 && edits && buildEdits_ && water == 0) {
        const auto it = buildEdits_->find(editKey(ci, cj));
        if (it != buildEdits_->end()) top = std::min(top, long(it->second));
    }
    const uint32_t H = uint32_t(std::clamp(top, 0L, 65535L));
    uint32_t fam = Soil;
    // the cover's class (geobake): 1 conifer forest, 2 green meadow, 3 rock, 4 snow,
    // 5 water, 6 BARE ground, 7 DRY meadow, 8 an ASPEN stand's floor (NAIP's NDVI and
    // LANDFIRE, 2026-10-10)
    const uint32_t cls = cv >> 4;
    switch (cls) {
    case 1: fam = Litter; break;   // forest: the needle duff
    case 2: case 7: case 8: fam = Grass; break;   // meadow, dry meadow, the grass and forbs under aspens
    case 3: case 4: fam = Rock; break;
    case 5: fam = Sand; break;     // water: a dry bed (no water here yet)
    default: fam = Soil; break;    // bare: dirt, trails, the road
    }
    // A DRAINED LAKE'S BED (the WORLD box's water off) is the slopes' own decomposed granite, not the
    // pale beach sand a lake's family is -- that read as a white salt flat (2026-10-11)
    if (dryBed) fam = Soil;
    // THE GROUND'S OWN VARIETY (the Kebler prototype, 2026-10-10, user: "the dirt is
    // very stale. can you improve the terrain?"): within a class, in WORLD-metre
    // patches every level agrees on -- the dirt between a dry meadow's tufts, a
    // sunny opening's grass in the duff, a few tufts on bare ground
    if (water == 0 && fam != Rock && fam != Sand) {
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
        if (cls == 1) {
            if (grassSide(p12 + 0.6f * p3)) fam = Grass;
            else if (p3 < -0.40f) fam = Soil;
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
    if (water == 0 && mossCls > 0.0f && fam != Rock && !evt_.empty() && !kNoMoss) {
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
    if (sx * sx + sz * sz > steep * steep) fam = Rock;
    if (rock > 0) fam = Rock;   // a boulder: granite, no grass on it
    uint32_t strand = 0;
    static const bool kNoStrands = std::getenv("V2_NO_STRANDS") != nullptr;   // a MEASURING switch (2026-10-10)
    // THE PHOTOGRAPH'S COLOUR here (geobake's 8-colour palette, the cover's low bits)
    // (a drained bed's photograph is the WATER: it takes the palette's most neutral colour instead)
    uint32_t photo = uint32_t(cv & 7u);
    if (dryBed && rampCount >= 8) {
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
    if (k == 0 && fam == Grass && !kNoStrands && showStrands) {
        float p = 0.15f + 0.55f * (warpNoise(int(ci), int(cj), 307u) + 0.5f);
        if (cls == 7) p *= 0.6f;          // a dry meadow: thin
        else if (cls == 8) p *= 1.25f;    // under aspens: thick
        // ...AND THE GRASS AS GREEN AS THE PHOTOGRAPH IS: a lush swale thick with
        // blades, a dry tan slope thin (the colour's green over its red and blue)
        if (rampCount >= 8) {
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
    if (k == 0 && water == 0 && strand == 0 && fam != Rock && fam != Sand) {
        const float stoneP = cls == 6 ? 0.07f : cls == 7 ? 0.02f : cls == 1 ? 0.012f : 0.004f;
        if (float(hashVoxel(int(ci), int(cj), 907) & 1023u) * (1.0f / 1023.0f) < stoneP) fam = Rock;
    }
    // A WATER COLUMN: family 7, a 13-bit depth (see texelTop), the bed's own family lost
    // (a lake's bed is sand)
    if (water > 0) return H | (((water >> 10) & 7u) << 16) | (kWaterFam << 19) | ((water & 1023u) << 22);
    // SCATTERED RELIEF, v1.6's beaches (user 2026-10-10: "look to the tropical beaches in
    // v1.6. how the terrain is scattered"): at 10 cm, single voxels of sand and dirt stand
    // one higher than the ground round them -- on sand in streaks along a wind ripple (a
    // ~0.6 m wavelength bent by a 6 m noise), on dirt in small clumps and the odd lone
    // grain -- so bare ground is a rough surface, not a smooth sheet. Not where it was
    // dug. (The walk reads the DEM's own height: it does not feel the 10 cm.)
    uint32_t bump = 0;
    if (k == 0 && strand == 0 && (fam == Sand || fam == Soil) &&
        !(edits && buildEdits_ && buildEdits_->count(editKey(ci, cj)))) {
        const float u = float(hashVoxel(int(ci), int(cj), 941) & 1023u) * (1.0f / 1023.0f);
        if (fam == Sand) {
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
    uint32_t green = 0;
    if (strand >= 2u && strand <= 5u) {
        const float jit = float(hashVoxel(int(ci), int(cj), 1297) & 1023u) * (0.12f / 1023.0f) - 0.06f;
        const float g = patchNoise(fx, fz, 9.0, 1301u) + 0.4f * patchNoise(fx, fz, 3.0, 1307u) + jit;
        if (g > 0.12f) green = patchNoise(fx, fz, 14.0, 1319u) > 0.0f ? 1u : 2u;
        else if (g < -0.22f) green = 3u;
    }
    return std::min(H + bump, 65535u) | (strand << 16) | (fam << 19) | (green << 22) | (photo << 29);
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
                    const float ht = c.aspen ? c.h * float(1.0 - 0.25 * q * q) : c.h * float(1.0 - 0.55 * q);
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
        }
    }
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
                const float u = float(hashVoxel(int(i0 + int64_t(i)), int(j0 + int64_t(j)), 1543 + k) & 1023u) * (1.0f / 1023.0f);
                if (u < share) m = std::max(m, 0.85f * hArea[o] / cover[o]);
            }
            if (m < 1.5f) continue;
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
void ClipGround::build(Job &j) {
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
        const DemTiles::View view = viewFor(k, r.x0, r.y0, r.x1, r.y1);   // the tiles it reads, pinned
        const RockTiles::View rv = rockViewFor(k, r.x0, r.y0, r.x1, r.y1);
        const RockTiles::View *rp = rv.any ? &rv : nullptr;
        Shore shore = shoreOf(view);
        if (shore.any) shore.bed = bedViewFor(k, r.x0, r.y0, r.x1, r.y1);
        // THE FAR FOREST over it (levels kCanopyLevel and out), one byte a column
        std::vector<uint8_t> canopy;
        canopyOf(k, r.x0, r.y0, r.x1, r.y1, &canopy);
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
void ClipGround::upload(Falcor::RenderContext *ctx, const Job &j) {
    const auto t0 = std::chrono::steady_clock::now();
    double firstMs = 0.0;
    bool barrier = false;
    for (size_t q = 0; q < j.rects.size(); ++q) {
        const Rect &rc = j.rects[q];
        if (rc.pitch) {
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
    if (!ok) return;
    tex = device->createTexture2D(kN, kN, Falcor::ResourceFormat::R32Uint, kLevels, kMips, nullptr,
                                  Falcor::ResourceBindFlags::ShaderResource);
    tex->setName("v2::clipGround");
    stageBuf_ = device->createBuffer(kSlot * kSlots, Falcor::ResourceBindFlags::None, Falcor::MemoryType::Upload);
    if (stageBuf_) {
        stageBuf_->setName("v2::clipStaging");
        stagePtr_ = static_cast<uint8_t *>(stageBuf_->map());
    }
    {
        pinNear(originX + eye.x, originZ + eye.z);
    }
    // EVERY LEVEL BEFORE THE FIRST FRAME
    const auto t0 = std::chrono::steady_clock::now();
    for (int k = 0; k < kLevels; ++k) {
        Job j;
        j.level = k;
        wantCorner(k, eye, &j.ci, &j.cj);
        build(j);
        upload(ctx, j);
    }
    std::printf("  clip     %d levels built in %.2f s (tallest %.1f m); then %d-column steps, the strip only\n",
                kLevels, std::chrono::duration<double>(std::chrono::steady_clock::now() - t0).count(), maxH * kCell0,
                kStep);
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
    {   // THE PLAYER'S WINDOW, re-pinned as the eye nears its edge -- on a worker
        const double ex = originX + eye.x, ez = originZ + eye.z;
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
            if (stagePtr_ && frame_ >= slotFrame_[sl] + kSlotLagFrames) {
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
