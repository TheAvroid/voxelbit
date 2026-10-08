// ---------------------------------------------------------------------------
// world_stream.cpp -- World's the resident ring and the queries over it: solids, columns, decor, the wood reset.
//
// The BODIES only. World is declared in world/world.h, which keeps every
// member, every comment and every default argument -- read that first.
// tools/outline.py moved the long bodies here on 2026-10-04, so an edit to one
// of them recompiles this file instead of the whole engine.
// ---------------------------------------------------------------------------
#include "world/world.h"

namespace v2 {

bool World::update(Vec3 camPos, int buildBudget, bool rebuildTop,
                int farBudget) {
    buildTrisFrame_ = 0;   // see kBuildTrisFrame
    bladeRecMs_ = bladeUpMs_ = 0.0;
    // THE RING'S CENTRE, A LITTLE AHEAD OF A MOVING EYE -- see leadPrev_.
    // Two seconds of the smoothed velocity, at most one chunk; a jump (a
    // teleport) or a stop resets it, and the load and a hop never lead.
    float sxc = camPos.x, szc = camPos.z;
    {
        static const bool leadOff = std::getenv("V2_LEAD_OFF") != nullptr;
        const bool inFrame = buildBudget == 2 && farBudget <= kFarBudget;
        const auto now = std::chrono::steady_clock::now();
        if (inFrame && !leadOff) {
            if (leadHave_) {
                const double dt = std::chrono::duration<double>(now - leadT_).count();
                const float dx = camPos.x - leadPrev_.x, dz = camPos.z - leadPrev_.z;
                if (dt > 1e-4 && dt < 0.5 && dx * dx + dz * dz < 50.0f * 50.0f) {
                    const float a = float(1.0 - std::exp(-dt / 0.4));
                    leadVx_ += (float(dx / dt) - leadVx_) * a;
                    leadVz_ += (float(dz / dt) - leadVz_) * a;
                } else {
                    leadVx_ = leadVz_ = 0.0f;
                }
            }
            leadPrev_ = camPos;
            leadT_ = now;
            leadHave_ = true;
            float lx = leadVx_ * 2.0f, lz = leadVz_ * 2.0f;
            const float len = std::sqrt(lx * lx + lz * lz), cap = float(CHUNK_VOX) * VOXEL_M;
            if (len > cap) lx *= cap / len, lz *= cap / len;
            sxc += lx;
            szc += lz;
        } else {
            leadHave_ = false;
            leadVx_ = leadVz_ = 0.0f;
        }
    }
    const int cx = floorDiv(int(floorf(sxc / VOXEL_M)), CHUNK_VOX);
    const int cz = floorDiv(int(floorf(szc / VOXEL_M)), CHUNK_VOX);
    // V2_DEBRIS_PROF: where an update over 10 ms went.
    static const bool uprof = std::getenv("V2_DEBRIS_PROF") != nullptr;
    auto uT = std::chrono::steady_clock::now();
    const auto uT0 = uT;
    double uLap[8] = {};
    // V2_STREAM_GPUSEG=1: the same laps as GPU profiler events, "u0".."u7" -- each the
    // device's time from one lap mark to the next (2026-10-08 lows pass: on the slowest
    // 1% of frames "stream" held 2-4 ms that none of its named scopes did)
    static const bool gseg = std::getenv("V2_STREAM_GPUSEG") != nullptr;
    // (named by ORDER, uhead then u1..u9 -- ul(2) is called twice, and an event
    //  started twice in one frame is not one Falcor promises to keep)
    static const std::string kSegN[10] = {"uhead", "u1", "u2", "u3", "u4", "u5", "u6", "u7", "u8", "u9"};
    int gOpen = -1, gNext = 0;
    auto gpuSeg = [&](bool last) {
        if (!gseg) return;
        Falcor::Profiler *pr = ctx_->getProfiler();
        if (gOpen >= 0) pr->endEvent(ctx_, kSegN[gOpen]);
        gOpen = -1;
        if (!last && gNext < 10) pr->startEvent(ctx_, kSegN[gNext]), gOpen = gNext++;
    };
    gpuSeg(false);
    auto ul = [&](int k) {
        gpuSeg(k == 7);   // (ul(7) is the end: the last event closes there)
        if (!uprof) return;
        const auto n = std::chrono::steady_clock::now();
        uLap[k] += std::chrono::duration<double, std::milli>(n - uT).count();
        uT = n;
    };

    // WHERE THE DEVICE HAS ACTUALLY GOT TO. Polled once, at the top, and
    // never waited on -- everything downstream that needs to know whether
    // some earlier frame's work has finished compares against this.
    if (fence_) {
        const uint64_t v = fence_->getCurrentValue();
        if (v > deviceDone_) deviceDone_ = v;
    }
    if (asHeap_) asHeap_->reclaim(deviceDone_);
    // -- THE LOOSE RING, WARMED A SLOT A FRAME (2026-10-04, user: "when killing
    //    life and the red emmisive voxels show up and break apart, there is
    //    really bad hitching") -------------------------------------------
    // A kill breaks the body into 8 pieces, each taking the next of
    // kLooseRing slots, and a slot made its vertex, index and scratch buffers
    // the first time it was used: 24 createBuffer calls on the kill's frame,
    // slower as video memory filled -- measured 2.4, 5.9 and 8.0 ms of
    // "acquire" and 1.1-3.8 ms of "prebuild" (the scratch) on three kills in
    // a row, the shatter 4.8 -> 13.7 ms. So the ring is filled ahead, one
    // slot a frame (64 KB each, ~12 MB in all), and a kill finds it warm.
    // No new member, so it reloads into a running game.
    if (looseRing_.slots.empty()) looseRing_.slots.resize(kLooseRing);
    for (LooseRing::Slot &rs : looseRing_.slots)
        if (!rs.verts || !rs.idx || !rs.scratch) {
            rs.fit(device_, 1, 1);
            rs.fitScratch(device_, 1);
            break;
        }
    upRing_.retire(deviceDone_);
    scratchRing_.retire(deviceDone_);

    // IDLE MEANS: nothing arrived last frame and nothing is being meshed.
    // Measured before the drain, because the drain is what it gates -- and
    // taken from LAST frame's delivery rather than this one's, since this
    // frame's has not happened yet.
    // NEAR work only (2026-09-27): with the far ring streaming, the whole
    // queue was never empty, the budgeted per-frame drain never ran, and
    // compactions piled up until the valve paid for them in one 20-30 ms
    // stall -- every one of the worst frames on a flight.
    streamIdle_ = (lastAdopted_ == 0 && mesher_.inFlightNear() == 0);

    bool changed = false;
    // Compacting a structure REPLACES it, so the top level has to be told:
    // the instance still describes the same geometry, but at a new address.
    // ONE GENERATION, so a backlog is spread over frames rather than
    // spent on whichever one the streamer happens to go idle on. See
    // drainCompactions.
    ul(0);
    // GPU SCOPES INSIDE "stream" (2026-10-04 pass): the parent's end stamp
    // lands after the submit below, so it measures idle GPU too -- these
    // close before it and are the streamer's real device cost.
    // (the per-frame drain moved below the adoption -- see "COMPACTION RIDES ALONG")

    releaseBuildInputs();
    ul(1);

    // Hand back pooled buffers nothing has wanted for a few hundred frames.
    // The prime asks for far more at once than flying ever does, and
    // without this its peak would stay resident for the whole session.
    // Aged on FRAMES, not on the fence: the fence only moves when a frame
    // records something, so a standing camera would never age anything out
    // -- which is precisely when the prime's peak has least reason to stay.
    // (V2_DEBRIS_PROF's "pools+rering+take" lap, split -- 2026-10-08 lows pass: one
    //  walk had a 109 ms update in it and 10-15 ms ones beside)
    const auto lp0 = std::chrono::steady_clock::now();
    double lpPools = 0.0, lpRering = 0.0, lpStages = 0.0, lpTake = 0.0, lpBlades = 0.0, lpCompact = 0.0, lpDefrag = 0.0, lpValve = 0.0, lpFarTake = 0.0;
    auto lpMs = [](std::chrono::steady_clock::time_point a) {
        return std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - a).count();
    };
    ++frameNo_;
    drainFlyerReleases();
    if (frameNo_ > kPoolIdle) {
        const uint64_t cutoff = frameNo_ - kPoolIdle;
        vertPool_.trim(cutoff);
        idxPool_.trim(cutoff);
        scratchPool_.trim(cutoff);
        rawPool_.trim(cutoff);
        // ...AND THE RAW POOL IS CAPPED. It gets back every uncompacted
        // structure once its compacted copy is made, and at most
        // kUncompactedBudget of those are ever in flight -- yet it was
        // holding 1.48 GB (measured at a [G] press, 2026-09-27), video
        // memory the structure heap then had to grow around mid-hop in
        // 50-200 ms frames.
        rawPool_.trimToBytes(kRawPoolCap, deviceDone_);
    }
    lpPools = lpMs(lp0);
    const auto lp1 = std::chrono::steady_clock::now();
    if (!primed_ || cx != lastCx_ || cz != lastCz_) {
        lastCx_ = cx;
        lastCz_ = cz;
        primed_ = true;
        const auto tr = std::chrono::steady_clock::now();
        changed |= rering(cx, cz);
        prof_.reringMs +=
            std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - tr)
                .count();
    }
    lpRering = lpMs(lp1);

    ul(2);
    // Collect a batch first, then build them together. See adoptMany.
    const auto tk = std::chrono::steady_clock::now();
    std::vector<ChunkBuild> batch;
    ChunkBuild b;
    // -- AND THE ADOPT BUDGET STAYS PUT. MEASURED, TWICE ----------------
    //
    // This lifted the budget by the number of outstanding edit chunks, on
    // the theory that a till's disc was arriving a slab at a time. Both
    // halves of that were wrong and the measurements say so:
    //
    //   * a hoe bite re-meshes ONE chunk, sometimes two (--swing-log prints
    //     it now) -- which already fits in a budget of two, so there was
    //     never a queue here to jump;
    //   * lifting it adopted several chunks on one frame, and every adopt
    //     feeds the BLAS compaction drain. That drain is deliberately
    //     budgeted (see kDrainPerFrame and the note in walking-hitches)
    //     because it was 61 ms unbounded -- and it went straight back
    //     there: 28.9, 40.2 and 60.7 ms drain spikes appeared on the worst
    //     frames the moment this shipped.
    //
    // The queue jump in remesh() is the half that was worth keeping: it
    // costs nothing and puts an edit in front of STREAMING, which is a real
    // queue with real depth. `urgent_` is still tracked for that.
    // THE DETAIL, TOO, TAKES MORE WHILE A BACKLOG LASTS: two a frame is the
    // walking rate (and the note above is why it is not raised in general),
    // but after a hop the whole disc is waiting and two a frame is six
    // seconds. Four while TWENTY-FOUR or more are ready -- a hop's backlog,
    // not a flight's trickle: at eight it fired all through a fast flight,
    // and every extra detail chunk is ~20 MB of uncompacted structure
    // pushing the valve toward a forced drain.
    // ONE A FRAME WHEN NOTHING IS PILED UP (2026-10-04 pass, user: "the game just
    // feels hitching even though the frames are getting 100+"). In a 2182x1137
    // window a frame is ~6.5 ms and one near build ~1.5 ms of GPU, so two on a
    // frame was a 50% bump. Measured flying at 25 m/s: frames over 1.5x the
    // median 128 -> 31-55, p90 9.5 -> 8.6-9.9 ms, the mean within 2%. One a
    // frame is still 60-140 chunks a second, far over what a flight crosses;
    // a hop's backlog keeps its four. V2_NEAR_TAKE=2 is the old rate.
    // -- TWO A FRAME AGAIN, FOUR FROM A BACKLOG OF TWELVE (user 2026-10-08: "the
    //    grass stands are still loading in very slow. make them load in much
    //    faster" + "the dirt also is loading in slow") ---------------------------
    // The one-a-frame above was measured at ~6.5 ms frames. The user renders
    // 22-26 ms at 3820x1990 (37-46 a second), so one a frame was ~40 chunks a
    // second -- about what a flight's leading edge needs, nothing to spare -- and
    // the 1.5 ms of a second chunk is ~6% of their frame, not 50%. And the
    // backlog's four now starts at TWELVE ready (24 left a hop's ~600 chunks
    // trickling a chunk a frame once it dipped under). V2_NEAR_TAKE=N (N > 1)
    // still overrides the walking rate.
    static const int kNearTake = std::getenv("V2_NEAR_TAKE") ? maxi(1, std::atoi(std::getenv("V2_NEAR_TAKE"))) : 1;
    const size_t nearReady = mesher_.doneCount(false);
    const bool nearBacklog = buildBudget == 2 && nearReady >= (streamOld() ? 24u : 12u);
    const int walkTake = kNearTake > 1 ? kNearTake : (streamOld() ? 1 : 2);
    int nearTake = nearBacklog ? 4 : buildBudget == 2 ? walkTake : buildBudget;
    // THE NEAR RING WAITS FOR ITS COMPACTIONS TOO (2026-10-06 1% lows pass) --
    // the far ring's rule, see below: past the hard line no near chunk is
    // adopted this frame (the far ring draws there meanwhile) and a bounded
    // drain runs instead of adoptMany's forced one
    inFrameStream_ = buildBudget == 2 && farBudget <= kFarBudget;
    if (inFrameStream_ && mesher_.doneCount(false) < 24 &&
        uncompactedBytes() >= kUncompactedBudget + kValveHardOver) {
        nearTake = 0;
        ++prof_.nearHeld;
        if (drainCompactions(false, kValveDrainItems)) changed = true;
    }
    // GRASS BUILT AHEAD FIRST (world_sway.cpp, stageGrass): a chunk whose
    // patches are all there now goes in the batch, and takes this frame's turn.
    static const bool kGrassStage = [] {   // V2_GRASS_STAGE=0: every chunk adopted as it comes (the old way, for A/B)
        const char *e = std::getenv("V2_GRASS_STAGE");
        return !(e && e[0] == '0');
    }();
    const bool walking = buildBudget == 2 && kGrassStage;
    // (each streaming step that records GPU work has a scope of its own: the 1% lows
    //  were ~5 ms of "stream" GPU with only 0.4 of it in "near" -- 2026-10-08)
    if (walking && !grassStages_.empty()) {
        FALCOR_PROFILE(ctx_, "grassAhead");
        const auto lpg = std::chrono::steady_clock::now();
        tickGrassStages(batch);
        lpStages = lpMs(lpg);
    }
    int staged = 0;
    // -- THE NEAR RING INSIDE THE FRAME'S BUILD BUDGET TOO (2026-10-06 lows
    //    pass, items 2 and 3) ---------------------------------------------
    // The backlog's four-a-frame (see above) was the first seconds' slow
    // frames: setting off at a run straight after a load, frames of 26-31 ms
    // carried 5-9 ms of near builds -- two to four 100-230 k triangle chunks
    // on one frame. With a frame on screen the take now stops once the batch
    // holds kBuildTrisFrame (the first chunk always goes); the load and a hop
    // keep their four. V2_BUDGET_OFF=1 lifts it with the rest of the budget.
    static const bool lowsOld = std::getenv("V2_LOWS_OLD") != nullptr;   // the three changes off, for A/B
    const bool nearCapped = inFrameStream_ && !buildBudgetOff() && !lowsOld;
    size_t batchTris = 0;
    for (const ChunkBuild &x : batch) batchTris += x.mesh.triCount();
    // ...and a backlog gets twice the triangles: a detail chunk is 100-230 k, so
    // at kBuildTrisFrame alone the "four" above was nearly always one.
    const size_t nearTrisCap = nearBacklog && !streamOld() ? 2 * buildTrisCap() : buildTrisCap();
    const auto lpt = std::chrono::steady_clock::now();
    while (int(batch.size()) + staged < nearTake && !(nearCapped && !batch.empty() && batchTris >= nearTrisCap) &&
           mesher_.takeNearNearest(&b, cx, cz)) {   // inward out -- see takeNearNearest
        requested_.erase(chunkKey(b.cx, b.cz));
        urgent_.erase(chunkKey(b.cx, b.cz));
        dropGrassStagesOf(chunkKey(b.cx, b.cz));   // a newer build of a staged chunk wins
        if (wanted_.count(chunkKey(b.cx, b.cz)) == 0) { ++prof_.nearDropped; continue; }  // evicted while queued
        if (walking && stageGrass(b)) {   // too much grass for one frame: built ahead first
            ++staged;
            continue;
        }
        batch.push_back(std::move(b));
        batchTris += batch.back().mesh.triCount();
    }
    lpTake = lpMs(lpt);
    // THE FAR RING, on its own budget -- see kFarBudget.
    //
    // -- AND IT RIDES ON A REBUILD THAT IS ALREADY HAPPENING -------------
    //
    // (user 2026-09-27: "the performance dropped".) Every adopt means a
    // whole-TLAS rebuild -- 2.5 ms of main thread at ~78k instances -- and
    // on a real flight (545 chunks crossed) the far ring's three-a-frame
    // turned rebuilds from one frame in three (308 of 900, far off) into
    // EVERY frame (879): streaming 1.8 -> 5.1 ms a frame, p99 27 -> 38 ms.
    // So a far batch is taken on a frame that is rebuilding anyway -- a
    // near adopt, a compaction handed back, a chunk crossing -- or on every
    // fourth frame so a still camera keeps filling, twice the size so the
    // throughput holds. The prime passes its own budget and is never held.
    const bool farDue = farBudget > kFarBudget || changed || !batch.empty() ||
                        (frameNo_ & 3u) == 0u;
    // ...AND MORE OF THEM WHEN THEY ARE PILED UP -- after a hop, a load or
    // a respawn there are hundreds waiting, and six a frame is eight
    // seconds of a half-built horizon. Up to 24 while the backlog lasts.
    const size_t farBacklog = mesher_.doneCount(true);
    const int farTake = farBudget > kFarBudget
                            ? farBudget
                            : maxi(2 * kFarBudget, mini(24, int(farBacklog / 8)));
    // -- THE FAR RING WAITS FOR ITS COMPACTIONS, IT DOES NOT FORCE THEM ----
    //
    // (2026-10-06 hitch pass, user: "I want a smooth 80-90 fps ... investigate
    // hitching while walking and running".) Walking at 3820x1990 the worst
    // frame was 116-128 ms, every run, a few seconds in: the far ring adopting
    // up to 24 builds a frame pushed the uncompacted structures past the hard
    // valve (576 MB), and the valve's drainCompactions(true) waited for the
    // GPU and compacted the whole backlog on one frame. So while a frame is
    // on screen (not a hop, not the load) the PRODUCER backs off instead: over
    // budget only four far chunks a frame, and past half the hard margin none,
    // with a bounded drain -- no GPU wait -- in their place. The finished
    // meshes wait in the mesher's queue; the hard valve stays as the backstop.
    int farTakeNow = farTake;
    // THE FAR RING TAKES WHAT THE BUDGET HAS LEFT (see kBuildTrisFrame): a far
    // chunk is ~10-20 k triangles, and one a frame always goes
    // -- ...COUNTING THIS FRAME'S NEAR BATCH, AND NOT ON TOP OF IT AT ALL (2026-10-08,
    //    the 1% lows: "Im interest and fixing the lowest frames") ----------------------
    // The near batch is built further down (adoptMany), so buildTrisFrame_ did not
    // hold it yet and the far ring took up to 13 chunks on top of a 100-230 k one:
    // on the slowest 1% of frames the near adopt was +2.0 ms of GPU and the far ring
    // +1.2 beside it. Now its triangles count, and a frame that adopts a near chunk
    // takes no far chunk unless the far backlog is past kFarStackOk (one heavy build
    // a frame). V2_ONE_HEAVY=0 is the old stacking, for A/B.
    static const bool kOneHeavy = !(std::getenv("V2_ONE_HEAVY") && std::atoi(std::getenv("V2_ONE_HEAVY")) == 0);
    constexpr size_t kFarStackOk = 48;
    const size_t nearBatchTris = kOneHeavy ? batchTris : 0;
    if (buildBudget == 2 && farBudget <= kFarBudget && !buildBudgetOff()) {
        const size_t used = buildTrisFrame_ + nearBatchTris;
        const size_t left = used < buildTrisCap() ? buildTrisCap() - used : 0;
        farTakeNow = std::max(1, std::min(farTakeNow, int(left / 15000)));
    }
    if (kOneHeavy && inFrameStream_ && !batch.empty() && farBacklog < kFarStackOk) farTakeNow = 0;
    if (buildBudget == 2 && farBudget <= kFarBudget) {
        const size_t unc = uncompactedBytes();
        if (unc >= kUncompactedBudget + kValveHardOver / 2) {
            farTakeNow = 0;
            ++prof_.farHeld;
            const auto lpv = std::chrono::steady_clock::now();
            if (drainCompactions(false, kValveDrainItems)) changed = true;
            lpValve = lpMs(lpv);
        } else if (unc >= kUncompactedBudget) {
            farTakeNow = mini(farTake, 4);
        }
    }
    std::vector<ChunkBuild> farBatch;
    const auto lpf = std::chrono::steady_clock::now();
    // THE STALE ONES OUT FIRST, in one pass, and freed a few a frame -- see
    // ChunkMesher::sweepFar. (A hop and the load free them at once: no frame to keep.)
    {
        const size_t before = farGraveyard_.size();
        mesher_.sweepFar(farGraveyard_, [&](const ChunkBuild &c) {
            const auto w = farWanted_.find(chunkKey(c.cx, c.cz));
            return w == farWanted_.end() || w->second != c.lodStep;
        });
        for (size_t i = before; i < farGraveyard_.size(); ++i) {
            const ChunkBuild &c = farGraveyard_[i];
            const auto rq = farRequested_.find(chunkKey(c.cx, c.cz));
            if (rq != farRequested_.end() && rq->second == c.lodStep) farRequested_.erase(rq);
            ++prof_.farDropped;
        }
        // FREED OFF THE MAIN THREAD: sixteen a frame was still 5-12 ms -- handing a far
        // chunk's mesh back to the heap is the cost -- so a batch goes to a thread of
        // its own to be destroyed there (nothing else holds them: they are moved-out
        // results nobody adopted)
        if (!farGraveyard_.empty() && (!inFrameStream_ || farGraveyard_.size() >= 8 || (frameNo_ & 31u) == 0u)) {
            std::thread([dead = std::move(farGraveyard_)]() mutable { dead.clear(); }).detach();
            farGraveyard_ = std::vector<ChunkBuild>();
        }
    }
    int lpFarIters = 0, lpFarDrops = 0;
    const size_t lpFarQ = farBacklog;
    while (farDue && int(farBatch.size()) < farTakeNow && mesher_.takeFarNearest(&b, cx, cz)) {
        ++lpFarIters;
        const long long k = chunkKey(b.cx, b.cz);
        const auto rq = farRequested_.find(k);
        if (rq != farRequested_.end() && rq->second == b.lodStep) farRequested_.erase(rq);
        const auto w = farWanted_.find(k);
        if (w == farWanted_.end() || w->second != b.lodStep) { ++prof_.farDropped; ++lpFarDrops; continue; }  // moved on
        if (farInner_.count(k) && chunks_.count(k)) {   // the detail beat it
            farInner_.erase(k);
            farWanted_.erase(w);
            continue;
        }
        farBatch.push_back(std::move(b));
        ++prof_.farAdopted;
    }
    lpFarTake = lpMs(lpf);
    // (adopted below, after the take timer -- see there)
    prof_.takeMs +=
        std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - tk).count();
    lastAdopted_ = batch.size();
    const size_t uNear = batch.size(), uFar = farBatch.size();
    ul(2);
    if (!batch.empty()) {
        FALCOR_PROFILE(ctx_, "near");
        adoptMany(std::move(batch));
        changed = true;
    }
    ul(3);
    // The far ring's adopt, OUTSIDE the take timer so `take` in the profile
    // stays the queue and nothing else. Its BLAS time lands in `blas`.
    // V2_FILL_LOG=1: one line per frame that adopts, with the distances in
    // chunks -- the only way to SEE the order the world fills in, headless.
    static const bool kFillLog = std::getenv("V2_FILL_LOG") != nullptr;
    if (kFillLog && (lastAdopted_ > 0 || !farBatch.empty())) {
        // ...and the two queues behind it: finished but not yet adopted (the
        // main thread's budget is the limit) vs still meshing (the workers are)
        // (+ the blades still queued behind their ground -- see tickChunkGrass)
        std::printf("FILL %llu near %zu ready %zu meshing %zu blades %zu far", (unsigned long long)frameNo_,
                    size_t(lastAdopted_), mesher_.doneCount(false), mesher_.inFlightNear(), grassQ_.size());
        for (const ChunkBuild &fb : farBatch) {
            const int dx = fb.cx - cx, dz = fb.cz - cz;
            std::printf(" %.1f", std::sqrt(float(dx * dx + dz * dz)));
        }
        std::printf("\n");
    }
    if (!farBatch.empty()) {
        FALCOR_PROFILE(ctx_, "far");
        adoptFar(std::move(farBatch));
        changed = true;
    }
    changed |= updateHorizon(cx, cz, changed);
    ul(4);
    // Only worth a pass when something could have changed what lingers.
    if (lastAdopted_ > 0 || !farBatch.empty() || lingerCheck_) {
        lingerCheck_ = false;
        changed |= settleLingering();
    }

    // Deferred while priming: the top-level structure is rebuilt WHOLE
    // every time it changes, so doing it once per batch of adopted chunks
    // meant hundreds of full rebuilds to reach the same state one rebuild
    // at the end would have produced.
    ul(5);
    // ...and last frames' chunks get their blades -- see Chunk::grassBlas --
    // after the adoption, out of what the frame's build budget has left
    {
        FALCOR_PROFILE(ctx_, "blades");
        const auto lpb = std::chrono::steady_clock::now();
        if (tickChunkGrass()) changed = true;
        lpBlades = lpMs(lpb);
    }
    // -- COMPACTION RIDES ALONG (2026-10-06 1% lows pass) -----------------
    // A compacted structure has a new address, so every drain that compacts
    // anything costs a WHOLE TLAS rebuild -- 2-14 ms of main thread, and it
    // ran every frame there was a backlog, on top of the rebuilds the
    // adoptions already asked for (~1,000 rebuilds in a 2,280-frame run). So
    // in frame it drains only when this frame rebuilds anyway, or every 8th
    // frame (taking 8), or when the backlog passes half its budget; the load
    // and a hop drain every call as before.
    {
        static const bool everyFrame = std::getenv("V2_DRAIN_EVERY") != nullptr;   // the old way, for A/B
        const bool due = everyFrame || !inFrameStream_ || changed || (frameNo_ % 8u) == 0u ||
                         uncompactedBytes() >= kUncompactedBudget / 2;
        if (due) {
            FALCOR_PROFILE(ctx_, "compact");
            const auto lpc = std::chrono::steady_clock::now();
            const int take = (inFrameStream_ && !changed && !everyFrame) ? kDrainPerFrame * 4 : kDrainPerFrame;
            if (drainCompactions(false, take)) changed = true;
            lpCompact = lpMs(lpc);
        }
    }
    // THE SLABS KEPT COMPACT while a frame is on screen -- see World::defragAs. It
    // moves structures only on a frame that rebuilds the TLAS anyway (the far ring's
    // rule): moving on its own forced ~130 extra rebuilds a run.
    if (inFrameStream_) {
        FALCOR_PROFILE(ctx_, "defrag");
        const auto lpd = std::chrono::steady_clock::now();
        defragAs(changed && rebuildTop);
        lpDefrag = lpMs(lpd);
    }
    if (changed && rebuildTop) rebuildTlas();
    ul(6);

    // Close the frame's recording and put a fence value behind it. This is
    // a submit and NOT a wait: it costs a driver call, and it is what makes
    // "has the device finished with this buffer" answerable next frame
    // without anybody stopping to ask.
    // (TRIED 2026-10-08 and measured no better: leaving the builds in the frame's one
    //  submission and signalling at the next frameMark. Two interleaved pairs, running
    //  in the pines: wall p99 23.1/23.5 ms against 22.9/22.9 split, and the "stream"
    //  scope's unaccounted 2-4 ms was there either way -- it is not the device idling
    //  between two submissions.)
    if (recorded_) {
        ctx_->submit(false);
        ctx_->signal(fence_.get(), epoch_);
        ++epoch_;
        recorded_ = false;
        ++submitsSinceFrame_;
        endDeviceFrameIfDue();
    }
    ul(7);
    if (uprof) {
        const double tot = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - uT0).count();
        if (tot > 10.0)
            std::printf("  uprof    update %.1f ms: fence %.1f  compact %.1f  pools+rering+take %.1f  "
                        "adopt %zu: %.1f  far %zu: %.1f  linger %.1f  tlas %.1f  submit %.1f  [pools %.1f rering %.1f stages %.1f take %.1f | blades %.1f compact %.1f defrag %.1f | far valve %.1f take %.1f (%d taken, %d dropped, %zu queued) | blade rec %.1f up %.1f]\n",
                        tot, uLap[0], uLap[1], uLap[2], uNear, uLap[3], uFar, uLap[4], uLap[5], uLap[6],
                        uLap[7], lpPools, lpRering, lpStages, lpTake, lpBlades, lpCompact, lpDefrag, lpValve, lpFarTake, lpFarIters, lpFarDrops, lpFarQ, bladeRecMs_,
                        bladeUpMs_);
    }
    return changed;
}

void World::groundPatch(int16_t *out, int n, int i0, int j0, int step, int ri0,
                     int rj0, int ri1, int rj1) const {
    TerrainMemo memo;
    long long haveKey = 0;
    bool have = false;
    std::shared_ptr<const ChunkEdits> ce;
    // THE TOP OF ONE COLUMN, WITH ITS OWN CHUNK'S EDITS.
    //
    // ITS OWN, WHICH IT WAS NOT. The cell scan below walks up to `step`
    // voxels past the sampled column and read the SAMPLE's edit map the
    // whole way, so every column of the cell that crossed a chunk boundary
    // was asked the wrong map: ce->voxel came back false, the scan stopped
    // at once, and the generated height -- the ground as it was before
    // anybody dug -- was reported for a column that may have a shaft in it.
    // Within `step` voxels of a chunk seam, that is a pit the solver cannot
    // see, which is the phantom lid this whole function exists to remove.
    //
    // The one-entry cache is what made the old code want a single fetch:
    // EditStore::get takes a lock. A cell is walked in row-major order, so
    // a cache of one turns the 4 x 4 into one or two fetches, and the
    // common case -- a world nobody has dug in -- is a null every time.
    // WHICH CHUNK'S EDITS COVER THIS COLUMN, through the one-entry cache.
    // Split out of topAt so the question "has anything here been dug at
    // all" can be asked WITHOUT evaluating the terrain -- see the skip in
    // the loop below, which is the whole of this function's cost.
    auto editsFor = [&](int qi, int qj) -> const std::shared_ptr<const ChunkEdits> & {
        const int qcx = floorDiv(qi, CHUNK_VOX), qcz = floorDiv(qj, CHUNK_VOX);
        const long long k = chunkKey(qcx, qcz);
        if (!have || k != haveKey) {
            ce = mesher_.edits.get(qcx, qcz);
            haveKey = k;
            have = true;
        }
        return ce;
    };
    // ...AND THE TOP OF A COLUMN WHOSE GENERATED HEIGHT IS ALREADY KNOWN.
    // It was computed inside here before, which meant every caller that
    // also needed the generated height -- and both of them do -- paid for
    // several octaves of noise twice over the same column.
    auto topWith = [&](int qi, int qj, int gh) {
        const std::shared_ptr<const ChunkEdits> &e = editsFor(qi, qj);
        if (!e) return gh;
        int y = gh;
        for (int d = 0; d < kUndermineDepthVox; ++d, --y) {
            uint8_t m = mat::AIR;
            if (!e->voxel(qi, qj, y, &m) || m != mat::AIR) break;
        }
        return y;
    };
    // The cell range that overlaps the rect. A cell `i` covers world voxels
    // [i0 + i*step, i0 + i*step + step - 1], so it is in if its far edge
    // reaches ri0 and its near edge does not pass ri1. Clamped, and empty
    // when the rect misses the patch entirely.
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
    for (int j = cj0; j <= cj1; ++j)
        for (int i = ci0; i <= ci1; ++i) {
            const int wi = i0 + i * step, wj = j0 + j * step;
            const int h = terrain.heightVox(wi, wj, memo);
            // -- THE LOWEST GROUND IN THE CELL, NOT THE GROUND AT ONE
            //    CORNER OF IT (user 2026-09-14: "digging up dirt seems to
            //    teleport the chunks to the surface") ------------------
            //
            // THE PATCH IS SAMPLED EVERY `step` VOXELS AND A DIG IS THREE
            // ACROSS. At step 4 a pit is narrower than the spacing, so the
            // sampled columns walk straight past it and the solver keeps a
            // flat lid over a hole that is plainly there -- which is the
            // exact fault the note above this function says was FIXED. It
            // was fixed for the column that happens to be sampled and for
            // no other.
            //
            // It only started throwing things when the dirt got five
            // voxels deeper: a soil pit used to bottom out on stone within
            // half a metre, which is inside updateDebris' own 0.5 m of
            // slack, and now it is over a metre. A chip born a metre under
            // a phantom floor is ejected through it.
            //
            // SO THE CELL'S MINIMUM, and only where an edit actually is.
            // The scan is step*step columns of an edit map that is empty
            // almost everywhere -- `ce` is null for every chunk nobody has
            // dug in, which is nearly all of them -- so the common case
            // costs one null test more than it did.
            //
            // MINIMUM RATHER THAN THE SAMPLE, because the two ways of being
            // wrong are not equal: a floor that is too LOW lets a body fall
            // into a pit it could have rested beside, and a floor that is
            // too HIGH throws it out of a pit it is standing in. Only one
            // of those looks like teleporting.
            int y = topWith(wi, wj, h);
            // -- THE CELL'S MINIMUM, BUT ONLY WHERE SOMETHING WAS DUG ----
            //
            // (user 2026-09-15: "when the life dies and turns red, it clips
            // straight through the ground".)
            //
            // THE MINIMUM WAS TAKEN OVER EVERY CELL AND THAT IS WHY BODIES
            // SANK. This scan exists for one thing: a pick bite is 3 voxels
            // and the samples are 4 apart, so a pit can fall between them
            // and the solver keeps a lid over a hole that is plainly there.
            // Natural ground has no such problem -- the samples describe it
            // exactly -- but taking the minimum anyway hands back the
            // LOWEST corner of every cell, which on a slope is the bottom
            // of a 0.4 m step. MEASURED: a corpse resting on a hillside sat
            // 0.42 m inside it, which is most of the animal.
            //
            // So a neighbour only counts if it has actually been DUG --
            // its edited top is below what the generator says. That keeps
            // the pit, which is the whole point, and leaves every slope in
            // the world alone.
            // -- AND IT IS SKIPPED WHERE NOTHING HAS BEEN DUG ----------
            //
            // (user 2026-09-15: "can you investigate hitching in the game
            // ... just as im walking around the environment its hitching".)
            //
            // THIS SCAN WAS THE HITCH, AND FOR UNDUG GROUND IT WAS PROVABLY
            // DEAD WORK. A neighbour only counts if its top is BELOW what
            // the generator says -- the test two lines down -- and where
            // there are no edits, topWith returns exactly the generated
            // height. So the branch could never be taken; it simply
            // evaluated the terrain first and then threw the answer away.
            //
            // Fifteen neighbours on each of 25,600 samples is 384,000
            // octave-noise evaluations per rebuild, all of it for the rare
            // cell with a pit in it. MEASURED on the frame the player
            // crosses the patch boundary, which is the whole of the fault:
            //
            //     sampling the patch   65.8 ms      the PhysX cook   0.25 ms
            //
            // -- that is four dropped frames at 60 fps, every time, and the
            // old note above ("costs one null test more than it did") was
            // describing the null test it does AFTER the noise rather than
            // instead of it.
            //
            // THE FOUR CORNERS, because a cell may straddle a chunk seam
            // and it is the CHUNK that owns an edit map. Clean chunks --
            // which is nearly every chunk in the world, for ever -- answer
            // this in four integer divisions and a cached pointer test.
            // ...AND AGAINST THE EDITED BOX, NOT MERELY THE CHUNK. Asking
            // "has this chunk any edits" turned the sweep back on for every
            // cell of a chunk the moment one hoe bite landed in it -- see
            // ChunkEdits::touchesRect, which records what that measured.
            // A cell is 4x4 voxels and a chunk is hundreds of them, so the
            // box is the difference between sweeping the bite and sweeping
            // the wood around it.
            const int wi1 = wi + step - 1, wj1 = wj + step - 1;
            auto dugNear = [&](int qi, int qj) {
                const std::shared_ptr<const ChunkEdits> &e = editsFor(qi, qj);
                return e && e->touchesRect(wi, wj, wi1, wj1);
            };
            const bool anyDug = dugNear(wi, wj) || dugNear(wi1, wj) || dugNear(wi, wj1) ||
                                dugNear(wi1, wj1);
            if (anyDug)
                for (int dj = 0; dj < step; ++dj)
                    for (int di = 0; di < step; ++di) {
                        if (!di && !dj) continue;
                        const int qi = wi + di, qj = wj + dj;
                        // -- THE CHEAP HALF FIRST, AND IT IS WHY TILLING
                        //    HITCHED (user 2026-09-17: "when tilling the
                        //    land, the terrain glitches out").
                        //
                        // `anyDug` above turns this scan on for a whole
                        // CHUNK, and a till makes a chunk dirty for as long
                        // as the bed lasts -- so every ground-patch rebuild
                        // near tilled earth paid the full fifteen-neighbour
                        // sweep again, and the hoe sets groundDirty_ on
                        // every swing. MEASURED, walking while tilling:
                        // worst frame 68.5 ms with 25-42 ms of it in the
                        // physics rebuild, against 26-33 ms for the same
                        // walk without the hoe.
                        //
                        // AND IT WAS DEAD WORK, for the same reason the
                        // skip above was. This loop can only lower `y` when
                        // a column's EDITED top is under its generated one,
                        // which needs an edit entry in that column -- and a
                        // column with no edit span has none by definition.
                        // So the span is asked first: a hash lookup against
                        // a map that is empty for all but the eighty-one
                        // columns a bite actually turned, while heightVox
                        // under it is several octaves of noise.
                        //
                        // A TILL CANNOT FALL BETWEEN THE SAMPLES ANYWAY --
                        // it is twenty-eight voxels across and they are four
                        // apart -- so the sweep never had anything to find
                        // there. The narrow pick bite this scan exists for
                        // still works: its columns carry spans.
                        const std::shared_ptr<const ChunkEdits> &qe = editsFor(qi, qj);
                        if (!qe) continue;
                        if (qe->col.find(ChunkEdits::ckey(qi, qj)) == qe->col.end()) continue;
                        // ONCE, and used for both questions below. It was
                        // evaluated twice: once inside topAt and again for
                        // the dug test.
                        const int qh = terrain.heightVox(qi, qj, memo);
                        const int qy = topWith(qi, qj, qh);
                        if (qy >= y) continue;
                        // Dug, or merely lower ground? The generator answers
                        // for nothing anybody has touched.
                        if (qy >= qh) continue;
                        y = qy;
                    }
            // Higher ground inside the cell is not what this is looking
            // for: the minimum is the floor, and a rise within one cell is
            // the patch's own coarseness and was always there.
            //
            // `h` used to be dead here -- computed, then `(void)h` -- while
            // topAt evaluated the very same column again a line later. It
            // is the sample's generated height and it now feeds both the
            // column's own top and nothing else needs asking twice.
            out[size_t(i) + size_t(j) * size_t(n)] = int16_t(y);
        }

    // -- WIDENING THE PIT WAS TRIED, MEASURED, AND TAKEN OUT AGAIN ------
    //
    // The minimum above is what this function says it is: the lowest ground
    // in the cell. A pit narrower than the sample spacing is therefore a
    // DIMPLE -- one sample down, its neighbours still at the surface -- and
    // the fix that suggests itself is to spread the depression onto those
    // neighbours so the hole has a flat bottom a body can rest on.
    //
    // IT WAS WRITTEN AND IT MADE THINGS WORSE. Dilating by one sample makes
    // the smallest possible hole 1.2 m wide in the solver, and everything
    // that digs at the SURFACE leaves its spoil lying inside that radius:
    // measured with --soil-test, a chip set down 0.4 m from a pit sank 2.19
    // m into ground that was plainly still there, and one 1.6 m away sank a
    // third of a metre. That is what "digging dirt voxels is very glitchy"
    // looks like, and a pick working underground never shows it.
    //
    // AND IT WAS NOT BUYING ANYTHING. The shaft ejection it was written for
    // is fixed by the BACKSTOP alone -- see the footprint probe in
    // updateDebris, which is what actually stopped a chip being teleported
    // to the rim. With the dilation removed --shaft-test still leaves the
    // spoil 4.3 m down, and --soil-test's chips rest on the surface at
    // every distance. Two measurements, one line of code, and the line is
    // the one that had to go.
}

int World::dropScatterUndermined(Physics &ph, const Vec3 &at, float radiusM, double nowMs) {
    if (!ph.available()) {
        if (undermineLog) std::printf("  [under] SKIPPED -- no physics\n");
        return 0;
    }
    const float span = radiusM + 2.0f;
    if (undermineLog)
        std::printf("  [under] called at (%.2f, %.2f, %.2f) span %.2f\n", double(at.x),
                    double(at.y), double(at.z), double(span));
    const int x0 = floorDiv(int(std::floor((at.x - span) / VOXEL_M)), CHUNK_VOX);
    const int x1 = floorDiv(int(std::floor((at.x + span) / VOXEL_M)), CHUNK_VOX);
    const int z0 = floorDiv(int(std::floor((at.z - span) / VOXEL_M)), CHUNK_VOX);
    const int z1 = floorDiv(int(std::floor((at.z + span) / VOXEL_M)), CHUNK_VOX);
    TerrainProbe probe(&terrain, &mesher_.edits);
    const float r2 = span * span;
    int dropped = 0;
    for (int cz = z0; cz <= z1; ++cz)
        for (int cx = x0; cx <= x1; ++cx) {
            const long long key = chunkKey(cx, cz);
            auto it = chunks_.find(key);
            if (it == chunks_.end()) continue;
            Chunk &c = it->second;
            for (size_t i = 0; i < c.decorAt.size() && i < c.decorDesc.size(); ++i) {
                const DecorAt &q = c.decorAt[i];
                // -- THE CAP TOO, WHICH IT NEVER WAS ------------------
                //
                // (user 2026-09-16: "the terrain glitches out" -- this is
                // the half of that report which is not the hoe.)
                //
                // FLOWER, CAP AND CONE ARE ONE SET EVERYWHERE ELSE. Both
                // scatterShownNear and hideScatterOn test
                // `kind != 2 && kind != 3 && kind != 4`, and this one line
                // left the CAP out -- so a mushroom whose ground was dug
                // away stayed hanging in the air, and NOTHING FLOATS is the
                // rule this engine has been told twice.
                //
                // IT HID BEHIND THE MISMATCH. --soil-test counts what is
                // still drawn with scatterShownNear, which DOES include the
                // cap, so the failure read as "a flower did not fall" and
                // the flower code looked correct because it was. What gave
                // it away was the diagnostic staying silent: the item was
                // being skipped before the support test ever ran.
                if (q.kind != 2 && q.kind != 3 && q.kind != 4) continue;
                if (!c.decorDesc[i].instanceMask) continue;   // already down or hidden
                const float dx = q.midX() - at.x, dz = q.midZ() - at.z;
                if (dx * dx + dz * dz > r2) continue;
                // IS THERE ANYTHING UNDER IT. The placement's y is the
                // model's own bottom, so the ground is the voxel below --
                // and three voxels of slack, because a stamp sits in the
                // first air cell above a surface that a slope can put half
                // a voxel either way.
                const int qi = int(std::floor(q.midX() / VOXEL_M));
                const int qj = int(std::floor(q.midZ() / VOXEL_M));
                const int qy = int(std::floor(q.y / VOXEL_M));
                bool held9 = false;
                int heldBy = 0, heldAt = 0;
                for (int d = 1; d <= 3 && !held9; ++d)
                    if (probe.material(qi, qj, qy - d) != mat::AIR) {
                        held9 = true;
                        heldBy = int(probe.material(qi, qj, qy - d));
                        heldAt = d;
                    }
                if (held9) {
                    if (undermineLog)
                        std::printf("  [under]   HELD kind %d at vox (%d,%d,%d) by material "
                                    "%d, %d below\n",
                                    int(q.kind), qi, qj, qy, heldBy, heldAt);
                    continue;
                }
                // ---- it is standing on nothing: down it goes ----------
                const ModelTemplate &t = templateFor(q.kind, int(q.index));
                c.decorDesc[i].instanceMask = 0;
                markFelled(c, key, int(i));
                ++dropped;
                if (undermineLog)
                    std::printf("  [under]   DROPPED kind %d slot %d, mask now %u\n",
                                int(q.kind), int(i),
                                unsigned(c.decorDesc[i].instanceMask));
                if (t.volume.empty() || t.sx <= 0) continue;   // hidden, at least
                const int n = maxi(maxi(t.sx, t.sy), t.sz);
                std::vector<uint8_t> cube(size_t(n) * size_t(n) * size_t(n), mat::AIR);
                const int ox = (n - t.sx) / 2, oy = (n - t.sy) / 2, oz = (n - t.sz) / 2;
                for (int y = 0; y < t.sy; ++y)
                    for (int z = 0; z < t.sz; ++z)
                        for (int x = 0; x < t.sx; ++x) {
                            const uint8_t v = t.volume[size_t(x) + size_t(z) * size_t(t.sx) +
                                                       size_t(y) * size_t(t.sx) * size_t(t.sz)];
                            if (v == mat::AIR) continue;
                            cube[size_t(x + ox) + size_t(z + oz) * size_t(n) +
                                 size_t(y + oy) * size_t(n) * size_t(n)] = v;
                        }
                // AT ITS OWN MIDDLE, and with no throw on it: this is
                // something losing its footing, not something being hit.
                const Vec3 mid(q.midX(), q.y + 0.5f * float(t.sy) * VOXEL_M, q.midZ());
                const Vec3 still{0.0f, 0.0f, 0.0f};
                const Vec3 spin{jitter(1.4f), jitter(1.4f), jitter(1.4f)};
                spawnDebris(ph, cube, n, mid, still, spin, nowMs, 0.0f, nullptr, kDebrisSoft);
            }
        }
    if (dropped) rebuildTlas();
    return dropped;
}

void World::collidersNear(Vec3 p, float reach, std::vector<Solid> *out, bool withToolOnly) const {
    out->clear();
    const float span = reach + 8.0f;
    const int x0 = floorDiv(int(floorf((p.x - span) / VOXEL_M)), CHUNK_VOX);
    const int x1 = floorDiv(int(floorf((p.x + span) / VOXEL_M)), CHUNK_VOX);
    const int z0 = floorDiv(int(floorf((p.z - span) / VOXEL_M)), CHUNK_VOX);
    const int z1 = floorDiv(int(floorf((p.z + span) / VOXEL_M)), CHUNK_VOX);
    for (int cz = z0; cz <= z1; ++cz)
        for (int cx = x0; cx <= x1; ++cx) {
            auto it = chunks_.find(chunkKey(cx, cz));
            if (it == chunks_.end()) continue;
            for (const Solid &s : it->second.solids) {
                if (s.toolOnly && !withToolOnly) continue;
                // -- ON THE MODEL, NOT ON THE TRUNK ---------------------
                //
                // This tested s.cx/s.hx, which for a pine is a 60 cm trunk
                // and for the tree is nothing like the truth. Every caller
                // that goes on to ask solidAtWorld is asking about the
                // VOXELS -- crowns, branches, a boulder's overhang -- so a
                // gather that measured the collider handed them a list
                // with the answer already left out of it. See
                // solidWorldBox.
                //
                // IT COSTS ALMOST NOTHING WHERE IT MATTERS LEAST. The
                // wide gathers (115 m for the birds and the bunnies) are
                // dominated by `reach`, so their lists barely change; the
                // 2.8 m gather a butterfly makes round itself is the one
                // that grows, and that one was wrong.
                float bx = 0.0f, bz = 0.0f, bhx = 0.0f, bhz = 0.0f;
                solidWorldBox(s, VOXEL_M, &bx, &bz, &bhx, &bhz);
                if (fabsf(bx - p.x) < reach + bhx && fabsf(bz - p.z) < reach + bhz)
                    out->push_back(s);
            }
        }
}

int World::ghostColliders(bool verbose) {
    int found = 0;
    for (auto &kv : chunks_) {
        Chunk &c = kv.second;
        for (const Solid &sl : c.solids) {
            if (sl.hx <= 0.0f || sl.hz <= 0.0f) continue;   // already dropped
            if (sl.decorSlot < 0 || size_t(sl.decorSlot) >= c.decorDesc.size()) continue;
            const bool hidden = !c.decorDesc[size_t(sl.decorSlot)].instanceMask;
            // -- TWO SHAPES OF THE SAME FAULT --------------------------
            //
            //    HIDDEN: nothing is drawn at a live collider.
            //
            //    NO VOXELS: the collider is live and DRAWN, but carries no
            //    volume -- and Player::blocked falls through to touches(),
            //    which is the ELLIPSE inscribed in hx/hz. That stops the
            //    player on a circle drawn round the model instead of on
            //    its voxels, so a thin trunk blocks a body standing in
            //    clear air beside it. Both read as an invisible barrier
            //    and only one of them is a hidden instance, which is why
            //    the first version of this check found nothing.
            const bool ghostBox = sl.vol == nullptr;
            if (!hidden && !ghostBox) continue;
            ++found;
            if (verbose && found <= 12)
                std::printf("  GHOST    chunk %lld slot %d  at %.1f, %.1f  "
                            "half %.2f x %.2f  top %.1f  kind %d  %s%s\n",
                            (long long)kv.first, int(sl.decorSlot), sl.cx, sl.cz, sl.hx,
                            sl.hz, sl.top, sl.modelKind,
                            hidden ? "HIDDEN" : "drawn",
                            ghostBox ? "  NO VOXELS -> ellipse blocking" : "");
        }
    }
    if (verbose)
        std::printf("  ghosts   %d collider(s) with nothing drawn at them\n", found);
    std::fflush(stdout);
    return found;
}

void World::decorNear(int kind, Vec3 p, float reach, std::vector<Vec3> *out) const {
    out->clear();
    const float span = reach + 8.0f;
    const int x0 = floorDiv(int(floorf((p.x - span) / VOXEL_M)), CHUNK_VOX);
    const int x1 = floorDiv(int(floorf((p.x + span) / VOXEL_M)), CHUNK_VOX);
    const int z0 = floorDiv(int(floorf((p.z - span) / VOXEL_M)), CHUNK_VOX);
    const int z1 = floorDiv(int(floorf((p.z + span) / VOXEL_M)), CHUNK_VOX);
    for (int cz = z0; cz <= z1; ++cz)
        for (int cx = x0; cx <= x1; ++cx) {
            auto it = chunks_.find(chunkKey(cx, cz));
            if (it == chunks_.end()) continue;
            const Chunk &c = it->second;
            for (size_t i = 0; i < c.decorAt.size() && i < c.decorDesc.size(); ++i) {
                const DecorAt &q = c.decorAt[i];
                if (int(q.kind) != kind) continue;
                if (!c.decorDesc[i].instanceMask) continue;
                if (fabsf(q.x - p.x) > reach || fabsf(q.z - p.z) > reach) continue;
                out->push_back(Vec3(q.x, q.y, q.z));
            }
        }
}

bool World::nearestFruit(int index, const Vec3 &p, float reach, Vec3 *at) const {
    if (fruit_.empty()) return false;
    float best = 1e30f;
    const float r2 = reach * reach;
    const float span = reach + 8.0f;
    const int x0 = floorDiv(int(floorf((p.x - span) / VOXEL_M)), CHUNK_VOX);
    const int x1 = floorDiv(int(floorf((p.x + span) / VOXEL_M)), CHUNK_VOX);
    const int z0 = floorDiv(int(floorf((p.z - span) / VOXEL_M)), CHUNK_VOX);
    const int z1 = floorDiv(int(floorf((p.z + span) / VOXEL_M)), CHUNK_VOX);
    for (int cz = z0; cz <= z1; ++cz)
        for (int cx = x0; cx <= x1; ++cx) {
            auto it = chunks_.find(chunkKey(cx, cz));
            if (it == chunks_.end()) continue;
            const Chunk &c = it->second;
            for (size_t i = 0; i < c.decorAt.size() && i < c.decorDesc.size(); ++i) {
                const DecorAt &q = c.decorAt[i];
                if (q.kind != 6 || int(q.index) != index) continue;
                if (!c.decorDesc[i].instanceMask) continue;
                const float dx = q.midX() - p.x, dz = q.midZ() - p.z;
                const float d = dx * dx + dz * dz;
                if (d > r2 || d >= best) continue;
                best = d;
                if (at) {
                    const ModelTemplate &mt = templateFor(6, int(q.index));
                    *at = Vec3(q.midX(), q.y + 0.5f * float(mt.sy) * VOXEL_M, q.midZ());
                }
            }
        }
    return best < 1e29f;
}

void World::reloadWorld() {
    mesher_.edits.clear();
    farInner_.clear();
    for (auto it = chunks_.begin(); it != chunks_.end();) {
        pool_.release(it->second.triOffset, it->second.tris);
        releaseChunkGrass(it->second);
        releaseGrass(it->second);
        it = chunks_.erase(it);
    }
    grassQ_.clear();
    for (auto it = far_.begin(); it != far_.end();) {
        pool_.release(it->second.triOffset, it->second.tris);
        it = far_.erase(it);
    }
    farTris_ = 0;
    farWanted_.clear();
    farRequested_.clear();
    clearGrassStages();   // chunks held back for their grass belong to the world going
    wanted_.clear();
    requested_.clear();
    urgent_.clear();
    // ...and the ring has to be re-drawn rather than assumed unchanged: it
    // short-circuits on the player not having moved, and on a reload he has
    // not.
    primed_ = false;
    groundDirty_ = true;
}

void World::finishPrime(Vec3 camPos) {
    // -- THE DETAIL ONLY (2026-09-27, "can you speed up the loading") ----
    // The far ring used to be primed too: 2,292 more chunks, every one a
    // main-thread BLAS, before the first frame. It is scenery behind haze,
    // so it now streams in over the first second or two at the backlog
    // rate (up to 24 a frame), nearest first -- the world visibly grows
    // outward from the player rather than making them wait for it.
    while (mesher_.inFlightNear() > 0 || !requested_.empty()) {
        // No cap worth the name here and no top-level rebuild: nothing is
        // being displayed yet, so the only thing that matters is draining
        // the queue as fast as the workers can fill it. 48 at a time keeps
        // the uncompacted structures held simultaneously well inside video
        // memory.
        if (!update(camPos, 48, false))
            std::this_thread::sleep_for(std::chrono::milliseconds(1));
    }
    // Nothing may still be waiting to be compacted when the first frame is
    // drawn: those entries are holding an uncompacted structure each, and
    // the whole ring's worth would not fit.
    drainCompactions(true);
    rebuildTlas();
    mesher_.setNearFirst(false);
}

}  // namespace v2
