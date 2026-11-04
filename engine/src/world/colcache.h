// ===========================================================================
// world/colcache.h -- WHAT THE LIFE ASKS OF A COLUMN, ASKED ONCE
// ===========================================================================
//
// (user 2026-09-30: "profile the entire engine again ... find optimizations
//  without sacrificing visual quality ... the hitching is currently really
//  bad".)
//
// MEASURED: the marchers' step was 2.0-3.0 ms of every frame, worst 7.4, for
// ~80 animals -- 25-37 us each -- and nearly all of it is three questions about
// a ground column: how high (heightVox), is it under water (the lake line and
// wetColumn), is it a beach (topMaterial). Each animal asks ~150 of them a
// frame: two look-ahead rays of ~16 samples, three questions a sample, and 24
// corners for the smoothed footing. On the DEM worlds every one of those is a
// bilinear read, the seam blends and the biome weights, from scratch.
//
// AN ANIMAL WALKS 2 CM A FRAME OVER 10 CM COLUMNS, so the columns it asks this
// frame are almost all the ones it asked the last few: the answers are kept,
// keyed by column, in a direct-mapped table (a clash simply recomputes). The
// same answers, exactly -- this is a memo, not an approximation -- so nothing
// any animal does changes.
//
// WHAT CAN CHANGE UNDER IT: the ground, where somebody digs -- so a column in
// a chunk with edits is never cached for height (the probe asks the edit layer
// as before); and anything a runtime setting moves (the water line) -- so every
// entry expires kLifeSec after it was made, which is shorter than anybody can
// notice and still hundreds of frames of reuse.
//
// MAIN THREAD ONLY: no locks. The meshers never see it.
// ---------------------------------------------------------------------------
#pragma once

#include <climits>
#include <cmath>
#include <cstdint>
#include <unordered_map>
#include <vector>

#include "world/voxelworld.h"

namespace v2 {

class ColumnCache {
  public:
    ColumnCache() : t_(size_t(1) << kBits) {}

    // Call once a frame with the frame's clock -- see kLifeSec.
    void tick(double nowSec) {
        if (nowSec - genAt_ >= kLifeSec || nowSec < genAt_) {
            ++gen_;
            genAt_ = nowSec;
        }
    }
    void clear() { ++gen_; }

    // The generator's top voxel -- VoxelTerrain::heightVox, remembered.
    int heightVox(const VoxelTerrain &t, int i, int j) {
        E &e = at(i, j);
        if (e.h == kUnset) {
            TerrainMemo memo;
            e.h = t.heightVox(i, j, memo);
        }
        return e.h;
    }

    // walkGroundM, remembered where nothing has been dug: the top surface in
    // metres. A chunk with edits goes to the probe exactly as before.
    float groundM(const VoxelTerrain &t, const EditStore *edits, float x, float z) {
        const int i = int(std::floor(x / VOXEL_M)), j = int(std::floor(z / VOXEL_M));
        if (edits && chunkEdited(*edits, EditStore::floorDiv(i, CHUNK_VOX), EditStore::floorDiv(j, CHUNK_VOX))) {
            TerrainProbe probe(&t, edits);
            return float(probe.topVox(i, j) + 1) * VOXEL_M;
        }
        return float(heightVox(t, i, j) + 1) * VOXEL_M;
    }

    // HAS ANYBODY DUG IN THIS CHUNK -- EditStore::get takes a lock the 26
    // mesher threads also take, and walkGroundM asked it on every probe. The
    // answer is kept until the store's revision moves, which is the moment
    // somebody digs, so a fresh hole is seen on the very next probe.
    bool chunkEdited(const EditStore &edits, int cx, int cz) {
        const uint64_t rev = edits.revision();
        if (rev != editRev_) {
            editRev_ = rev;
            edited_.clear();
        }
        const long long key = ((long long)(cx) << 32) ^ (long long)(uint32_t)cz;
        const auto it = edited_.find(key);
        if (it != edited_.end()) return it->second;
        const bool e = edits.get(cx, cz) != nullptr;
        edited_.emplace(key, e);
        return e;
    }

    // App::wetColumnAt, remembered: the lake line, the height, wetColumn.
    bool wet(const VoxelTerrain &t, float x, float z) {
        const int i = int(std::floor(x / VOXEL_M)), j = int(std::floor(z / VOXEL_M));
        E &e = at(i, j);
        if (e.wet < 0) {
            TerrainMemo memo;
            const int line = t.lakeLineAt(t.wx(i), t.wx(j), memo);
            if (line == VoxelTerrain::kNoWaterVox) {
                e.wet = 0;
            } else {
                if (e.h == kUnset) e.h = t.heightVox(i, j, memo);
                e.wet = t.wetColumn(i, j, e.h, line, memo) ? 1 : 0;
            }
        }
        return e.wet != 0;
    }

    // App::sandAt, remembered: a beach column outside the desert.
    bool sand(const VoxelTerrain &t, float x, float z) {
        const int i = int(std::floor(x / VOXEL_M)), j = int(std::floor(z / VOXEL_M));
        E &e = at(i, j);
        if (e.sand < 0) {
            if (t.desertMix(x, z) >= 0.5f) {
                e.sand = 0;
            } else {
                TerrainMemo memo;
                if (e.h == kUnset) e.h = t.heightVox(i, j, memo);
                // ...AND THE TROPICS' BEACH (2026-10-02, user: "keep all of the life
                // off the beach of the tropics"): its gold sand is the block's ramp
                // entry 8/9, not mat::SAND, so the material test called it ground
                e.sand = (isSand(t.topMaterial(i, j, e.h, memo)) ||
                          (t.hasTropicsMap() && t.tropicsAt(x, z) && t.tropicsBeach(x, z))) ? 1 : 0;
            }
        }
        return e.sand != 0;
    }

    // hits and misses since the last call -- for V2_MARCH_PROF
    void takeStats(long long *hits, long long *misses) {
        *hits = hits_, *misses = misses_;
        hits_ = misses_ = 0;
    }

  private:
    static constexpr int kBits = 17;   // 131,072 columns: ~2 MB
    static constexpr double kLifeSec = 2.0;
    static constexpr int kUnset = INT_MIN;
    struct E {
        long long key = LLONG_MIN;
        uint32_t gen = 0;
        int h = kUnset;
        int8_t wet = -1, sand = -1;
    };
    E &at(int i, int j) {
        const long long key = ((long long)(i) << 32) ^ (long long)(uint32_t)j;
        uint64_t hsh = uint64_t(key) * 0x9E3779B97F4A7C15ull;
        E &e = t_[size_t(hsh >> (64 - kBits))];
        if (e.key != key || e.gen != gen_) {
            e = E{};
            e.key = key;
            e.gen = gen_;
            ++misses_;
        } else {
            ++hits_;
        }
        return e;
    }
    std::vector<E> t_;
    std::unordered_map<long long, bool> edited_;   // by chunk -- see chunkEdited
    uint64_t editRev_ = ~0ull;
    uint32_t gen_ = 1;
    double genAt_ = -1e30;
    long long hits_ = 0, misses_ = 0;
};

}  // namespace v2
