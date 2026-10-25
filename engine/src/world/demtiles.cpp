// ---------------------------------------------------------------------------
// demtiles.cpp -- see demtiles.h.
// ---------------------------------------------------------------------------
#include "world/demtiles.h"
#include "world/tilepack.h"   // VBTILE2's records

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstring>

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
struct TileHeader {
    char magic[8];   // "VBTILE1"
    int32_t levels, tile, w0, h0;
    float datum;
    int32_t rampCount;
    uint8_t ramp[30];
    uint8_t pad[66];
};
#pragma pack(pop)
static_assert(sizeof(TileHeader) == 128, "vbtile header");

}  // namespace

DemTiles::~DemTiles() {
    if (f_) std::fclose(f_);
}

// THE BAKE: the whole DEM and cover read once (this is the data step, not the
// game's), every level made from the one below, every tile written in turn.
bool DemTiles::bake(const std::string &demPath, const std::string &covPath, const std::string &out, float floorM,
                    std::string *err) {
    auto fail = [&](const char *why) {
        if (err) *err = why;
        return false;
    };
    const auto t0 = std::chrono::steady_clock::now();
    FILE *f = std::fopen(demPath.c_str(), "rb");
    if (!f) return fail("cannot open the .vbdem");
    DemHeader dh{};
    if (std::fread(&dh, sizeof dh, 1, f) != 1 || std::memcmp(dh.magic, "VBDEM01", 7) != 0) {
        std::fclose(f);
        return fail("not a VBDEM01 file");
    }
    if (std::abs(dh.metresPerSampleX - 1.0) > 1e-6 || std::abs(dh.metresPerSampleY - 1.0) > 1e-6) {
        std::fclose(f);
        return fail("the tiles are baked from 1 m DEMs only");
    }
    const int W = dh.w, H = dh.h;
    std::vector<float> dem(size_t(W) * size_t(H));
    const bool got = std::fread(dem.data(), sizeof(float), dem.size(), f) == dem.size();
    std::fclose(f);
    if (!got) return fail("short .vbdem");
    float lowest = 1e30f;
    for (float v : dem) lowest = std::min(lowest, v);
    const float datum = lowest - floorM;

    std::vector<uint8_t> cov;
    TileHeader th{};
    std::memcpy(th.magic, "VBTILE1", 8);
    if (FILE *fc = std::fopen(covPath.c_str(), "rb")) {
        CovHeader ch{};
        if (std::fread(&ch, sizeof ch, 1, fc) == 1 && std::memcmp(ch.magic, "VBCOV03", 7) == 0 && ch.w == W && ch.h == H) {
            th.rampCount = std::min(10, int(ch.rampCount));
            std::memcpy(th.ramp, ch.ramp, sizeof th.ramp);
            cov.resize(size_t(W) * size_t(H));
            if (std::fread(cov.data(), 1, cov.size(), fc) != cov.size()) cov.clear();
        }
        std::fclose(fc);
    }
    th.levels = kLevels, th.tile = kTile, th.w0 = W, th.h0 = H, th.datum = datum;

    FILE *o = std::fopen(out.c_str(), "wb");
    if (!o) return fail("cannot write the .vbtile");
    std::fwrite(&th, sizeof th, 1, o);
    // level 0 as 10 cm steps, then each level the 2 x 2 average of the last
    std::vector<float> lh(dem.size());
    for (size_t q = 0; q < dem.size(); ++q) lh[q] = (dem[q] - datum) * 10.0f;
    std::vector<float>().swap(dem);
    std::vector<uint8_t> lc = cov.empty() ? std::vector<uint8_t>(lh.size(), 0) : cov;
    std::vector<uint8_t>().swap(cov);
    int lw = W, lhh = H;
    std::vector<uint8_t> rec(kRecord);
    size_t written = 0;
    for (int d = 0; d < kLevels; ++d) {
        const int tx = (lw + kTile - 1) / kTile, ty = (lhh + kTile - 1) / kTile;
        for (int y = 0; y < ty; ++y)
            for (int x = 0; x < tx; ++x) {
                uint16_t *hp = reinterpret_cast<uint16_t *>(rec.data());
                uint8_t *cp = rec.data() + size_t(kTile) * kTile * 2;
                for (int j = 0; j < kTile; ++j)
                    for (int i = 0; i < kTile; ++i) {
                        const int sx = std::min(lw - 1, x * kTile + i), sy = std::min(lhh - 1, y * kTile + j);   // clamped at the edge
                        const float v = lh[size_t(sy) * lw + sx];
                        hp[size_t(j) * kTile + i] = uint16_t(std::clamp(std::lround(v), 0L, 65535L));
                        cp[size_t(j) * kTile + i] = lc[size_t(sy) * lw + sx];
                    }
                std::fwrite(rec.data(), 1, rec.size(), o);
                written += rec.size();
            }
        if (d + 1 == kLevels) break;
        const int nw = (lw + 1) / 2, nh = (lhh + 1) / 2;
        std::vector<float> nhv(size_t(nw) * nh);
        std::vector<uint8_t> ncv(size_t(nw) * nh);
        for (int j = 0; j < nh; ++j)
            for (int i = 0; i < nw; ++i) {
                const int x0 = 2 * i, y0 = 2 * j, x1 = std::min(lw - 1, x0 + 1), y1 = std::min(lhh - 1, y0 + 1);
                nhv[size_t(j) * nw + i] = 0.25f * (lh[size_t(y0) * lw + x0] + lh[size_t(y0) * lw + x1] +
                                                   lh[size_t(y1) * lw + x0] + lh[size_t(y1) * lw + x1]);
                ncv[size_t(j) * nw + i] = lc[size_t(y0) * lw + x0];
            }
        lh.swap(nhv);
        lc.swap(ncv);
        lw = nw, lhh = nh;
    }
    std::fclose(o);
    std::printf("  tiles    baked %s: %dx%d, %d levels of %d^2 tiles, %.0f MB, in %.1f s\n", out.c_str(), W, H, kLevels,
                kTile, written / 1048576.0,
                std::chrono::duration<double>(std::chrono::steady_clock::now() - t0).count());
    return true;
}

bool DemTiles::open(const std::string &path, std::string *err) {
    f_ = std::fopen(path.c_str(), "rb");
    if (!f_) {
        if (err) *err = "cannot open the .vbtile";
        return false;
    }
    TileHeader th{};
    const bool read = std::fread(&th, sizeof th, 1, f_) == 1;
    packed_ = read && std::memcmp(th.magic, "VBTILE2", 7) == 0;   // packed a record at a time (world/tilepack.h)
    if (!read || (!packed_ && std::memcmp(th.magic, "VBTILE1", 7) != 0) || th.levels != kLevels || th.tile != kTile) {
        if (err) *err = "not a VBTILE1/VBTILE2 file of this layout";
        std::fclose(f_);
        f_ = nullptr;
        return false;
    }
    w0 = th.w0, h0 = th.h0, datum = th.datum, rampCount = th.rampCount;
    std::memcpy(ramp, th.ramp, sizeof ramp);
    uint64_t at = sizeof th, rec = 0;
    for (int d = 0; d < kLevels; ++d) {
        levelBase_[d] = at;
        levelFirst_[d] = rec;
        rec += uint64_t(tilesX(d)) * uint64_t(tilesY(d));
        at += uint64_t(tilesX(d)) * uint64_t(tilesY(d)) * kRecord;
    }
    if (packed_) {   // THE TABLE: the record count, then rec + 1 file offsets (the last one the end of the last blob)
        uint64_t n = 0;
        packOff_.clear();
        if (std::fread(&n, 8, 1, f_) == 1 && n == rec) {
            packOff_.resize(size_t(n) + 1);
            if (std::fread(packOff_.data(), 8, packOff_.size(), f_) != packOff_.size()) packOff_.clear();
        }
        if (packOff_.empty()) {
            if (err) *err = "a VBTILE2 file with a bad record table";
            std::fclose(f_);
            f_ = nullptr;
            return false;
        }
    }
    return true;
}

std::shared_ptr<const DemTiles::Tile> DemTiles::tile(int d, int tx, int ty) {
    tx = std::clamp(tx, 0, tilesX(d) - 1);
    ty = std::clamp(ty, 0, tilesY(d) - 1);
    const uint64_t k = key(d, tx, ty);
    {
        std::lock_guard<std::mutex> l(mu_);
        auto it = cache_.find(k);
        if (it != cache_.end()) {
            lru_.splice(lru_.begin(), lru_, it->second.lru);
            ++hits;
            return it->second.tile;
        }
    }
    // NOT CACHED: read it WITHOUT the cache's lock (2026-10-09: a big level's 170
    // reads held it, and the walk's own lookup on the main thread waited 250 ms)
    auto t = std::make_shared<Tile>();
    t->h.resize(size_t(kTile) * kTile);
    t->c.resize(size_t(kTile) * kTile);
    if (packed_) {   // VBTILE2: the blob read under the file's lock, unpacked outside it
        const uint64_t r = levelFirst_[d] + uint64_t(ty) * uint64_t(tilesX(d)) + uint64_t(tx);
        std::vector<uint8_t> blob;
        if (r + 1 < packOff_.size() && packOff_[size_t(r) + 1] > packOff_[size_t(r)]) {
            blob.resize(size_t(packOff_[size_t(r) + 1] - packOff_[size_t(r)]));
            std::lock_guard<std::mutex> fl(fileMu_);
            if (_fseeki64(f_, int64_t(packOff_[size_t(r)]), SEEK_SET) != 0 || std::fread(blob.data(), 1, blob.size(), f_) != blob.size())
                blob.clear();
        }
        thread_local std::vector<uint8_t> raw;
        raw.resize(kRecord);
        if (!blob.empty() && tpUnpack(blob.data(), blob.size(), raw.data(), raw.size())) {
            std::memcpy(t->h.data(), raw.data(), t->h.size() * 2);
            std::memcpy(t->c.data(), raw.data() + t->h.size() * 2, t->c.size());
        }
    } else {
        std::lock_guard<std::mutex> fl(fileMu_);
        const uint64_t off = levelBase_[d] + (uint64_t(ty) * uint64_t(tilesX(d)) + uint64_t(tx)) * kRecord;
        if (_fseeki64(f_, int64_t(off), SEEK_SET) == 0) {
            std::fread(t->h.data(), 2, t->h.size(), f_);
            std::fread(t->c.data(), 1, t->c.size(), f_);
        }
    }
    std::lock_guard<std::mutex> l(mu_);
    auto it = cache_.find(k);   // another thread may have read it meanwhile: theirs stands
    if (it != cache_.end()) return it->second.tile;
    ++loads;
    lru_.push_front(k);
    cache_[k] = Entry{t, lru_.begin()};
    cachedBytes += kRecord;
    while (cachedBytes > kCacheBytes && !lru_.empty()) {
        cache_.erase(lru_.back());
        lru_.pop_back();
        cachedBytes -= kRecord;
    }
    return t;
}

// level d's sample grid: the DEM centred on world 0, sample (i, j) at the
// middle of its own 2^d x 2^d metres
auto DemTiles::view(int d, double x0, double z0, double x1, double z1) -> View {
    View v;
    v.d = d, v.lw = levelW(d), v.lh = levelH(d), v.w0 = w0, v.h0 = h0, v.plainM = plainM;
    const double s = double(1 << d);
    auto sx = [&](double x) { return (x + w0 * 0.5) / s - 0.5; };
    auto sy = [&](double z) { return (z + h0 * 0.5) / s - 0.5; };
    int a0 = std::clamp(int(std::floor(sx(x0))) - 1, 0, v.lw - 1);
    const int a1 = std::clamp(int(std::floor(sx(x1))) + 2, 0, v.lw - 1);
    int b0 = std::clamp(int(std::floor(sy(z0))) - 1, 0, v.lh - 1);
    const int b1 = std::clamp(int(std::floor(sy(z1))) + 2, 0, v.lh - 1);
    // AT LEAST TWO SAMPLES EACH WAY (2026-10-10): a window wholly past the data's
    // edge clamps to ONE column, and heightM's clamp(ix, 0, w - 2) then had its
    // bounds crossed (w - 2 = -1) and read before the window -- the ground mesh's
    // far rings ask for exactly such windows, and it crashed the worker. BOTH WAYS: a
    // window wholly BEFORE the data clamps both ends to 0 (the second crash, the same
    // day), so the far end is pushed out as well as the near end in
    a0 = std::min(a0, std::max(0, a1 - 1));
    b0 = std::min(b0, std::max(0, b1 - 1));
    const int a1w = std::max(a1, std::min(v.lw - 1, a0 + 1)), b1w = std::max(b1, std::min(v.lh - 1, b0 + 1));
    v.a0 = a0, v.b0 = b0, v.w = a1w - a0 + 1, v.h = b1w - b0 + 1;
    v.hs.resize(size_t(v.w) * v.h);
    v.cs.resize(size_t(v.w) * v.h);
    for (int ty = b0 / kTile; ty <= b1w / kTile; ++ty)
        for (int tx = a0 / kTile; tx <= a1w / kTile; ++tx) {
            const std::shared_ptr<const Tile> t = tile(d, tx, ty);
            const int ya = std::max(b0, ty * kTile), yb = std::min(b1w, ty * kTile + kTile - 1);
            const int xa = std::max(a0, tx * kTile), xb = std::min(a1w, tx * kTile + kTile - 1);
            for (int y = ya; y <= yb; ++y) {
                const size_t src = size_t(y - ty * kTile) * kTile + size_t(xa - tx * kTile);
                const size_t dst = size_t(y - b0) * v.w + size_t(xa - a0);
                std::memcpy(&v.hs[dst], &t->h[src], size_t(xb - xa + 1) * 2);
                std::memcpy(&v.cs[dst], &t->c[src], size_t(xb - xa + 1));
            }
        }
    return v;
}

float DemTiles::View::heightM(double wx, double wz) const {
    const double s = double(1 << d);
    // level coordinates, clamped at the DATA's edge (the ground runs on flat past it), then into the window
    const double gx = std::clamp((wx + w0 * 0.5) / s - 0.5, 0.0, double(lw) - 1.001) - a0;
    const double gy = std::clamp((wz + h0 * 0.5) / s - 0.5, 0.0, double(lh) - 1.001) - b0;
    const int ix = std::clamp(int(std::floor(gx)), 0, w - 2), iy = std::clamp(int(std::floor(gy)), 0, h - 2);
    const float fx = std::clamp(float(gx - ix), 0.0f, 1.0f), fy = std::clamp(float(gy - iy), 0.0f, 1.0f);
    const uint16_t *p = &hs[size_t(iy) * w + ix];
    const float a = float(p[0]) + (float(p[1]) - float(p[0])) * fx;
    const float b = float(p[w]) + (float(p[w + 1]) - float(p[w])) * fx;
    return edgeFade(wx, wz, w0, h0, plainM, (a + (b - a) * fy) * 0.1f);
}

uint8_t DemTiles::View::cover(double wx, double wz) const {
    const double s = double(1 << d);
    const int ix = std::clamp(int(std::lround((wx + w0 * 0.5) / s - 0.5)), 0, lw - 1) - a0;
    const int iy = std::clamp(int(std::lround((wz + h0 * 0.5) / s - 0.5)), 0, lh - 1) - b0;
    return cs[size_t(std::clamp(iy, 0, h - 1)) * w + size_t(std::clamp(ix, 0, w - 1))];
}

float DemTiles::sampleAt(int d, int sx, int sy) {
    sx = std::clamp(sx, 0, levelW(d) - 1);
    sy = std::clamp(sy, 0, levelH(d) - 1);
    const std::shared_ptr<const Tile> t = tile(d, sx / kTile, sy / kTile);
    return float(t->h[size_t(sy % kTile) * kTile + size_t(sx % kTile)]) * 0.1f;
}

float DemTiles::heightM(double wx, double wz) {
    const double gx = std::clamp(wx + w0 * 0.5 - 0.5, 0.0, double(w0) - 1.001);
    const double gy = std::clamp(wz + h0 * 0.5 - 0.5, 0.0, double(h0) - 1.001);
    const int ix = int(gx), iy = int(gy);
    const float fx = float(gx - ix), fy = float(gy - iy);
    const float p00 = sampleAt(0, ix, iy), p10 = sampleAt(0, ix + 1, iy);
    const float p01 = sampleAt(0, ix, iy + 1), p11 = sampleAt(0, ix + 1, iy + 1);
    const float a = p00 + (p10 - p00) * fx, b = p01 + (p11 - p01) * fx;
    return edgeFade(wx, wz, w0, h0, plainM, a + (b - a) * fy);
}

uint8_t DemTiles::coverAt(double wx, double wz) {
    const int sx = std::clamp(int(std::floor(wx + w0 * 0.5)), 0, levelW(0) - 1);
    const int sy = std::clamp(int(std::floor(wz + h0 * 0.5)), 0, levelH(0) - 1);
    const std::shared_ptr<const Tile> t = tile(0, sx / kTile, sy / kTile);
    if (t->c.empty()) return 0;
    return t->c[size_t(sy % kTile) * kTile + size_t(sx % kTile)];
}

}  // namespace v2
