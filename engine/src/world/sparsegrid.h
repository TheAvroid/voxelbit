// sparsegrid.h -- A LEVEL'S VOXELS, SPARSE (user 2026-11-10, earth.bat's Times Square: "I want you to expand the map by 4x.
// make sure the buildings are very high quality still" -> "yes do both").
//
// A level was held as DENSE grids -- the collider (levelVol_), its pristine copy, the drawn copy (levelDisplay_), the
// file's own palette indices while loading, the grounded flags -- each one byte (or bit) a cell, sky and all. Times
// Square's 100 m was 2 G cells and the game sat at 12.5 GB; 200 m is 9 G cells, ~50 GB. Its voxels are under 1% of them.
//
// So: 16^3 BRICKS, a brick made on the first write that is not AIR; an all-air brick is a null pointer and costs 16
// bytes. Bricks are SHARED between copies and copied on the first write to a shared one, so the pristine copy (level
// reset) costs nothing until something is carved. The index is VoxAsset's, k = x + z*sx + y*sx*sz, and grid[k] reads
// and `grid[k] = v` writes, so code written for the dense vectors reads the same; get(x, y, z) skips the index's two
// divisions on the hot paths (the walk's collider, collide.h volAt).
#pragma once
#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <string>
#include <vector>
#include "voxel/vox.h"

namespace v2 {

class SparseGrid {
  public:
    static constexpr int kB = 16;
    static constexpr int kB3 = kB * kB * kB;
    using Brick = std::array<uint8_t, kB3>;

    void init(int sx, int sy, int sz) {
        sx_ = sx, sy_ = sy, sz_ = sz;
        bx_ = (sx + kB - 1) / kB, by_ = (sy + kB - 1) / kB, bz_ = (sz + kB - 1) / kB;
        bricks_.assign(size_t(bx_) * size_t(by_) * size_t(bz_), nullptr);
    }
    void clear() {
        bricks_.clear();
        bricks_.shrink_to_fit();
        sx_ = sy_ = sz_ = bx_ = by_ = bz_ = 0;
    }
    bool empty() const { return sx_ == 0 || sy_ == 0 || sz_ == 0; }
    size_t size() const { return size_t(sx_) * size_t(sy_) * size_t(sz_); }
    int sx() const { return sx_; }
    int sy() const { return sy_; }
    int sz() const { return sz_; }
    int bx() const { return bx_; }
    int by() const { return by_; }
    int bz() const { return bz_; }

    uint8_t get(int x, int y, int z) const {
        const std::shared_ptr<Brick> &b = bricks_[brick(x, y, z)];
        return b ? (*b)[size_t(cell(x, y, z))] : uint8_t(0);
    }
    void set(int x, int y, int z, uint8_t v) {
        std::shared_ptr<Brick> &b = bricks_[brick(x, y, z)];
        if (!b) {
            if (!v) return;
            b = std::make_shared<Brick>();
            b->fill(0);
        } else if (b.use_count() > 1) {
            b = std::make_shared<Brick>(*b);   // (shared with a copy: this write is ours alone)
        }
        (*b)[size_t(cell(x, y, z))] = v;
    }
    uint8_t getk(size_t k) const {
        int x, y, z;
        split(k, &x, &y, &z);
        return get(x, y, z);
    }
    void setk(size_t k, uint8_t v) {
        int x, y, z;
        split(k, &x, &y, &z);
        set(x, y, z, v);
    }
    // grid[k] -- a read, or (non-const) a write through the proxy, as a dense vector's element is used
    struct Ref {
        SparseGrid *g;
        size_t k;
        operator uint8_t() const { return g->getk(k); }
        Ref &operator=(uint8_t v) {
            g->setk(k, v);
            return *this;
        }
        Ref &operator=(const Ref &o) { return *this = uint8_t(o); }
    };
    uint8_t operator[](size_t k) const { return getk(k); }
    Ref operator[](size_t k) { return Ref{this, k}; }

    // THE BRICKS THAT HOLD ANYTHING, for a pass over every voxel without visiting the sky: f(bx, by, bz, data) with
    // data the brick's 16^3 bytes (x fastest, then z, then y -- cell()), read only
    template <class F> void forEachBrick(F f) const {
        for (int y = 0; y < by_; ++y)
            for (int z = 0; z < bz_; ++z)
                for (int x = 0; x < bx_; ++x)
                    if (const std::shared_ptr<Brick> &b = bricks_[size_t(x) + size_t(z) * size_t(bx_) + size_t(y) * size_t(bx_) * size_t(bz_)])
                        f(x, y, z, b->data());
    }
    // one brick's 16^3 bytes (cell() order), or null where it holds nothing (or is off the grid)
    const uint8_t *brickData(int gx, int gy, int gz) const {
        if (gx < 0 || gy < 0 || gz < 0 || gx >= bx_ || gy >= by_ || gz >= bz_) return nullptr;
        const std::shared_ptr<Brick> &b = bricks_[size_t(gx) + size_t(gz) * size_t(bx_) + size_t(gy) * size_t(bx_) * size_t(bz_)];
        return b ? b->data() : nullptr;
    }
    size_t bricksLive() const {
        size_t n = 0;
        for (const auto &b : bricks_) n += b ? 1 : 0;
        return n;
    }
    size_t bytes() const { return bricksLive() * sizeof(Brick) + bricks_.size() * sizeof(std::shared_ptr<Brick>); }
    static int cell(int x, int y, int z) { return (x & (kB - 1)) + ((z & (kB - 1)) << 4) + ((y & (kB - 1)) << 8); }

  private:
    size_t brick(int x, int y, int z) const {
        return size_t(x >> 4) + size_t(z >> 4) * size_t(bx_) + size_t(y >> 4) * size_t(bx_) * size_t(bz_);
    }
    void split(size_t k, int *x, int *y, int *z) const {
        const size_t layer = size_t(sx_) * size_t(sz_);
        const size_t yy = k / layer, r = k - yy * layer;
        const size_t zz = r / size_t(sx_);
        *y = int(yy), *z = int(zz), *x = int(r - zz * size_t(sx_));
    }
    int sx_ = 0, sy_ = 0, sz_ = 0, bx_ = 0, by_ = 0, bz_ = 0;
    std::vector<std::shared_ptr<Brick>> bricks_;
};

// A LEVEL'S DRAWN COPY: VoxAsset's own field names over the sparse grid (levelDisplay_.a[k] reads and writes as before)
struct SparseAsset {
    int sx = 0, sy = 0, sz = 0;
    SparseGrid a;
    uint8_t at(int x, int y, int z) const {   // (0 outside, as VoxAsset::at)
        if (x < 0 || y < 0 || z < 0 || x >= sx || y >= sy || z >= sz) return 0;
        return a.get(x, y, z);
    }
};

// THE LEVEL'S FILE, STRAIGHT INTO BRICKS. voxParse composes a file into ONE dense model and toWorldWhole turns it the
// world's way up into a second -- 9 G cells each for a 200 m city. This places every piece's voxels exactly where those
// two would (the first piece of each shape, at its corner less the scene's minimum; MagicaVoxel's y is the level's z,
// its z the height) into a SparseGrid of palette entries, and hands back the palette and the upright dimensions.
inline bool loadLevelSparse(const std::string &path, SparseGrid *out, int *sx, int *sy, int *sz,
                            std::array<std::array<uint8_t, 4>, 255> *pal, std::string *err) {
    std::vector<uint8_t> raw;
    VoxScene sc;
    if (!voxLoadScene(path, &raw, &sc, err)) return false;
    std::vector<const VoxScene::Piece *> use;
    std::vector<int> seen;
    for (const VoxScene::Piece &p : sc.pieces) {
        bool had = false;
        for (int s : seen) had = had || s == p.shape;
        if (had) continue;
        seen.push_back(p.shape);
        use.push_back(&p);
    }
    if (use.empty()) {
        if (err) *err = "no models in file";
        return false;
    }
    long long minX = use[0]->ox, minY = use[0]->oy, minZ = use[0]->oz;
    long long maxX = minX + use[0]->sx, maxY = minY + use[0]->sy, maxZ = minZ + use[0]->sz;
    for (const VoxScene::Piece *p : use) {
        minX = std::min(minX, p->ox), minY = std::min(minY, p->oy), minZ = std::min(minZ, p->oz);
        maxX = std::max(maxX, p->ox + p->sx), maxY = std::max(maxY, p->oy + p->sy), maxZ = std::max(maxZ, p->oz + p->sz);
    }
    const long long w = maxX - minX, h = maxY - minY, d = maxZ - minZ;   // (MagicaVoxel's x, y, z extents)
    if (w <= 0 || h <= 0 || d <= 0 || w > 32000 || h > 32000 || d > 32000) {
        if (err) *err = "implausible level dimensions";
        return false;
    }
    *sx = int(w), *sy = int(d), *sz = int(h);   // (upright: the height is MagicaVoxel's z)
    out->init(*sx, *sy, *sz);
    for (const VoxScene::Piece *p : use) {
        const long long ox = p->ox - minX, oy = p->oy - minY, oz = p->oz - minZ;
        for (size_t q = 0; q + 4 <= p->voxelBytes; q += 4) {
            const int x = p->voxels[q], y = p->voxels[q + 1], z = p->voxels[q + 2];
            const uint8_t c = p->voxels[q + 3];
            if (!c || x >= p->sx || y >= p->sy || z >= p->sz) continue;
            const long long wx = ox + x, wy = oy + y, wz = oz + z;
            if (wx < 0 || wy < 0 || wz < 0 || wx >= w || wy >= h || wz >= d) continue;
            out->set(int(wx), int(wz), int(wy), c);
        }
    }
    *pal = sc.pal;
    return true;
}

}   // namespace v2
