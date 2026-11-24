// ---------------------------------------------------------------------------
// world_stream.cpp -- World's frame: the device's upkeep, the compactions, the
// top-level structure -- and THE SEAM where the ground used to be.
//
// THE TERRAIN WAS RIPPED OUT (user 2026-10-09: "rip out the terrain completely
// but keep everything else ... we're going to store the voxels differently. or
// set it up for streaming", then "rip it all" -- the chunk ring, the mesher, the
// far ring and the horizon went too). What is left of the world's terrain side
// is the set of questions the rest of the engine still asks it -- the colliders
// near a point, a patch of column tops, the decor near a point -- and each one
// answers "nothing here". A new voxel store answers them for real.
//
// The BODIES only. World is declared in world/world.h.
// ---------------------------------------------------------------------------
#include <future>
#include "world/world.h"

namespace v2 {

int World::ringSignalMode() {
    static const int kMode = std::getenv("V2_RING_SIGNAL") ? std::atoi(std::getenv("V2_RING_SIGNAL"))
                             : std::getenv("V2_CORE_OLD") ? 0 : 2;
    return kMode;
}

// THE STAGING RING'S EPOCH TOLD TO THE FENCE, at the top of a frame (frameMark): everything recorded under this epoch --
// the last frame's copies out of the ring -- was submitted with that frame, so a signal queued now, with nothing of
// this frame recorded yet, comes after all of it. No submission of its own. See update's note at the ring
void World::ringSignalAtFrame() {
    if (ringSignalMode() != 2 || !ctx_ || !fence_) return;
    if (upRing_.live.empty() || upRing_.live.back().epoch < epoch_) return;
    ctx_->signal(fence_.get(), epoch_);
    ++epoch_;
}

bool World::update(Vec3 camPos, int buildBudget, bool rebuildTop, int farBudget) {
    (void)camPos;
    buildTrisFrame_ = 0;   // see kBuildTrisFrame
    if (fence_) {
        const uint64_t v = fence_->getCurrentValue();
        if (v > deviceDone_) deviceDone_ = v;
    }
    if (asHeap_) asHeap_->reclaim(deviceDone_);
    // THE LOOSE RING'S SLOTS, made one a frame (see LooseRing)
    if (looseRing_.slots.empty()) looseRing_.slots.resize(kLooseRing);
    for (LooseRing::Slot &rs : looseRing_.slots)
        if (!rs.verts || !rs.idx || !rs.scratch) {
            rs.fit(device_, 1, 1);
            rs.fitScratch(device_, 1);
            break;
        }
    upRing_.retire(deviceDone_);
    scratchRing_.retire(deviceDone_);

    bool changed = false;
    releaseBuildInputs();
    ++frameNo_;
    drainFlyerReleases();
    // A BUFFER NOBODY HAS ASKED FOR IN kPoolIdle FRAMES GOES BACK
    if (frameNo_ > kPoolIdle) {
        const uint64_t cutoff = frameNo_ - kPoolIdle;
        vertPool_.trim(cutoff);
        idxPool_.trim(cutoff);
        scratchPool_.trim(cutoff);
        rawPool_.trim(cutoff);
        rawPool_.trimToBytes(kRawPoolCap, deviceDone_);
    }
    inFrameStream_ = buildBudget == 2 && farBudget <= kFarBudget;
    // THE COMPACTIONS THAT HAVE LANDED replace their structures, and the top
    // level is rebuilt over them -- see drainCompactions
    {
        FALCOR_PROFILE(ctx_, "compact");
        if (drainCompactions(false, kDrainPerFrame)) changed = true;
    }
    if (inFrameStream_) {
        FALCOR_PROFILE(ctx_, "defrag");
        defragAs(changed && rebuildTop);
    } else if (asHeap_ && frameNo_ % 120 == 0) {
        // THE EMPTY STRUCTURE SLABS GO BACK WHATEVER STREAMS (user 2026-11-22, making room for the 2x tree distance --
        // the /vram ledger: 2880 MB of v2::blasSlab for 1613 MB live, 19 WHOLE transient slabs, 1216 MB, held all game).
        // defragAs hands them back, but it only runs while the old terrain streams (inFrameStream_), and that terrain
        // went -- so the load's and the snow's uncompacted builds left their emptied slabs behind for good. Every 120
        // frames now, as defragAs did: whole slabs over 512 MB of free room go back (V2_SLAB_KEEP_MB). V2_SLAB_KEEP_MB=0:
        // nothing handed back, as before
        static const double kKeepMb = std::getenv("V2_SLAB_KEEP_MB") ? std::atof(std::getenv("V2_SLAB_KEEP_MB")) : 512.0;
        if (kKeepMb > 0.0) {
            const uint64_t back = asHeap_->releaseEmpty(uint64_t(kKeepMb * 1048576.0));
            if (back) {
                asHeap_->cost.handedBack += size_t(back / AsSlabHeap::kSlab);
                asHeap_->cost.handedBackBytes += back;
                std::printf("blas: %.0f MB of empty structure slabs handed back (%.0f MB kept free)\n", double(back) / 1048576.0, kKeepMb);
            }
        }
    }
    if (changed && rebuildTop) rebuildTlas();

    // ...OR THE STAGING RING HOLDS COPIES OF THIS EPOCH (the streaming core, 2026-11-15: "tlasprof ... sent 21.0 MB in 450
    // (21.0 MB past the ring)" -- every one of them). A ring range is let go when the fence has passed the epoch it was
    // taken in, and the fence was only told of an epoch HERE, on a frame a structure build had been recorded. The top
    // level's own uploads -- the moving bands every rebuild, the trees' sway, the near copies -- record no build: standing
    // still nothing ever let their ranges go, the ring filled once and stayed full, and from then on every upload went
    // through updateBuffer -- Falcor's upload heap, a fresh buffer for anything past its page size -- for the rest of the
    // game: the 12-50 ms "upload" spikes of a flight. Now the fence is told of the ring's epoch every frame -- AT THE
    // FRAME'S START (ringSignalAtFrame, from frameMark), not here: signalling here needs this frame's open list sent
    // first, a second submission in the middle of every frame, and with it the whole frame ran ~5 ms longer (26.9 ->
    // 32.2 ms on the same flight, every GPU pass the same length -- the wait before the frame grew instead).
    // V2_RING_SIGNAL: 0 never (as before 11-15), 1 here with a submit, 2 at the frame's start (the default)
    const bool ringOwes = ringSignalMode() == 1 && !upRing_.live.empty() && upRing_.live.back().epoch >= epoch_;
    if (recorded_ || ringOwes) {
        ctx_->submit(false);
        ctx_->signal(fence_.get(), epoch_);
        ++epoch_;
        recorded_ = false;
        ++submitsSinceFrame_;
        endDeviceFrameIfDue();
    }
    return changed;
}

// -- THE SEAM: what the rest of the engine asks of the ground ---------------
// No ground: every column is far below anything that stands, falls or flies.
void World::groundPatch(int16_t *out, int n, int i0, int j0, int step, int ri0, int rj0, int ri1, int rj1) const {
    // THE PHYSICS' GROUND, from the same answer the walk gets (VoxelTerrain::
    // groundTopVox -- the streamed ground) less the boulders' tops, which the
    // bodies' windows hold as the stone itself (bodyGroundTopVox); none set,
    // nothing to land on. The
    // dirty-box subset is v1.6's: only the rows and columns over [ri0..ri1] x
    // [rj0..rj1] are rewritten, the rest of `out` is the caller's.
    auto lo = [&](int r, int base) {
        if (r == INT_MIN) return 0;
        const long long v = (long long)(r) - base - step + 1;
        const long long q = v >= 0 ? v / step : -((-v + step - 1) / step);
        return int(q < 0 ? 0 : (q > n - 1 ? n : q));
    };
    auto hi = [&](int r, int base) {
        if (r == INT_MAX) return n - 1;
        const long long v = (long long)(r) - base;
        const long long q = v >= 0 ? v / step : -((-v + step - 1) / step);
        return int(q < 0 ? -1 : (q > n - 1 ? n - 1 : q));
    };
    const int ci0 = lo(ri0, i0), ci1 = hi(ri1, i0);
    const int cj0 = lo(rj0, j0), cj1 = hi(rj1, j0);
    // ROWS ON EVERY CORE (2026-10-14 optimisation pass: a rebuild was 4-5 ms on the frame, every few metres walked -- the
    // "physics" hitch): each sample is its own column's answer (the streamed ground's nearColumn and the boulders'
    // snapshot, both any-thread), so bands of rows run at once and write their own rows -- the same heights, sooner
    auto rows = [&](int ja, int jb) {
        for (int j = ja; j <= jb; ++j)
        for (int i = ci0; i <= ci1; ++i) {
            int h = terrain.bodyGroundTopVox ? terrain.bodyGroundTopVox(i0 + i * step, j0 + j * step)   // (a body's)
                    : terrain.groundTopVox   ? terrain.groundTopVox(i0 + i * step, j0 + j * step)
                                             : INT16_MIN;
            // ...STEPPED DOWN OUT OF A BOULDER'S WAY (user 2026-10-13: "clean up the physics on the rocks"): a sample
            // is a height over `step` columns either side, so one on the hillside beside a boulder sloped the field up
            // INTO the stone -- a rock's cut-off top caught on it, tilted and slept there. Within a step of a boulder
            // the field drops to its ground line, and the windows' own 10 cm floors are the ground there
            // (buildSolidWindow, and buildWindow's ring for a chip).
            if (terrain.boulderBaseNear) {
                const int b = terrain.boulderBaseNear(i0 + i * step, j0 + j * step, step);
                if (b != INT_MAX && b - 1 < h) h = b - 1;   // (a surface height; h is the top voxel's index -- topVox's)
            }
            out[size_t(i) + size_t(j) * size_t(n)] = int16_t(std::clamp(h, int(INT16_MIN), int(INT16_MAX)));
        }
    };
    const int nRows = cj1 - cj0 + 1, nCols = ci1 - ci0 + 1;
    if (nRows <= 0 || nCols <= 0) return;
    const int tasks = (nRows * nCols >= 4000) ? std::min(8, std::max(1, nRows / 8)) : 1;
    if (tasks == 1) {
        rows(cj0, cj1);
        return;
    }
    std::vector<std::future<void>> fs;
    const int per = (nRows + tasks - 1) / tasks;
    for (int t = 1; t < tasks; ++t) {
        const int ja = cj0 + t * per, jb = std::min(cj1, ja + per - 1);
        if (ja <= jb) fs.push_back(std::async(std::launch::async, rows, ja, jb));
    }
    rows(cj0, std::min(cj1, cj0 + per - 1));
    for (auto &f : fs) f.get();
}

int World::dropScatterUndermined(Physics &ph, const Vec3 &at, float radiusM, double nowMs) {
    (void)ph, (void)at, (void)radiusM, (void)nowMs;
    return 0;   // no scatter stands on anything
}

void World::collidersNear(Vec3 p, float reach, std::vector<Solid> *out, bool withToolOnly) const {
    (void)p, (void)reach, (void)withToolOnly;
    out->clear();   // no trees, no rocks, no placed structures
}

int World::ghostColliders(bool verbose) {
    (void)verbose;
    return 0;
}

void World::decorNear(int kind, Vec3 p, float reach, std::vector<Vec3> *out) const {
    (void)kind, (void)p, (void)reach;
    out->clear();
}

bool World::nearestFruit(int index, const Vec3 &p, float reach, Vec3 *at) const {
    (void)index, (void)p, (void)reach, (void)at;
    return false;
}

void World::reloadWorld() {
    rebuildTlas();   // nothing to regenerate: the bands stay as they are
}

size_t World::shedVram(bool hard) {
    // (the sway kits and the ring it shed went with the terrain.) WHAT IT SHEDS NOW (user 2026-11-22, the 2x tree
    // distance's room): the empty structure slabs, down to 256 MB of free room near the budget, 128 MB over it -- the
    // vram guard's "near budget" line had handed back 0 MB since the terrain went
    // ...AND THE FAR TREES' BUILD SCRATCH, when it is idle and the budget is tight (hard) -- it was let go after any 900
    // quiet frames and made again in play (the 11-23 hitch push; see refitTlas in world_bands.cpp)
    size_t farBack = 0;
    if (hard && tlasFarScratch_ && !farInFlight_ && farFramesSince_ > 900 && !farSoft_ && !farNow_ && !farLazy_) {
        farBack = size_t(tlasFarScratch_->getSize());
        tlasFarScratch_ = nullptr;
    }
    if (!asHeap_) return farBack;
    asHeap_->reclaim(deviceDone_);
    const uint64_t back = asHeap_->releaseEmpty(hard ? (128ull << 20) : (256ull << 20));
    asHeap_->cost.handedBack += size_t(back / AsSlabHeap::kSlab);
    asHeap_->cost.handedBackBytes += back;
    return size_t(back) + farBack;
}

void World::finishPrime(Vec3 camPos) {
    (void)camPos;
    // nothing streams in: what waits to be compacted is done before the first frame
    drainCompactions(true);
    rebuildTlas();
}

}  // namespace v2
