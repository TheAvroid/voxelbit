// ---------------------------------------------------------------------------
// chunks.h -- the world, endlessly, a chunk at a time. CPU side only.
//
// The terrain was a fixed patch: one height field, meshed once at startup into
// one acceleration structure, with a hard edge you could walk to. This replaces
// it with a ring of chunks that follows the camera, so the wood goes on for as
// far as anyone cares to fly.
//
// THREE THINGS MAKE IT AFFORDABLE, and they are the whole design:
//
// 1. THE WORLD IS A PURE FUNCTION. heightM(x, z) and topMaterial(i, j, h) depend
//    on nothing but their arguments, so a chunk can be meshed by any thread at
//    any time with no shared state, no locking and no ordering. Nothing is ever
//    "generated" in the sense of being decided and stored -- it is recomputed,
//    identically, whenever it is needed. That is also why a chunk can be thrown
//    away and rebuilt later without the world changing under you.
//
// 2. MESHING RUNS ON WORKER THREADS, STRUCTURE BUILDS RUN BUDGETED ON THE MAIN ONE.
//    Meshing a chunk is 65k columns of noise and is the expensive half; it is
//    also pure CPU work, so it parallelises perfectly. Building the structure
//    afterwards has to be recorded on the immediate command list, so that half
//    is capped at a couple of chunks per frame. Crossing a chunk boundary
//    therefore costs a few frames of catch-up rather than one long stall.
//
// 3. NOTHING PER-CHUNK IS BOUND TO THE PIPELINE. Under OptiX this was the
//    fiddliest part of the design: every resident chunk owned a shader binding
//    table record for the life of its residency, handed its slot on when it was
//    evicted, and published 32 bytes over the bus whenever the ring moved.
//    Inline ray tracing has no table, so a chunk carries its triangle-attribute
//    offset in the instance record the structure needed anyway, and residency
//    stops being a binding problem. See gpu/world.h.
//
// The top-level structure is rebuilt whole when the resident set changes,
// because the instance count changes with it. At a few thousand instances that
// is well under a millisecond and not worth the complexity of anything cleverer.
// ---------------------------------------------------------------------------
#pragma once

#include <algorithm>
#include <atomic>
#include <chrono>
#include <condition_variable>
#include <cstdio>
#include <deque>
#include <map>
#include <mutex>
#include <thread>
#include <vector>

#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>   // SetThreadPriority -- see ChunkMesher::run
#endif
#include "platform/sampleprof.h"   // V2_SAMPLE_PROF -- the workers register

#include "voxel/expand.h"
#include "player/collide.h"
#include "world/voxelworld.h"
#include "world/lodmesh.h"
#include "world/pinegen.h"
#include "world/borealgen.h"
#include "world/oakfloorgen.h"
#include "world/islandfloorgen.h"
#include "world/oakgen.h"
#include "world/desertgen.h"
#include "world/swampgen.h"
#include "world/palmgen.h"
#include "world/islandgen.h"
#include "world/arcticgen.h"

namespace v2 {

// What a worker decides to put on the ground, in world column coordinates. The
// main thread turns these into instances once it knows the template handles.
struct Placement {
    int kind;   // 0 pine, 1 rock, 2 flower, 3 mushroom, 4 pinecone
    int index;  // which model of that kind
    int ci, cj;  // world column
    int h;       // terrain height there, in voxels
    int yaw;     // quarter turns
    uint32_t cell;  // hash stream for tint and sink
    // Voxels ABOVE the model's own base. Zero for anything standing on the
    // ground; for a pinecone it is the branch it was perched on.
    int yOff = 0;
    // Voxels BELOW the sink decorSink already asks for -- how much further this
    // particular placement has to go down before nothing of its underside is
    // above the ground it spans. Zero on flat ground.
    //
    // IT IS CARRIED RATHER THAN RECOMPUTED because the two sides that need it
    // cannot both reach the terrain. decorSink is a pure function of the model,
    // and makeInstance in gpu/world.h -- which turns this into a transform, and
    // from that a collider -- has no height field to ask. Measuring it once
    // here, in the worker that already has the terrain open, is also what keeps
    // the visual and the collider from ever disagreeing: there is one number
    // and they both read it.
    int extraSink = 0;
};

// The CPU-side result of meshing one chunk. Produced by a worker, consumed by
// the main thread.
struct ChunkBuild {
    int cx = 0, cz = 0;
    VoxMesh mesh;
    // THE GRASS TIPS CUT OUT OF `mesh` near the eye, to move (voxel/grasscut.h)
    std::vector<vox::GrassPatchMesh> grass;
    std::vector<Placement> decor;
    // Whether this chunk drew any water. Only these need re-meshing when the
    // swell moves, and on this world that is under one chunk in a hundred --
    // which is the entire reason an animated lake is affordable.
    bool hasWater = false;
    // FAR RING: the cell this was meshed at, in voxels -- 0 for a full-detail
    // chunk. See world/lodmesh.h; World routes the two kinds to different maps.
    int lodStep = 0;
    // ...and, for a far chunk, which scatter slot each kept placement was. The
    // near chunk's decor slot IS the scatter index, and a felled tree is
    // remembered by (chunk, slot) -- so this is what lets the far ring leave a
    // tree down that was cut down near. See World::adoptFar.
    std::vector<int> farSlot;
    // THE GRASS BLADES APART FROM THE GROUND (2026-10-06, user: "do 1 as long as
    // it doesnt effect the visual quality"). A near chunk's blades -- the
    // triangles with a strand -- are 5-60% of its 150-250 k, and its structure
    // was 5-8 ms of GPU in one frame. The mesher hands them over separately so
    // World can build the ground on arrival and the blades a frame or two
    // later (World::grassQ_) -- only for a NEW chunk at the edge of the near
    // ring, where a blade is under a pixel. Edits, hops and the load build both
    // at once. Empty when the chunk has few blades.
    VoxMesh grassMesh;
};

// ---------------------------------------------------------------------------
// The pool that meshes chunks.
//
// Deliberately dumb: a queue of coordinates in, a queue of finished meshes out,
// one mutex over each. The work items are tens of milliseconds each, so there
// is nothing to gain from anything finer grained and a great deal to lose in
// making a rendering bug look like a threading one.
// ---------------------------------------------------------------------------
class ChunkMesher {
  public:
    // The terrain is copied, not referenced. It is a handful of floats and the
    // workers must never see it change halfway through a chunk.
    void start(const VoxelTerrain &terrain, int threads) {
        terrain_ = terrain;
        threads_ = threads;
        stop_ = false;
        for (int i = 0; i < threads; ++i) workers_.emplace_back([this] { run(); });
    }

    // -----------------------------------------------------------------------
    // THE GENERATOR CHANGED, AND THE ONLY WAY TO TELL THE WORKERS IS TO
    // REPLACE THEM.
    //
    // (user 2026-09-20: "snow is not working at all" -- and `--snow` at
    // launch works perfectly, which is the whole clue.)
    //
    // A SETTING THAT CHANGES THE GROUND CANNOT BE SET ON World::terrain
    // ALONE. The note over start() says the terrain is copied rather than
    // referenced, and run() then takes a SECOND copy per worker -- `terr` --
    // once, outside the job loop, with that worker's BrickStore built around
    // it. So a worker's view of the world is fixed for the life of the
    // thread, and its brick cache is fixed with it. Setting snowOn on the
    // main thread's terrain and erasing every chunk does exactly nothing:
    // they are re-meshed, by the same workers, out of the same generator and
    // the same cached bricks, and come back identical.
    //
    // RESTARTING IS NOT A HEAVY HAMMER, IT IS THE ONLY CORRECT ONE. Handing
    // a live worker a new terrain mid-chunk is the bug start()'s note exists
    // to prevent, and even done safely it would leave every BrickStore full
    // of the old world's bricks. Ending the threads ends the caches with
    // them, which is the point rather than a side effect.
    //
    // THE QUEUES GO TOO. Anything pending describes a world that no longer
    // exists, and anything finished would be adopted as if it did.
    // -----------------------------------------------------------------------
    void restart(const VoxelTerrain &terrain) {
        joinWorkers();
        {
            std::lock_guard<std::mutex> lk(inMx_);
            pending_.clear();
            busy_ = 0;
            busyFar_ = 0;
        }
        {
            std::lock_guard<std::mutex> lk(outMx_);
            done_.clear();
            doneFar_.clear();
        }
        // A COPY OF POINTERS NOW, not of 1.2 GB: the DEM's samples and the
        // cover's grids are shared with the game's terrain (core/cowvec.h).
        // Measured 2026-10-08 on a cover swap: copy 0-11 ms, and the ~600 ms
        // left in retargetTerrain is joinWorkers above -- the workers finishing
        // the chunk each is on.
        terrain_ = terrain;
        stop_ = false;
        for (int i = 0; i < threads_; ++i) workers_.emplace_back([this] { run(); });
    }

    ~ChunkMesher() { joinWorkers(); }

    void joinWorkers() {
        {
            std::lock_guard<std::mutex> lk(inMx_);
            stop_ = true;
        }
        inCv_.notify_all();
        for (auto &t : workers_) if (t.joinable()) t.join();
        workers_.clear();
    }

    // -----------------------------------------------------------------------
    // `urgent` PUTS THE CHUNK AT THE FRONT, AND IT IS THE WHOLE OF THE HOE BUG.
    //
    // (user 2026-09-17: "the tilling with the hoe is still glitching out the
    //  terrain. pursue it further".)
    //
    // THIS QUEUE IS FIFO AND AN EDIT WAS JOINING THE BACK OF IT. Streaming
    // fills it continuously while the player walks -- that is what it is for --
    // and a chunk costs about 46 ms to mesh, so a hoe swing's re-mesh sat
    // behind however many chunks the streamer happened to have outstanding.
    // MEASURED, standing still and tilling at frame 15: the 81 columns are in
    // the edit layer immediately and the ground still had not changed on screen
    // at frame 34, nineteen frames later. Rendered with --no-dlss as well, so
    // it is not the denoiser holding a stale image: the GEOMETRY was still the
    // old ground.
    //
    // That is the glitch. You swing, the hoe knocks, the earth does not turn --
    // and then some fraction of a second later a disc of it pops. It gets worse
    // the more the streamer has to do, which is why it shows up while walking
    // and why chasing it as a frame-time spike only ever explained part of it.
    //
    // AN EDIT IS NOT STREAMING. A streamed chunk is at the edge of sight and
    // nobody can tell what order those land in; an edit is under the crosshair,
    // the player caused it, and it is the only thing they are looking at. So it
    // goes to the front. It cannot starve the streamer: the player can only
    // make a handful of edits a second and each is one or two chunks.
    void request(int cx, int cz, bool urgent = false) {
        {
            std::lock_guard<std::mutex> lk(inMx_);
            // STILL PUSHED TO THE FRONT when it is urgent, and the flag as well
            // -- see the note over Job. The position is belt and braces: the
            // pick scans for the flag, so an urgent job wins wherever it sits,
            // and putting it at the head means the scan finds it immediately.
            if (urgent)
                pending_.push_front({cx, cz, true});
            else
                pending_.push_back({cx, cz, false});
        }
        inCv_.notify_one();
    }

    // -- A WHOLE RING'S WORTH IN ONE LOCK (2026-09-23) --------------------
    //
    // rering asked for each new chunk with request(), and crossing a chunk
    // boundary is thirty-odd of them. Each one took inMx_ and woke a worker --
    // and the woken worker's first act is to take inMx_ itself and scan the
    // queue for the nearest job, so the main thread queued behind the workers
    // it had just woken, thirty times over. Measured: the ask half of rering
    // at up to 9.5 ms. Same queue, same order, same pick -- one lock, and every
    // worker woken once at the end.
    void requestMany(const std::vector<std::pair<int, int>> &cells, int lodStep = 0) {
        if (cells.empty()) return;
        {
            std::lock_guard<std::mutex> lk(inMx_);
            for (const auto &c : cells) pending_.push_back({c.first, c.second, false, lodStep});
        }
        inCv_.notify_all();
    }

    // WHICH CHUNK THE FILL GROWS OUT OF. Called by World::rering every time the
    // player changes chunk, which includes the frame a teleport lands on.
    void setCentre(int cx, int cz) {
        std::lock_guard<std::mutex> lk(inMx_);
        centreX_ = cx;
        centreZ_ = cz;
    }

    // Take one finished chunk, if there is one.
    // -- THE MAIN THREAD NEVER WAITS ON outMx_ (2026-10-08, the 1% lows) -----------
    // The workers run below normal on the efficiency cores, and one descheduled
    // while it held this lock to push a result left the main thread blocked behind
    // it: 26-33 ms "far take" updates running in the pines, the classic priority
    // inversion (inMx_ had it first -- see run()). Every main-thread reader TRIES the
    // lock: if a worker has it, nothing is taken this frame and the counts are the
    // last ones read; the result is taken the next frame.
    bool take(ChunkBuild *out) {
        std::unique_lock<std::mutex> lk(outMx_, std::try_to_lock);
        if (!lk.owns_lock()) return false;
        if (done_.empty()) return false;
        *out = std::move(done_.front());
        done_.pop_front();
        return true;
    }
    // ...OF ONE KIND. The near and far rings are adopted against separate
    // budgets, so a far chunk at the head of the queue must not hold up a near
    // one behind it, nor the other way round.
    //
    // TWO QUEUES, NOT ONE SCANNED. The first cut walked done_ for the first
    // item of the wanted kind; after a prime or a hop that deque holds two
    // thousand far chunks, and every near take walked all of them under the
    // lock the workers push through -- 1.1 s of `take` over one 900-frame walk.
    // WHILE THE LOAD PRIMES, THE DETAIL GOES FIRST: nothing is on screen yet,
    // so the far ring's head start buys nothing and only slows the prime.
    void setNearFirst(bool v) {
        std::lock_guard<std::mutex> lk(inMx_);
        nearFirst_ = v;
    }
    size_t doneCount(bool farRing) {
        std::unique_lock<std::mutex> lk(outMx_, std::try_to_lock);
        if (lk.owns_lock()) lastDone_[0] = done_.size(), lastDone_[1] = doneFar_.size();
        return lastDone_[farRing ? 1 : 0];   // (the last count read, when a worker holds it)
    }
    size_t lastDone_[2] = {0, 0};
    // NEAREST FIRST, as the workers pick their jobs -- see the gaps note in
    // World::rering. A far result near the disc is a hole until it lands; one
    // at the rim is behind the haze. Linear over the backlog, which is a few
    // hundred at worst and usually a handful.
    // -- THE STALE FAR RESULTS, SWEPT IN ONE PASS (2026-10-08 lows pass) -----------
    // Running in the pines, one frame took 393 far results of which 390 were for a
    // ring the player had already left: each one found by a nearest-first scan of
    // the whole queue, erased from its middle and dropped -- 41 ms on the main
    // thread. This moves every result `dead` says is unwanted into `out` in one
    // linear pass (never waiting on the lock -- see take), for the caller to free a
    // few a frame. Returns how many went.
    template <class Dead>
    size_t sweepFar(std::vector<ChunkBuild> &out, Dead dead) {
        std::unique_lock<std::mutex> lk(outMx_, std::try_to_lock);
        if (!lk.owns_lock() || doneFar_.empty()) return 0;
        size_t w = 0, n = 0;
        for (size_t r = 0; r < doneFar_.size(); ++r) {
            if (dead(doneFar_[r])) {
                out.push_back(std::move(doneFar_[r]));
                ++n;
            } else {
                if (w != r) doneFar_[w] = std::move(doneFar_[r]);
                ++w;
            }
        }
        doneFar_.resize(w);
        return n;
    }
    bool takeFarNearest(ChunkBuild *out, int cx, int cz) {
        std::unique_lock<std::mutex> lk(outMx_, std::try_to_lock);   // never waits -- see take
        if (!lk.owns_lock()) return false;
        if (doneFar_.empty()) return false;
        size_t pick = 0;
        long long best = -1;
        for (size_t q = 0; q < doneFar_.size(); ++q) {
            const long long dx = (long long)doneFar_[q].cx - cx;
            const long long dz = (long long)doneFar_[q].cz - cz;
            const long long d2 = dx * dx + dz * dz;
            if (best < 0 || d2 < best) { best = d2; pick = q; }
        }
        *out = std::move(doneFar_[pick]);
        doneFar_.erase(doneFar_.begin() + long(pick));
        return true;
    }
    // ...AND THE NEAR RING THE SAME WAY (user 2026-10-08: "the patches should
    // load from inwards to outwards like the terrain"). take() handed the
    // detail over in the order the 26 workers happened to FINISH, so a chunk
    // at the disc's rim could be adopted -- and its grass shown -- before the
    // one under the player. The backlog is a handful, so the scan is free.
    bool takeNearNearest(ChunkBuild *out, int cx, int cz) {
        std::unique_lock<std::mutex> lk(outMx_, std::try_to_lock);   // never waits -- see take
        if (!lk.owns_lock()) return false;
        if (done_.empty()) return false;
        size_t pick = 0;
        long long best = -1;
        for (size_t q = 0; q < done_.size(); ++q) {
            const long long dx = (long long)done_[q].cx - cx;
            const long long dz = (long long)done_[q].cz - cz;
            const long long d2 = dx * dx + dz * dz;
            if (best < 0 || d2 < best) { best = d2; pick = q; }
        }
        *out = std::move(done_[pick]);
        done_.erase(done_.begin() + long(pick));
        return true;
    }
    bool take(ChunkBuild *out, bool farRing) {
        if (!farRing) return take(out);
        std::unique_lock<std::mutex> lk(outMx_, std::try_to_lock);   // never waits -- see take
        if (!lk.owns_lock()) return false;
        if (doneFar_.empty()) return false;
        *out = std::move(doneFar_.front());
        doneFar_.pop_front();
        return true;
    }

    size_t inFlight() {
        std::lock_guard<std::mutex> lk(inMx_);
        return pending_.size() + busy_;
    }
    // ...THE NEAR RING'S ALONE. The far ring streams almost continuously while
    // anything moves, so "nothing in flight" stopped ever being true once it
    // existed -- and that is the test World uses to trickle compactions out a
    // little each frame. See World::update's streamIdle_.
    size_t inFlightNear() {
        std::lock_guard<std::mutex> lk(inMx_);
        size_t n = busy_ - busyFar_;
        for (const Job &j : pending_) if (j.lodStep == 0) ++n;
        return n;
    }

    // Meshing cost, summed across workers. Atomic rather than guarded because
    // it is written from every worker and read from the main thread, and a
    // profile counter must never be able to serialise the thing it measures.
    std::atomic<double> meshMs{0.0};
    std::atomic<size_t> meshCount{0};
    // ...of which the far ring's, and its share of meshMs (the profile splits them)
    std::atomic<size_t> meshCountFar{0};
    std::atomic<double> meshMsFar{0.0};
    // ...and a near chunk's three stages: the bricks, the expand, the scatter
    std::atomic<double> stageMs[3] = {0.0, 0.0, 0.0};
    std::atomic<double> brickMs[4] = {0.0, 0.0, 0.0, 0.0};   // gather, ground, water, grass
    static void addMs(std::atomic<double> &a, double ms) {
        for (double cur = a.load(std::memory_order_relaxed);
             !a.compare_exchange_weak(cur, cur + ms, std::memory_order_relaxed);)
            ;
    }

    // Footprints of the decor models, so a worker can space them without
    // reaching into the GPU-side templates.
    // sx, sz, sy is the model's bounding box; baseX and baseZ are the footprint
    // where it MEETS THE GROUND, which is a different and usually smaller
    // number -- see kBaseHeightM in collide.h.
    // sx, sz, sy is the model's bounding box; baseX and baseZ the footprint
    // that meets the ground, and cx, cz where that footprint sits relative to
    // the box centre, in metres. The last two are what make a disc land on a
    // birch's TRUNK rather than under the middle of its crown -- see the note
    // on ModelCollider::baseCX in scene/collide.h.
    struct Footprint { int sx, sz, sy, baseX, baseZ; float cx, cz; };
    // GROUND SOMETHING ALREADY OCCUPIES: a box of half extents hx, hz with a
    // circle of radius r rolled around it. Both degenerate cases are used and
    // that is the point of writing it this way --
    //
    //   * A BOULDER is a circle: hx = hz = 0, r its radius. A stone is lumpy
    //     and round-ish, and a circle is the honest shape for it.
    //   * A TRUNK is a box: r = 0, hx and hz its base footprint. A circle
    //     INSCRIBES that footprint and therefore leaves the four corners
    //     unguarded, which is exactly where the last of the mushrooms were
    //     still standing in the bark -- measured at 7 in 1213 after the discs
    //     were re-centred, each a voxel or two deep.
    //
    // One expression covers both: push the query point out of the box first,
    // then compare what is left against the radii. With hx = hz = 0 that is
    // the circle-circle test this used to be, unchanged.
    struct Disc {
        float x, z, r;
        float hx = 0.0f, hz = 0.0f;
        // Does a circle of radius q at (qx, qz) reach this?
        bool reaches(float qx, float qz, float q) const {
            const float dx = maxf(0.0f, fabsf(qx - x) - hx);
            const float dz = maxf(0.0f, fabsf(qz - z) - hz);
            const float reach = q + r;
            return dx * dx + dz * dz < reach * reach;
        }
    };
    // The rock scatter's grid, named because two passes now have to agree about
    // it: the one that places rocks and the one that avoids them.
    static constexpr float kRockStride = 1.6f;
    // HOW FAR APART TWO OF THE SAME STONE HAVE TO BE.
    //
    // (user 2026-09-21: "prevent spawning THE SAME type of rock next to each
    //  other".)
    //
    // NOT a spacing rule -- two DIFFERENT boulders side by side is a rock
    // field and reads fine. What does not read is the same model twice in one
    // glance, because a voxel stone has a silhouette you recognise and the
    // repeat looks stamped. Fourteen metres is about the depth of a stand
    // (the same number the scatter notes use for "one view"), so a repeat is
    // pushed out of the glance that would pair them.
    static constexpr float kRockSameApartM = 14.0f;
    static constexpr uint32_t kRockSalt = 0x51ED2701u;
    // ---- how flush is flush, and when to give up instead ------------------
    //
    // A DOUBLED BOULDER IS HELD TO FLAT GROUND -- but this is a matter of taste
    // rather than of correctness, and it is worth being clear which. Nothing
    // floats at any setting: groundDrop measures the ground under the base and
    // the model is sunk until it meets it. What this decides is how far into a
    // slope a boulder is allowed to bury ITSELF before a smaller stone is put
    // there instead.
    //
    // TWELVE, not eight. Eight is 80 cm of fall across a base several metres
    // wide, which sounds reasonable and is far stricter than it sounds -- the
    // largest models would have found a site one time in seven (see the table
    // in the scatter). Twelve is 1.2 m, which a 5.6 m boulder wears without
    // looking sunk, and it roughly doubles how many of them the wood carries.
    //
    // Everything smaller is simply sunk until it meets the ground, and only
    // refused when that would swallow it: past 55% of its own height there is
    // nothing left standing out to look at.
    int bigRockFlatVox = 12;
    float maxBuryFrac = 0.55f;
    std::vector<Footprint> pineFoot, rockFoot, flowerFoot, mushroomFoot, pineconeFoot;
    // HOW MANY TIMES ITS MEASURED SIZE each tree model is grown (pinegen's
    // kPgGrow, birchgen/oakgen's kGrow; 1 for anything read from a file), by
    // pineFoot index. Every match of a MEASURED height to a model goes through
    // measuredH, so a lidar tree takes the slot that was measured at its height
    // and is drawn at that slot's grown size. Empty = all 1.
    std::vector<float> treeGrow;
    float measuredH(int m) const {
        const float g = (m >= 0 && m < int(treeGrow.size())) ? treeGrow[size_t(m)] : 1.0f;
        return float(pineFoot[size_t(m)].sy) * VOXEL_M / g;
    }
    // -- THE DESERT'S TWO SCATTERS, WHICH ARE v1's ------------------------
    //
    // (user 2026-09-19: "import the desert assets from v1 ... create the
    //  desert biome now.")
    //
    // Nine cacti and six scrub bushes, out of the same asset folders v1 reads
    // (game/assets/foilage/cactus and desert_shrub). They go through
    // scatterSmall like the flowers and the mushrooms rather than through the
    // tree scatter: v1 calls them "the desert's second and third scatter" and
    // they are decorations with a footprint, not a stand with a canopy and a
    // spacing rejection.
    //
    // THE DENSITY IS THE GATE. scatterSmall multiplies by desertMix for these
    // two kinds, so they simply do not exist outside the sand and thin out
    // across the rim with it -- the same dither the floor uses. v1 gates them
    // on `desertM >= 0.85` and its note calls that "an ADMIT test, not a
    // reject"; a weight IS that test, with a soft edge for free.
    std::vector<Footprint> cactusFoot, shrubFoot;
    // HALVED 2026-09-19 ("reduce the cactus population by 50%. this includes
    // the shrubs as well"), from 0.055 and 0.10. The cacti are also twice the
    // size they were, so the sand reads fuller at half the count than it did
    // at the full one.
    float cactusDensity = 0.0275f;
    float shrubDensity = 0.05f;

    // -- THE MEASURED DESERT (Organ Pipe, 2026-09-28) -------------------------
    //
    // slot -> desertgen::DgSpecies for the generated cacti and shrubs (empty:
    // v1's sets, picked uniformly as before), and where the generated desert
    // TREES sit in pines_: [desertTreeBase, desertTreeBase + desertTreeCount).
    std::vector<int> cactusSpecies, shrubSpecies;
    int desertTreeBase = 0, desertTreeCount = 0;

    // -- THE CYPRESS SWAMP (Lake Fausse Pointe, 2026-09-28) ------------------
    //
    // Its generated trees at pines_[swampTreeBase, + swampTreeCount) and its
    // understory at shrubs_[swampShrubBase, + swampShrubCount) -- see
    // swampgen.h. The block was scanned, so every tree is a lidar crown; the
    // vegetation map (LANDFIRE through evt2veg, flag SWAMP) says which species.
    int swampTreeBase = 0, swampTreeCount = 0;
    int swampShrubBase = 0, swampShrubCount = 0;
    // -- THE ISLAND (Sanibel, 2026-10-01) ------------------------------------------
    // palmgen's palms at pines_[tropicsPalmBase, + tropicsPalmCount) and islandgen's
    // broadleaves at [tropicsTreeBase, + tropicsTreeCount). A crown takes a species
    // by WHERE it stands -- the Gulf beach, the bay's edge, the interior -- and
    // that species' slot nearest its height.
    int tropicsPalmBase = 0, tropicsPalmCount = 0, tropicsTreeBase = 0, tropicsTreeCount = 0;
    bool inTropics(float x, float z) const { return tropicsPalmCount > 0 && terrain_.tropicsAt(x, z); }
    // On or within `r` of the beach sand (the tropics cover's Rock class, sand entries)?
    bool nearBeach(float x, float z, float r) const {
        if (terrain_.tropicsBeach(x, z)) return true;
        for (int k = 0; k < 8; ++k) {
            const float a = float(k) * 0.7853982f;
            for (float d = r * 0.5f; d <= r + 0.01f; d += r * 0.5f)
                if (terrain_.tropicsBeach(x + cosf(a) * d, z + sinf(a) * d)) return true;
        }
        return false;
    }
    int tropicsModel(float x, float z, float hM, uint32_t cell) const;
    // An invented (unmeasured) crown's height on the island: mostly 4-12 m, a few to 18
    float tropicsInventedH(uint32_t cell) const {
        const float u = hashUnit(seed + 0x15A4u, cell);
        return 3.5f + 14.0f * u * u;
    }
    // THE ARCTIC'S WINTER SHRUBS in shrubs_ (kind 8): [arcticShrubBase, + arcticShrubCount),
    // slot k is arcticgen::kShrubH[k] metres tall. See arcticShrubPlant.
    int arcticShrubBase = 0, arcticShrubCount = 0;
    bool inMeasuredSwamp(float x, float z) const {
        return terrain_.hasSwampMap() && terrain_.swampMapAt(x, z) >= 0.5f;
    }
    // A measured crown in the swamp: IN THE WATER it is a cypress or a tupelo
    // (nothing else roots there); on the ridges and flats it is what the
    // vegetation map's mix says. Returns the model or -1.
    int swampTreeModel(float x, float z, float hM, bool wet, uint32_t cell) const;
    int swampSmallSlot(float x, float z, uint32_t cell) const {
        float palm = 0.4f;
        if (const VegGroup *g = terrain_.hasVeg() ? terrain_.vegAt(x, z) : nullptr)
            if (g->has(VegGroup::kSwamp)) palm = 0.3f + g->oak[VegGroup::kSwPalmettoW];
        const int sp = hashUnit(seed + 0x5A44u, cell) < palm ? swampgen::kSwPalmetto : swampgen::kSwButtonbush;
        int n = 0;
        for (int k = 0; k < swampShrubCount; ++k) n += swampgen::shrubSpeciesOf(k) == sp;
        if (n == 0) return -1;
        int pick = int(hashU32(cell, 0x5A45u) % uint32_t(n));
        for (int k = 0; k < swampShrubCount; ++k)
            if (swampgen::shrubSpeciesOf(k) == sp && pick-- == 0) return swampShrubBase + k;
        return -1;
    }
    bool inMeasuredDesert(float x, float z) const {
        return terrain_.hasDesertMap() && terrain_.desertMapAt(x, z) >= 0.5f;
    }
    // The plant mix LANDFIRE gives this spot (VegGroup::DesertMix), or null.
    const float *desertMixAt(float x, float z) const {
        const VegGroup *g = terrain_.hasVeg() ? terrain_.vegAt(x, z) : nullptr;
        return (g && g->has(VegGroup::kDesert)) ? g->oak : nullptr;
    }
    // One slot of a species, by hash; -1 if the set has none.
    static int slotOfSpecies(const std::vector<int> &species, int sp, uint32_t h) {
        int n = 0;
        for (int v : species) n += v == sp;
        if (n == 0) return -1;
        int pick = int(h % uint32_t(n));
        for (size_t i = 0; i < species.size(); ++i)
            if (species[i] == sp && pick-- == 0) return int(i);
        return -1;
    }
    // The slot of a species nearest a measured height (10% jitter), or -1.
    int slotNearestHeight(const std::vector<int> &species, const std::vector<Footprint> &foot, int sp, float hM,
                          uint32_t cell) const {
        int k = -1;
        float bd = 1e30f;
        for (size_t i = 0; i < species.size() && i < foot.size(); ++i) {
            if (species[i] != sp) continue;
            const float d = fabsf(float(foot[i].sy) * VOXEL_M - hM) * (1.0f + 0.1f * hashUnit(seed + 0xDE51u + uint32_t(i), cell));
            if (d < bd) bd = d, k = int(i);
        }
        return k;
    }
    // WHICH CACTUS OR SHRUB, by what grows here: LANDFIRE's plant mix for the
    // cacti; for the shrubs the ground -- brittlebush and jojoba on the rocky
    // slopes, creosote and bursage on the bajada, galleta in the flats.
    int desertSmallSlot(int kind, float x, float z, uint32_t cell) const;
    // How much fuller the measured desert's two scatters are than the old
    // band's: its cacti by the share of the plants that are cacti, its shrubs
    // by theirs (Sonoran scrub is 15-30% perennial cover, mostly shrubs).
    float desertScatterScale(int kind, float x, float z) const {
        const float *m = desertMixAt(x, z);
        if (kind == 7) {
            const float c = m ? m[VegGroup::kSaguaro] + m[VegGroup::kOrganPipe] + m[VegGroup::kCholla] + m[VegGroup::kOcotillo]
                              : 0.4f;
            return 0.25f + 1.1f * c;   // the lidar adds the tall ones
        }
        return 1.2f + 3.2f * (m ? m[VegGroup::kDesertShrub] : 0.6f);
    }
    // THE LIDAR'S PLANTS IN THE DESERT. Every crown the laser found over
    // 1.5 m stands where it was measured, at its measured height: a slender
    // one is a saguaro (or an organ pipe, where the map says those grow), a
    // broad one a desert tree -- ironwood and mesquite along the washes, palo
    // verde on the bajada -- and a low broad one a creosote or a jojoba.
    // Returns false when nothing fits (the caller skips it).
    // THE ARCTIC'S MEASURED SHRUBS (user 2026-09-29: "use the point cloud
    // data"): every crown NEON's lidar found at Toolik (0.6-3.5 m, the willow
    // and dwarf birch standing above the snow) takes the winter shrub slot
    // nearest its height, jittered so neighbours of one height differ.
    bool arcticShrubPlant(ChunkBuild *b, const VoxelTerrain::LidarTree &lt, int ci, int cj, int h, uint32_t cell,
                          TerrainMemo &memo, float *keepR) const;

    bool desertLidarPlant(ChunkBuild *b, const VoxelTerrain::LidarTree &lt, int ci, int cj, int h, uint32_t cell,
                          TerrainMemo &memo, float *keepR) const;

    // ---- THE SIERRA'S CHAPARRAL, decor kind 9 ------------------------------
    //
    // (user 2026-09-27: "can you upgrade the vegetation on the ground?")
    //
    // The Desolation's understory is montane chaparral on the granite:
    // greenleaf and pinemat manzanita, huckleberry oak, bush chinquapin and
    // mountain whitethorn in the openings, red heather round the lakes. Empty
    // (and so off) unless the world asked for it -- see World::loadChaparral.
    // `chaparralSpecies` is slot -> shrubgen::SgSpecies, so a site can pick a
    // SPECIES from where it is and then any slot of it.
    std::vector<Footprint> chaparralFoot;
    std::vector<int> chaparralSpecies;
    float chaparralDensity = 0.45f;
    static constexpr float kChaparralStride = 2.2f;

    // HOW MUCH CHAPARRAL THIS GROUND CARRIES, 0..~1.9, multiplied into the
    // density. It is a THICKET plant -- manzanita and huckleberry oak spread
    // from the root into patches tens of metres across with bare granite or
    // open forest floor between -- so most of the weight is a 40 m patch
    // field, and the cover class scales it: most on the rock and in the
    // openings, least under a closed canopy, none on snow, water, sand or ice,
    // and none in the birch region (the Boundary Waters are not the Sierra).
    float chaparralWeight(float x, float z, FbmMemo &m) const;
    // -- THE SIERRA'S DEAD WOOD ON THE FLOOR ------------------------------------
    //
    // (user 2026-09-27: "dead wood on the pine side".) Logs and stumps --
    // borealgen's kBgSierraLog / kBgSierraStump -- under the canopy, where the
    // trees that fall come from: ~80 a hectare under a closed crown (Sierra
    // mixed conifer carries 50-200 logs over 25 cm a hectare), a few in the
    // open, none on snow or water. Not patchy like the thickets -- a tree falls
    // where a tree stood -- so no fbm: chaparralSlot recomputes it exactly to
    // split a placement between the thicket and the log.
    // Density: weight x chaparralDensity (0.45) per 2.2 m lattice cell, so
    // 0.085 is ~0.038 a cell, one per ~125 m2.
    float sierraDeadWeight(float x, float z) const;
    // Where the Sierra's logs and stumps sit in the kind-9 set; set by
    // World::loadChaparral from the species table. 0 when none were loaded.
    std::vector<int> sierraDeadSlots_;
    int sierraDeadCount_ = 0;
    // -- THE ISLAND'S GROUND (Sanibel, 2026-10-01): islandfloorgen's plants at
    // [tropicsFloorBase_, + tropicsFloorCount_) of the kind-9 set, by ZONE --
    //   the upper beach (on the sand, within 15 m of the Gulf): the wrack line,
    //     sea purslane, fallen coconuts and fronds, driftwood;
    //   the dune (the sand further up): sea oats, railroad vine, Spanish bayonet,
    //     sea oxeye, sea grape;
    //   the interior (under and between the palms): saw palmetto thickets, coontie,
    //     sea grape, the odd yucca;
    //   the wet edge (by the bay or a slough, off the beach): leather fern,
    //     cordgrass, sea oxeye.
    int tropicsFloorBase_ = 0, tropicsFloorCount_ = 0;
    enum TropicsZone : int { kIzStrand, kIzDune, kIzInterior, kIzWet, kIzRocky };
    // WHERE THE SHORE IS ROCK (2026-10-01, Kualoa: "I want to see procedurally
    // generated rocks on the shore"): the photo's own basalt, and, along the
    // waterline, stretches of coast a smooth 160 m noise field calls rocky --
    // about two fifths of it, in reaches a few hundred metres long, as the
    // windward coast runs: sand, a rocky point, sand.
    float rockyCoast(float x, float z) const {
        const float fx = x / 160.0f, fz = z / 160.0f;
        const int ix = int(floorf(fx)), iz = int(floorf(fz));
        const float tx = fx - float(ix), tz = fz - float(iz);
        auto h = [&](int a, int b) { return hashUnit(seed + 0xB45Au, hashU32(uint32_t(a), uint32_t(b))); };
        const float sx = tx * tx * (3.0f - 2.0f * tx), sz = tz * tz * (3.0f - 2.0f * tz);
        const float a = h(ix, iz) + (h(ix + 1, iz) - h(ix, iz)) * sx, b = h(ix, iz + 1) + (h(ix + 1, iz + 1) - h(ix, iz + 1)) * sx;
        return a + (b - a) * sz;
    }
    TropicsZone tropicsZone(float x, float z) const {
        const CoverField &cv = terrain_.cover();
        if (!cv.ok()) return kIzInterior;
        const float sd = cv.shoreDistance(x, z);   // negative on land
        if (terrain_.tropicsBasalt(x, z) && sd > -60.0f) return kIzRocky;
        if (sd > -14.0f && rockyCoast(x, z) > 0.58f) return kIzRocky;
        const bool sand = terrain_.tropicsBeach(x, z);
        if (sand) return sd > -15.0f ? kIzStrand : kIzDune;
        if (sd > -25.0f) return kIzWet;
        return kIzInterior;
    }
    // -- THE REEF (user 2026-10-05: "procedurally generate coral reefs in the
    // tropical ocean", then "spice up the water ... add things that would
    // naturally be on the ocean sand surface. add sea weed"). The sea bed out to
    // ~400 m from the shore: reef patches tens of metres across on a 70 m noise,
    // sand channels between them with seaweed, urchins, sea stars, cucumbers and
    // rubble, the odd lone coral head out on the sand. Only the OPEN SEA (the
    // column's water line is the tropics' sea level -- not the fishponds), and
    // only 0.6 to 14 m deep. The kind-9 scatter's water gate lets these through
    // and nothing else (reefAt, in scatterSmall).
    float reefPatch(float x, float z) const {
        const float p = fbm(x * 0.014f + 17.1f, z * 0.014f - 3.3f, 3);
        return sstep(clampf((p - 0.34f) / 0.22f, 0.0f, 1.0f));
    }
    float reefWeight(float x, float z) const {
        const float sd = terrain_.cover().shoreDistance(x, z);
        if (sd < 2.0f || sd > 450.0f) return 0.0f;
        const float fade = 1.0f - sstep(clampf((sd - 300.0f) / 150.0f, 0.0f, 1.0f));
        // a weight of 2.2 fills every 2.2 m cell (chaparralDensity 0.45): the
        // patches are a reef, the channels between still hold one cell in two
        return fade * (1.1f + 1.2f * reefPatch(x, z));
    }
    bool reefAt(float x, float z, int h, TerrainMemo &memo) const {
        if (tropicsFloorCount_ <= 0 || !terrain_.hasTropicsMap() || !terrain_.tropicsAt(x, z)) return false;
        if (!terrain_.mappedWater(x, z)) return false;
        const float sea = terrain_.tropicsSeaM();
        if (sea <= 0.0f) return false;
        const int line = terrain_.lakeLineAt(x, z, memo);
        if (line == VoxelTerrain::kNoWaterVox || fabsf(float(line + 1) * VOXEL_M - sea) > 0.35f) return false;
        const int depth = line - h;
        return depth >= 6 && depth <= 140;
    }
    float tropicsFloorWeight(float x, float z, FbmMemo &m) const {
        const CoverField &cv = terrain_.cover();
        if (cv.ok() && cv.at(x, z) == CoverField::Water) return reefWeight(x, z);
        if (terrain_.tropicsBasalt(x, z)) return 0.0f;   // bare lava and the cliffs' rock
        // drifts and thickets, not a carpet
        const float p = fbm(m, x * 0.035f + 51.3f, z * 0.035f - 7.9f, 3);
        const float patch = sstep(clampf((p - 0.38f) / 0.3f, 0.0f, 1.0f));
        switch (tropicsZone(x, z)) {
            case kIzRocky: return 0.9f + 1.4f * patch;      // the rocks lie thick where the coast is rock
            case kIzStrand: return 0.10f + 0.25f * patch;   // the wrack is a line, the rest scattered
            case kIzDune: return 0.35f + 1.2f * patch;      // sea oats and vine over the dune
            case kIzWet: return 0.4f + 1.1f * patch;        // fern and cordgrass fringe
            default: {
                const float can = terrain_.lidarCanopy(x, z);
                const float c = can >= 0.0f ? lerpf(0.9f, 0.6f, can) : 0.8f;
                return c * (0.3f + 1.4f * patch);           // saw palmetto in thickets
            }
        }
    }
    int tropicsFloorSlot(float x, float z, uint32_t cell) const;
    // Where the boreal slots begin in the kind-9 set (the Sierra's are first);
    // 0 when none were loaded. See World::loadChaparral.
    int borealBase_ = 0;
    // ...and the lily pads, last: [padBase_, padBase_ + padCount_). Species id
    // kPadSpecies, which neither chaparralSlot nor borealSlot ever asks for.
    static constexpr int kPadSpecies = 19;
    int padBase_ = 0, padCount_ = 0;

    // WHICH SHRUB, from where it stands. Weights per species (greenleaf
    // manzanita, pinemat manzanita, huckleberry oak, bush chinquapin,
    // whitethorn, red heather), bent by the place:
    //   * by the water (within 20 m of a shore)  heather, and pinemat
    //   * high (> 2,450 m)                       pinemat and huckleberry oak
    //   * low (< 2,150 m)                        greenleaf manzanita, whitethorn
    //   * under the canopy                       chinquapin -- the shade-tolerant one
    //   * on the bare granite                    huckleberry oak, pinemat
    // ONE SPECIES TO A THICKET: the roll is taken on a 12 m cell four times in
    // five, so a patch is mostly one plant spreading, with the odd other.
    int chaparralSlot(float x, float z, int hVox, uint32_t cell) const;
    // WHICH PLANT ON THE OAK WOOD'S FLOOR (oakfloorgen's species 22..55), from
    // where it stands. Pachaug State Forest, Connecticut: under the oaks the
    // mountain laurel thicket, witch hazel, maple-leaved viburnum, seedlings,
    // Pennsylvania sedge, Canada mayflower and the leaf litter; in the gaps
    // hay-scented fern, raspberry and gray dogwood; within 20 m of a pond or in
    // LANDFIRE's swamp and wet-meadow cells highbush blueberry, sweet
    // pepperbush, buttonbush, tussock sedge, cattail, interrupted fern; on the
    // ledge rock columbine and fern; logs, stumps, maitake and puffballs
    // throughout. Prickly ash, mayapple and phlox are rare there: weight 0. A
    // colony is one species four times in five, on an 8 m cell.
    int oakFloorSlot(float x, float z, uint32_t cell) const;
    // WHICH BOREAL PLANT, from where it stands (species ids are borealgen's):
    //   hazel, mountain maple, speckled alder, juneberry, lowbush blueberry,
    //   bracken, bunchberry, wild sarsaparilla, bluebead lily, fallen log,
    //   snapped stump, reindeer lichen, moss --
    // bent by the place: under the canopy the shade plants and the logs; in
    // the open bracken, blueberry and juneberry; within 20 m of a shore the
    // speckled alder thicket; on the bare granite lichen, moss and blueberry.
    // A colony is one species -- the roll is on a 10 m cell four times in five.
    int borealSlot(float x, float z, uint32_t cell) const;
    // The beehive's footprint. Empty in the pine wood, which is what turns the
    // hive pass off there -- no flag needed.
    std::vector<Footprint> hiveFoot;
    // Per pine model, every crown voxel resting on wood -- see collectPerches.
    std::vector<std::vector<Perch>> pinePerch;
    // Where the birches begin in pineFoot / pinePerch. Pines are [0, birchBase)
    // and birches [birchBase, size) -- see loadPines. 0 means every model is a
    // birch, size means every one is a pine, and both are what --birch / --pine
    // produce.
    int birchBase = 0;
    // THE YELLOW-GREEN BIRCHES: [yellowBirchBase, oakBase) are the hand-made
    // birches [birchBase, yellowBirchBase) with yellow-green leaves; half the
    // trees wear them (user 2026-09-29). 0: not loaded. See birchLeaf.
    int yellowBirchBase = 0;
    // A birch picked by any of the pickers below becomes its yellow-green copy
    // for half the trees, by the tree's own cell hash -- so every pass that
    // plants or replays the same tree agrees.
    int birchLeaf(int k, uint32_t cell) const {
        if (yellowBirchBase > birchBase && k >= birchBase && k < yellowBirchBase &&
            hashUnit(seed + 0x7E11u, cell) < 0.5f)
            return k + (yellowBirchBase - birchBase);
        return k;
    }
    // -- THE BIRCH WOOD'S CLASSES (2026-09-27) --------------------------------
    //
    // (user: "build a birch generator styled on my 16 originals. mix
    //  conifers.") Absolute model indices, filled by World::loadPines when the
    // 48-tree set loaded. Empty means the old uniform pick.
    struct BirchClasses {
        std::vector<int> paper, aspen, young, conifer, coniferYoung;
        void clear() { paper.clear(); aspen.clear(); young.clear(); conifer.clear(); coniferYoung.clear(); }
        bool ok() const { return !paper.empty() && !aspen.empty(); }
    };
    BirchClasses birchClasses;
    // Smooth value noise, 0..1, for the groves -- a lattice of `cell` metres.
    // -- A STAND'S ONE DRAW (user 2026-10-01: "let each stand look like its
    //    stand") ----------------------------------------------------------
    // The species of a measured tree used to be one die roll per TREE, so a
    // group's mix (75% Jeffrey, 10% red fir ...) came out salt-and-pepper and
    // every stand read as the same even blend. Now the roll is per PATCH: the
    // nearest point of a jittered kStandPatchM lattice owns a uniform number,
    // and the trees round it share it -- a Jeffrey grove, then a red-fir belt,
    // then lodgepole. kStandOddShare of trees still roll their own (the odd
    // fir among the pines). The SHARES ARE UNCHANGED: a uniform draw per
    // patch over many patches is the same distribution as one per tree.
    // V2_STAND_MIX=1 is the old per-tree roll, for an A/B.
    static constexpr float kStandPatchM = 45.0f;
    static constexpr float kStandOddShare = 0.2f;
    float standU(float x, float z, uint32_t cell, uint32_t salt) const {
        static const bool perTree = std::getenv("V2_STAND_MIX") != nullptr;
        const float own = hashUnit(seed + salt, cell);
        if (perTree || hashUnit(seed + salt + 0x0DDu, cell) < kStandOddShare) return own;
        const float c = kStandPatchM;
        const int ix = int(std::floor(x / c)), iz = int(std::floor(z / c));
        float best = 1e30f;
        uint32_t owner = 0;
        for (int dz = -1; dz <= 1; ++dz)
            for (int dx = -1; dx <= 1; ++dx) {
                const uint32_t k = hashU32(uint32_t(ix + dx) * 0x9E37u + 0x51u, uint32_t(iz + dz) * 0x85EBu + 0x33u);
                const float px = (float(ix + dx) + 0.15f + 0.7f * hashUnit(0x57A1u, k)) * c;
                const float pz = (float(iz + dz) + 0.15f + 0.7f * hashUnit(0x57A2u, k)) * c;
                const float d2 = (px - x) * (px - x) + (pz - z) * (pz - z);
                if (d2 < best) best = d2, owner = k;
            }
        return hashUnit(seed + salt + 0x57A3u, owner);
    }
    static float groveNoise(float x, float z, float cell, uint32_t salt) {
        const float fx = x / cell, fz = z / cell;
        const float x0 = std::floor(fx), z0 = std::floor(fz);
        float tx = fx - x0, tz = fz - z0;
        tx = tx * tx * (3.0f - 2.0f * tx);
        tz = tz * tz * (3.0f - 2.0f * tz);
        auto H = [&](int a, int b) { return hashUnit(salt, hashU32(uint32_t(a), uint32_t(b))); };
        const int xi = int(x0), zi = int(z0);
        const float a = H(xi, zi) + (H(xi + 1, zi) - H(xi, zi)) * tx;
        const float b = H(xi, zi + 1) + (H(xi + 1, zi + 1) - H(xi, zi + 1)) * tx;
        return a + (b - a) * tz;
    }
    // WHICH TREE THE BIRCH WOOD PLANTS HERE. The two scatter passes call this
    // and nothing else, so they cannot disagree (see collectTrees).
    //   * NO CONIFERS: the birch wood and the pine wood are separate biomes
    //     (user 2026-09-27: "not mixed in"); a pine never comes from here.
    //   * GROVES: quaking aspen grows in clonal stands, so a 70 m field puts
    //     aspen in patches and paper birch between them, never a salt-and-
    //     pepper mix.
    //   * YOUNG trees, 8% on the whole and up to 20% at a grove's edge, where
    //     the suckers spread.
    int birchModel(float x, float z, uint32_t cell) const {
        const BirchClasses &bc = birchClasses;
        const float g = 0.6f * groveNoise(x, z, 70.0f, 0xA5E1u) + 0.4f * groveNoise(x, z, 28.0f, 0xA5E2u);
        const bool aspen = g > 0.56f;
        const float edge = std::max(0.0f, 1.0f - std::fabs(g - 0.56f) * 12.0f);
        if (!bc.young.empty() && hashUnit(seed + 0xB0A7u, cell) < 0.08f + 0.12f * edge)
            return birchLeaf(bc.young[size_t(hashU32(seed + 0xB0A8u, cell) % uint32_t(bc.young.size()))], cell);
        const std::vector<int> &v = aspen ? bc.aspen : bc.paper;
        return birchLeaf(v[size_t(hashU32(seed + 15u, cell) % uint32_t(v.size()))], cell);
    }
    // A MEASURED TREE IN THE BIRCH WOOD: its grove says aspen or paper birch
    // (the same field birchModel reads, so lidar and invented woods agree on
    // where the aspen stands are), and within that species -- young models
    // included, which are simply the short ones -- the model nearest the
    // height the laser measured. -1 when the classes are not loaded.
    static constexpr float kMatureBirch = 1.45f;
    // THE SNOW-DRESSED PINES: [snowBase_, snowBase_ + snowCount_) are pines
    // [0, snowCount_) with snow on their boughs (pinegen::pgSnowDressed). A
    // pine whose foot is in the snowpack -- the same test that sets the
    // shader's snow bit (World::makeInstance) -- becomes its snowy copy.
    int snowBase_ = 0, snowCount_ = 0;
    // -- THE MEASURED OAK WOOD (2026-09-27: Pachaug State Forest, CT) ----------
    // oakgen's forty-four by species (oakgen::kindOf: white, bur, red, black,
    // hickory, other hardwood), absolute model indices; filled by
    // World::loadPines when the generated set loaded. Empty: the old uniform
    // oak pick (the imported oaks of the classic world).
    struct OakClasses {
        std::array<std::vector<int>, 6> byKind;
        int base = 0;
        void clear() {
            for (auto &v : byKind) v.clear();
            base = 0;
        }
        bool ok() const {
            for (const auto &v : byKind)
                if (!v.empty()) return true;
            return false;
        }
    };
    OakClasses oakClasses;
    // The oak floor's slots in the kind-9 set (oakfloorgen, species 22..55),
    // after the lily pads: [oakFloorBase_, oakFloorBase_ + oakFloorCount_).
    int oakFloorBase_ = 0, oakFloorCount_ = 0;
    // Where a measured tree stands in the oak wood: the region's own line,
    // no dither -- the same hard edge the birch wood draws.
    bool inOakWood(float x, float z) const { return terrain_.hasOakMap() && terrain_.oakMapAt(x, z) >= 0.5f; }
    // -- NO PRONGS, ANYWHERE (user 2026-09-27, the third report: "theres still
    //    4 prongs coming out of a pine tree ... its coming out the top") -----
    // The candelabra of leaders, the dead spike top and the broken top's bush
    // of new leaders. They were kept off sheltered ground (below 2,550 m) and
    // allowed on the exposed high ground -- which is where the red fir lives,
    // so its "snow-broken, candelabra of leaders" slot stood there with four
    // prongs; and the invented scatter and the oak wood's conifers never asked
    // at all. Now no pick anywhere takes one. Forks (two tops) stay.
    static bool pineProngs(int m) {
        return m >= 0 && m < pinegen::kPgPineCount &&
               (pinegen::kPgSlotSpecs[size_t(m)].tr & (pinegen::kPgSpike | pinegen::kPgCandelabra | pinegen::kPgBroken)) != 0;
    }
    // THE STAND THINS AS ITS TREES GROW (user 2026-09-27: "double the height of
    // the oak and birch trees ... keep things proportional", "make the pine
    // trees 50% taller"). A tree grown g times its measured size has a crown g
    // times as wide, and on every measured stem the crowns would close into a
    // roof -- a stand scaled whole keeps 1/g^2 of its stems per area. So each
    // measured tree stands with probability 1 / g^2 of the wood it is in: a
    // quarter of the oak and birch woods' stems, 44% of the pines'. The two
    // loops that read the lidar trees (the scatter and the trunk list the
    // rocks keep clear of) both ask this, by the tree's index.
    float pineGrow = 1.0f, birchGrow = 1.0f, oakGrow = 1.0f;   // set by World with treeGrow
    // Below this a measured crown is a shrub the scatter already covers --
    // except in the desert, where a 1.5 m crown is a creosote or a young
    // saguaro and is placed as one.
    float lidarMinH(float x, float z) const {
        if (terrain_.arcticMapAt(x, z) >= 0.5f) return 0.5f;   // the arctic's crowns are shrubs
        return inMeasuredDesert(x, z) ? 1.5f : 4.0f;
    }
    bool lidarTreeStands(uint32_t t, float x, float z) const;
    static constexpr float kMeadowKeep = 0.15f, kRockKeep = 0.4f, kBrushKeep = 0.55f;
    // The oak of this species nearest a measured height AND CROWN (30% jitter,
    // as the pines take theirs), or any species' nearest when that one has no
    // model.
    //
    // THE CROWN COUNTS (user 2026-09-27: "is the density correct in the oak
    // forest? seems dense?"). By height alone half the oaks drawn at 17-22 m
    // were the OPEN-GROWN forms -- a savanna oak's 13-23 m crown -- over lidar
    // crowns 6-8 m across at forest spacing, so the canopy read twice as thick
    // as the stand is. The width term (0.6 m of height per metre of crown) lets
    // an open form win only where the measured crown really is that broad: a
    // field edge, a pond shore. crownM <= 0 (no measurement) is height alone.
    int oakNearest(int kind, float hM, uint32_t cell, float crownM = 0.0f) const;
    // A MEASURED TREE IN THE OAK WOOD, from LANDFIRE's group under it (or the
    // nearest forest group): conifer with probability 1 - broadleaf (white pine
    // and pitch pine, hemlock -- the stand-ins' live pines), else aspen with
    // probability `aspen`, else the oak[] species. -1: leave k alone.
    int oakWoodModel(float x, float z, float hM, uint32_t cell, int pineLiveEnd, float crownM = 0.0f) const;
    // THE SNAGS: [snagBase_, snagBase_ + snagCount_) are pinegen's standing dead
    // trees (kPgDead), after the live slots. No scatter picks one by range; a
    // tree becomes one only through snagFor. 0/0 when the set is not pinegen's.
    int snagBase_ = 0, snagCount_ = 0;
    // DEAD WOOD ON THE PINE SIDE (user 2026-09-27). The 2012-16 drought and its
    // bark beetles left the Sierra's mixed conifer 5-15% standing dead; the
    // Tahoe basin, cooler and wetter, sits at the low end, and mortality falls
    // with elevation (the beetles need warm summers; the subalpine stands were
    // barely touched). So the share is by zone, like lidarSpecies' bands, and a
    // tree under 8 m is never one -- a snag that small reads as a stick.
    // Returns k itself, or the snag nearest hM, the same species preferred.
    bool isSnag(int k) const {
        if (snagCount_ <= 0) return false;
        if (snowCount_ > 0 && k >= snowBase_ && k < snowBase_ + snowCount_) k -= snowBase_;   // its snowy copy
        return k >= snagBase_ && k < snagBase_ + snagCount_;
    }
    int snagFor(int k, float hM, int hVox, uint32_t cell) const {
        if (snagCount_ <= 0 || hM < 8.0f || k < 0 || k >= pinegen::kPgPineCount) return k;
        const float asl = terrain_.usingDem() ? terrain_.dem().worldToAsl(float(hVox) * VOXEL_M) : 2300.0f;
        const float rate = asl < 2100.0f ? 0.09f : asl < 2450.0f ? 0.07f : asl < 2650.0f ? 0.045f : 0.03f;
        if (hashUnit(seed + 0x5A6Du, cell) >= rate) return k;
        const int kind = pinegen::kPgSlots[size_t(k)].kind;
        int best = k;
        float bd = 1e30f;
        for (int m = snagBase_; m < snagBase_ + snagCount_ && m < int(pineFoot.size()); ++m) {
            const float d = fabsf(measuredH(m) - hM) *
                            (pinegen::kPgSlots[size_t(m)].kind == kind ? 1.0f : 1.5f);
            if (d < bd) { bd = d; best = m; }
        }
        return best;
    }
    int snowSwap(int k, float x, float z) const {
        return (snowCount_ > 0 && k >= 0 && k < snowCount_ && terrain_.snowDepthM(x, z) >= 0.05f) ? k + snowBase_
                                                                                                   : k;
    }
    // The model of a birch class nearest a measured height.
    int birchNearestIn(const std::vector<int> &cls, float hM, uint32_t cell) const {
        int k = -1;
        float bd = 1e30f;
        for (int m : cls) {
            if (m < 0 || m >= int(pineFoot.size())) continue;
            const float d = fabsf(measuredH(m) - hM) *
                            (1.0f + 0.3f * hashUnit(seed + 0x3E3u + uint32_t(m), cell));
            if (d < bd) { bd = d; k = m; }
        }
        return birchLeaf(k, cell);
    }
    // The aspen nearest a measured height, for an aspen grove on the pine side.
    int aspenNearest(float hM, uint32_t cell) const {
        int k = -1;
        float bd = 1e30f;
        for (int m : birchClasses.aspen) {
            if (m < 0 || m >= int(pineFoot.size())) continue;
            const float d = fabsf(measuredH(m) - hM) *
                            (1.0f + 0.3f * hashUnit(seed + 0x3E2u + uint32_t(m), cell));
            if (d < bd) { bd = d; k = m; }
        }
        return birchLeaf(k, cell);
    }
    int birchNearest(float x, float z, float hM, uint32_t cell) const;
    // ...and where the OAKS begin. Birches are [birchBase, oakBase) and oaks
    // [oakBase, size) -- see loadPines. Equal to the array size means no oak
    // models were loaded, which is what --pine and --birch produce.
    int oakBase = 0;
    // ...AND WHERE THE CHERRIES BEGIN, which is the same three models again in
    // blossom -- see tools/cherry_from_oak.py. Oaks are [oakBase, cherryBase)
    // and cherries [cherryBase, size). Equal to the array size means no cherry
    // models loaded and the cherry band plants ordinary oaks, which is the
    // right failure: a green wood rather than a bald strip.
    //
    // THE SCATTER DOES NOT DRAW FOR IT. There is no fourth species roll, on
    // purpose: a cherry wood IS an oak wood -- same footprints, same spacing,
    // same yaws, same everything -- so the draw stays three-way and the CHOSEN
    // oak is shifted into this range afterwards. That is what makes "identical
    // to the oak forest" true by construction instead of by two tables being
    // kept in step.
    int cherryBase = 0;
    // -- ...AND THE PALER HALF OF THE BLOSSOM ---------------------------
    //
    // (user 2026-09-19: "create a light pink variant of half the cherry trees.
    //  half the cherry trees are regular pink and the other half is lighter
    //  pink".)
    //
    // A FIFTH range, [cherryLightBase, size), holding the same three models a
    // third time under a paler ramp -- see tools/cherry_from_oak.py --variant
    // light. Equal to the array size means no light set was loaded, and the
    // whole wood is the ordinary blossom.
    int cherryLightBase = 0;
    // How much of the lattice the oak fills. Well under the birch's 0.84: an
    // oak_7 is seventeen metres across and the spacing rejection below keeps
    // 0.30 of a footprint clear, so a high roll here would be spent almost
    // entirely on candidates that are then thrown away for standing in each
    // other. Sparse and large is what an oak wood is.
    //
    // HALVED BY HEADCOUNT, NOT BY KNOB (user 2026-09-19: "cut the oak tree
    // density by 50%", then "actually cut it in half").
    //
    // 0.21 -> 0.0975. THE TWO ARE NOT THE SAME THING and that is the whole
    // reason this number looks arbitrary. This knob is the share of lattice
    // cells that OFFER a candidate; the spacing rejection then culls from that,
    // so the headcount does not track it one for one. Measured over --ouachita,
    // which is all oak, so the printed tree count IS the oak count:
    //
    //     density   trees    of baseline
    //     0.21      1305     100%     <- baseline
    //     0.117      758      58.1%
    //     0.105      688      52.7%   <- "half the knob" is NOT half the wood
    //     0.0993     661      50.6%
    //     0.0975     652      49.96%  <- half of 1305 is 652.5
    //
    // That is count ~ density^0.93, i.e. SUBLINEAR: halving the knob removes
    // slightly LESS than half the trees, because the ground freed by each tree
    // that goes is partly re-offered to its neighbours. The note this replaces
    // recorded the opposite (0.42 -> 0.21 giving 44%, an exponent of 1.18) and
    // it is not wrong -- the oaks were rebaked half again as wide since, and a
    // wider tree spends more of the knob on candidates that are then rejected
    // for standing in each other. So the exponent is a property of the CURRENT
    // models and must be re-measured whenever they change. Do not carry it.
    //
    // The count is spawn-independent here -- --spawn 7 and --spawn 42 both give
    // 1305 and 661 -- because --ouachita scores its own spawn and this total is
    // the whole world's decor rather than a view ring. That makes it a better
    // measurement than the per-spawn one the old note used.
    //
    // To re-measure:
    //   v2.exe --background --ouachita --oak-density <d> --out x.png | grep trees
    //
    // WAS 0.42 -> 0.21 (user 2026-09-17: "reduce the oak trees in half"), whose
    // measurement over one wood at --spawn 7 was 3079 trees -> 1355 (44%).
    //
    // THIS DEFAULT IS NOW OVERWRITTEN by World::oakDensity, which app_load
    // pushes from Options (--oak-density). It stays as the value a mesher built
    // without a World would use.
    float oakDensity = 0.0975f;
    // The subset of those wide enough to hang a beehive from -- empty in the
    // pine wood, which is one of the two things that turns the hive pass off.
    std::vector<std::vector<Perch>> pineHivePerch;
    // -- AND THE ORCHARD --------------------------------------------------
    //
    // The two fruit models, and per OAK model the anchors a crop can hang
    // from, angle-sorted so it rings the crown -- see fruitAnchors. Both are
    // empty outside the oak wood, which is what turns the pass off there:
    // the same no-flag arrangement hiveFoot uses for the pines.
    // A crop is at most this many, which is the browser engine's cap moved
    // 10 -> 20 when the counts were doubled: left at 10 the two giant tiers
    // would both clip to it and the doubling would land on every tier EXCEPT
    // the ones it was asked for. Also the size of hangFruit's column scan.
    static constexpr int kFruitMax = 20;
    // ...and what the count is a function of -- see hangFruit for how this was
    // solved rather than picked.
    static constexpr int kFruitFootDiv = 10000;
    // NO FRUIT BELOW 4 m. oak_1 is a 2.1 m bush and the next model up is 11 m,
    // so anywhere between them draws the same line; 40 voxels says WHY in the
    // units the argument is made in.
    static constexpr int kFruitMinTreeVox = 40;
    std::vector<Footprint> fruitFoot;
    std::vector<std::vector<Perch>> oakFruitPerch;
    int pineconesPerTree = 14;
    // mushroomFoot holds the small models first and the doubled ones after it.
    // Everything at or past this index is a big one.
    int mushroomBig0 = 0;
    // THE BIRCH FLOWERS BEGIN HERE. One file, loaded twice: once with its
    // stems mapped to the pine's grass ramp and once to the birch's, so a
    // flower's stem is the same green as the blade it is standing in. Same
    // shape as mushroomBig0 above.
    int flowerBirch0 = 0;
    // -- THE CHERRY WOOD'S COPY OF EACH DECORATION SET, 2026-09-19 --------
    //
    // (user: pink moss, pink flowers, pink mushrooms.)
    //
    // THE TREES' POSITIONAL RULE, three more times: everything before the base
    // is the ordinary set and everything from it is the same models wearing
    // mat::CPINK_0. Each copy is a FULL duplicate of what precedes it, which is
    // what lets the scatter shift be one line -- an index that was valid is
    // valid plus the base, so the big/small mushroom draw and the pine/birch
    // flower split both keep working inside the copy at the same offsets.
    //
    // Zero, or equal to the set's size, means no copy was loaded and the
    // cherry band gets the ordinary decoration -- which is the wood this was
    // before today.
    int rockCherry0 = 0;
    // ...AND THE SAND'S, WHICH IS THE SAME STONES WITH NO MOSS ON THEM. It
    // follows the cherry copy, so the ordinary set is [0, rockCherry0), the
    // pink one [rockCherry0, rockDesert0) and the bare one [rockDesert0, size).
    int rockDesert0 = 0;
    // WHERE THE BOULDERS STOP within one rock set -- big and mid are
    // [0, rockSmall0) and the pebbles run from it. See the desert's size cut
    // in scatterSmall, and World::loadRocks, which records it.
    int rockSmall0 = 0;
    // The mismatch report above runs on mesher threads, so its counter is
    // atomic and capped -- a wrong band would otherwise print per stone.
    mutable std::atomic<int> rockWarn_{0};

    // -- HOW MANY OF rockFoot ARE THE ORDINARY SET ------------------------
    //
    // The copies are appended, so the ordinary (green-moss) stones are
    // [0, FIRST COPY). Both places that pick a rock have to draw from that
    // range and then shift -- and for a while only one of them did:
    // collectRocks kept rolling over the whole list, so the disc it reserved
    // for a boulder was a DIFFERENT boulder's disc, and the flowers and
    // mushrooms it is there to keep out of the stone went back to growing
    // inside it.
    //
    // THE FIRST COPY, not the cherry one: a world pinned to the desert loads
    // the bare set and no pink one, so rockCherry0 is zero there and the bare
    // set is the first.
    int rockOrdinary() const {
        int first = 0;
        for (int b : {rockCherry0, rockDesert0, rockOak0})
            if (b > 0 && (first == 0 || b < first)) first = b;
        return (first > 0 && first < int(rockFoot.size())) ? first : int(rockFoot.size());
    }
    // THE OAK WOOD'S STONES ARE GLACIAL ERRATICS: [rockOak0, +26), the
    // granite's size classes in the granite's order. ONE FUNCTION for the
    // placer and collectRocks, whose reserved disc has to be this stone's --
    // an erratic is not the granite's shape, as a pink copy was.
    int rockOak0 = 0;
    int rockOakShift(int k, float x, float z) const {
        return (rockOak0 > 0 && k >= 0 && k < rockOrdinary() && rockOak0 + k < int(rockFoot.size()) &&
                inOakWood(x, z))
                   ? k + rockOak0
                   : k;
    }
    // The oak's halving of the stone (user 2026-09-19, the classic oak band)
    // does not reach the MEASURED oak wood: New England's woods are full of
    // glacial boulders, and the user asked for the rocks (2026-09-27).
    float rockOakThin(float x, float z) const { return terrain_.hasOakMap() ? 0.0f : terrain_.oakMix(x, z); }
    int flowerCherry0 = 0;
    int mushroomCherry0 = 0;
    // ...AND THE SWAMP'S BROWN BOLETE COPY, the same small-then-big layout
    // (0 = none). Most of the swamp's mushrooms draw from it -- see the scatter.
    int mushroomSwamp0 = 0;
    // ...AND THE BLOSSOM'S BUSH, which is the desert's scrub with its flowers
    // turned pink -- see World::loadCherryBush. [0, shrubCherry0) is the red
    // one and [shrubCherry0, size) the pink.
    int shrubCherry0 = 0;
    // Density INSIDE a colony now, not over the whole wood: the patches cover
    // a fifth of the ground, so the old 0.22 spread over everything is about
    // this much concentrated into them. A bed wants to look like a bed.
    // Rocks down a quarter, 0.010 -> 0.0075. Asked for alongside the doubling
    // of the mid stones, and the two go together: eleven of the models are now
    // boulders rather than six, so the same density would have put noticeably
    // more large rock in the wood than before rather than the same amount at a
    // new size.
    // -----------------------------------------------------------------------
    // 0.24, WHICH IS v1's 0.08 THROUGH v2's GRASS FILTER.
    //
    // v1 plants on 8% of its candidate cells. v2 cannot use that number
    // directly, because scatterSmall is called with grassOnly and **a pine
    // column carries a blade only 31.8% of the time** -- so 0.08 here is 0.025
    // on the ground, and 0.08 measured 1 flower per 2,412 columns against v1's
    // 800. The filter is right and stays (a flower grows out of grass, not out
    // of bare litter); the rate in front of it has to be divided by it.
    //
    // MEASURED over the engine's own 625-chunk ring, as "one flower per N
    // columns" so it can be read against v1's 800 directly:
    //
    //              pine            birch
    //     0.08     1 per 2412      1 per 1332
    //     0.16     1 per 1203      1 per  668
    //     0.24     1 per  803      1 per  445     <-- shipped
    //     0.32     1 per  601      1 per  333
    //
    // 0.24 puts the PINE on v1's number to within half a per cent. The birch is
    // denser, at 445, and that is right twice over: its floor grows blades on
    // 63.6% of columns rather than 31.8, and v1 gives its oak/birch band the
    // full rate while thinning the pine forest to 0.375 of it. The ratio here
    // comes out of the ground cover rather than a second constant, which is the
    // same relationship without a number to keep in step.
    // -----------------------------------------------------------------------
    // HALVED, 0.24 -> 0.12 (user 2026-09-13: "reduce the frequency of the
    // flowers in half"). That is one flower per ~1,600 columns in the pine and
    // ~890 in the birch, against v1's 800 -- so v2 now sits at half v1's meadow
    // in the pine and just under it in the birch. The table above is still the
    // map: every figure in it doubles.
    float rockDensity = 0.0075f, flowerDensity = 0.12f;
    // -----------------------------------------------------------------------
    // THE FLOWERS ARE v1's NOW (user 2026-09-13, second pass: "the flowers are
    // still not right, still too sparse. look to v1s code into how to do the
    // flowers properly").
    //
    // THE STRUCTURE WAS WRONG, NOT THE NUMBER. Tripling a colony field three
    // times over never got there because v2 and v1 disagree about what a patch
    // IS:
    //
    //   v2   a colony GATES PRESENCE. Most of the wood has no bed on it at all,
    //        and flowers exist only inside the beds. Push it and you either run
    //        out of beds to add (coverage tops out) or the beds merge.
    //   v1   a uniform meadow. EVERY cell may carry a flower at one flat rate;
    //        the coarse patch decides only WHICH SPECIES. What reads as
    //        "grouped" is a drift of one colour into another, not a clump of
    //        plants in bare ground.
    //
    // v1's own numbers, from flowerAt in game/index.html:
    //
    //     FLWCELL   8 voxels    one candidate per 64 columns
    //     rate      0.08        "0.08 of cells, a QUARTER of the old
    //                            per-column density"
    //     FLWPATCH  12 cells    96 voxels of one species -- "holds ~11
    //                            flowers ... a drift of one colour into
    //                            another rather than a tile"
    //
    // which is one flower per 800 columns, or one per 8 square metres at 10 cm
    // voxels. v2 was at one per 8,844 columns -- ELEVEN TIMES sparser -- and no
    // amount of coverage was going to close that, because 96% coverage of an
    // 18 m lattice is still only one bed per 18 m.
    //
    // So the colony keeps its species half and loses its presence half, the
    // scatter grid drops from 1.35 m to v1's 0.8, and the rate becomes v1's
    // 0.08. See scatterSmall and colonyAt.
    //
    // THE PINE'S 0.375 IS NOT COPIED. v1 thins the pine forest to 37.5% of the
    // oak's rate and gives the oak and birch the full one. The ask here was "in
    // all biomes", twice, so both woods get the full rate.
    // -----------------------------------------------------------------------
    // (What follows is the previous pass, kept because its measurements are
    // still the reason the colony field is shaped the way it is.)
    // THREE TIMES THE FLOWERS (user 2026-09-13: "triple the rate of the
    // flowers. in all biomes. keep them grouped and somewhat spread out").
    //
    // These two are what moved, and BOTH of them had to become names first --
    // the coverage was a bare `> 0.68` inside colonyAt and the cell was a
    // static constexpr, so neither could be swept without a rebuild.
    //
    // WHY NOT THE OBVIOUS KNOB. There are four ways to get more flowers and
    // three of them break the other half of the request:
    //
    //   flowerDensity   how crowded one bed is. Tripling it packs the SAME
    //                   patches until they read as bedding rather than as a
    //                   plant that spread from one root. Left at 0.45, so a
    //                   bed looks exactly as it did.
    //   colony radius   makes each bed bigger. Three times the area is 1.7x
    //                   the radius, and at a 15 m lattice neighbouring beds
    //                   then overlap -- which is two species mixed again, the
    //                   one thing the colony field exists to prevent.
    //   coverage alone  tops out. Measured: even at 1.0 -- every site live,
    //                   which is the even wash colonyAt's own note warns about
    //                   -- an 18 m lattice only reaches 2.90x.
    //   CELL SIZE       more beds, same size, same spacing rules. This one.
    //
    // So it is mostly the lattice (18 -> 15 m, 1.44x the sites) and the rest
    // coverage (0.32 -> 0.72), which together put down 2.3x as many beds. The
    // count rises by more than the beds do because a denser lattice also fills
    // the gaps BETWEEN beds that the old spacing left, and by less than the
    // product because new sites land on ground an existing colony already
    // covered and colonyAt keeps only the strongest.
    //
    // MEASURED over the engine's own 625-chunk ring, both woods, at the three
    // places the pine-density notes use:
    //
    //                       pine                birch
    //     400, 0        1605 -> 4632  2.89x   3466 -> 10020  2.89x
    //     2000, 1500    1355 -> 4342  3.20x   3290 -> 10287  3.13x
    //     400, -3000    1245 -> 4254  3.42x   2970 -> 10072  3.39x
    //
    // Mean 3.15x. It runs a little over three where the wood was sparsest,
    // which is the right way round: those are the places that read as having
    // no flowers at all.
    //
    // A QUARTER OF THE GROUND HAS FLOWERS ON IT NOW, against an eighth before
    // -- 0.72 x (mean bed area 78 m^2) / (15 m cell) -- so there is still three
    // times as much bare floor as flowered, and the beds are still beds.
    // -----------------------------------------------------------------------
    // -----------------------------------------------------------------------
    // WHAT FRACTION OF THE SPECIES REGIONS GROW ANYTHING AT ALL.
    //
    // 0.5 (user 2026-09-13: "reduce the amount of flowers in half again. just
    // reduce the amount of groups, but not the amount WITHIN a group").
    //
    // THIS IS THE ONLY KNOB THAT DOES THAT. flowerDensity is how crowded a bed
    // is and halving it would thin every bed; colonyCellM is how big a bed is
    // and shrinking it would make them all smaller. Making half the regions
    // BARREN leaves the surviving ones exactly as full and exactly as large as
    // they were, and there are half as many of them -- which is the sentence
    // above, read literally.
    //
    // A BARREN REGION IS NOT A GAP IN A LATTICE. The regions are a jittered
    // Voronoi, so a dead one is an irregular blob of bare floor between two
    // live beds, and its edges are the same wandering lines every other
    // boundary has. Turning off half a SQUARE grid would have read as a
    // chequerboard.
    // -----------------------------------------------------------------------
    float colonyCoverage = 0.5f;
    // HOW BIG ONE SPECIES' DRIFT IS. v1's FLWPATCH x FLWCELL = 12 x 8 = 96
    // voxels; this is that in metres. It is no longer a spacing between beds,
    // because there are no beds -- it is the scale at which the colour changes.
    // -----------------------------------------------------------------------
    // 10 m ACROSS (user 2026-09-13: "the flower groups are too big, reduce the
    // size of the group in half across all flowers"). This is the LINEAR
    // extent halved, 20 -> 10, which is what "half the size" says about
    // something you are looking at on the ground; the area goes to a quarter
    // and so does the flower count in a group.
    //
    // IT IS BACK NEAR v1's 9.6 AND THAT IS FINE NOW, which is worth stating
    // because the note this replaces argued the opposite. 20 was chosen to stop
    // the wood reading as a seed packet -- but that was never really the size,
    // it was the SHAPE: the regions tiled on an axis-aligned floor() grid, so
    // four species met at every lattice corner along ruled seams. colonyAt uses
    // a jittered Voronoi now, where a point belongs to exactly one site by
    // construction and two regions meet along one wandering line. With that
    // fixed, small regions read as separate beds rather than as confetti, and
    // the size is free to be whatever looks right.
    //
    // WHAT A GROUP HOLDS, at flowerDensity 0.12: about five flowers in the pine
    // and eleven in the birch, the difference being that the birch floor grows
    // blades on twice as many columns and a flower needs one. v1's own note
    // calls ~11 "enough to read as a patch of roses"; the pine is thinner than
    // that, and it is thin because the rate was halved and the group halved on
    // top of it. Both were asked for, in that order.
    // -----------------------------------------------------------------------
    float colonyCellM = 10.0f;
    // ONE CANDIDATE PER 0.8 m, v1's FLWCELL of 8 voxels. It is BOTH the grid
    // and the jitter -- a candidate is thrown up to half a cell either way --
    // and v1's note says why it is not larger: "the cell also sets the MINIMUM
    // SPACING ... much larger than 8 turns a uniform meadow into visible
    // clumps-and-gaps".
    float flowerStrideM = 0.8f;
    // Mushrooms are NOT colonised the way flowers are. A flower bed is a patch
    // and reads wrong scattered evenly; a mushroom in a conifer wood is mostly
    // a thing you come across on its own, so this is a flat low probability
    // over any grass the wood will grow.
    float mushroomDensity = 0.015f;
    // HALF AS MANY MUSHROOMS UNDER THE BIRCHES. A fungus in a conifer wood
    // lives on the needle litter, and the birch floor has none -- so this is
    // the pine's density scaled per position rather than a second constant, and
    // retuning the pine wood still moves both together.
    float birchMushroomScale = 0.5f;
    // Multiplies the stand-density gate. The old engine capped the wood at a
    // fixed number of trees over a fixed patch; an endless world has no total
    // to cap, so the control has to be a DENSITY -- 1.0 is every site the
    // terrain will accept, which is a genuinely dark forest to stand in.
    //
    // THE COUNT FALLS BY SLIGHTLY LESS THAN THIS DOES, and it is worth knowing
    // why before chasing the difference. This scales how many sites are
    // OFFERED; the spacing test below then rejects any that land too close to
    // one already placed. Offer fewer and proportionally fewer of them clash,
    // so a quarter off here is measured as 22-24% fewer pines on the ground,
    // and the exact figure depends on how thick the stand was to begin with.
    //
    // A QUARTER MORE PINES -- AND THE KNOB HAD TO GO UP BY 38% TO BUY THEM.
    // 0.2325 -> 0.3210.
    //
    // Asked for as a quarter more trees, and 0.2906 -- the knob itself plus a
    // quarter -- is not that, for the same reason the paragraph above gives
    // read backwards: offering a quarter more candidates puts proportionally
    // more of them within a trunk's width of one already standing, and the
    // spacing test takes the difference. 0.29 was measured at 7069 trees, which
    // is +16.9%, so two thirds of what it was asked for. The elasticity here is
    // about 0.66 -- a percent on the knob buys two thirds of a percent of wood
    // -- and it keeps falling as the stand thickens, which is why this was
    // solved by sweeping rather than by scaling.
    //
    // MEASURED, ring for ring on a pinned pine wood, at the three places the
    // birch notes below use:
    //
    //     400, 0        6046 -> 7557    +25.0%
    //     2000, 1500    5822 -> 7283    +25.1%
    //     400, -3000    6285 -> 7900    +25.7%
    //
    // THE LANDFORM CANNOT MOVE THESE NUMBERS, which is worth writing down
    // because it is not obvious and it is what made the smoothing in heightM
    // free: every one of the six figures above came back identical on the
    // rounded field. A tree's PLACE is decided by the lattice, the jitter, the
    // stand-density gate and the spacing test, none of which can see the
    // height; the two gates that can are the shore band and kTreeSlope, and
    // over a 625-chunk ring neither fires on ground either field produces. The
    // wood stands where it always stood, on smoother hills.
    //
    // The gate this multiplies tops out at 0.97, so there is still two thirds
    // of the knob's range left above this -- at 1.0 every cell the stand
    // density admits would take a tree and the clumping would flatten into an
    // even field, which is the thing that gate exists to prevent.
    // -----------------------------------------------------------------------
    // HOW A STAND-DENSITY READING BECOMES A PLANTING PROBABILITY.
    //
    // It was `saturate((dens - 0.30) / 0.32) * 0.92 + 0.05` -- linear in the
    // field, so every part of the wood scaled together and "more trees" could
    // only ever mean "more trees everywhere in the same proportion".
    //
    // SQUARED, so the increase lands in the THICKETS. The user asked for a
    // quarter more pine with the denser parts filled in further, and those are
    // two different requests: the first is the mean, the second is the shape.
    // Solved against a 141,000-sample survey of the field so the total is
    // exactly +25% and the distribution is what moved:
    //
    //     clearings  1.10x     mid wood  0.97x     thickets  1.47x
    //
    // The floor is RAISED to 0.090 as the curve is squared, which is what
    // keeps the clearings from emptying -- s^2 alone took them to 0.56x, and a
    // wood whose glades are barer is not what was asked for. Squaring with a
    // low floor also thins the mid wood hard (0.93x); at 0.090 it is 0.97x,
    // near enough untouched.
    // -----------------------------------------------------------------------
    // -- THE STAND GATE, AND ITS FOUR NUMBERS ARE NAMED NOW -----------------
    //
    // They were literals inside this function, which made the one question
    // worth asking about them impossible to answer cheaply: a total can be
    // raised entirely inside stands that were already thick, and that is
    // exactly the change nobody wants. Named and non-static, the scatter
    // harness can sweep them against THIS code rather than against a copy of
    // the formula that would drift from it.
    //
    //   knee/span  where the noise starts producing trees, and over what range
    //   gain       how thick the thickest stand gets
    //   floor      and what a CLEARING still gets, which is the one that fills
    //              the sparse areas in
    float standKnee = 0.30f, standSpan = 0.32f;
    // -- THE FLOOR IS 0.262 NOW, AND IT IS THE WHOLE OF THE +25% ------------
    //
    // "Increase the pine trees by 25%. fill in the sparse areas more." Those
    // are two requests and this one number answers both, which is why nothing
    // else in the gate moved.
    //
    // THE FLOOR IS WHAT A CLEARING GETS. Raising the GAIN would have put the
    // extra quarter where the wood was already thick -- a bigger total and the
    // same bare patches, which is the opposite of what was asked. Raising the
    // floor adds the same probability to every cell in the wood, so all of it
    // lands in the cells that had least.
    //
    // Measured over a 625-chunk pine ring with the scatter harness:
    //
    //                       total   /ha    p10   bottom decile   empty chunks
    //   0.090 (before)       8432   205.9    3       0.95             27
    //   0.262 (now)         10553   257.6    7       2.81             20
    //
    // +25.15% overall, and the thin end very nearly trebles. The thick stands
    // are untouched: p90 went 27 to 29 and the max 33 to 36, which is the floor
    // arriving there too and nothing more.
    float standGain = 1.20f, standFloor = 0.262f;

    float standGate(float dens) const {
        const float s = saturate((dens - standKnee) / standSpan);
        return s * s * standGain + standFloor;
    }

    // 0.3666: 0.3210 x 1.142. Not x1.25 -- squaring the curve raises its own
    // mean from 0.602 to 0.659, so the density only has to make up the rest.
    // The measured total is +25.0%.
    float treeDensity = 0.3666f;  // was 0.55, less a quarter three times, then +25% of wood

    // WHICH SPECIES A MEASURED TREE IS, from where it stands -- the Tahoe
    // basin's zones (Emerald Bay to the Desolation crest), rolled with `u`.
    // Below ~2,100 m Jeffrey pine with fir (the white fir of the lower slopes
    // is drawn as red fir, the one fir modelled); 2,100-2,450 m the mixed
    // belt; above it red fir and lodgepole, Jeffrey only on the dry granite,
    // western white pine scattered throughout. Off a DEM it is the mixed belt.
    //
    // SEVEN SPECIES since the set was rebuilt as forty individual adults (user
    // 2026-09-27): sugar pine on the low west shore, mountain hemlock on the
    // cold slopes above ~2,300 m, whitebark pine in the treeline band.
    //
    // -- ...AND NOW FROM A MAP, WHERE THERE IS ONE (user 2026-09-27: "real
    // species maps instead of elevation dice") ----------------------------------
    // LANDFIRE's Existing Vegetation Type, baked to forest.vbveg (tools/
    // evt2veg.py): each 10 m cell names an ecological system -- Sierra red fir,
    // mountain hemlock, subalpine lodgepole, Jeffrey pine, mixed conifer -- with
    // the share of each of the seven species that grows in it. The cell under
    // the tree answers, or the nearest forest group within 300 m when the cell
    // carries no conifers (open water under a shoreline crown, a road). The bands
    // below stay as the answer off the map.
    int lidarSpecies(int hVox, float u, float x, float z) const;

    // The closest two trunks may ever stand, whatever the stand table asks for.
    // It was the floor of the old canopy rule and keeps that job; what it no
    // longer shares is the job of spacing an OPEN wood, which the canopy term
    // beside it does on its own. See the clash test.
    float kTrunkKeepM = 1.5f;
    float treeStride = 2.4f;

    // ---- the birch wood ----------------------------------------------------
    //
    // 4.4 m between candidates against the pine's 2.4, carried over from the
    // browser engine's BKCELL = 44. A birch crown is wider than a pine's and
    // the wood is meant to read as open rather than dense, so the same tree
    // density on a coarser grid gives a stand you can see through.
    //
    // THE CLUMPING IS THE PINE'S, UNCHANGED. Both woods run the same
    // standDensity gate, which is a sixty-metre field -- so both get the same
    // behaviour of thick stands with clearings between them rather than trees
    // spread evenly. Only the grid under it changes.
    float birchStride = 4.4f;
    // A QUARTER FEWER BIRCHES, TWICE OVER. 0.84 -> 0.54 -> 0.363.
    //
    // -- THE SECOND QUARTER, 0.54 -> 0.363 -------------------------------
    //
    // Asked for the same way and paid for the same way, but it cost LESS of
    // the knob than the first one did: a 32.8% cut where the first took 35.7%.
    // That is the note below read forwards rather than backwards. The wood is
    // thinner than it was, so it sits further from the packing the spacing test
    // will allow, so less of what it stops offering was going to be rejected
    // anyway -- and the knob therefore has to over-reach by less to deliver the
    // same quarter.
    //
    // MEASURED at the same three places, ring for ring on a pinned birch wood:
    //
    //     400, 0        8977 -> 6734    -25.0%
    //     2000, 1500    8839 -> 6655    -24.7%
    //     400, -3000    9500 -> 7040    -25.9%
    //
    // AND THE PINE WOOD IS BIT FOR BIT UNCHANGED, which is the check this knob
    // always has to pass: a pinned pine wood gives 7557 trees and 967 rocks at
    // 400, 0 before and after, because nothing reads this outside the isBirch
    // branch. The hives thin with the birches as before -- 75 -> 58 at 400, 0 --
    // for the same reason they did the first time: one birch in a hundred is
    // still one birch in a hundred.
    //
    // -- THE FIRST QUARTER, 0.84 -> 0.54 ---------------------------------
    //
    // Asked for as a quarter off the frequency, and 0.63 -- the knob itself
    // less a quarter -- is not that. This is a probability per CANDIDATE, and
    // the spacing test below rejects fewer of the survivors as the wood thins,
    // so offering a quarter fewer gave back only 17% fewer trees. The birch
    // feels that far more than the pine does (see treeDensity, which loses
    // 22-24% for the same cut): the same 625-chunk ring holds 12002 birches
    // where a pinned pine wood holds 6010, which puts the birch much closer
    // to the packing the spacing test will allow, so more of what it stops
    // offering was going to be rejected anyway.
    //
    // MEASURED ring for ring on a pinned birch wood, at the three places the
    // birchExtra note below uses, with the trees at their present height:
    //
    //     400, 0        12002 -> 8977    -25.2%
    //     2000, 1500    11849 -> 8839    -25.4%
    //     400, -3000    12685 -> 9500    -25.1%
    //
    // It scales EVERY pass, pass 0 and the extra ones alike, so the wood thins
    // evenly rather than by undoing the second sweep -- the stands and the
    // clearings between them keep their shape, there is simply more room
    // inside a stand. The hives thin with it: one birch in a hundred is still
    // one birch in a hundred, and there are a quarter fewer birches to roll.
    //
    // Before that: DOUBLED, 0.42 -> 0.84. The opening value came from treating
    // the browser engine's coarser 4.4 m grid as "an open wood", and it read as
    // too open -- a birch stand is dense, it is the TRUNKS being pale and bare
    // that make it feel light rather than the gaps between them.
    //
    // The gate above it tops out at 0.97, so there was headroom at 0.84 and
    // there is a great deal now -- at 1.0 every cell the stand-density field
    // admits would take a tree and the clumping would flatten out into an even
    // field, which is the thing that gate exists to prevent.
    // -- HALVED, AND HALVED MEANS THE TREES, NOT THE KNOB ----------------
    //
    // (user 2026-09-18: "can you reduce the frequency of the birch forest
    // trees by 50%".)
    //
    // 0.3317 -> 0.1467, which is a 56% cut to the number and a 50.07% cut to
    // the wood. Those differ because this is a probability per CANDIDATE and
    // the spacing test below rejects fewer of the survivors as the stand
    // thins, so offering half as many sites never gives half as many trees --
    // the quarter-cut above measured 17% for exactly this reason.
    //
    // MEASURED with the engine's own ring count at (400, 0), --birch pinned:
    //
    //     0.3317   12054 trees     the wood as it was
    //     0.1400    5792 trees     -51.95%, overshot
    //     0.1467    6019 trees     -50.07%
    //
    // The two trials fit trees proportional to density^0.85 to four figures,
    // which is what picked 0.1467 rather than a third bisection step.
    //
    // 0.3317: 0.363 x 0.914, which is 1 / 1.0945 -- the factor by which
    // squaring standGate raised its own mean. The birch wood was not asked to
    // change, and it shares the gate, so its density is scaled back to hold
    // its tree count where it was.
    float birchDensity = 0.1467f;

    // TWICE AS MANY BIRCHES, AS AN EXTRA SWEEP RATHER THAN A BIGGER NUMBER.
    //
    // Asked for directly. Neither of the two obvious knobs can pay it:
    // birchDensity is a probability per cell and the gate above it tops out
    // at 0.97, so 0.84 has less than a fifth left in it; and the STRIDE is
    // shared with the pines by construction (see the note in the scatter),
    // so halving it would double the pine wood too and re-roll every tree in
    // the world on a lattice that no longer lines up with the old one.
    //
    // So the birch gets a second pass over the SAME lattice instead: one
    // more candidate per cell, jittered from a different hash, kept only
    // where the ground is birch. Three properties follow, and they are the
    // whole reason it is shaped this way:
    //
    //   * THE EXISTING WOOD DOES NOT MOVE. Pass 0 runs first and unchanged,
    //     so every pine and every birch that stood before still stands, in
    //     the same place. The new trees fill gaps.
    //   * THE PINES ARE UNTOUCHED. A later candidate that lands on pine
    //     ground is dropped rather than planted. A pinned pine wood comes
    //     back bit for bit: 6786 trees before and after.
    //   * SPACING IS STILL SHARED. Both passes push into the same `placed`
    //     list, so a new birch cannot grow through an old one -- which is
    //     exactly what a second LATTICE could not have promised, and is why
    //     the one-lattice rule survives this.
    //
    // MEASURED, on a pinned birch wood at three places, ring against ring:
    //
    //     400, 0        7055 -> 13967    1.98x
    //     2000, 1500    6884 -> 13583    1.97x
    //     400, -3000    7496 -> 14792    1.97x
    //
    // THAT TABLE IS FROM BEFORE THE TREES GREW, and the numbers in it no
    // longer come back. Re-run against the models it was measured on, 400, 0
    // still gives 13955 -- but those models have since been revoxelised
    // taller, a birch being 18.2 to 30.5 m now, and a wider trunk clashes more
    // often: the same ring on the same settings dropped to 12002. Growing the
    // wood upwards thinned it by 14% on its own, before birchDensity above
    // took its quarter.
    //
    // Re-measured where it stands now, at 400, 0: 4579 trees with these passes
    // off, 8977 with them on. 1.96x -- so the doubling this exists for is back,
    // and it is the THINNER wood that gave it back. Fewer candidates on the
    // same ground clash less often, which is the note above read from the
    // other end.
    //
    // AND ZERO IS THE OLD WOOD, EXACTLY, which is the check worth keeping:
    // birchExtra = 0 gives one pass and reproduced the pre-change build to
    // the tree -- 7055 trees, 1089 rocks, 74 hives at 400, 0. Anything that
    // disturbs pass 0 shows up there as a number that no longer matches.
    //
    // The hives ride along, 74 -> 157, because one birch in a hundred
    // carries one and there are twice as many birches to roll. The rocks
    // fall, 1089 -> 1000, and that is collectTrees working: a rock defers
    // to a trunk, and there are more trunks to defer to.
    // Extra candidates per cell, and FRACTIONAL because whole ones cannot
    // land on the number that was asked for. One whole extra pass offers
    // twice the birch and delivers 1.70x -- the spacing test takes the rest,
    // since twice the candidates on the same ground clash more often than
    // once. The part beyond the last whole pass is spent as a per-cell
    // probability, and that is what lets this be tuned to the figure measured
    // below rather than to whatever a whole number happens to land on.
    float birchExtra = 1.5f;
    // Mixed into the cell hash on the later passes, stepped by the pass so
    // that a third candidate is not a copy of the second. One rehash gives
    // the jitter, the species roll, the density gate, the model, the yaw,
    // the sink and the hive roll all their own streams -- one place to get
    // right instead of seven.
    static constexpr uint32_t kBirchPassSalt = 0x5B17u;

    // ONE BIRCH IN TWENTY CARRIES A BEEHIVE.
    //
    // The browser engine's BKHIVE, and its note records how it got there:
    // 0.10 -> 0.05 -> 0.02, then "make birch 1%". A hive is a landmark you come
    // across, not furniture -- at a tenth you meet one every few strides and it
    // stops being either.
    //
    // FIVE PER CENT (user 2026-09-14: "add behives to 5%% of the birch trees"),
    // which is v1's own middle value and a hive roughly every other stand
    // rather than every other wood. It matters more than it did: the bees are
    // here now, and a hive you never find is five bees you never meet.
    float birchHiveRate = 0.05f;
    // -- AND HOW MANY OAKS BEAR FRUIT --------------------------------------
    //
    // (user 2026-09-17: "add apples and oranges to some of the trees in the
    //  oak forest. import the v1 mechanics of this.")
    //
    // 0.15, WHICH IS THE BROWSER ENGINE'S OWN SETTLED VALUE and carries its
    // history with it: it shipped at 0.10, was measured in-game at 7 of 124
    // oaks, was doubled to 0.20, read as TOO MANY, and settled here -- about
    // one oak in nine. Importing the mechanic means importing the number it
    // arrived at, not re-deriving one.
    //
    // A SHARE OF THE TREES THAT CAN BEAR, not of every oak. The bush tier is
    // excluded below, and the browser engine keeps the exclusion visible in
    // the number rather than re-basing it onto the whole population.
    float oakFruitRate = 0.15f;
    uint32_t seed = 20260904u;
    // V4 SCAFFOLDING, AND OFF IN v2. This was the blank canvas a NanoVDB
    // world was going to be built into, and it defaulted ON there. v2 has no
    // VDB and no flag that turns it back on, so leaving it true means the
    // generator is never asked and the world renders as nothing but sky.
    bool emptyWorld = false;

    // ------------------------------------------------------------------
    // WHICH MESHER BUILDS A CHUNK.
    //
    // On: the brick path -- src/voxel, 64^3 bricks merged by bit arithmetic
    // and expanded back to triangles by expandChunk. Off: VoxelTerrain's
    // original per-voxel meshChunk.
    //
    // BOTH ARE KEPT AND THAT IS DELIBERATE. The two produce the same SURFACE
    // -- tests/voxel_parity_test.cpp checks every face of it against the
    // terrain function itself -- but not the same triangles, because the
    // brick path merges where meshChunk does not. So this flag is the A/B any
    // future "the world looks wrong" starts from, and it costs one branch per
    // chunk to keep.
    //
    // ------------------------------------------------------------------
    // ON. The brick path draws everything the old mesher drew, and water
    // besides.
    //
    // It was off while the bricks had no grass: meshChunk drew 51,962 blade
    // triangles a chunk and the bricks drew none, so turning it on would have
    // shipped a grassless world -- and, less obviously, made the triangle
    // saving look twice as good as it was (2.04x, when terrain-for-terrain it
    // is 1.35x). Blades are in the occupancy column now and mergePlane splits
    // on the strand code, so the face sets match exactly.
    //
    // MEASURED PER KIND at chunk (0,0), because comparing totals is only honest
    // once both paths draw the same things:
    //
    //     terrain   76,086 -> 56,210 tris   1.35x
    //     blades    51,962 -> 53,200 tris   0.98x   (a blade is 1 voxel wide;
    //                                                nothing to merge)
    //     water          0 ->    172 tris   meshChunk cannot draw it
    //     FACES    178,389 -> 178,389       identical, both directions
    //
    // Build time stays at parity (16.3 ms against 15.9) because 14.2 ms of both
    // is the heightfield noise, which is the same field either way.
    //
    // THE ONE PLACE THE TWO DISAGREE IS AROUND A DIG, and the old mesher is the
    // one that is wrong: 138 ground faces on chunk (-18,-16), mean 11.8 voxels
    // from the carve, each confirmed present by TerrainProbe and absent from
    // meshChunk. tests/voxel_ab_test.cpp documents it; voxel_parity_test is the
    // independent check that the bricks match the terrain function there.
    //
    // Set this false to get the old mesher back for an A/B -- it is kept for
    // exactly that, and costs one branch per chunk.
    bool useBricks = true;

    // -----------------------------------------------------------------------
    // THE WAVE PHASE THE NEXT JOB WILL BE MESHED AT, in seconds.
    //
    // Atomic and read once per job rather than per column: a worker copies the
    // terrain locally and stamps this into it before meshing, so two workers
    // can be a tick apart without racing and a chunk simply carries whatever
    // phase it was built at. The alternative -- one shared terrain mutated by
    // the main thread while workers read it -- is a data race on every float
    // in the generator.
    // -----------------------------------------------------------------------
    std::atomic<float> waveTime{0.0f};

    // So the scheduler can skip the whole cycle when the swell is off.
    bool waveVoxMaxIsZero() const { return terrain_.waveVoxMax <= 0; }

    // THE EDIT LAYER. Written on the main thread by a swing, read here by the
    // workers -- see EditStore, which publishes by copy so the two never race.
    EditStore edits;

  private:
    VoxelTerrain terrain_;
    std::vector<std::thread> workers_;

  public:
    // -- OFF THE FRAME THREAD'S CORES ONCE THE LOAD IS DONE (2026-10-06 1% lows
    //    pass) -------------------------------------------------------------
    // hardware_concurrency - 2 workers is 26 on the user's 14700K, and below-
    // normal priority does not stop a worker running on the SAME physical core
    // as the frame thread (hyper-threading): the TLAS plan's far loop -- the
    // same ~3,800 chunks every time -- took 1.0 to 7.6 ms depending on what
    // the workers were doing. On a hybrid part the workers are steered to the
    // efficiency cores after the prime (when nothing waits on them), and the
    // performance cores -- which the frame thread prefers, see main.cpp -- are
    // left to the frame. V2_MESH_ALLCORES=1 keeps them everywhere.
    // Returns how many workers were steered.
    int steerToEfficiencyCores() {
        if (std::getenv("V2_MESH_ALLCORES")) return 0;
        ULONG len = 0;
        GetSystemCpuSetInformation(nullptr, 0, &len, GetCurrentProcess(), 0);
        if (!len) return 0;
        std::vector<uint8_t> buf(len);
        if (!GetSystemCpuSetInformation(reinterpret_cast<PSYSTEM_CPU_SET_INFORMATION>(buf.data()), len, &len,
                                        GetCurrentProcess(), 0))
            return 0;
        BYTE top = 0, low = 255;
        for (ULONG o = 0; o < len;) {
            const auto *e = reinterpret_cast<const SYSTEM_CPU_SET_INFORMATION *>(buf.data() + o);
            if (e->Type == CpuSetInformation) {
                top = (std::max)(top, e->CpuSet.EfficiencyClass);
                low = (std::min)(low, e->CpuSet.EfficiencyClass);
            }
            o += e->Size;
        }
        if (top == low) return 0;   // not a hybrid part
        std::vector<ULONG> ids;
        for (ULONG o = 0; o < len;) {
            const auto *e = reinterpret_cast<const SYSTEM_CPU_SET_INFORMATION *>(buf.data() + o);
            if (e->Type == CpuSetInformation && e->CpuSet.EfficiencyClass == low) ids.push_back(e->CpuSet.Id);
            o += e->Size;
        }
        if (ids.empty()) return 0;
        int n = 0;
        for (std::thread &t : workers_)
            if (SetThreadSelectedCpuSets(static_cast<HANDLE>(t.native_handle()), ids.data(), ULONG(ids.size()))) ++n;
        return n;
    }

  private:
    int threads_ = 0;   // kept so restart() can raise the same crew
    // =======================================================================
    // A JOB, AND WHY IT IS NO LONGER A BARE PAIR.
    // =======================================================================
    //
    // (user 2026-09-22: "when teleporting and the terrain starts to generate,
    //  the terrain generates outwards in, instead of inwards to outwards. can
    //  you fix this and make the terrain always generate from the player
    //  outwards".)
    //
    // THE REQUEST ORDER WAS ALREADY RIGHT AND IT WAS NOT ENOUGH. World::rering
    // sorts the whole disc by distance and asks for the nearest chunk first;
    // this queue was strict FIFO, so on a walk the two agree and the ground
    // fills outward from your feet. A TELEPORT is where they come apart:
    //
    //   * the ring you are LEAVING still has its outstanding requests sitting
    //     in this queue, and every one of them is now kilometres away. They
    //     are meshed first, at full price, and then thrown away by the adopt
    //     (`wanted_.count == 0`) -- so the first thing the workers do after a
    //     hop is a pile of work for a place you are not;
    //   * `requested_` is not cleared across the hop, so rering SKIPS those
    //     chunks when it draws the new disc -- and on a short hop the ones it
    //     skips can be the near ones;
    //   * and the water re-mesh ring (see waveRing_) keeps pushing jobs in
    //     behind them, all of which are for chunks that are already resident.
    //
    // ORDER AT THE HEAD OF THE QUEUE IS A PROMISE THE PRODUCER CANNOT KEEP.
    // Whatever the request order was, what the player sees is decided by what
    // the WORKERS pick up, so that is where "from the player outwards" belongs.
    // run() now takes the pending job nearest the ring's centre rather than the
    // oldest one, which makes the fill order true by construction and needs no
    // caller to be careful: a stale request from the old ring is simply the
    // furthest thing in the queue and is done last.
    //
    // IT COSTS A LINEAR SCAN of at most a ring's worth of entries -- about 700
    // -- under the input lock, per job. That is a few microseconds against a
    // chunk that takes tens of milliseconds to mesh.
    //
    // `urgent` IS STILL FIRST, AND IT HAS TO BE SAID EXPLICITLY NOW. An edit
    // used to jump the queue by being pushed to the FRONT, which a nearest-
    // first pick would quietly undo -- so the flag rides with the job and the
    // pick honours it before it looks at distance. In practice an edit is
    // under the crosshair and would win on distance anyway; relying on that
    // would be relying on a coincidence.
    struct Job {
        int cx = 0, cz = 0;
        bool urgent = false;
        int lodStep = 0;  // 0 = full detail; else the far ring's cell, in voxels
    };
    std::deque<Job> pending_;
    // WHERE THE PLAYER IS, IN CHUNKS. Set by World::rering, read by the pick
    // below; guarded by inMx_ with the queue it is used against, so a worker
    // can never read a centre that is half-written.
    int centreX_ = 0, centreZ_ = 0;
    std::deque<ChunkBuild> done_;
    std::deque<ChunkBuild> doneFar_;  // the far ring's -- see take(out, farRing)
    std::mutex inMx_, outMx_;
    std::condition_variable inCv_;
    bool stop_ = false;
    size_t busy_ = 0;
    size_t busyFar_ = 0;   // the part of busy_ that is far-ring work
    bool nearFirst_ = false;   // see setNearFirst

    // -----------------------------------------------------------------------
    // One chunk through the brick path, as the VoxMesh the rest of the engine
    // already knows how to build a BLAS from.
    //
    // THE BRICKS ARE DROPPED AGAIN ON PURPOSE. Keeping them is what makes an
    // edit cost 0.24 ms instead of 16, and it is worth having -- but not HERE.
    // These stores belong to mesh workers, and a dig happens on the main
    // thread against a chunk that may be resident in any of them or in none.
    // Holding them would grow a second copy of the ring per worker (22 bricks
    // a chunk, 625 chunks, four threads) to serve a lookup that cannot safely
    // reach it. The edit-side store is its own job; see src/voxel/store.h.
    //
    // The stack LRU is NOT dropped, and that is the part worth keeping: it is
    // the 14 ms of noise, and the next chunk this worker takes is usually
    // adjacent.
    VoxMesh meshChunkFromBricks(vox::BrickStore &store, int cx, int cz, bool *hasWater,
                                std::vector<vox::GrassPatchMesh> *grass = nullptr) {
        const auto t0 = std::chrono::steady_clock::now();
        store.buildChunk(cx, cz);
        *hasWater = store.chunkHasWater(cx, cz);
        const auto t1 = std::chrono::steady_clock::now();
        // the grass near the eye cut out to move -- read ONCE, so this chunk's
        // ground and its patches come from the same cut (voxel/grasscut.h)
        const vox::GrassCut gc = vox::grassCutNow();
        VoxMesh m = (gc.on && grass) ? vox::expandChunkCut(store, cx, cz, gc, grass) : vox::expandChunk(store, cx, cz);
        store.evictChunk(cx, cz);
        const auto t2 = std::chrono::steady_clock::now();
        addMs(stageMs[0], std::chrono::duration<double, std::milli>(t1 - t0).count());
        addMs(stageMs[1], std::chrono::duration<double, std::milli>(t2 - t1).count());
        for (int i = 0; i < 4; ++i) addMs(brickMs[i], store.prof[i]), store.prof[i] = 0.0;
        return m;
    }

    void run();

    // -----------------------------------------------------------------------
    // What stands on this chunk.
    //
    // Every decision is hashed on the WORLD column, never on a chunk-local one,
    // so a tree is in the same place regardless of which chunk is meshing it
    // and regardless of what the camera has visited. That is the property that
    // makes eviction safe: a chunk rebuilt an hour later is identical.
    //
    // Spacing is only enforced WITHIN a chunk. A proper Poisson process would
    // need to see across the boundary, which would mean either a shared grid or
    // meshing the neighbours first -- and the visible cost of not doing it is
    // that two trees occasionally stand closer than they should across a seam.
    // That is a far better trade than serialising the chunk builds.
    // -----------------------------------------------------------------------
    // PUBLIC, for the scatter harness. It is a pure function of the chunk
    // coordinates and the knobs above -- no threads, no GPU, no state of its
    // own -- which is exactly what lets a density be swept in a g++ loop
    // instead of by launching the engine a dozen times.
  public:
    // -----------------------------------------------------------------------
    // WHAT THE FAR RING PLANTS: what can be seen from four hundred metres.
    //
    // Trees, the big and mid boulders, the cacti and the chaparral -- each is
    // metres across, several pixels even at the outer edge. Flowers,
    // mushrooms, cones, hives, fruit, small stones and the desert scrub are a
    // few decimetres and would cost an instance each to draw less than a pixel.
    // The scatter itself runs unchanged, so a far tree stands exactly where the
    // same tree stands when its chunk comes into the full-detail disc.
    // -----------------------------------------------------------------------
    void keepFarDecor(ChunkBuild *b) const;

    void scatter(ChunkBuild *b);

    // -- LILY PAD COLONIES ON THE SHALLOWS, TO THE EDGE OF THE RING ----------
    //
    // (user 2026-09-27: "can you make the lillypads procedurally generate as
    //  far as the 400m ring".)
    //
    // LakeLife's pads are a pool of 78 live ones handed out nearest-first, so
    // however far their reach they gather round the player and the far lakes
    // have none. These are the WATER'S OWN: placed by the chunk, from the
    // chunk's hash, so they stream in and out with the ground -- to the edge
    // of the near ring (384 m at the default view) and a quarter of them on
    // past it with the far ring's decor.
    //
    // WHERE LILIES GROW: shallow water, 0.2 to 2 m deep, within 35 m of the
    // shore, in COLONIES -- a 25 m noise field decides which bays have them,
    // so a lake is lily-choked in its coves and open in the middle. A 1.6 m
    // lattice with jitter, most cells filled inside a colony. Each pad sits ON
    // the surface: the lake line is its ground and one voxel up undoes kind
    // 9's sink, so its underside is the water.
    void scatterPads(ChunkBuild *b);

  private:
    // -----------------------------------------------------------------------
    // Flowers grow in COLONIES, ONE SPECIES TO A COLONY. Roses stand with
    // roses, lavender with lavender.
    //
    // A uniform random scatter cannot express either half of that. Raise its
    // density and you get an even wash over the whole wood, which reads as
    // wallpaper; pick the model per site and you get every species shuffled
    // through every patch, which reads as a seed packet rather than a plant
    // that spread from one root.
    //
    // So a colony is an OBJECT here, not a threshold on a noise field. Sites
    // sit on a jittered eighteen-metre grid, two thirds of them are used, and
    // each one carries its own radius AND its own species. A point takes both
    // from whichever site covers it most strongly, so the species cannot
    // change inside a patch -- that is the property the old fbm-threshold
    // field could not offer at any frequency, because the field said where the
    // flowers were and nothing at all about what they were.
    //
    // Two colonies of different species can still meet, and that is fine: the
    // handover happens where both are at the outer edge of their falloff and
    // there is almost nothing growing on either side of the line.
    //
    // Inside a patch the placement is still jittered on the scatter grid
    // rather than clumped further, because a real colony is spread over its
    // ground, not piled at a point. The site says WHERE and WHAT, the grid
    // still says how far apart.
    // -----------------------------------------------------------------------
    struct Colony {
        // 0..1 how strongly this ground is inside a patch. ALWAYS 1 while
        // colonyCoverage is 1, which is what makes the scatter a meadow rather
        // than a set of beds -- see the v1 note over colonyCoverage.
        float w = 0.0f;
        int species = 0;   // the one flower model the whole patch is made of
    };

    // Eighteen metres between sites, and the site sits in the middle half of
    // its cell. Both numbers are about SEPARATION: two neighbouring colonies
    // that overlap heavily are two species mixed again, just in bigger lumps.

    Colony colonyAt(float x, float z, int speciesCount, FbmMemo &wobMemo) const;

    // -----------------------------------------------------------------------
    // Is the ground under a footprint flat enough to hide a base sunk this far?
    //
    // Sampled on a grid rather than at the corners: a boulder can span a gully
    // whose lowest point is nowhere near a corner, and a corners-only test
    // would put it straight over the top of one. Five by five over the
    // footprint is twenty-five height evaluations, and it runs only for the
    // handful of sites per chunk that have already passed the density gate.
    //
    // The tolerance is `sink - 1`. A rock hung on a column of height h has its
    // base at h + 1 - sink; ground at h - d meets that base exactly when
    // d == sink - 1, and anything deeper is a gap.
    // -----------------------------------------------------------------------
    bool groundHolds(int ci, int cj, int h, int bx, int bz, int sink, TerrainMemo &memo) const {
        return groundDrop(ci, cj, h, bx, bz, memo) <= maxi(0, sink - 1);
    }

    // -----------------------------------------------------------------------
    // HOW FAR THE GROUND FALLS AWAY UNDER A FOOTPRINT, in voxels, measured from
    // the column the model is hung on. Negative is never returned: ground that
    // only RISES cannot leave a gap.
    //
    // This is the measurement everything about sitting flush is built on, and
    // it replaces asking about a SLOPE. A slope is a gradient at a point and
    // says nothing useful about a thing four metres across: a rock can sit on a
    // column whose immediate neighbours are level and still have the ground
    // two metres down by the time it reaches its own edge. What matters is the
    // LOWEST ground anywhere under the base, because that is the one place
    // daylight gets in.
    //
    // The sample grid follows the footprint rather than being fixed at 5x5. A
    // mushroom eight voxels across does not need twenty-five height
    // evaluations -- it needs four -- and a doubled boulder seventy across
    // wants more than five to a side or it steps straight over a gully. One
    // sample per four voxels, clamped to [2, 6] a side, which is 4 evaluations
    // for the smallest and 36 for the largest.
    // -----------------------------------------------------------------------
    // -----------------------------------------------------------------------
    // EVERY PINE THAT COULD REACH THIS CHUNK, as trunk circles on the ground.
    //
    // Rocks used to ignore trees entirely, and there was a comment saying so on
    // purpose: a boulder half under a canopy is what a real wood looks like.
    // That was true when a rock was three to five metres. It stopped being true
    // when the big stones were revoxelised to twelve and twenty-two, because a
    // stone that size does not sit under a canopy -- it contains the tree.
    //
    // THE TREE WINS, and the rock is the one that moves. There are two hundred
    // times more trees than boulders, a missing rock is invisible, and a tree
    // with a rock through it is not. It is also the only order that works
    // across a chunk boundary: the trees are already placed by the time the
    // rocks are scattered, so the rock can defer to them, while a tree cannot
    // defer to a rock that does not exist yet.
    //
    // THE NEIGHBOURS HAVE TO BE WALKED ON THEIR OWN LATTICE, which is the part
    // that is easy to get wrong. treeStride is 2.4 m and a chunk is 25.6, so
    // 25.6 / 2.4 is not a whole number and the tree grids of two chunks DO NOT
    // LINE UP -- each starts at its own origin. A neighbour's trees therefore
    // cannot be re-derived from this chunk's lattice at all; the only way to
    // know them is to run the neighbour's. Hence the 3x3 sweep. One ring is
    // enough because the widest rock reaches about ten metres and a chunk is
    // twenty-five, so nothing beyond the immediate neighbours can be touched.
    //
    // The intra-chunk spacing rejection is deliberately NOT applied. It depends
    // on the order the placing chunk happened to walk its own cells, which is
    // not reproducible from here -- and skipping it can only ADD trees to this
    // list, never remove one. An over-estimate costs a rock that a rejected
    // tree would have left room for; an under-estimate would put a rock through
    // a trunk, which is the thing being fixed.
    // -----------------------------------------------------------------------
    void collectTrees(ChunkBuild *b, std::vector<Disc> *out, TerrainMemo &memo) const;

    // -----------------------------------------------------------------------
    // EVERY ROCK THAT COULD REACH THIS CHUNK, as circles on the ground.
    //
    // Walked over the chunk's own rock lattice PLUS a margin, because a stone
    // is placed by whichever chunk owns its centre column but is several metres
    // wide and reaches into its neighbours. Without the margin a mushroom could
    // still be swallowed within a rock-radius of every chunk edge, which is the
    // most visible place to get it wrong -- a seam of them.
    //
    // HASH-ONLY, exactly like the same-kind spacing test below it: this asks
    // where a rock WOULD go and how big it is, not whether the terrain under it
    // would have accepted it. Re-running the height, material and flatness
    // tests per cell would cost more than the whole scatter, and being wrong in
    // this direction only ever drops a mushroom that a rejected rock would have
    // left room for.
    //
    // The margin cells are keyed off THIS chunk's lattice arithmetic, which is
    // the same expression the OWNING chunk uses but reached from a different
    // origin -- so the two only agree if the float arithmetic agrees exactly.
    // It does, and that was worth checking rather than assuming: comparing
    // chunk N's view of its margin against chunk N+1's view of the same cells,
    // over an 80 x 80 spread of chunks, 26 244 boundary cells and NOT ONE
    // disagreement. The chunk pitch is a whole number of strides (25.6 / 1.6 =
    // 16) and both sides land on the same representable multiple, so the keys
    // are identical rather than merely close.
    // -----------------------------------------------------------------------
    // -- ONE STONE PER CELL, AND WHAT IS AT A CELL IS A PURE FUNCTION OF
    //    WHERE THE CELL IS ------------------------------------------------
    //
    // Everything the scatter decides about a site comes out of the position
    // hash and nothing else. That is what lets the variety rule below look at
    // a NEIGHBOUR without having placed it: the neighbour is re-derived, not
    // remembered, so the answer is the same from every chunk that can see the
    // pair. See the boundary-agreement note over collectRocks -- this inherits
    // it, and it is the reason this takes a world position rather than a cell
    // index: the two callers count cells from different origins.
    struct RockAt {
        bool any = false;
        float x = 0.0f, z = 0.0f;
        int model = 0;      // what this cell rolls, BEFORE any variety shift
        uint32_t prio = 0;  // the position hash -- the tie-break
    };

    // ...AND THE OAK'S OWN WEIGHT, WHICH IS NOT OPTIONAL HERE.
    //
    // scatterSmall thins the stone across the oak and the desert rims --
    // `w *= 1 - 0.5 * max(oakMix, desertMix)` -- and collectRocks has always
    // used the plain density. That was HARMLESS while the two only had to
    // agree about the model at ONE cell: reserving a disc at a site with no
    // rock in it is merely conservative.
    //
    // THE VARIETY RULE MADE IT LOAD-BEARING. Each site now asks its NEIGHBOURS
    // what they roll, so a neighbour that one caller believes in and the other
    // does not is a neighbour that shifts one caller's model and not the
    // other's -- and then the disc reserved is a different stone's box from
    // the stone placed. Measured as `--clip-test --oak` failing with 47
    // creature-frames inside a rock, in the oak and nowhere else, which is
    // this term exactly.
    // How much of the ordinary stone density survives here: none on the ice,
    // thinning across the seam. One function so the placer and its mirror in
    // rockAtBase ask the identical question.
    float arcticRockKeep(float bx, float bz) const {
        if (terrain_.woodBit(bx, bz) & kWoodArctic) return 0.0f;
        // ...AND NO SIERRA GRANITE ON THE ISLAND (2026-10-01): Sanibel is sand and
        // shell on a barrier island -- there is no bedrock to break into boulders
        if (terrain_.hasTropicsMap() && terrain_.tropicsAt(bx, bz)) return 0.0f;
        return 1.0f - terrain_.arcticMix(bx, bz);
    }
    RockAt rockAtBase(float bx, float bz, int ordinary) const {
        RockAt r;
        if (ordinary <= 0) return r;
        const uint32_t c = hashU32(uint32_t(int(bx * 16.0f)) ^ kRockSalt,
                                   uint32_t(int(bz * 16.0f)));
        const float w = (1.0f - 0.5f * clampf(maxf(rockOakThin(bx, bz), terrain_.desertMix(bx, bz)),
                                              0.0f, 1.0f)) *
                        arcticRockKeep(bx, bz);
        if (hashUnit(seed + 41u, c) >= rockDensity * w) return r;
        r.x = bx + (hashUnit(seed + 42u, c) - 0.5f) * kRockStride;
        r.z = bz + (hashUnit(seed + 43u, c) - 0.5f) * kRockStride;
        r.model = int(hashUnit(seed + 44u, c) * float(ordinary)) % ordinary;
        r.prio = c;
        r.any = true;
        return r;
    }

    // -----------------------------------------------------------------------
    // WHICH STONE THIS SITE GETS, ONCE ITS NEIGHBOURS HAVE HAD THEIR SAY.
    //
    // (user 2026-09-21: "prevent spawning THE SAME type of rock next to each
    //  other".)
    //
    // IT RE-ROLLS THE MODEL, IT DOES NOT DROP THE ROCK. Refusing the site
    // would thin the scatter to fix a repetition, which is the wrong trade:
    // the stone is wanted, it is the SHAPE that must differ. The site keeps
    // its place and walks forward through the ordinary set until it finds a
    // model no nearby twin has already claimed.
    //
    // ONE FUNCTION, TWO CALLERS, AND THAT IS NOT TIDINESS. collectRocks
    // reserves the disc that keeps other decor off the stone and scatterSmall
    // places the stone; the note over the roll in collectRocks records what it
    // cost the last time those two drew different models -- the reserved box
    // was the wrong size. A shift applied in one of them only would be that
    // bug again, so there is one place to apply it.
    //
    // AGAINST THE NEIGHBOUR'S BASE ROLL, not its final one. The final roll is
    // what this function computes, so asking for it would be circular; the
    // base is what the neighbour would have been and is enough to break up a
    // pair. A rare triple can still land two alike, which is a repeat further
    // apart rather than a repeat touching.
    //
    // STRICT AND ANTISYMMETRIC, so of any crowded pair exactly one has to
    // move, and both sides of a chunk seam agree on which.
    // -----------------------------------------------------------------------
    int rockVariety(float bx, float bz, float x, float z, uint32_t c, int base,
                    int ordinary) const;

    void collectRocks(ChunkBuild *b, std::vector<Disc> *out) const;

    // -----------------------------------------------------------------------
    // HOW FAR THE GROUND FALLS UNDER A MODEL'S BASE.
    //
    // WHERE THE BASE IS, NOT WHERE THE BOX IS, and that distinction is the
    // whole bug this carries the fix for. A model is stood on the terrain
    // height at its placement column, which is the middle of its BOUNDING BOX
    // -- and for a birch the bounding box is centred on the CROWN. Birch 7 and
    // birch 10 have their trunks 5.19 m and 5.40 m from the middle of their own
    // box, so the ground was being measured five metres from the tree and the
    // trunk was left standing over whatever the ground did where it actually
    // is. Measured: 6 trees in 958 hanging in the air, up to 1.10 m of daylight
    // under them, and every one of them a birch 7 or a birch 10.
    //
    // `oi`/`oj` is that offset, in world voxels, already turned by the
    // placement's quarter turn.
    //
    // EVERY COLUMN, not a sample of them. A base footprint is a trunk -- a
    // couple of dozen columns -- and a five-by-five sample of it can step over
    // the one that is low. Sampling coarsely to save work on something this
    // small was buying nothing and could only ever be wrong.
    // -----------------------------------------------------------------------
    int groundDrop(int ci, int cj, int h, int bx, int bz, TerrainMemo &memo, int oi = 0,
                   int oj = 0) const {
        if (bx <= 0 || bz <= 0) return 0;
        const int cx = ci + oi, cz = cj + oj;
        const int hx = bx / 2, hz = bz / 2;
        // A cap, for a footprint big enough that walking it column by column
        // would cost something -- a boulder, not a trunk. 64 a side is 4,096
        // lookups, and the stride only ever coarsens something already large.
        const int stepX = maxi(1, bx / 64), stepZ = maxi(1, bz / 64);
        int lowest = h;
        for (int dz = 0; dz <= bz; dz += stepZ)
            for (int dx = 0; dx <= bx; dx += stepX) {
                const int g = terrain_.heightVox(cx - hx + dx, cz - hz + dz, memo);
                if (g < lowest) lowest = g;
            }
        return maxi(0, h - lowest);
    }

    // The offset from a model's box centre to its BASE centre, in world voxels,
    // turned by the placement's quarter turn. Footprint::cx/cz is that offset
    // in the model's own frame, in metres -- see ModelCollider::baseCX.
    static void baseOffsetVox(const Footprint &f, int yaw, int *oi, int *oj) {
        const int dx = int(lroundf(((yaw & kYawMirror) ? -f.cx : f.cx) / VOXEL_M));
        const int dz = int(lroundf(f.cz / VOXEL_M));
        switch (yaw & 3) {
            case 1: *oi = dz;  *oj = -dx; break;
            case 2: *oi = -dx; *oj = -dz; break;
            case 3: *oi = -dz; *oj = dx;  break;
            default: *oi = dx; *oj = dz;  break;
        }
    }

    // A TREE'S TURN: the quarter turn it always had, plus -- on half of them,
    // on its own hash so no tree's quarter turn changed -- the mirror
    // (kYawMirror, player/collide.h). Eight orientations of each model instead
    // of four. ONE function because three places derive it and they must
    // agree: the lidar pass, the invented pass and trunkFootprints.
    int treeYaw(uint32_t cell) const {
        return (int(hashUnit(seed + 16u, cell) * 4.0f) & 3) |
               ((hashU32(seed + 0x313Bu, cell) & 1u) ? int(kYawMirror) : 0);
    }

    // A perch in a tree model's own voxels, as the offset from the model centre
    // in world voxels -- the tree's mirror first (the voxel x lands at
    // sx - 1 - x), then its quarter turn, the same four cases as kRot.
    static void perchOffset(const Perch &q, const Footprint &pf, int yaw, int *rx, int *rz) {
        const int px = (yaw & kYawMirror) ? pf.sx - 1 - int(q.x) : int(q.x);
        const int dx = px - pf.sx / 2;
        const int dz = int(q.z) - pf.sz / 2;
        switch (yaw & 3) {
            case 1: *rx = dz;  *rz = -dx; break;
            case 2: *rx = -dx; *rz = -dz; break;
            case 3: *rx = -dz; *rz = dx;  break;
            default: *rx = dx; *rz = dz;  break;
        }
    }

    // -----------------------------------------------------------------------
    // CONES ON A TREE THAT WAS JUST PLACED.
    //
    // Every candidate comes from collectPerches, so it is a voxel with wood
    // directly beneath it and a cone put there is sitting on the branch rather
    // than hanging in the air near one. Nothing here can float, and nothing
    // here needs a tolerance to say so.
    //
    // THE TREE'S QUARTER TURN HAS TO BE APPLIED BY HAND, and this is the part
    // that is easy to get wrong. The perch is in the pine model's own voxel
    // frame; the tree it belongs to has been rotated about the model centre by
    // makeInstance. So the offset from the centre is rotated the same way here
    // -- the same four cases as kRot, in integers -- and if the two ever
    // disagree the cones drift off into the neighbouring tree's canopy.
    // treeExtraSink is whatever the trunk was sunk BEYOND its own decorSink to
    // meet the ground. A cone rides the tree, so it has to come down by the
    // same amount or the whole scatter of them floats where the tree used to
    // be. It is passed through as the cone's OWN extraSink, which makeInstance
    // already subtracts for every kind -- so the two stay locked together
    // without a second rule about pinecones anywhere.
    void hangPinecones(ChunkBuild *b, int pineIndex, int ci, int cj, int h, int yaw,
                       uint32_t cell, int treeExtraSink);

    // -----------------------------------------------------------------------
    // A BEEHIVE IN ONE BIRCH IN A HUNDRED.
    //
    // The same geometry as a pinecone and for the same reason: both hang in a
    // crown, both are placed from a perch collectPerches already found, and
    // both must ride the tree's quarter turn and its extra sink or they drift
    // out of it. So this is hangPinecones with three differences, and they are
    // all "a hive is not a cone":
    //
    //   * ONE, not fourteen. A hive is a landmark; the rate is per TREE rather
    //     than a count per tree.
    //   * ITS OWN HASH STREAM. Sharing the cone's would tie "does this tree get
    //     a hive" to "where does its first cone go", so the two would move
    //     together whenever either was retuned.
    //   * THE HIGHEST PERCH OF A FEW, not a uniform draw. A hive low in the
    //     trunk reads as a growth on the bark; hung out at height it reads as a
    //     hive. Four candidates and the highest wins -- cheap, and enough to
    //     push it into the crown without needing the browser engine's full
    //     clear-box test.
    //
    // The pine wood plants none of these: hiveFoot is empty there, so the first
    // line returns and there is no biome test to keep in step.
    // -----------------------------------------------------------------------
    void hangHive(ChunkBuild *b, int treeIndex, int ci, int cj, int h, int yaw, uint32_t cell,
                  int treeExtraSink);

    // -----------------------------------------------------------------------
    // AN ORCHARD IN THE OAK WOOD -- apples and oranges, the browser engine's
    // rules brought across whole.
    //
    // (user 2026-09-17: "I want you to add apples and oranges to some of the
    //  trees in the oak forest. import the v1 mechanics of this.")
    //
    // It is hangPinecones' geometry again -- a perch, the tree's quarter turn
    // applied by hand, the tree's extra sink ridden down -- and four rules that
    // are all "a crop is not a scatter". Every one of them is the browser
    // engine's, and every one was argued there before it was written:
    //
    //   * ONE SPECIES PER TREE. An apple tree is an apple tree. Drawn on its
    //     own salt, 50/50, so it cannot correlate with the bearing roll: share
    //     that stream and every fruiting oak is the same fruit.
    //   * THE BUSH TIER BEARS NOTHING. A berry bush already carries fruit, and
    //     hanging a 40 cm apple in a 2 m shrub reads as litter. Asked as a
    //     HEIGHT rather than as an index, so adding a model to the oak set
    //     cannot quietly make a shrub bear -- see kFruitMinTreeVox.
    //   * THE COUNT COMES OFF THE CROWN'S OWN FOOTPRINT, not a constant. A
    //     young oak carries six and a giant eighteen, which is the difference
    //     between a wood with fruit in it and a wood with fruit on it.
    //   * ONE FRUIT PER COLUMN. Two apples in one column is one apple inside
    //     another; the angular draw makes it rare and does not make it
    //     impossible, so it is still refused.
    //
    // THE ELIGIBILITY TEST COMES BEFORE THE DRAW, for the reason written out
    // over hangHive: rolled first, the rate is 15% of all oaks and then every
    // tree with nowhere to hang anything silently drops out afterwards, so the
    // number stops meaning what it says.
    // -----------------------------------------------------------------------
    void hangFruit(ChunkBuild *b, int treeIndex, int ci, int cj, int h, int yaw, uint32_t cell,
                   int treeExtraSink);

    // `avoid`, when given, is ground already taken by something of another
    // kind -- in practice the boulders. Nothing in this pass may stand inside
    // one. See collectRocks.
    static constexpr float kAppleGroundStride = 3.0f, kAppleGroundDensity = 0.015f;

    void scatterSmall(ChunkBuild *b, int kind, const std::vector<Footprint> &foot, float density,
                      float stride, bool grassOnly, const std::vector<Disc> *avoid = nullptr);
};

}  // namespace v2
