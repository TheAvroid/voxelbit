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
#include "world/world.h"

namespace v2 {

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
    }
    if (changed && rebuildTop) rebuildTlas();

    if (recorded_) {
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
    (void)i0, (void)j0, (void)step, (void)ri0, (void)rj0, (void)ri1, (void)rj1;
    for (int k = 0; k < n * n; ++k) out[k] = INT16_MIN;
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
    (void)hard;
    return 0;   // the sway kits and the ring it shed went with the terrain
}

void World::finishPrime(Vec3 camPos) {
    (void)camPos;
    // nothing streams in: what waits to be compacted is done before the first frame
    drainCompactions(true);
    rebuildTlas();
}

}  // namespace v2
