// ---------------------------------------------------------------------------
// rocktiles.h -- THE LIDAR ROCKS, FROM DISK IN TILES (the streaming test,
// user 2026-10-09: "ddo rocks too").
//
// tools/lpc2veg measures each boulder's top above the bare earth at 0.5 m from
// the survey's points (smooth, hard, solid returns, not under a crown);
// tools/rock2tiles packs those rasters into one .vbrocks beside the .vbdem, in
// WORLD metres, as 128 m tiles (256 x 256 cells) -- only the tiles with rock in
// them are stored. Each cell: its top in cm above the ground, and its distance
// to the rock's edge (cm), from which the shoulders round off.
//
// The clipmap's finer levels (kRockLevels) read a View of the cells under the
// strip they build and stand every column under a rock that much taller,
// flagged Rock: the prototype's boulders (b2aeb410's GroundTile) -- heights
// blended among ROCK cells only, the outline where rock holds half the blend,
// a quarter-circle shoulder by the distance to the edge, no side steeper than
// ~60 degrees, nothing under 12 cm (the ground's own roughness).
// ---------------------------------------------------------------------------
#pragma once

#include <cstdint>
#include <cstdio>
#include <list>
#include <memory>
#include <mutex>
#include <string>
#include <unordered_map>
#include <vector>

namespace v2 {

struct RockTiles {
    static constexpr size_t kCacheBytes = 128ull << 20;

    struct Tile {
        std::vector<uint16_t> cm;   // top above the ground, cm (0: no rock)
        std::vector<uint8_t> e;     // distance to the rock's edge, cm
    };

    bool open(const std::string &path, std::string *err);
    ~RockTiles();
    bool ok() const { return f_ != nullptr; }

    float x0 = 0.0f, z0 = 0.0f, cell = 0.5f;   // world NW corner of tile (0, 0); a cell, metres
    int tc = 256, tilesX = 0, tilesY = 0;
    size_t stored = 0;                          // tiles with rock

    // One tile, from the cache or the file (null: no rock there).
    std::shared_ptr<const Tile> tile(int a, int b);

    // THE CELLS UNDER A WORLD RECTANGLE, copied dense (no lock to sample).
    struct View {
        int i0 = 0, j0 = 0, w = 0, h = 0;   // cells [i0, i0+w) x [j0, j0+h) of the whole raster
        float x0 = 0.0f, z0 = 0.0f, cell = 0.5f;
        bool any = false;                   // a rock anywhere in it
        std::vector<uint16_t> cm;
        std::vector<uint8_t> e;
        // how much taller the ground stands at a world point: the boulder, metres (0: none)
        float raiseM(double wx, double wz) const;
    };
    View view(double wx0, double wz0, double wx1, double wz1);

    size_t cachedBytes = 0, loads = 0;

  private:
    FILE *f_ = nullptr;
    std::vector<int64_t> off_;   // a tile's offset in the file (0: none)
    // VBROCKS2 (world/tilepack.h): each stored tile a packed blob of len_ bytes at off_
    bool packed_ = false;
    int codec_ = 0;   // VBROCKS3: the tiles are LZMS (kTpLzms), VBROCKS2 XPRESS
    std::vector<uint32_t> len_;
    std::mutex mu_, fileMu_;
    struct Entry {
        std::shared_ptr<const Tile> tile;
        std::list<uint64_t>::iterator lru;
    };
    std::unordered_map<uint64_t, Entry> cache_;
    std::list<uint64_t> lru_;
};

}  // namespace v2
