// ---------------------------------------------------------------------------
// demtiles.cpp -- see demtiles.h.
// ---------------------------------------------------------------------------
#include "world/mapstream.h"
#include "world/demtiles.h"
#include "world/tilepack.h"   // VBTILE2's records
#include "world/tilereduce.h"   // one sample from four: water and land not mixed (2026-11-17)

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
    {
        std::lock_guard<std::mutex> l(pfMu_);
        pfQuit_ = true;
    }
    pfCv_.notify_all();
    for (std::thread &t : pfWorkers_)
        if (t.joinable()) t.join();
    {
        std::lock_guard<std::mutex> l(warmMu_);
        warmQuit_ = true;
    }
    warmCv_.notify_all();
    for (std::thread &t : warmWorkers_)
        if (t.joinable()) t.join();
    if (f_) std::fclose(f_);
}

// THE PREFETCH'S WORKERS: the nearest record queued, its blob into the disk cache (mapstream::range keeps it)
// RECORD r's BYTES IN THE FILE, either layout: packed, its blob (packOff_); raw (VBTILE1 -- the live converter's), its
// fixed record. False: no such record, or a packed one with no blob
bool DemTiles::recRange(uint32_t r, uint64_t *off, uint64_t *len) const {
    if (packed_) {
        if (size_t(r) + 1 >= packOff_.size() || packOff_[r + 1] <= packOff_[r]) return false;
        *off = packOff_[r], *len = packOff_[r + 1] - packOff_[r];
        return true;
    }
    for (int d = kLevels - 1; d >= 0; --d)
        if (uint64_t(r) >= levelFirst_[d]) {
            const uint64_t k = uint64_t(r) - levelFirst_[d];
            if (k >= uint64_t(tilesX(d)) * uint64_t(tilesY(d))) return false;
            *off = levelBase_[d] + k * kRecord, *len = kRecord;
            return true;
        }
    return false;
}

void DemTiles::pfWork() {
    for (;;) {
        uint32_t r = 0;
        {
            std::unique_lock<std::mutex> l(pfMu_);
            pfCv_.wait(l, [&] { return pfQuit_ || !pfQueue_.empty(); });
            if (pfQuit_) return;
            r = pfQueue_.front();
            pfQueue_.erase(pfQueue_.begin());
            ++pfBusy_;
        }
        uint64_t ro = 0, rl = 0;
        if (!recRange(r, &ro, &rl)) {
            --pfBusy_;
            continue;
        }
        std::vector<uint8_t> b;
        std::string err;
        if (mapstream::range(url_, tileCache_, ro, rl, &b, &err)) {
            ++pfDone_;
            std::lock_guard<std::mutex> l(pfMu_);
            pfHave_.insert(r);
        } else {   // (not had: let a later pass ask again)
            std::lock_guard<std::mutex> l(pfMu_);
            pfKnown_.erase(r);
        }
        --pfBusy_;
    }
}

bool DemTiles::prefetchWait(double wx, double wz, double timeoutS) {
    if (!remote_) return false;
    const auto t0 = std::chrono::steady_clock::now();
    pfX_ = 1e30, pfT_ = {};   // (asked now, whatever was asked before)
    prefetch(wx, wz);
    for (;;) {
        {
            std::lock_guard<std::mutex> l(pfMu_);
            if (pfQueue_.empty() && pfBusy_.load() == 0) break;
        }
        if (std::chrono::duration<double>(std::chrono::steady_clock::now() - t0).count() > timeoutS) break;
        std::this_thread::sleep_for(std::chrono::milliseconds(5));
    }
    std::printf("  map      %zu tiles round the spawn fetched before the first build (%.1f s)%c", pfDone_.load(),
                std::chrono::duration<double>(std::chrono::steady_clock::now() - t0).count(), 10);
    return true;
}

// THE WARMING WORKERS (a map on disk -- see warmWorkers_): the newest tile asked for, read into the cache
void DemTiles::warmWork() {
    for (;;) {
        std::array<int, 3> t{};
        {
            std::unique_lock<std::mutex> l(warmMu_);
            warmCv_.wait(l, [&] { return warmQuit_ || !warmQ_.empty(); });
            if (warmQuit_) return;
            // (the one nearest the eye -- setEye; the queue is a few hundred at most, a scan is nothing next to a read)
            size_t best = warmQ_.size() - 1;
            double bestD = 1e300;
            for (size_t i = 0; i < warmQ_.size(); ++i) {
                const auto &q = warmQ_[i];
                const double s = double(1 << q[0]);
                const double cx = (double(q[1]) * kTile + 0.5 * kTile) * s - 0.5 * w0 - warmEyeX_;
                const double cz = (double(q[2]) * kTile + 0.5 * kTile) * s - 0.5 * h0 - warmEyeZ_;
                const double d2 = cx * cx + cz * cz;
                if (d2 < bestD) bestD = d2, best = i;
            }
            t = warmQ_[best];
            warmQ_[best] = warmQ_.back();
            warmQ_.pop_back();
        }
        tile(t[0], t[1], t[2]);   // (read and cached -- tile() takes the cache's lock only round the map)
        std::lock_guard<std::mutex> l(warmMu_);
        warmKnown_.erase(key(t[0], t[1], t[2]));
    }
}

bool DemTiles::ready(int d, double x0, double z0, double x1, double z1) {
    if (!remote_) {
        static const bool kWarm = !(std::getenv("V2_TILE_WARM") && std::atoi(std::getenv("V2_TILE_WARM")) == 0);
        if (!kWarm || !f_) return true;
        const double s = double(1 << d);
        auto sx = [&](double x) { return (x + w0 * 0.5) / s - 0.5; };
        auto sy = [&](double z) { return (z + h0 * 0.5) / s - 0.5; };
        const int a0 = std::clamp(int(std::floor(sx(x0))) - 1, 0, levelW(d) - 1), a1 = std::clamp(int(std::floor(sx(x1))) + 2, 0, levelW(d) - 1);
        const int b0 = std::clamp(int(std::floor(sy(z0))) - 1, 0, levelH(d) - 1), b1 = std::clamp(int(std::floor(sy(z1))) + 2, 0, levelH(d) - 1);
        std::vector<std::array<int, 3>> missing;
        {
            std::lock_guard<std::mutex> l(mu_);
            for (int ty = b0 / kTile; ty <= b1 / kTile; ++ty)
                for (int tx = a0 / kTile; tx <= a1 / kTile; ++tx)
                    if (!cache_.count(key(d, tx, ty))) missing.push_back({d, tx, ty});
        }
        if (missing.empty()) return true;
        {
            std::lock_guard<std::mutex> l(warmMu_);
            for (const auto &t : missing)
                if (warmKnown_.insert(key(t[0], t[1], t[2])).second) warmQ_.push_back(t);
            if (warmWorkers_.empty())
                for (int i = 0; i < 4; ++i) warmWorkers_.emplace_back([this] { warmWork(); });
        }
        warmCv_.notify_all();
        return false;
    }
    // (the tiles view() would read for this rectangle)
    const double s = double(1 << d);
    auto sx = [&](double x) { return (x + w0 * 0.5) / s - 0.5; };
    auto sy = [&](double z) { return (z + h0 * 0.5) / s - 0.5; };
    const int a0 = std::clamp(int(std::floor(sx(x0))) - 1, 0, levelW(d) - 1), a1 = std::clamp(int(std::floor(sx(x1))) + 2, 0, levelW(d) - 1);
    const int b0 = std::clamp(int(std::floor(sy(z0))) - 1, 0, levelH(d) - 1), b1 = std::clamp(int(std::floor(sy(z1))) + 2, 0, levelH(d) - 1);
    std::vector<uint32_t> missing;
    for (int ty = b0 / kTile; ty <= b1 / kTile; ++ty)
        for (int tx = a0 / kTile; tx <= a1 / kTile; ++tx) {
            const uint32_t r = uint32_t(levelFirst_[d] + uint64_t(ty) * uint64_t(tilesX(d)) + uint64_t(tx));
            uint64_t ro = 0, rl = 0;
            if (!recRange(r, &ro, &rl)) continue;   // (no blob: nothing to wait for)
            {
                std::lock_guard<std::mutex> l(pfMu_);
                if (pfHave_.count(r)) continue;
            }
            {
                std::lock_guard<std::mutex> l(mu_);
                if (cache_.count(key(d, tx, ty))) continue;
            }
            bool asked = false;
            {
                std::lock_guard<std::mutex> l(pfMu_);
                asked = pfKnown_.count(r) != 0;
            }
            // (on disk from an earlier session -- once looked for, remembered)
            if (!asked && mapstream::rangeCached(tileCache_, ro, rl)) {
                std::lock_guard<std::mutex> l(pfMu_);
                pfHave_.insert(r);
                continue;
            }
            missing.push_back(r);
        }
    if (missing.empty()) return true;
    {
        std::lock_guard<std::mutex> l(pfMu_);
        for (const uint32_t r : missing)
            if (pfKnown_.insert(r).second) pfQueue_.insert(pfQueue_.begin(), r);   // (wanted now: ahead of the ring)
        if (pfWorkers_.empty())
            for (int i = 0; i < 32; ++i) pfWorkers_.emplace_back([this] { pfWork(); });
    }
    pfCv_.notify_all();
    return false;
}

void DemTiles::prefetch(double wx, double wz) {
    if (!remote_) return;
    // (level 0 to 1.7 km round the eye, each coarser level twice as far: what the clipmap's levels read -- its finest
    //  five are 205 m .. 3.3 km across at under 2 m a column, level 0's samples; each next one the next DEM level)
    constexpr double kAheadM = 1700.0, kLeadS = 6.0, kLeadMaxM = 1500.0;
    const auto now = std::chrono::steady_clock::now();
    const double moved = std::hypot(wx - pfX_, wz - pfZ_);
    const double dt = std::chrono::duration<double>(now - pfT_).count();
    if (moved < 16.0 && dt < 0.25) return;   // (asked again only every 16 m or quarter second)
    if (pfX_ < 1e29 && dt > 0.0 && dt < 5.0) {   // its pace, smoothed
        const double vx = (wx - pfX_) / dt, vz = (wz - pfZ_) / dt;
        pfVx_ = 0.7 * pfVx_ + 0.3 * vx, pfVz_ = 0.7 * pfVz_ + 0.3 * vz;
    }
    pfX_ = wx, pfZ_ = wz, pfT_ = now;
    double ax = pfVx_ * kLeadS, az = pfVz_ * kLeadS;
    const double lead = std::hypot(ax, az);
    if (lead > kLeadMaxM) ax *= kLeadMaxM / lead, az *= kLeadMaxM / lead;
    const double hx = wx + ax, hz = wz + az;   // (where it will be)
    // every level's tiles round the eye and round where it is heading, by how near (a coarse tile counts as nearer)
    std::vector<std::pair<double, uint32_t>> want;
    {
        std::lock_guard<std::mutex> cl(mu_);
        std::lock_guard<std::mutex> pl(pfMu_);
        for (int d = 0; d < kLevels; ++d) {
            const double T = double(kTile << d), R = kAheadM * double(1 << d);
            const double ox = 0.5 * double(w0), oz = 0.5 * double(h0);   // (world 0 is the DEM's middle)
            const double cx[2] = {wx, hx}, cz[2] = {wz, hz};
            for (int k = 0; k < 2; ++k) {
                if (k == 1 && lead < 32.0) break;
                const int tx0 = std::max(0, int(std::floor((cx[k] - R + ox) / T))), tx1 = std::min(tilesX(d) - 1, int(std::floor((cx[k] + R + ox) / T)));
                const int ty0 = std::max(0, int(std::floor((cz[k] - R + oz) / T))), ty1 = std::min(tilesY(d) - 1, int(std::floor((cz[k] + R + oz) / T)));
                for (int ty = ty0; ty <= ty1; ++ty)
                    for (int tx = tx0; tx <= tx1; ++tx) {
                        const uint32_t r = uint32_t(levelFirst_[d] + uint64_t(ty) * uint64_t(tilesX(d)) + uint64_t(tx));
                        if (pfKnown_.count(r) || cache_.count(key(d, tx, ty))) continue;
                        const double mx = (tx + 0.5) * T - ox, mz = (ty + 0.5) * T - oz;
                        want.push_back({std::hypot(mx - wx, mz - wz) / double(1 << d), r});
                    }
            }
        }
        if (want.empty()) return;
        std::sort(want.begin(), want.end());
        // (the queue made again: the nearest first, what is no longer near let go to be asked for later)
        for (uint32_t r : pfQueue_) pfKnown_.erase(r);
        pfQueue_.clear();
        for (const auto &w : want)
            if (pfKnown_.insert(w.second).second) pfQueue_.push_back(w.second);
        if (pfWorkers_.empty())
            for (int i = 0; i < 32; ++i) pfWorkers_.emplace_back([this] { pfWork(); });   // (the wire's wait, not the CPU's)
    }
    pfCv_.notify_all();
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
    // (...OR THE HEADER'S OWN MINIMUM WHERE THAT IS LOWER -- the map edited in place (tools/smoothshore.py keeps the
    //  original's there): the datum stays where it was, so the running game can take the edit live (reopenLocal refuses a
    //  moved datum). A header with no minimum (0 or past the data) changes nothing)
    if (dh.minM > 0.0f && dh.minM < lowest) lowest = dh.minM;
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
                // (WATER AND LAND NOT MIXED -- world/tilereduce.h, 2026-11-17, the flat sheets of water at Diablo Dam: was
                //  the plain 2 x 2 average with the top-left sample's cover)
                const float h4[4] = {lh[size_t(y0) * lw + x0], lh[size_t(y0) * lw + x1], lh[size_t(y1) * lw + x0],
                                     lh[size_t(y1) * lw + x1]};
                const uint8_t c4[4] = {lc[size_t(y0) * lw + x0], lc[size_t(y0) * lw + x1], lc[size_t(y1) * lw + x0],
                                       lc[size_t(y1) * lw + x1]};
                tileReduce4(h4, c4, &nhv[size_t(j) * nw + i], &ncv[size_t(j) * nw + i]);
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

bool DemTiles::readAt(uint64_t off, void *dst, size_t len) {
    if (remote_) {
        std::vector<uint8_t> b;
        std::string rerr;
        if (!mapstream::range(url_, tileCache_, off, len, &b, &rerr)) {
            std::printf("  map      WARNING: %s%c", rerr.c_str(), 10);
            return false;
        }
        std::memcpy(dst, b.data(), len);
        return true;
    }
    std::lock_guard<std::mutex> fl(fileMu_);
    return _fseeki64(f_, int64_t(off), SEEK_SET) == 0 && std::fread(dst, 1, len, f_) == len;
}

bool DemTiles::open(const std::string &path, std::string *err) {
    // STREAMED (world/mapstream.h): a stub in place of the file -- its URL, and a folder of its tiles as they come
    remote_ = mapstream::readStub(path, &url_, nullptr, nullptr);
    if (remote_) {
        tileCache_ = path + ".tiles";
    } else {
        f_ = std::fopen(path.c_str(), "rb");
        if (!f_) {
            if (err) *err = "cannot open the .vbtile";
            return false;
        }
    }
    TileHeader th{};
    const bool read = readAt(0, &th, sizeof th);
    // packed a record at a time (world/tilepack.h): VBTILE2 XPRESS, VBTILE3 LZMS (the shipped one)
    const bool lzms = read && std::memcmp(th.magic, "VBTILE3", 7) == 0;
    packed_ = lzms || (read && std::memcmp(th.magic, "VBTILE2", 7) == 0);
    codec_ = lzms ? kTpLzms : kTpXpress;
    if (!read || (!packed_ && std::memcmp(th.magic, "VBTILE1", 7) != 0) || th.levels != kLevels || th.tile != kTile) {
        if (err) *err = "not a VBTILE1/2/3 file of this layout";
        if (f_) std::fclose(f_);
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
        if (readAt(sizeof th, &n, 8) && n == rec) {
            packOff_.resize(size_t(n) + 1);
            if (!readAt(sizeof th + 8, packOff_.data(), packOff_.size() * 8)) packOff_.clear();
        }
        if (packOff_.empty()) {
            if (err) *err = "a VBTILE2 file with a bad record table";
            if (f_) std::fclose(f_);
            f_ = nullptr;
            return false;
        }
    }
    return true;
}

bool DemTiles::reopenLocal(const std::string &path, std::string *err) {
    if (remote_) {
        if (err) *err = "a streamed map";
        return false;
    }
    FILE *nf = std::fopen(path.c_str(), "rb");
    if (!nf) {
        if (err) *err = "cannot open " + path;
        return false;
    }
    TileHeader th{};
    const bool read = std::fread(&th, 1, sizeof th, nf) == sizeof th;
    // (...OR A PACKED ONE -- user 2026-12-02, earth.bat's 100 km: "dont do the whole 100km, just do my current area":
    //  tools/vbtpatch makes one square of the packed .vbtile again into <map>.vbtile.patch, the rest copied; its record
    //  table read here as open() reads it)
    const bool lzms = read && std::memcmp(th.magic, "VBTILE3", 7) == 0;
    const bool packed = lzms || (read && std::memcmp(th.magic, "VBTILE2", 7) == 0);
    if (!read || (!packed && std::memcmp(th.magic, "VBTILE1", 7) != 0) || th.levels != kLevels || th.tile != kTile || th.w0 != w0 || th.h0 != h0) {
        std::fclose(nf);
        if (err) *err = "not the same map's layout (size changed?)";
        return false;
    }
    if (std::fabs(th.datum - datum) > 1e-3f) {   // (everything reads heights over this datum -- a moved one needs a relaunch)
        std::fclose(nf);
        if (err) *err = "its datum moved (the lowest ground changed) -- restart to take it";
        return false;
    }
    std::vector<uint64_t> table;
    if (packed) {
        uint64_t n = 0, rec = 0;
        for (int d = 0; d < kLevels; ++d) rec += uint64_t(tilesX(d)) * uint64_t(tilesY(d));
        if (_fseeki64(nf, int64_t(sizeof th), SEEK_SET) == 0 && std::fread(&n, 8, 1, nf) == 1 && n == rec) {
            table.resize(size_t(n) + 1);
            if (std::fread(table.data(), 8, table.size(), nf) != table.size()) table.clear();
        }
        if (table.empty()) {
            std::fclose(nf);
            if (err) *err = "a packed .vbtile with a bad record table";
            return false;
        }
    }
    {
        std::lock_guard<std::mutex> fl(fileMu_);   // (the order readAt and tile keep: never mu_ across a read)
        std::lock_guard<std::mutex> l(mu_);
        if (f_) std::fclose(f_);
        f_ = nf;
        packed_ = packed;
        codec_ = lzms ? kTpLzms : kTpXpress;
        packOff_.swap(table);
        cache_.clear();
        lru_.clear();
        cachedBytes = 0;
        rampCount = th.rampCount;
        std::memcpy(ramp, th.ramp, sizeof ramp);
    }
    {
        std::lock_guard<std::mutex> l(warmMu_);
        warmKnown_.clear();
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
            if (!readAt(packOff_[size_t(r)], blob.data(), blob.size())) blob.clear();
        }
        thread_local std::vector<uint8_t> *rawP = nullptr;   // (see tpBuf -- blink and per-thread constructors)
        if (!rawP) rawP = new std::vector<uint8_t>();
        std::vector<uint8_t> &raw = *rawP;
        raw.resize(kRecord);
        if (!blob.empty() && tpUnpack(blob.data(), blob.size(), raw.data(), raw.size(), codec_)) {
            std::memcpy(t->h.data(), raw.data(), t->h.size() * 2);
            std::memcpy(t->c.data(), raw.data() + t->h.size() * 2, t->c.size());
        }
    } else if (remote_) {   // (a raw record streamed -- the live converter's, tools/livemap.py: ONE range, the
                            //  prefetch's own, so what it put in the disk cache is what is read)
        const uint64_t off = levelBase_[d] + (uint64_t(ty) * uint64_t(tilesX(d)) + uint64_t(tx)) * kRecord;
        thread_local std::vector<uint8_t> *rawP = nullptr;   // (see tpBuf -- blink and per-thread constructors)
        if (!rawP) rawP = new std::vector<uint8_t>();
        std::vector<uint8_t> &raw = *rawP;
        raw.resize(kRecord);
        if (readAt(off, raw.data(), kRecord)) {
            std::memcpy(t->h.data(), raw.data(), t->h.size() * 2);
            std::memcpy(t->c.data(), raw.data() + t->h.size() * 2, t->c.size());
        }
    } else {
        const uint64_t off = levelBase_[d] + (uint64_t(ty) * uint64_t(tilesX(d)) + uint64_t(tx)) * kRecord;
        readAt(off, t->h.data(), t->h.size() * 2);
        readAt(off + t->h.size() * 2, t->c.data(), t->c.size());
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
