// ---------------------------------------------------------------------------
// groundmesh.h -- THE GROUND AS TRIANGLES, FOR THE RAYS NOBODY LOOKS ALONG (the
// Kebler prototype's step 2, 2026-10-10).
//
// MEASURED FIRST (headless, 3820x1990 out, DLSS Performance, trees off, the
// streaming test standing in its forest): the trace was 43 ms, and 38 of it was
// the SHADOW and BOUNCE rays walking the clipmap (TraceGround.slang) -- the
// camera's own walk ~2.4. A camera ray's neighbours walk the same columns, so its
// texture reads are cache hits; a bounce goes anywhere, ~50 steps a ray through
// ~200 MB of slices, and each step is a memory miss. Coarser walks, distance
// bands, the radiance cache and fewer bounces together stopped at ~21 ms. Rays
// that go anywhere are what the RT cores are for -- v1.6 traced ALL its rays,
// six bounces, against triangles in 7.6 ms.
//
// SO: the camera keeps the exact 10 cm columns (it is what you see), and every
// other ray traces THIS -- a smooth triangle mesh of the ground in square tiles
// round the eye, four rings of them (1, 4, 16, 64 m cells), each tile its own
// small structure in the top level under its own mask (MASK_GROUND: the camera's
// rays never see it). A vertex is the LOWEST 1 m sample round it, a little
// under, so the mesh lies just below the columns and a ray leaving a column top
// does not catch on it. It shapes bounce light and distant shadows; nobody sees it.
//
// NO HITCH, BY CONSTRUCTION -- the opposite of v1.6's chunks: every buffer
// (vertices, structures, scratch, staging) is made at start and never grows; a
// tile is 8,192 triangles, built at most kBuildsPerFrame a frame, nearest first,
// never compacted, never waited on; the heights are gathered on a worker, so a
// disk read never lands on the frame. A slot is reused only once no top level
// can still name it (kRetireFrames).
// ---------------------------------------------------------------------------
#pragma once

#include "core/vecmath.h"
#include "world/demtiles.h"

#include <array>
#include <atomic>
#include <condition_variable>
#include <cstdint>
#include <deque>
#include <functional>
#include <mutex>
#include <thread>
#include <unordered_map>
#include <vector>

#include "Core/API/Buffer.h"
#include "Core/API/RenderContext.h"
#include "Core/API/RtAccelerationStructure.h"

namespace v2 {

class World;

struct GroundMesh {
    static constexpr int kCells = 64;                 // a tile is kCells x kCells cells
    static constexpr int kVerts = kCells + 1;         // ...and (kCells+1)^2 vertices
    static constexpr int kRings = 4;
    static constexpr int kSide = 15;                  // tiles a side, every ring (odd: the eye's tile in the middle)
    static constexpr int kSlots = 900;                // 4 rings, the inner holes cut, plus room to retire
    static constexpr int kBuildsPerFrame = 3;
    static constexpr uint64_t kRetireFrames = 10;   // > the band's publish lag (4) + frames in flight
    static constexpr float kUnderM = 0.15f;           // how far under the lowest column a vertex sits
    static float cellM(int r) { return float(1 << (2 * r)); }      // 1, 4, 16, 64 m
    static float tileM(int r) { return cellM(r) * float(kCells); } // 64, 256, 1024, 4096 m

    // The buffers, once. `tiles` is the streamed ground's own data (ClipGround's).
    bool init(const Falcor::ref<Falcor::Device> &device, Falcor::RenderContext *ctx, DemTiles *tiles);
    // Once a frame (after the clipmap's update): tiles in and out round the eye
    // (LOCAL metres; originX/Z the world point local 0 stands on), finished tiles
    // uploaded and built, and the World's ground band set when it changed.
    void update(Falcor::RenderContext *ctx, const Vec3 &eye, double originX, double originZ, World &world);
    // THE GROUND WAS DUG in this WORLD rectangle (metres): the fine rings' tiles over
    // it are gathered again -- into a fresh slot, the old one live until the new is
    // built, so there is never a frame with a hole in the mesh
    void invalidate(double x0, double z0, double x1, double z1);
    // the lowest dug top in a world rectangle, metres (ClipGround::editLowM; read on the worker)
    std::function<float(double, double, double, double)> editLow;
    // ...and the shore's low (ClipGround::shoreLowM -- water.bat's sand eased under the lidar to its water): every ring
    std::function<float(double, double, double, double)> shoreLow;
    // THE LAKES DRAINED ([L]'s WORLD box, water off, 2026-10-11): the DEM is hydro-flattened, so the
    // mesh lay on the old water's surface -- a lid over the dry bed, and every sun ray from the bed hit
    // it (the drained bay came out black). While set, a vertex over lake cover drops kLakeDropM, below
    // the deepest bed (Tahoe's ~500 m): the bed is lit, its sides a steep wall. Read on the worker;
    // regatherAll() after a change.
    bool dropLakes = false;
    static constexpr float kLakeDropM = 600.0f;   // (the fallback, with no drainedDepth)
    // ...TO THE BED THE COLUMNS SHOW, NOT 600 M (user 2026-10-12, a video: "the terrain is failing to load when
    // flying fast above it" -- dark walls standing in the hills): the cover map calls every tarn, pond and wet
    // patch water, and on the coarse rings one vertex is 16-64 m of ground -- so a pond dropped a whole cell
    // 600 m into a pit whose sides the far camera rays (camSoft) saw as walls, popping in as tiles streamed.
    // ClipGround::drainedDepthOver: the depth the levels themselves dig a drained lake to.
    std::function<std::function<float(double, double)>(const DemTiles::View &, double, double, double, double)>
        drainedDepth;
    // EVERY LIVE TILE GATHERED AGAIN (the WORLD box's water switched live, 2026-10-11 -- a mesh left
    // drained under a filled lake cast its half-dropped triangles' shadows on the shallows as dark
    // blots): as invalidate's, each into a fresh slot, a few a frame as the pool frees them
    void regatherAll();
    ~GroundMesh();

    bool ok = false;
    Falcor::ref<Falcor::Buffer> verts;   // every slot's vertices, float3, slot-major (the shader's gGroundVerts)
    // -- the measure (printed with the clipmap's line)
    int tilesLive = 0, builds = 0, queued = 0;
    // HOLES IN THE MESH round WORLD (x, z) out to radiusM, a sample every stepM: the samples no live tile of any ring
    // covers, and the nearest one's distance (user 2026-10-25, a video: square pits ahead when flying fast)
    int holesAround(double x, double z, double radiusM, double stepM, double *nearestM) const;
    double buildWorstMs = 0.0;
    uint64_t blasBytes = 0;

  private:
    struct Key {
        int r = 0;
        int64_t ti = 0, tj = 0;   // the tile, in its ring's own tile grid (world)
        bool operator==(const Key &o) const { return r == o.r && ti == o.ti && tj == o.tj; }
    };
    struct KeyHash {
        size_t operator()(const Key &k) const {
            return size_t(uint64_t(k.ti) * 0x9E3779B97F4A7C15ull ^ uint64_t(k.tj) * 0xC2B2AE3D27D4EB4Full ^ uint64_t(k.r));
        }
    };
    struct Slot {
        Key key;
        bool live = false;       // built and in the band
        bool busy = false;       // asked of the worker, not yet built
        uint64_t freeAt = 0;     // retired: free again from this frame
        Falcor::ref<Falcor::RtAccelerationStructure> as;
    };
    struct Job {
        int slot = -1;
        Key key;
        std::vector<float> xyz;   // kVerts^2 float3, tile-local x/z, y above the datum
    };

    Falcor::ref<Falcor::Device> device_;
    DemTiles *tiles_ = nullptr;
    std::vector<Slot> slots_;
    std::vector<int> free_;
    std::unordered_map<Key, int, KeyHash> live_;   // tile -> slot (built or being built)
    std::unordered_map<Key, int, KeyHash> redo_;   // tile -> the slot its re-gather is going into
    std::vector<std::array<double, 4>> redoRects_;   // dug world rectangles, not yet asked for
    std::vector<Key> redoAll_;                       // regatherAll's tiles, not yet asked for
    Falcor::ref<Falcor::Buffer> index_;            // the shared topology
    Falcor::ref<Falcor::Buffer> blasBuf_;          // every slot's structure, slot-major
    uint64_t blasStride_ = 0;
    Falcor::ref<Falcor::Buffer> scratch_;          // kBuildsPerFrame scratch areas
    uint64_t scratchStride_ = 0;
    Falcor::ref<Falcor::Buffer> stage_;            // mapped upload ring: kBuildsPerFrame x kStageFrames slots
    uint8_t *stagePtr_ = nullptr;
    static constexpr int kStageFrames = 4;
    uint64_t frame_ = 0;
    double placedOX_ = 1e300, placedOZ_ = 1e300;   // the origin the band was written for
    bool bandDirty_ = false;
    int framesSincePublish_ = 0;

    // the worker
    std::thread worker_;
    std::mutex mu_;
    std::condition_variable cv_;
    std::deque<Job> todo_, done_;
    bool quit_ = false;
    void workerLoop();
    void gather(Job &j);
    void publish(World &world, double originX, double originZ);
};

}  // namespace v2
