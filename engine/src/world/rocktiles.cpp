// ---------------------------------------------------------------------------
// rocktiles.cpp -- see rocktiles.h.
// ---------------------------------------------------------------------------
#include "world/rocktiles.h"
#include "world/tilepack.h"   // VBROCKS2's tiles

#include <algorithm>
#include <cmath>
#include <cstring>

namespace v2 {

bool RockTiles::open(const std::string &path, std::string *err) {
    f_ = std::fopen(path.c_str(), "rbN");
    if (!f_) {
        if (err) *err = "cannot open " + path;
        return false;
    }
    char mg[8] = {};
    float hd[3] = {};
    int32_t ti[3] = {};
    const bool read = std::fread(mg, 8, 1, f_) == 1;
    // packed a tile at a time (world/tilepack.h): VBROCKS2 XPRESS, VBROCKS3 LZMS (the shipped one)
    const bool lzms = read && std::memcmp(mg, "VBROCKS3", 8) == 0;
    packed_ = lzms || (read && std::memcmp(mg, "VBROCKS2", 8) == 0);
    codec_ = lzms ? kTpLzms : kTpXpress;
    if (!read || (!packed_ && std::memcmp(mg, "VBROCKS1", 8) != 0) || std::fread(hd, 4, 3, f_) != 3 ||
        std::fread(ti, 4, 3, f_) != 3 || ti[0] <= 0 || ti[1] <= 0 || ti[2] <= 0) {
        if (err) *err = path + " is not a .vbrocks";
        std::fclose(f_);
        f_ = nullptr;
        return false;
    }
    x0 = hd[0], z0 = hd[1], cell = hd[2];
    tc = ti[0], tilesX = ti[1], tilesY = ti[2];
    off_.resize(size_t(tilesX) * size_t(tilesY));
    if (packed_) len_.resize(off_.size());   // VBROCKS2: the offsets, then each blob's length
    if (std::fread(off_.data(), 8, off_.size(), f_) != off_.size() ||
        (packed_ && std::fread(len_.data(), 4, len_.size(), f_) != len_.size())) {
        if (err) *err = path + ": short index";
        std::fclose(f_);
        f_ = nullptr;
        return false;
    }
    stored = 0;
    for (int64_t o : off_) stored += o != 0;
    return true;
}

RockTiles::~RockTiles() {
    if (f_) std::fclose(f_);
}

std::shared_ptr<const RockTiles::Tile> RockTiles::tile(int a, int b) {
    if (!f_ || a < 0 || b < 0 || a >= tilesX || b >= tilesY) return nullptr;
    const int64_t o = off_[size_t(b) * size_t(tilesX) + size_t(a)];
    if (o == 0) return nullptr;
    const uint64_t k = uint64_t(uint32_t(b)) << 32 | uint64_t(uint32_t(a));
    {
        std::lock_guard<std::mutex> l(mu_);
        auto it = cache_.find(k);
        if (it != cache_.end()) {
            lru_.splice(lru_.begin(), lru_, it->second.lru);
            return it->second.tile;
        }
    }
    // read WITHOUT the cache's lock, as DemTiles does
    auto t = std::make_shared<Tile>();
    const size_t n = size_t(tc) * size_t(tc);
    t->cm.resize(n);
    t->e.resize(n);
    if (packed_) {   // VBROCKS2: the blob read under the file's lock, unpacked outside it
        std::vector<uint8_t> blob(len_[size_t(b) * size_t(tilesX) + size_t(a)]);
        {
            std::lock_guard<std::mutex> fl(fileMu_);
            if (_fseeki64(f_, o, SEEK_SET) != 0 || std::fread(blob.data(), 1, blob.size(), f_) != blob.size()) blob.clear();
        }
        thread_local std::vector<uint8_t> *rawP = nullptr;   // (no per-thread constructor: blink -- see tilepack.cpp)
        if (!rawP) rawP = new std::vector<uint8_t>();
        std::vector<uint8_t> &raw = *rawP;
        raw.resize(n * 3);
        if (!blob.empty() && tpUnpack(blob.data(), blob.size(), raw.data(), raw.size(), codec_)) {
            std::memcpy(t->cm.data(), raw.data(), n * 2);
            std::memcpy(t->e.data(), raw.data() + n * 2, n);
        }
    } else {
        std::lock_guard<std::mutex> fl(fileMu_);
        if (_fseeki64(f_, o, SEEK_SET) == 0) {
            std::fread(t->cm.data(), 2, n, f_);
            std::fread(t->e.data(), 1, n, f_);
        }
    }
    const size_t bytes = n * 3;
    std::lock_guard<std::mutex> l(mu_);
    auto it = cache_.find(k);
    if (it != cache_.end()) return it->second.tile;
    ++loads;
    lru_.push_front(k);
    cache_[k] = Entry{t, lru_.begin()};
    cachedBytes += bytes;
    while (cachedBytes > kCacheBytes && !lru_.empty()) {
        cache_.erase(lru_.back());
        lru_.pop_back();
        cachedBytes -= bytes;
    }
    return t;
}

auto RockTiles::view(double wx0, double wz0, double wx1, double wz1) -> View {
    View v;
    v.x0 = x0, v.z0 = z0, v.cell = cell;
    if (!f_) return v;
    const int N = tilesX * tc, M = tilesY * tc;
    const int i0 = std::clamp(int(std::floor((wx0 - x0) / cell)) - 1, 0, N);
    const int j0 = std::clamp(int(std::floor((wz0 - z0) / cell)) - 1, 0, M);
    const int i1 = std::clamp(int(std::ceil((wx1 - x0) / cell)) + 1, 0, N);
    const int j1 = std::clamp(int(std::ceil((wz1 - z0) / cell)) + 1, 0, M);
    if (i1 <= i0 || j1 <= j0) return v;
    v.i0 = i0, v.j0 = j0, v.w = i1 - i0, v.h = j1 - j0;
    v.cm.assign(size_t(v.w) * size_t(v.h), 0);
    v.e.assign(v.cm.size(), 0);
    for (int b = j0 / tc; b <= (j1 - 1) / tc; ++b)
        for (int a = i0 / tc; a <= (i1 - 1) / tc; ++a) {
            const std::shared_ptr<const Tile> t = tile(a, b);
            if (!t) continue;
            v.any = true;
            const int ya = std::max(j0, b * tc), yb = std::min(j1, b * tc + tc);
            const int xa = std::max(i0, a * tc), xb = std::min(i1, a * tc + tc);
            for (int y = ya; y < yb; ++y) {
                const size_t src = size_t(y - b * tc) * tc + size_t(xa - a * tc);
                const size_t dst = size_t(y - j0) * v.w + size_t(xa - i0);
                std::memcpy(&v.cm[dst], &t->cm[src], size_t(xb - xa) * 2);
                std::memcpy(&v.e[dst], &t->e[src], size_t(xb - xa));
            }
        }
    return v;
}

float RockTiles::View::raiseM(double wx, double wz) const {
    if (!any) return 0.0f;
    const double fx = (wx - x0) / cell - 0.5 - i0, fz = (wz - z0) / cell - 0.5 - j0;
    const int ix = int(std::floor(fx)), iz = int(std::floor(fz));
    if (ix < -1 || iz < -1 || ix >= w || iz >= h) return 0.0f;
    // SMOOTHER AND ROUNDER (Lake Tahoe, 2026-10-10, user: "can you make the rocks smoother
    // and rounder instead of sharp and pointy"): the lidar's 0.5 m tops are noisy -- a cell
    // a return higher than its neighbour is a spike -- and four bilinear taps passed every
    // spike on. Now SIXTEEN, Gaussian-weighted (sigma 0.9 cell, ~0.45 m) round the point:
    // the height a soft mean over the rock cells, the outline where rock holds under 45% of
    // the weight (a rounded footprint, not a staircase of cells), a dome shoulder as wide as
    // the rock is tall, and no side steeper than ~50 degrees.
    float hs = 0.0f, ws = 0.0f, es = 0.0f, wall = 0.0f;
    for (int dz = -1; dz <= 2; ++dz)
        for (int dx = -1; dx <= 2; ++dx) {
            const int qx = ix + dx, qz = iz + dz;
            const float ddx = float(qx) - float(fx), ddz = float(qz) - float(fz);
            const float wq = std::exp(-(ddx * ddx + ddz * ddz) * (1.0f / (2.0f * 1.21f)));   // (sigma 1.1 cells: softer, 2026-10-29)
            wall += wq;
            if (qx < 0 || qz < 0 || qx >= w || qz >= h) continue;
            const size_t k = size_t(qz) * size_t(w) + size_t(qx);
            if (!cm[k]) continue;
            hs += wq * float(cm[k]) * 0.01f;
            es += wq * float(e[k]) * 0.01f;
            ws += wq;
        }
    const float cover = wall > 0.0f ? ws / wall : 0.0f;
    if (cover < 0.45f) return 0.0f;   // the outline
    const float H = hs / ws;
    // the distance in from the outline, less how far this point sits outside the rock's core
    const float din = std::max(0.0f, es / ws - (1.0f - cover) * 1.2f * cell);
    const float shoulder = std::clamp(1.5f * H, 0.45f, 2.7f);   // (half again as wide: rounder, 2026-10-29 -- "way more rounder")
    const float t = std::min(1.0f, din / shoulder + 0.1f);
    const float round = std::sqrt(std::max(0.0f, 1.0f - (1.0f - t) * (1.0f - t)));
    const float r = std::min(H * round, 1.2f * (din + 0.1f));
    return r < 0.12f ? 0.0f : r;
}

}  // namespace v2
