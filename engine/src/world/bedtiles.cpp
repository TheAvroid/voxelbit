// ---------------------------------------------------------------------------
// bedtiles.cpp -- see bedtiles.h.
// ---------------------------------------------------------------------------
#include "world/bedtiles.h"

#include <algorithm>
#include <cmath>
#include <cstring>

namespace v2 {

bool BedTiles::open(const std::string &path, std::string *err) {
    f_ = std::fopen(path.c_str(), "rbN");
    if (!f_) {
        if (err) *err = "cannot open " + path;
        return false;
    }
    char mg[8] = {};
    float hd[3] = {};
    int32_t ti[3] = {};
    if (std::fread(mg, 8, 1, f_) != 1 || std::memcmp(mg, "VBBED1", 6) != 0 || std::fread(hd, 4, 3, f_) != 3 ||
        std::fread(ti, 4, 3, f_) != 3 || ti[0] <= 0 || ti[1] <= 0 || ti[2] <= 0) {
        if (err) *err = path + " is not a .vbbed";
        std::fclose(f_);
        f_ = nullptr;
        return false;
    }
    x0 = hd[0], z0 = hd[1], cell = hd[2];
    tc = ti[0], tilesX = ti[1], tilesY = ti[2];
    off_.resize(size_t(tilesX) * size_t(tilesY));
    if (std::fread(off_.data(), 8, off_.size(), f_) != off_.size()) {
        if (err) *err = path + ": short index";
        std::fclose(f_);
        f_ = nullptr;
        return false;
    }
    stored = 0;
    for (int64_t o : off_) stored += o != 0;
    return true;
}

BedTiles::~BedTiles() {
    if (f_) std::fclose(f_);
}

std::shared_ptr<const BedTiles::Tile> BedTiles::tile(int a, int b) {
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
    auto t = std::make_shared<Tile>(size_t(tc) * size_t(tc), uint16_t(0));
    {
        std::lock_guard<std::mutex> fl(fileMu_);
        if (_fseeki64(f_, o, SEEK_SET) == 0) std::fread(t->data(), 2, t->size(), f_);
    }
    const size_t bytes = t->size() * 2;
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

auto BedTiles::view(double wx0, double wz0, double wx1, double wz1) -> View {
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
    for (int b = j0 / tc; b <= (j1 - 1) / tc; ++b)
        for (int a = i0 / tc; a <= (i1 - 1) / tc; ++a) {
            const std::shared_ptr<const Tile> t = tile(a, b);
            if (!t) continue;
            v.any = true;
            const int ya = std::max(j0, b * tc), yb = std::min(j1, b * tc + tc);
            const int xa = std::max(i0, a * tc), xb = std::min(i1, a * tc + tc);
            for (int y = ya; y < yb; ++y)
                std::memcpy(&v.cm[size_t(y - j0) * v.w + size_t(xa - i0)], &(*t)[size_t(y - b * tc) * tc + size_t(xa - a * tc)],
                            size_t(xb - xa) * 2);
        }
    v.fillHoles();
    return v;
}

// Two chamfer passes (3-4) carrying each known cell's depth to the cells nearest it -- a view is a
// strip's cells, ~1e5..1e6 of them near the eye. Views past kMaxFill cells (the coarse levels, kilometres
// of 2 m cells) are left unfilled: there the wall is too far to see through the water.
void BedTiles::View::fillHoles() {
    constexpr size_t kMaxFill = size_t(8) << 20;
    nearCm.clear();
    if (!any || w <= 0 || h <= 0 || size_t(w) * size_t(h) > kMaxFill) return;
    const size_t n = size_t(w) * size_t(h);
    constexpr uint16_t kFar = 0xFFFF;
    std::vector<uint16_t> dist(n, kFar);
    nearCm.assign(n, 0);
    for (size_t q = 0; q < n; ++q)
        if (cm[q]) dist[q] = 0, nearCm[q] = cm[q];
    const uint16_t lim = uint16_t(kFillCells * 3);
    auto relax = [&](size_t q, size_t p, uint16_t step) {
        if (dist[p] == kFar) return;
        const uint32_t d = uint32_t(dist[p]) + step;
        if (d < dist[q] && d <= lim) dist[q] = uint16_t(d), nearCm[q] = nearCm[p];
    };
    for (int y = 0; y < h; ++y)
        for (int x = 0; x < w; ++x) {
            const size_t q = size_t(y) * w + x;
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
            if (x + 1 < w) relax(q, q + 1, 3);
            if (y + 1 < h) {
                relax(q, q + w, 3);
                if (x + 1 < w) relax(q, q + w + 1, 4);
                if (x > 0) relax(q, q + w - 1, 4);
            }
        }
}

float BedTiles::View::nearDepthM(double wx, double wz) const {
    if (nearCm.empty()) return -1.0f;
    const double fx = (wx - x0) / cell - 0.5 - i0, fz = (wz - z0) / cell - 0.5 - j0;
    const int ix = int(std::floor(fx)), iz = int(std::floor(fz));
    if (ix < -1 || iz < -1 || ix >= w || iz >= h) return -1.0f;
    const float tx = float(fx - ix), tz = float(fz - iz);
    const float wq[4] = {(1 - tx) * (1 - tz), tx * (1 - tz), (1 - tx) * tz, tx * tz};
    const int qx[4] = {ix, ix + 1, ix, ix + 1}, qz[4] = {iz, iz, iz + 1, iz + 1};
    float s = 0.0f, ws = 0.0f;
    for (int q = 0; q < 4; ++q) {
        if (qx[q] < 0 || qz[q] < 0 || qx[q] >= w || qz[q] >= h) continue;
        const uint16_t c = nearCm[size_t(qz[q]) * size_t(w) + size_t(qx[q])];
        if (!c) continue;
        s += wq[q] * float(c) * 0.01f;
        ws += wq[q];
    }
    return ws > 0.0f ? s / ws : -1.0f;
}

float BedTiles::View::depthM(double wx, double wz) const {
    if (!any) return -1.0f;
    const double fx = (wx - x0) / cell - 0.5 - i0, fz = (wz - z0) / cell - 0.5 - j0;
    const int ix = int(std::floor(fx)), iz = int(std::floor(fz));
    if (ix < -1 || iz < -1 || ix >= w || iz >= h) return -1.0f;
    const float tx = float(fx - ix), tz = float(fz - iz);
    const float wq[4] = {(1 - tx) * (1 - tz), tx * (1 - tz), (1 - tx) * tz, tx * tz};
    const int qx[4] = {ix, ix + 1, ix, ix + 1}, qz[4] = {iz, iz, iz + 1, iz + 1};
    float s = 0.0f, ws = 0.0f;
    for (int q = 0; q < 4; ++q) {
        if (qx[q] < 0 || qz[q] < 0 || qx[q] >= w || qz[q] >= h) continue;
        const uint16_t c = cm[size_t(qz[q]) * size_t(w) + size_t(qx[q])];
        if (!c) continue;
        s += wq[q] * float(c) * 0.01f;
        ws += wq[q];
    }
    return ws > 0.0f ? s / ws : -1.0f;
}

}  // namespace v2
