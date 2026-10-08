// ---------------------------------------------------------------------------
// world_accel.cpp -- World's acceleration structures: loose builds, scratch, compaction, chunk batches.
//
// The BODIES only. World is declared in world/world.h, which keeps every
// member, every comment and every default argument -- read that first.
// tools/outline.py moved the long bodies here on 2026-10-04, so an edit to one
// of them recompiles this file instead of the whole engine.
// ---------------------------------------------------------------------------
#include "world/world.h"

namespace v2 {

auto World::openGroup() -> CompactGroup & {
    if (!groups_.empty() && !groups_.back().sealed &&
        groups_.back().items.size() < kGroupSize)
        return groups_.back();
    if (!groups_.empty() && !groups_.back().sealed) groups_.back().sealed = true;

    CompactGroup g;
    if (!freeSizeBufs_.empty()) {
        g.sizeGpu = freeSizeBufs_.back().first;
        g.sizeCpu = freeSizeBufs_.back().second;
        freeSizeBufs_.pop_back();
    } else {
        g.sizeGpu = device_->createBuffer(kGroupSize * sizeof(uint64_t),
                                          ResourceBindFlags::UnorderedAccess,
                                          Falcor::MemoryType::DeviceLocal);
        g.sizeCpu = device_->createBuffer(kGroupSize * sizeof(uint64_t),
                                          ResourceBindFlags::None,
                                          Falcor::MemoryType::ReadBack);
    }
    g.opened = epoch_;
    groups_.push_back(std::move(g));
    return groups_.back();
}

auto World::recordBuild(const VoxMesh &m, CompactGroup *group, bool ownResult,
                       LooseRing::Slot *ring) -> Staged {
    const bool compacted = group != nullptr;
    Staged g;
    g.query = compacted ? uint32_t(group->items.size()) : 0u;

    const auto rb0 = std::chrono::steady_clock::now();
    const size_t vbytes = m.position.size() * sizeof(Vec3);
    const size_t ibytes = m.index.size() * sizeof(uint32_t);
    buildTrisFrame_ += m.triCount();   // the frame's build budget -- see kBuildTrisFrame
    // -- THE BUILD READS ITS INPUTS STRAIGHT OUT OF THE STAGING RING -------
    //
    // (2026-10-02, "the hitching when flying".) Every streamed chunk took a
    // vertex and an index buffer from the pools, copied the staging ring
    // into them, and barriered them -- and a 60 m/s flight measured ~4,500
    // misses in EACH of those pools (and the scratch's), every one a
    // committed-resource create on the main thread, 3.8 s between them,
    // with the pools holding ~2 GB of video memory for inputs that live
    // one frame. A structure build takes its triangles by GPU ADDRESS, and
    // an upload-heap buffer is permanently in a readable state, so the
    // build reads the ring range itself: no buffer, no copy, no barrier.
    // The range retires with the epoch exactly as before. The loose ring
    // (debris) keeps its own path; V2_BUILD_INPUTS_OLD=1 is the old one.
    static const bool inputsOld = std::getenv("V2_BUILD_INPUTS_OLD") != nullptr;
    if (!upRing_.buf && !upRingTried_) {
        upRingTried_ = true;
        upRing_.init(device_, 128ull << 20);
    }
    {
        uint64_t vo = 0, io = 0;
        if (!ring && !inputsOld && vbytes && ibytes && upRing_.alloc(vbytes, epoch_, &vo) &&
            upRing_.alloc(ibytes, epoch_, &io)) {
            copyWide(upRing_.ptr + vo, m.position.data(), vbytes);
            copyWide(upRing_.ptr + io, m.index.data(), ibytes);
            g.verts = g.idx = upRing_.buf;
            g.vertsOff = vo;
            g.idxOff = io;
            g.inputsInRing = true;
        }
    }
    if (g.inputsInRing) {
        // (staged above)
    } else if (ring) {
        ring->fit(device_, vbytes, ibytes);
        g.verts = ring->verts;
        g.idx = ring->idx;
    } else {
        g.verts = vertPool_.acquire(vbytes, deviceDone_);
        g.idx = idxPool_.acquire(ibytes, deviceDone_);
    }
    const auto rb1 = std::chrono::steady_clock::now();
    // THROUGH THE RING when it has room -- see UploadRing.
    if (!upRing_.buf && !upRingTried_) {
        upRingTried_ = true;
        upRing_.init(device_, 128ull << 20);
    }
    uint64_t vo = 0, io = 0;
    if (g.inputsInRing) {
        // read in place -- see above
    } else if (vbytes && ibytes && upRing_.alloc(vbytes, epoch_, &vo) && upRing_.alloc(ibytes, epoch_, &io)) {
        copyWide(upRing_.ptr + vo, m.position.data(), vbytes);
        copyWide(upRing_.ptr + io, m.index.data(), ibytes);
        ctx_->copyBufferRegion(g.verts.get(), 0, upRing_.buf.get(), vo, vbytes);
        ctx_->copyBufferRegion(g.idx.get(), 0, upRing_.buf.get(), io, ibytes);
    } else {
        ctx_->updateBuffer(g.verts.get(), m.position.data(), 0, vbytes);
        ctx_->updateBuffer(g.idx.get(), m.index.data(), 0, ibytes);
    }
    stagedSinceFrame_ += vbytes + ibytes;   // see endDeviceFrameIfDue
    const auto rb2 = std::chrono::steady_clock::now();
    blasAcquireMs_ += std::chrono::duration<double, std::milli>(rb1 - rb0).count();
    blasUpdateMs_ += std::chrono::duration<double, std::milli>(rb2 - rb1).count();
    // AND THE BARRIER BACK. updateBuffer leaves a buffer in CopyDest, and
    // buildAccelerationStructure adds no barriers of its own -- it is
    // handed raw device addresses and cannot know which resources they
    // belong to. Reading a CopyDest resource as a build input is undefined,
    // and on this driver it removes the device. Creating the buffer WITH
    // its data hid this, because that path leaves it in Common; filling a
    // recycled one by hand does not.
    if (!g.inputsInRing) {   // an upload heap is always readable -- and Falcor must not move its state
        ctx_->resourceBarrier(g.verts.get(), Falcor::Resource::State::NonPixelShader);
        ctx_->resourceBarrier(g.idx.get(), Falcor::Resource::State::NonPixelShader);
    }

    RtGeometryDesc geom{};
    geom.type = RtGeometryType::Triangles;
    // OPAQUE is what lets the shader's Proceed() return without ever
    // re-entering traversal: there is no any-hit to run. Foliage is cut
    // out by its voxels, not by an alpha test, so nothing is lost.
    geom.flags = RtGeometryFlags::Opaque;
    geom.content.triangles.transform3x4 = 0;
    geom.content.triangles.vertexFormat = Falcor::ResourceFormat::RGB32Float;
    geom.content.triangles.indexFormat = Falcor::ResourceFormat::R32Uint;
    geom.content.triangles.vertexCount = uint32_t(m.position.size());
    geom.content.triangles.indexCount = uint32_t(m.index.size());
    geom.content.triangles.vertexData = g.verts->getGpuAddress() + g.vertsOff;
    geom.content.triangles.indexData = g.idx->getGpuAddress() + g.idxOff;
    geom.content.triangles.vertexStride = sizeof(Vec3);

    RtAccelerationStructureBuildInputs inputs = {};
    inputs.kind = RtAccelerationStructureKind::BottomLevel;
    // ALLOW COMPACTION ONLY IF SOMETHING IS GOING TO COMPACT IT. The flag
    // is not free -- it makes the driver lay the structure out so its size
    // can be reported and a compacted copy taken -- and a loose piece's
    // compacted copy is thrown away, so it is paid for nothing.
    inputs.flags = compacted ? (RtAccelerationStructureBuildFlags::PreferFastTrace |
                                RtAccelerationStructureBuildFlags::AllowCompaction)
                             : RtAccelerationStructureBuildFlags::PreferFastTrace;
    if (blasMinimize_) inputs.flags = inputs.flags | RtAccelerationStructureBuildFlags::MinimizeMemory;
    inputs.descCount = 1;
    inputs.geometryDescs = &geom;

    const auto rb3 = std::chrono::steady_clock::now();
    const auto pre = RtAccelerationStructure::getPrebuildInfo(device_.get(), inputs);
    g.uncompactedSize = pre.resultDataMaxSize;
    // ...AND ITS SCRATCH FROM A RING TOO, for the same reason -- see DeviceRing.
    if (!ring && !inputsOld && !scratchRing_.buf && !scratchRingTried_) {
        scratchRingTried_ = true;
        scratchRing_.init(device_, kScratchRingBytes, ResourceBindFlags::UnorderedAccess, "v2::scratchRing");
    }
    uint64_t so = 0;
    if (ring) {
        ring->fitScratch(device_, pre.scratchDataSize);
        g.scratch = ring->scratch;
    } else if (!inputsOld && scratchRing_.alloc(pre.scratchDataSize, epoch_, &so)) {
        g.scratch = scratchRing_.buf;
        g.scratchOff = so;
        g.scratchInRing = true;
    } else {
        g.scratch = scratchPool_.acquire(pre.scratchDataSize, deviceDone_);
    }
    const auto rb4 = std::chrono::steady_clock::now();
    // -- THE STRUCTURE'S OWN BUFFER, FROM A POOL OF ITS OWN -----------
    //
    // `ownResult` used to mean a fresh createBuffer every time, and with
    // the scratch ring in place that was the last per-piece allocation
    // left: 87.4 ms of a 223 ms oak drain.
    //
    // A SEPARATE POOL FROM rawPool_, AND THAT IS THE WHOLE POINT. The note
    // over recordLooseBuild says why a loose build may not take a rawPool_
    // buffer: rawPool_ is handed back when a COMPACTION drains, and a loose
    // build keeps its uncompacted structure, so the pool reissued a buffer
    // that a rock was still being drawn out of. This pool is released from
    // exactly one place -- sweepLoose, when the body retires and the device
    // has passed it -- so nothing can take it while it is still on screen.
    //
    // ...AND NOW NOT EVEN THAT: A RANGE OF A SLAB (2026-09-27). The pool
    // only has what earlier bodies gave back, so a big tree's shatter still
    // made a buffer per piece: 880 pieces off the 72 m tulip poplar, 260 ms
    // of createBuffer over the drain, frames of 50-95 ms for a second after
    // it fell. The compacted structures' slabs (AsSlabHeap) are fenced the
    // same way sweepLoose is -- a range comes back when the Blas holding it
    // is destroyed, and is reusable only once the device has passed that --
    // so a piece takes a range there, and the pool is the fallback.
    g.uncompacted = nullptr;
    // -- ...AND THE STREAMED CHUNKS' TOO (2026-10-02) ------------------
    //
    // (user: "can you work on the hitching when flying. its hitching
    // really bad".) A 60 m/s flight measured 26,628 pool misses, 7.1 s of
    // createBuffer on the main thread, and the RAW pool -- this buffer --
    // was half of them: 13,382 misses, 3.9 s, because rawPool_ is capped
    // and trimmed every frame, so what a compaction hands back is thrown
    // away and made again a chunk later. The worst frames carried 10-38 ms
    // of "result". A slab range has exactly the life this buffer has --
    // freed with a fence when the compaction recycles it -- and costs a
    // free-list lookup. V2_RAW_POOL=1 is the old path, for A/B.
    static const bool rawPoolOld = std::getenv("V2_RAW_POOL") != nullptr;
    const uint64_t slabMax = ownResult ? kLooseSlabMaxBytes : (rawPoolOld ? 0ull : kRawSlabMaxBytes);
    if (asHeap_ && pre.resultDataMaxSize <= slabMax) {
        int slab = -1;
        uint64_t off = 0;
        // a chunk's uncompacted structure: a transient range -- see AsSlabHeap::alloc
        // (an own result -- a loose piece, or a grass patch: asClassNext_ says which)
        if (asHeap_->alloc(pre.resultDataMaxSize, &slab, &off, /*transient=*/!ownResult,
                           ownResult ? asClassNext_ : -1)) {
            g.uncompacted = asHeap_->slabs[size_t(slab)].buf;
            g.uncompactedOff = off;
            g.range = std::make_shared<AsRange>();
            g.range->heap = asHeap_;
            g.range->slab = slab;
            g.range->off = off;
            g.range->len = pre.resultDataMaxSize;
        }
    }
    if (!g.uncompacted)
        g.uncompacted = ownResult ? looseRawPool_.acquire(pre.resultDataMaxSize, deviceDone_)
                                  : rawPool_.acquire(pre.resultDataMaxSize, deviceDone_);
    const auto rb5 = std::chrono::steady_clock::now();

    RtAccelerationStructure::Desc cd;
    cd.setKind(RtAccelerationStructureKind::BottomLevel);
    cd.setBuffer(g.uncompacted, g.uncompactedOff, pre.resultDataMaxSize);
    g.as = RtAccelerationStructure::create(device_, cd);
    const auto rb6 = std::chrono::steady_clock::now();
    blasPrebuildMs_ += std::chrono::duration<double, std::milli>(rb4 - rb3).count();
    blasResultMs_ += std::chrono::duration<double, std::milli>(rb5 - rb4).count();
    blasCreateMs_ += std::chrono::duration<double, std::milli>(rb6 - rb5).count();
    blasRecordN_ += 1;

    RtAccelerationStructure::BuildDesc bd = {};
    bd.inputs = inputs;
    bd.source = nullptr;
    bd.dest = g.as.get();
    bd.scratchData = g.scratch->getGpuAddress() + g.scratchOff;

    ctx_->buildAccelerationStructure(bd, 0, nullptr);
    // -- THE COMPACTED SIZE, WITHOUT A QUERY POOL -- see emitCompactedSize --
    // ...queued while a chunk batch is recorded (see emitQ_), so the builds
    // go to the device back to back instead of one barrier apart
    if (compacted && group->sizeGpu && group->sizeCpu) {
        if (deferEmit_) {
            emitQ_.push_back({g.as->getGpuAddress(), g.uncompacted, group->sizeGpu, group->sizeCpu, g.query});
            g.sizeKnown = true;
        } else {
            g.sizeKnown = emitCompactedSize(g, *group);
        }
    }
    recorded_ = true;
    return g;
}

void World::flushEmits() {
    deferEmit_ = false;
    if (emitQ_.empty()) return;
    for (const PendingEmit &e : emitQ_) ctx_->uavBarrier(e.structure.get());
    ID3D12GraphicsCommandList *base =
        ctx_->getLowLevelData()->getCommandBufferNativeHandle().as<ID3D12GraphicsCommandList *>();
    ID3D12GraphicsCommandList4 *cl = nullptr;
    if (base) base->QueryInterface(IID_PPV_ARGS(&cl));
    // a run of consecutive slots in one size buffer is one emit and one copy
    size_t i = 0;
    while (i < emitQ_.size()) {
        size_t j = i + 1;
        while (j < emitQ_.size() && emitQ_[j].sizeGpu == emitQ_[i].sizeGpu &&
               emitQ_[j].query == emitQ_[j - 1].query + 1)
            ++j;
        const PendingEmit &e = emitQ_[i];
        ctx_->resourceBarrier(e.sizeGpu.get(), Falcor::Resource::State::UnorderedAccess);
        if (cl) {
            std::vector<D3D12_GPU_VIRTUAL_ADDRESS> src;
            for (size_t k = i; k < j; ++k) src.push_back(emitQ_[k].as);
            D3D12_RAYTRACING_ACCELERATION_STRUCTURE_POSTBUILD_INFO_DESC d = {};
            d.DestBuffer = e.sizeGpu->getGpuAddress() + uint64_t(e.query) * sizeof(uint64_t);
            d.InfoType = D3D12_RAYTRACING_ACCELERATION_STRUCTURE_POSTBUILD_INFO_COMPACTED_SIZE;
            cl->EmitRaytracingAccelerationStructurePostbuildInfo(&d, UINT(src.size()), src.data());
        }
        ctx_->copyBufferRegion(e.sizeCpu.get(), uint64_t(e.query) * sizeof(uint64_t), e.sizeGpu.get(),
                               uint64_t(e.query) * sizeof(uint64_t), uint64_t(j - i) * sizeof(uint64_t));
        i = j;
    }
    if (cl) cl->Release();
    emitQ_.clear();
}

void World::finishCompact(PendingCompact &p, CompactGroup &grp) {
    Staged &g = p.staged;
    const auto tr0 = std::chrono::steady_clock::now();
    // THE SIZE READ, TIMED ON ITS OWN -- see emitCompactedSize. Mapped and
    // unmapped per read rather than held: Map is what makes the device's
    // write visible to a CPU cache that may hold the previous group's value.
    uint64_t compacted = 0;   // 0 means "unknown": cloned at full size below
    if (g.sizeKnown) {
        if (const uint64_t *sz = static_cast<const uint64_t *>(grp.sizeCpu->map())) {
            compacted = sz[g.query];
            grp.sizeCpu->unmap();
        }
    }
    {
        const double ms = std::chrono::duration<double, std::milli>(
                              std::chrono::steady_clock::now() - tr0)
                              .count();
        prof_.compactReadMs += ms;
        prof_.compactReadWorst = std::max(prof_.compactReadWorst, ms);
        ++prof_.compactReads;
    }
    const uint64_t finalSize =
        (compacted > 0 && compacted < g.uncompactedSize) ? compacted : g.uncompactedSize;

    Blas b;
    // IN A SLAB, NOT A BUFFER OF ITS OWN -- see AsSlabHeap.
    if (!asHeap_) {
        asHeap_ = std::make_shared<AsSlabHeap>();
        asHeap_->device = device_;
        asHeap_->epoch = &epoch_;
    }
    uint64_t slabOff = 0;
    int slab = -1;
    RtAccelerationStructure::Desc bdc;
    bdc.setKind(RtAccelerationStructureKind::BottomLevel);
    // WHICH CLASS OF SLAB, by who will hold it -- see AsSlabHeap::kClsNear
    const bool chunkOwned = !p.direct && p.flyer < 0 && p.held < 0 && p.horizonSub < 0;
    const int cls = !chunkOwned ? AsSlabHeap::kClsLasting
                    : p.farRing ? AsSlabHeap::kClsFar
                    : p.part == 1 ? AsSlabHeap::kClsGrass
                                  : AsSlabHeap::kClsNear;
    if (asHeap_->alloc(finalSize, &slab, &slabOff, /*transient=*/false, cls)) {
        b.buffer = asHeap_->slabs[size_t(slab)].buf;
        b.range = std::make_shared<AsRange>();
        b.range->heap = asHeap_;
        b.range->slab = slab;
        b.range->off = slabOff;
        b.range->len = finalSize;
        bdc.setBuffer(b.buffer, slabOff, finalSize);
    } else {
        b.buffer = device_->createBuffer(finalSize, ResourceBindFlags::AccelerationStructure,
                                         Falcor::MemoryType::DeviceLocal);
        b.buffer->setName("v2::blas");
        bdc.setBuffer(b.buffer, 0, finalSize);
    }
    b.as = RtAccelerationStructure::create(device_, bdc);

    ctx_->copyAccelerationStructure(
        b.as.get(), g.as.get(),
        (finalSize == compacted) ? RenderContext::RtAccelerationStructureCopyMode::Compact
                                 : RenderContext::RtAccelerationStructureCopyMode::Clone);
    ctx_->uavBarrier(b.buffer.get());
    recorded_ = true;

    prof_.uncompactedMb += double(g.uncompactedSize) / (1024.0 * 1024.0);
    prof_.compactedMb += double(finalSize) / (1024.0 * 1024.0);

    if (p.direct) {
        *p.direct = std::move(b);
    } else if (p.flyer >= 0) {
        if (p.flyer < int(flyers_.size()) && !flyers_[size_t(p.flyer)].released)
            flyers_[size_t(p.flyer)].blas = std::move(b);
    } else if (p.held >= 0) {
        if (p.held < int(held_.size()) && p.held < int(heldGen_.size()) &&
            heldGen_[size_t(p.held)] == p.heldGen) {
            held_[size_t(p.held)].blas = std::move(b);
            // The instance record names a model index, not a structure, so
            // nothing here has to be told -- but the slot caches WHICH model
            // it last wrote, and the address it wrote has just changed under
            // it. Forgetting makes the next write re-state it.
            heldModel_ = -1;
        }
        // ...otherwise this is the compacted form of a model that has since
        // been rebuilt. Dropping it costs a buffer and a descriptor and
        // nothing else ever knew about it -- the same argument the chunk
        // branch below makes for an evicted chunk.
    } else if (p.horizonSub >= 0) {
        auto it = horizon_.tiles.find(p.key);
        if (it != horizon_.tiles.end()) it->second.sub[p.horizonSub].blas = std::move(b);
    } else {
        // The chunk may have been evicted while this was in flight, in
        // which case the compacted structure is simply dropped -- it is a
        // buffer and a descriptor, and nothing else ever knew about it.
        if (p.farRing) {
            auto it = far_.find(p.key);
            if (it != far_.end()) it->second.blas = std::move(b);
        } else {
            auto it = chunks_.find(p.key);
            if (it != chunks_.end()) (p.part == 1 ? it->second.grassBlas : it->second.blas) = std::move(b);
        }
    }
}

bool World::drainCompactions(bool force, int maxItems) {
    if (groups_.empty()) return false;
    const auto td = std::chrono::steady_clock::now();
    struct Timer {
        World *w;
        std::chrono::steady_clock::time_point t;
        ~Timer() {
            w->prof_.drainMs +=
                std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t)
                    .count();
        }
    } timer{this, td};
    ++prof_.drains;
    if (force) ++prof_.forcedDrains;
    // An open generation is sealed once it has aged, so a trickle of chunks
    // still gets compacted rather than sitting uncompacted indefinitely.
    if (!groups_.back().sealed && (force || epoch_ - groups_.back().opened >= kGroupAge))
        groups_.back().sealed = true;

    // The gate. Reading a size drains the device, so it waits for a moment
    // when that costs nothing -- the streamer being idle -- unless the
    // structures being held have grown past what the memory is worth.
    // (from HALF the budget while streaming, not the whole of it: waiting
    // for the valve piled a whole flight's worth of groups onto the frame
    // it closed on -- see kValveDrainItems. Each call is still bounded.)
    if (!force && !streamIdle_ && uncompactedBytes() < kUncompactedBudget / 2) return false;
    if (force) syncPoint();  // every outstanding build has now certainly run

    bool any = false;
    bool swayMoved = false;   // a sway piece compacted: its slots are patched, no rebuild asked
    int done = 0;
    while (!groups_.empty()) {
        CompactGroup &grp = groups_.front();
        if (!grp.sealed || grp.epoch > deviceDone_) break;
        // AS MANY AS THE BUDGET ALLOWS, FROM WHERE THIS GROUP GOT TO. The
        // generation is only retired -- and its size buffers only recycled --
        // once every one of its builds has been compacted, so a half-drained
        // group is left at the front for the next call.
        while (grp.next < grp.items.size()) {
            PendingCompact &p = grp.items[grp.next];
            // -- NOBODY WANTS THIS ONE COMPACTED, SO IT IS NOT ----------
            //
            // (user 2026-09-22: "theres bad lag" when a tree breaks.)
            //
            // kNoOwner IS DOCUMENTED AS "a build whose compacted form
            // nobody wants" and recordLooseBuild's own note says a loose
            // build "keeps the UNCOMPACTED structure and drops the
            // compacted copy, so nothing ever replaces it". Both were true
            // and the work was done anyway: finishCompact reads the
            // compacted size -- which flushes the query pool and drains the
            // DEVICE -- allocates a buffer for it, creates an acceleration
            // structure around that buffer, records a full GPU copy of the
            // structure into it, and then falls through to a
            // `chunks_.find(kNoOwner)` that cannot match and throws the
            // result away.
            //
            // EVERY DEBRIS BODY IN THE GAME GOES THROUGH THIS. A felled oak
            // is 448 of them, so a break was 448 readbacks, 448 buffers,
            // 448 acceleration structures and 448 structure copies, all
            // discarded -- drained two a frame, which spreads it over two
            // hundred frames of the minute AFTER the tree came apart.
            //
            // AND IT DOES NOT SPEND THE BUDGET. kDrainPerFrame is two
            // because each item costs a buffer creation and a structure
            // copy; one that does neither costs four pool releases and is
            // not what that budget is protecting the frame from.
            //
            // THE RECYCLE STILL RUNS, unchanged and in the same place: the
            // vertices, indices and scratch have to go back whatever
            // happens to the structure, and `ownResult` is what keeps the
            // uncompacted buffer out of the pool's hands. Only the
            // compaction is skipped.
            static const bool compactAll = [] {
                const char *e = std::getenv("V2_COMPACT_ALL");
                return e && *e && *e != '0';
            }();
            // -- ...NOR ONE WHOSE CHUNK HAS BEEN REBUILT SINCE (2026-09-23) --
            //
            // (user: "when using the hoe on the terrain, it glitches the
            //  ground. same thing when planting seeds. also using the shovel
            //  ... when the ground heals it also glitches the ground.")
            //
            // Every one of those is an edit, and an edit re-meshes the
            // chunk: a NEW build, handed to the chunk uncompacted, with its
            // own compaction queued behind it. The chunk's PREVIOUS build
            // may still be in this queue -- compaction is opportunistic, and
            // a chunk that streamed in on the walk can wait a long time --
            // and finishCompact handed its compacted copy to whatever chunk
            // held the key. So the ground went BACK to how it was before the
            // swing, for the frames until the new build's own compaction
            // landed and put the edit back: dug, undug, dug. A heal is a
            // re-mesh too, so it flickered the edit back in on the way out.
            // (And a lake re-meshes every wave step the same way.)
            //
            // The chunk's structure IS this build's uncompacted one exactly
            // when this is its latest build -- adoption and this function
            // are the only two writers. Anything else is history: the copy
            // is not made, which also saves the buffer and the copy it cost.
            const bool stale = staleChunkBuild(p);
            if (stale)
                ++((p.farRing ? far_.count(p.key) : chunks_.count(p.key)) ? prof_.staleCompactions
                                                                      : prof_.evictedCompactions);
            const bool wanted =
                !stale && (compactAll || !(p.key == kNoOwner && !p.direct && p.held < 0 && p.flyer < 0));
            // -- A SWAY PIECE ASKS FOR NO REBUILD (2026-10-05, "optimize the
            //    wind and trees"). Its only instances are sway slots, and those
            //    re-read the piece's structure every frame (writeSwaySlots) --
            //    a refit carries the new address. A kit is up to 256 pieces
            //    and kits are cut all through a walk (a tree changes tier at
            //    22 m and 60 m), so this drain, two a frame, was asking for a
            //    whole top-level rebuild -- 6.6 ms with the pick in it -- on a
            //    third of the walking frames: 677 rebuilds a walk, 212 without
            //    the sway. The slots are patched here as well, so a rebuild
            //    asked for by something else before tickSway reads no freed
            //    structure.
            const bool swayPiece = wanted && p.flyer >= 0 && size_t(p.flyer) < flyers_.size() &&
                                   flyers_[size_t(p.flyer)].sway;
            if (wanted && maxItems >= 0 && done >= maxItems) break;
            if (wanted) {
                finishCompact(p, grp);
                ++done;
            }
            recyclePending(p.staged);
            ++grp.next;
            if (swayPiece) swayMoved = true;
            else any = true;
        }
        if (grp.next < grp.items.size()) break;   // the budget ran out inside this group
        if (grp.sizeGpu && grp.sizeCpu) freeSizeBufs_.push_back({grp.sizeGpu, grp.sizeCpu});
        groups_.pop_front();
    }
    if (swayMoved) refreshSwayAddresses();
    {   // V2_DRAIN_PROF: any drain over 4 ms, what it did (2026-10-06 1% lows pass)
        static const bool dp = std::getenv("V2_DRAIN_PROF") != nullptr;
        if (dp) {
            const double ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - td).count();
            if (ms > 4.0)
                std::printf("  drainprof %.1f ms  force %d  max %d  compacted %d  groups left %zu  sway %d\n", ms,
                            force ? 1 : 0, maxItems, done, groups_.size(), swayMoved ? 1 : 0);
        }
    }
    return any;
}

auto World::recordHorizonBuild(const VoxMesh &m, long long key, int sub) -> Blas {
    const auto t0 = std::chrono::steady_clock::now();
    CompactGroup &grp = openGroup();
    Staged g = recordBuild(m, &grp);
    Blas raw;
    raw.buffer = g.uncompacted;
    raw.as = g.as;
    raw.range = g.range;   // a slab range, when it got one -- freed when both let go
    PendingCompact p;
    p.staged = std::move(g);
    p.key = key;
    p.horizonSub = sub;
    grp.epoch = epoch_;
    grp.items.push_back(std::move(p));
    const double ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count();
    buildMs_ += ms;
    prof_.blasMs += ms;
    ++prof_.blasCalls;
    return raw;
}

auto World::recordChunkBuild(const VoxMesh &m, long long key, bool farRing, int part) -> Blas {
    const auto t0 = std::chrono::steady_clock::now();
    if (m.triCount() > bigTris_) {
        bigTris_ = m.triCount(), bigFar_ = farRing;
        // chunkKey is (cx << 21) ^ cz: cz is the low 21 bits, sign-extended
        const long long cz = (long long)((unsigned long long)key << 43) >> 43;
        bigCz_ = int(cz), bigCx_ = int((key ^ cz) >> 21);
    }
    CompactGroup &grp = openGroup();
    Staged g = recordBuild(m, &grp);

    Blas raw;
    raw.buffer = g.uncompacted;
    raw.as = g.as;
    raw.range = g.range;   // a slab range, when it got one -- freed when both let go

    PendingCompact p;
    p.staged = std::move(g);
    p.key = key;
    p.farRing = farRing;
    p.part = part;
    grp.epoch = epoch_;
    grp.items.push_back(std::move(p));

    const double ms =
        std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count();
    buildMs_ += ms;
    prof_.blasMs += ms;
    ++prof_.blasCalls;
    return raw;
}

void World::tickWaves(float dt) {
    if (!wavesAnimate || mesher_.waveVoxMaxIsZero()) return;
    waveClock_ += dt;
    mesher_.waveTime.store(waveClock_, std::memory_order_relaxed);

    // Collect the wet chunks once per cycle rather than every frame: the
    // set only changes when the ring does.
    if (waveRing_.empty() || waveCursor_ >= waveRing_.size()) {
        waveRing_.clear();
        for (const auto &kv : chunks_)
            if (kv.second.hasWater) waveRing_.push_back({kv.second.cx, kv.second.cz});
        waveCursor_ = 0;
        if (waveRing_.empty()) return;
    }
    for (int n = 0; n < chunksPerTick && waveCursor_ < waveRing_.size(); ++n) {
        const auto cc = waveRing_[waveCursor_++];
        const long long k = chunkKey(cc.first, cc.second);
        if (!chunks_.count(k)) continue;
        if (requested_.count(k)) continue;  // already in flight
        requested_.insert(k);
        mesher_.request(cc.first, cc.second);
    }
}

auto World::recordLooseBuild(const VoxMesh &m) -> Blas {
    // NO GROUP -- see the note over the releases below.
    // ITS OWN BUFFER, AND THAT IS THE WHOLE POINT.
    //
    // recordBuild normally takes the structure's buffer from rawPool_, and
    // the drain hands it BACK to that pool once the device is done with it
    // -- which is correct for a chunk or a held model, because compaction
    // replaces their Blas with the compacted one before that happens.
    //
    // A loose build keeps the UNCOMPACTED structure and drops the compacted
    // copy, so nothing ever replaces it. Taking a pooled buffer meant the
    // pool reissued it to the next chunk build and wrote a different
    // structure over the top of a rock that was still being drawn: the
    // boulder vanished, and reading it took the device out. It showed up as
    // "I was moving while hitting the rock" because moving is what makes
    // the streamer build chunks, which is what consumes the pool.
    // THE RING, NOT THE POOLS -- see LooseRing for the measurement that
    // put it here. Filled lazily so a session that never fells anything
    // never pays for it.
    if (looseRing_.slots.empty()) looseRing_.slots.resize(kLooseRing);
    LooseRing::Slot &rs = looseRing_.slots[looseRing_.cursor];
    looseRing_.cursor = (looseRing_.cursor + 1) % looseRing_.slots.size();
    Staged g = recordBuild(m, nullptr, /*ownResult=*/true, &rs);
    rs.at = epoch_;
    Blas raw;
    raw.buffer = g.uncompacted;
    raw.as = g.as;
    raw.range = g.range;   // a slab range, when it got one -- see recordBuild
    // -- AND THE THREE SCRATCH BUFFERS GO STRAIGHT BACK ---------------
    //
    // THIS IS THE WHOLE COST OF A SHATTER. Measured on a 220-piece oak:
    // 222 ms of drain, 178 of it in the BLAS phase, and 95 of THAT inside
    // TransientPool::acquire -- 300 misses, one device allocation each,
    // leaving a pool of 222 slots holding 226 MB for three pools at once.
    // One slot per piece, for a burst of 220. Nothing recycled at all.
    //
    // AND NOTHING COULD, because until now a loose build joined a compaction
    // group and its Staged -- which owns the vertex, index and scratch
    // buffers -- was held by that group until the group drained. Every
    // piece of the tree therefore held three megabyte buffers for the whole
    // 55-frame drain, so the pool had no choice but to grow to the size of
    // the biggest tree anyone ever felled.
    //
    // THE GROUP WAS BUYING NOTHING. A loose build keeps the uncompacted
    // structure and DROPS the compacted copy -- that is stated three notes
    // up, and drainCompactions has a branch whose only job is to throw the
    // result away. So the membership cost three pinned buffers per piece to
    // produce a result that was discarded.
    //
    // These three are dead the moment the build is recorded. Handing them
    // back at `epoch_` is the same promise drainCompactions makes: unusable
    // again until the device has passed the submit that reads them, which is
    // exactly the submit this build was just recorded into.
    // NOTHING IS RELEASED HERE ANY MORE. The three buffers belong to the
    // ring and are reused by whichever piece comes round to that slot next;
    // handing them to the pools as well would be handing away something we
    // still own. They are cleared out of the Staged so nothing downstream
    // can mistake them for pooled buffers.
    g.verts = g.idx = g.scratch = nullptr;
    return raw;
}

// ---------------------------------------------------------------------------
// ONE STRUCTURE MOVED TO ANOTHER SLAB OF ITS CLASS (see defragAs). A clone of a
// structure is the structure: the copy is recorded, the owner takes the new Blas,
// and the old range goes back through AsRange's destructor -- fenced, so a frame
// still tracing the old copy finishes first. False when it would need a new slab.
// ---------------------------------------------------------------------------
bool World::relocateBlas(Blas &b, int cls, int avoid) {
    if (!b.as || !b.range || b.range->heap != asHeap_ || b.range->slab < 0) return false;
    const uint64_t len = b.range->len;
    int slab = -1;
    uint64_t off = 0;
    if (!asHeap_->alloc(len, &slab, &off, /*transient=*/false, cls, avoid, /*noGrow=*/true)) return false;
    Blas nb;
    nb.buffer = asHeap_->slabs[size_t(slab)].buf;
    nb.range = std::make_shared<AsRange>();
    nb.range->heap = asHeap_;
    nb.range->slab = slab;
    nb.range->off = off;
    nb.range->len = len;
    RtAccelerationStructure::Desc d;
    d.setKind(RtAccelerationStructureKind::BottomLevel);
    d.setBuffer(nb.buffer, off, len);
    nb.as = RtAccelerationStructure::create(device_, d);
    ctx_->copyAccelerationStructure(nb.as.get(), b.as.get(), RenderContext::RtAccelerationStructureCopyMode::Clone);
    ctx_->uavBarrier(nb.buffer.get());
    recorded_ = true;
    b = std::move(nb);
    return true;
}

// ---------------------------------------------------------------------------
// THE SLABS DEFRAGMENTED, AND THE EMPTY ONES HANDED BACK, WHILE PLAYING
// (2026-10-08, user: "go ahead and do all 4" -- item 1).
//
// WHY: "why do the frames drop so suddenly" was the game going OVER its video
// memory budget a minute into a run (the user's log: 10.85 of 10.47 GB, rendered
// 75 -> 21 a second). Running 80 s in the pines, the structures in use held steady
// at ~5.0 GB while the slabs under them only ever grew -- 5.4 -> 5.7 GB, 283 -> 750
// MB of it empty, 0 slabs handed back -- because a range freed by a chunk behind
// you is a hole in a slab the chunks ahead still hold, and releaseEmpty only takes
// a slab that is WHOLLY empty. Handing whole ones back on a timer alone was tried
// (10-06): it found none.
//
// WHAT: every kDefragEvery frames, the emptiest slab of the near, far or grass
// class -- at least kDefragShare free, and only if the rest of its class has room
// for what it still holds -- has up to kDefragBytes of its structures cloned into
// that room (relocateBlas). The TLAS is rebuilt the same frame (refitTlas does it
// when tlasWanted_), so nothing traces the old copies after the fence. A slab that
// empties is handed back by releaseEmpty, keeping kDefragKeep free for the next
// chunks. V2_DEFRAG=0 turns all of it off, for A/B.
// ---------------------------------------------------------------------------
void World::defragAs(bool rebuilding) {
    static const bool kOff = std::getenv("V2_DEFRAG") && std::atoi(std::getenv("V2_DEFRAG")) == 0;
    if (kOff || !asHeap_) return;
    constexpr uint64_t kDefragEvery = 3;               // frames between passes, at least
    constexpr double kDefragShare = 0.30;              // a slab this empty is worth emptying
    constexpr uint64_t kDefragBytes = 32ull << 20;     // moved a pass at most
    constexpr int kDefragMost = 128;                   // ...and structures
    // free space kept when slabs go back: 320 MB churned 33 slabs out and back in a
    // run (the transient side swings 150-550 MB), and the swings read as a falling room
    constexpr uint64_t kDefragKeep = 512ull << 20;
    constexpr uint64_t kDefragReleaseEvery = 120;      // frames between hand-backs
    const bool releaseDue = frameNo_ % kDefragReleaseEvery == 0;
    // MOVES RIDE ON A REBUILD THAT IS HAPPENING ANYWAY (see World::update); a hand-back
    // needs none -- a whole slab holds nothing the TLAS points at
    if (!releaseDue && (!rebuilding || lastDefragFrame_ + kDefragEvery > frameNo_)) return;
    const auto t0 = std::chrono::steady_clock::now();
    AsSlabHeap &H = *asHeap_;
    H.reclaim(deviceDone_);   // what the device has finished with is free space first

    // the free space of each class, and the candidate: the emptiest slab whose class
    // can take what is left in it without growing
    uint64_t clsFree[AsSlabHeap::kClasses] = {};
    for (const AsSlabHeap::Slab &sl : H.slabs)
        if (sl.buf && sl.cls < AsSlabHeap::kClasses) clsFree[sl.cls] += sl.freeBytes();
    int cand = -1;
    double best = 0.0;
    for (size_t si = 0; si < H.slabs.size(); ++si) {
        const AsSlabHeap::Slab &sl = H.slabs[si];
        if (!sl.buf || sl.whole()) continue;
        if (sl.cls != AsSlabHeap::kClsNear && sl.cls != AsSlabHeap::kClsFar && sl.cls != AsSlabHeap::kClsGrass) continue;
        const uint64_t fb = sl.freeBytes(), used = sl.size - fb;
        const double share = double(fb) / double(sl.size);
        if (share < kDefragShare) continue;
        if (clsFree[sl.cls] < fb + used + (8ull << 20)) continue;   // the rest of the class cannot hold it
        if (share > best) best = share, cand = int(si);
    }

    size_t moved = 0;
    uint64_t movedB = 0;
    if (cand >= 0 && rebuilding) {
        lastDefragFrame_ = frameNo_;
        const int cls = H.slabs[size_t(cand)].cls;
        auto in = [&](const Blas &b) { return b.as && b.range && b.range->heap == asHeap_ && b.range->slab == cand; };
        auto move = [&](Blas &b) {
            if (movedB >= kDefragBytes || int(moved) >= kDefragMost || !in(b)) return;
            const uint64_t len = b.range->len;
            if (relocateBlas(b, cls, cand)) ++moved, movedB += len;
        };
        if (cls == AsSlabHeap::kClsFar) {
            for (auto &kv : far_) move(kv.second.blas);
        } else {
            for (auto &kv : chunks_) {
                Chunk &c = kv.second;
                if (cls == AsSlabHeap::kClsNear) {
                    move(c.blas);
                } else {
                    move(c.grassBlas);
                    for (GrassPatch &p : c.grass) move(p.blas);
                }
            }
        }
        if (moved) tlasWanted_ = true;   // the addresses moved: rebuilt this frame, in refitTlas
    }
    H.cost.moved += moved;
    H.cost.movedBytes += movedB;

    // ...and the slabs that are whole now go back, a working set kept
    if (releaseDue) {
        const uint64_t back = H.releaseEmpty(kDefragKeep);
        if (back) {
            H.cost.handedBack += size_t(back / AsSlabHeap::kSlab);
            H.cost.handedBackBytes += back;
        }
    }
    const double ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count();
    H.cost.defragMs += ms;
    H.cost.defragWorstMs = std::max(H.cost.defragWorstMs, ms);
}

}  // namespace v2
