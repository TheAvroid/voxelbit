// ---------------------------------------------------------------------------
// bedtiles.h -- A LAKE'S BED, FROM DISK IN TILES (Lake Tahoe, 2026-10-10, user:
// "recreate lake tahoe again with our new terrain engine").
//
// The 1 m DEM is hydro-flattened -- a lake is a flat at its surface -- and the
// clipmap dug every lake by its distance to the shore, never deeper than 10 m.
// Lake Tahoe is 501 m deep. tools/geobake --bathy lays the USGS 1998 multibeam
// survey under the DEM's own surface and writes <name>.vbbed beside the .vbdem:
// "VBBED1", float x0, z0 (the block's WORLD NW corner), cell (2 m), int32 tc,
// tilesX, tilesY, int64 offset a tile (0: no lake bed there), then each stored
// tile: tc^2 uint16, the depth under the surface in cm (0: none).
//
// ClipGround reads a View of the cells under the strip it builds; a water
// column with a depth there takes it (bilinear among the cells that have one),
// one without keeps the shore rule.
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

struct BedTiles {
    static constexpr size_t kCacheBytes = 64ull << 20;

    bool open(const std::string &path, std::string *err);
    ~BedTiles();
    bool ok() const { return f_ != nullptr; }

    float x0 = 0.0f, z0 = 0.0f, cell = 2.0f;
    int tc = 256, tilesX = 0, tilesY = 0;
    size_t stored = 0;

    // THE WHOLE LAKE'S DEPTH, COARSE AND WHOLE (user 2026-10-12: "underwater has these weird pillar artifacts"):
    // the survey averaged into 32 m cells and every hole filled from the nearest surveyed cell at ANY distance --
    // a hole past the fine fill (64 m) or a 512 m tile with no survey at all used to fall to the shore rule's 10 m
    // and stood up from Tahoe's 400 m floor as a column to near the surface. Built once beside the .vbbed
    // (<name>.vbbed.coarse) and read at open.
    struct Coarse {
        int w = 0, h = 0;
        float x0 = 0.0f, z0 = 0.0f, cell = 32.0f;
        std::vector<uint16_t> cm;   // centimetres, every cell filled
        float depthM(double wx, double wz) const;
    };
    std::shared_ptr<const Coarse> coarse_;
    // THE SURVEYED LAKE'S SURFACE, metres above the map's datum (ClipGround sets it at load from the DEM under
    // surveyedAt): the survey is LAKE TAHOE's -- Fallen Leaf Lake, 45 m higher, sat on its grid and took junk depths
    // (half of it ~0 m: a straight seam), and every pond would have taken the fill's Tahoe depths. Water whose surface
    // is not this one's is not the survey's (ClipGround::waterDepthM). -1e9: not known (everything is).
    float levelM = -1.0e9f;
    // ...OR SEVERAL LAKES, EACH AT ITS OWN SURFACE (2026-11-27, user: "implement" real lake depth -- the North Cascades'
    // three reservoirs, Ross ~495 m, Diablo ~366 m, Gorge lower, in one bed file): <name>.vbbed.levels, one surface a
    // line (metres, the DEM's datum), read at open; when it is there, water at ANY of them takes the bed (within the same
    // tolerances levelM had) and levelM is the first. No file: levelM's one median, as Tahoe has always had.
    static constexpr int kMaxLevels = 8;
    float levels[kMaxLevels] = {};
    int nLevels = 0;
    bool levelNear(float hm, float tol) const {
        for (int i = 0; i < nLevels; ++i)
            if (hm - levels[i] <= tol && levels[i] - hm <= tol) return true;
        return false;
    }
    std::vector<std::pair<double, double>> surveyedAt;   // a few surveyed cells' world (x, z), for that

    struct View {
        int i0 = 0, j0 = 0, w = 0, h = 0;
        float x0 = 0.0f, z0 = 0.0f, cell = 2.0f;
        bool any = false;
        std::vector<uint16_t> cm;
        std::shared_ptr<const Coarse> coarse;   // the whole lake's (any view of a bed file has it, holes or not)
        float levelM = -1.0e9f;                 // the surveyed lake's surface (BedTiles::levelM)
        float levels[BedTiles::kMaxLevels] = {};   // ...or the lakes' surfaces (BedTiles::levels, the .levels file)
        int nLevels = 0;
        bool levelNear(float hm, float tol) const {
            for (int i = 0; i < nLevels; ++i)
                if (hm - levels[i] <= tol && levels[i] - hm <= tol) return true;
            return false;
        }
        float coarseDepthM(double wx, double wz) const { return coarse ? coarse->depthM(wx, wz) : -1.0f; }
        // the depth under the surface at a world point, metres (< 0: none known)
        float depthM(double wx, double wz) const;
        // THE SURVEY'S HOLES, FILLED (2026-10-11, user: "theres also a hard wall at the border of the
        // water"): the 1998 survey has no depth along much of the shore, and the shore rule dug those
        // cells to 10 m right beside surveyed cells a few decimetres deep -- a pit, walled where the survey
        // began. `nearCm`: each cell's NEAREST surveyed depth within kFillCells (0: none), so the clipmap
        // can hold the shore rule to the survey round it. fillHoles() makes it (view() calls it).
        static constexpr int kFillCells = 32;   // 64 m of 2 m cells
        std::vector<uint16_t> nearCm;
        void fillHoles();
        float nearDepthM(double wx, double wz) const;   // < 0: no survey within kFillCells
    };
    View view(double wx0, double wz0, double wx1, double wz1);

    size_t cachedBytes = 0, loads = 0;

  private:
    using Tile = std::vector<uint16_t>;
    std::shared_ptr<const Tile> tile(int a, int b);
    void buildCoarse(const std::string &path);
    FILE *f_ = nullptr;
    std::vector<int64_t> off_;
    std::mutex mu_, fileMu_;
    struct Entry {
        std::shared_ptr<const Tile> tile;
        std::list<uint64_t>::iterator lru;
    };
    std::unordered_map<uint64_t, Entry> cache_;
    std::list<uint64_t> lru_;
};

}  // namespace v2
