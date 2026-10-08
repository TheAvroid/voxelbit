// ---------------------------------------------------------------------------
// world_far.cpp -- World's the far ring, the horizon, colliders and instance placement.
//
// The BODIES only. World is declared in world/world.h, which keeps every
// member, every comment and every default argument -- read that first.
// tools/outline.py moved the long bodies here on 2026-10-04, so an edit to one
// of them recompiles this file instead of the whole engine.
// ---------------------------------------------------------------------------
#include "world/world.h"

namespace v2 {

bool World::reringFar(int cx, int cz) {
    const int R = nearRadius();
    const int F = farChunks;
    farWanted_.clear();
    farInner_.clear();
    if (F > R) {
        const int inner = maxi(0, R - kFarMargin);
        const int in2 = inner * inner, F2 = F * F;
        farWanted_.reserve(discChunks(F) - discChunks(maxi(1, inner)) + 64);
        for (int j = -F; j <= F; ++j)
            for (int i = -F; i <= F; ++i) {
                const int d2 = i * i + j * j;
                if (d2 > F2) continue;
                const long long k = chunkKey(cx + i, cz + j);
                if (d2 <= in2) {
                    // -- A PLACEHOLDER WHERE THE DETAIL IS NOT YET ------------
                    //
                    // (user 2026-09-27: "the terrain needs to load from the
                    // player outwards ... the outer band is loading inwards".)
                    // Measured after a 2.9 km hop: the detail disc fills at two
                    // chunks a frame from the middle -- six seconds -- while the
                    // far ring starts 333 m out, so what you saw was a distant
                    // ring first and the detail closing on it: inwards. Now the
                    // far form fills the INSIDE of the disc too wherever the
                    // detail is missing, it is meshed ahead of the detail (see
                    // ChunkMesher's pick), and settleLingering drops each one
                    // the moment its detail lands. Walking, every inner chunk is
                    // already resident, so this asks for nothing.
                    // Not while priming the load: nothing is on screen until the
                    // whole ring is in, so a placeholder there is thrown away.
                    if (primingBlocking_ || chunks_.count(k)) continue;
                    farInner_.insert(k);
                }
                farWanted_[k] = farStepFor(d2);
            }
    }
    // ...AND THE [G] DESTINATION'S FAR RING, round the prefetch centre --
    // see setPrefetch. Only where the player's own ring does not already
    // want the key.
    if (prefR_ > 0 && prefFar_ && F > prefR_) {
        const int PF = prefFarR();
        const int pin = maxi(0, prefR_ - kFarMargin), pin2 = pin * pin, PF2 = PF * PF;
        for (int j = -PF; j <= PF; ++j)
            for (int i = -PF; i <= PF; ++i) {
                const int d2 = i * i + j * j;
                if (d2 > PF2 || d2 <= pin2) continue;
                const long long k = chunkKey(prefCx_ + i, prefCz_ + j);
                if (!farWanted_.count(k)) farWanted_[k] = farStepFor(d2);
            }
    }

    // HYSTERESIS AT THE BAND EDGE. A chunk within two of the boundary keeps
    // the cell it already has, so crossing one chunk does not re-mesh a
    // whole ring of them twice over -- that churn was half of all far work
    // on a flight, and it queued ahead of chunks that were actually missing.
    for (auto &kv : farWanted_) {
        const auto have = far_.find(kv.first);
        if (have == far_.end() || have->second.step == kv.second) continue;
        const int kcz = int(int32_t(uint32_t(kv.first) & 0x1fffffu) << 11) >> 11;
        const int kcx = int((kv.first ^ (long long)kcz) >> 21);
        const float d = std::sqrt(float((kcx - cx) * (kcx - cx) + (kcz - cz) * (kcz - cz)));
        if (std::fabs(d - float(kFarBand2)) <= 2.0f) kv.second = have->second.step;
    }

    bool changed = false;
    for (auto it = far_.begin(); it != far_.end();) {
        // ...AND THE OTHER WAY: a far chunk the near disc has taken over is
        // kept until the near chunk is actually resident.
        if (farWanted_.count(it->first) == 0 && wanted_.count(it->first) &&
            !chunks_.count(it->first)) {
            ++it;
            continue;
        }
        if (farWanted_.count(it->first) == 0) {
            pool_.release(it->second.triOffset, it->second.tris);
            farTris_ -= it->second.tris;
            it = far_.erase(it);
            changed = true;
        } else {
            ++it;
        }
    }
    if (farWanted_.empty()) return changed;

    // Nearest first, one batch per cell size.
    struct Ask { int d2, cx, cz, step; };
    std::vector<Ask> order;
    for (int j = -F; j <= F; ++j)
        for (int i = -F; i <= F; ++i) {
            const long long k = chunkKey(cx + i, cz + j);
            const auto w = farWanted_.find(k);
            if (w == farWanted_.end()) continue;
            const auto have = far_.find(k);
            if (have != far_.end() && have->second.step == w->second) continue;
            const auto asked = farRequested_.find(k);
            if (asked != farRequested_.end() && asked->second == w->second) continue;
            order.push_back({i * i + j * j, cx + i, cz + j, w->second});
        }
    if (prefR_ > 0 && prefFar_ && F > prefR_) {
        const int far2 = 4 * F * F;   // behind every one of the player's own
        for (int j = -F; j <= F; ++j)
            for (int i = -F; i <= F; ++i) {
                const long long k = chunkKey(prefCx_ + i, prefCz_ + j);
                const auto w = farWanted_.find(k);
                if (w == farWanted_.end()) continue;
                const int pdx = prefCx_ + i - cx, pdz = prefCz_ + j - cz;
                if (std::abs(pdx) <= F && std::abs(pdz) <= F) continue;   // inside the player's square: asked above
                const auto have = far_.find(k);
                if (have != far_.end() && have->second.step == w->second) continue;
                const auto asked = farRequested_.find(k);
                if (asked != farRequested_.end() && asked->second == w->second) continue;
                order.push_back({far2 + i * i + j * j, prefCx_ + i, prefCz_ + j, w->second});
            }
    }
    std::sort(order.begin(), order.end(),
              [](const Ask &a, const Ask &b) { return a.d2 < b.d2; });
    while (!order.empty()) {
        const int step = order.front().step;
        farAsk_.clear();
        std::vector<Ask> rest;
        for (const Ask &a : order) {
            if (a.step != step) { rest.push_back(a); continue; }
            farRequested_[chunkKey(a.cx, a.cz)] = step;
            farAsk_.push_back({a.cx, a.cz});
        }
        mesher_.requestMany(farAsk_, step);
        order.swap(rest);
    }
    return changed;
}

void World::horizonThread() {
    LodScratch sc;
    for (;;) {
        HorizonJob job;
        {
            std::unique_lock<std::mutex> l(horizon_.work.mu);
            horizon_.work.cv.wait(l, [&] { return horizon_.work.quit || !horizon_.work.jobs.empty(); });
            if (horizon_.work.quit) return;
            // nearest first: the list is short (hundreds), a scan is nothing
            size_t best = 0;
            for (size_t k = 1; k < horizon_.work.jobs.size(); ++k)
                if (horizon_.work.jobs[k].d2 < horizon_.work.jobs[best].d2) best = k;
            job = horizon_.work.jobs[best];
            horizon_.work.jobs[best] = horizon_.work.jobs.back();
            horizon_.work.jobs.pop_back();
        }
        HorizonDone d;
        d.job = job;
        const int span = job.level == 1 ? kHorizonTileVox : kHorizonSubVox;
        const VoxelTerrain &t = terrain;
        meshHorizonTile(t, job.tx * span, job.tz * span, span / job.step, job.step, sc, d.mesh,
                        [&t, this](float x, float z) {
                            if (x < horizon_.x0 || x > horizon_.x1 || z < horizon_.z0 || z > horizon_.z1) return -1;
                            if (t.arcticMapAt(x, z) >= 0.5f) return 2;
                            if (t.tropicsAt(x, z)) return 3;
                            if (t.desertMapAt(x, z) >= 0.5f) return 1;
                            return 0;
                        });
        std::lock_guard<std::mutex> l(horizon_.work.mu);
        horizon_.work.done.push_back(std::move(d));
    }
}

bool World::updateHorizon(int cx, int cz, bool rebuilding) {
    if (horizonM <= 0.0f || !terrain.dem().ok()) return false;
    bool changed = false;
    horizon_.adopted = false;
    const float camX = (float(cx) + 0.5f) * CHUNK_M, camZ = (float(cz) + 0.5f) * CHUNK_M;
    const float tileM = float(kHorizonTileVox) * VOXEL_M, subM = float(kHorizonSubVox) * VOXEL_M;
    // where the nearer rings stop: a subtile wholly inside this is not drawn
    const int ring = maxi(viewChunks, farChunks);
    const float innerM = (float(ring) - 1.5f) * CHUNK_M;
    auto nearest = [&](float x0, float z0, float w) {
        const float dx = maxf(0.0f, maxf(x0 - camX, camX - (x0 + w)));
        const float dz = maxf(0.0f, maxf(z0 - camZ, camZ - (z0 + w)));
        return sqrtf(dx * dx + dz * dz);
    };
    auto farthest = [&](float x0, float z0, float w) {
        const float dx = maxf(fabsf(x0 - camX), fabsf(x0 + w - camX));
        const float dz = maxf(fabsf(z0 - camZ), fabsf(z0 + w - camZ));
        return sqrtf(dx * dx + dz * dz);
    };
    // the measured world only: past it the exterior is a blur of the border
    // (DemField::exteriorBase), fine for the far ring's last few hundred
    // metres and a false coastline of brown hills at kilometres
    const DemField &dem = terrain.dem();
    const float wx0 = dem.originX() - 0.5f * dem.spanX(), wx1 = dem.originX() + 0.5f * dem.spanX();
    const float wz0 = -0.5f * dem.spanZ(), wz1 = 0.5f * dem.spanZ();
    horizon_.x0 = wx0, horizon_.x1 = wx1, horizon_.z0 = wz0, horizon_.z1 = wz1;

    const bool moved = cx != horizon_.cx || cz != horizon_.cz;
    if (moved) {
        horizon_.cx = cx;
        horizon_.cz = cz;
        horizon_.want.clear();
        const int t0x = int(floorf((maxf(wx0, camX - horizonM)) / tileM)), t1x = int(floorf(minf(wx1, camX + horizonM) / tileM));
        const int t0z = int(floorf((maxf(wz0, camZ - horizonM)) / tileM)), t1z = int(floorf(minf(wz1, camZ + horizonM) / tileM));
        for (int tz = t0z; tz <= t1z; ++tz)
            for (int tx = t0x; tx <= t1x; ++tx) {
                const float x0 = float(tx) * tileM, z0 = float(tz) * tileM;
                const float dn = nearest(x0, z0, tileM);
                if (dn > horizonM) continue;
                if (dn >= kHorizonSplitM) {
                    horizon_.want[horizonKey(1, tx, tz)] = dn < kHorizonMidM ? 128 : 256;
                    continue;
                }
                for (int sz = 0; sz < 4; ++sz)
                    for (int sx = 0; sx < 4; ++sx) {
                        const float sx0 = x0 + float(sx) * subM, sz0 = z0 + float(sz) * subM;
                        if (farthest(sx0, sz0, subM) < innerM) continue;
                        horizon_.want[horizonKey(0, tx * 4 + sx, tz * 4 + sz)] = 64;
                    }
            }
        // ask for what is missing, and forget queued asks that are no longer wanted
        {
            std::lock_guard<std::mutex> l(horizon_.work.mu);
            horizon_.work.jobs.clear();
        }
        horizon_.asked.clear();
        std::vector<HorizonJob> ask;
        for (const auto &[k, step] : horizon_.want) {
            const auto have = horizon_.tiles.find(k);
            if (have != horizon_.tiles.end() && have->second.step == step) continue;
            HorizonJob j;
            j.key = k;
            j.level = int(k >> 56);
            j.tx = int(int32_t(uint32_t((k >> 28) & 0xFFFFFFu) << 8) >> 8);
            j.tz = int(int32_t(uint32_t(k & 0xFFFFFFFu) << 4) >> 4);
            j.step = step;
            const float w = j.level == 1 ? tileM : subM;
            const float dn = nearest(float(j.tx) * w, float(j.tz) * w, w);
            j.d2 = dn * dn;
            ask.push_back(j);
            horizon_.asked[k] = step;
        }
        if (!ask.empty()) {
            std::lock_guard<std::mutex> l(horizon_.work.mu);
            horizon_.work.jobs.insert(horizon_.work.jobs.end(), ask.begin(), ask.end());
        }
        if (horizon_.work.th.empty())
            for (int k = 0; k < 2; ++k) horizon_.work.th.emplace_back([this] { horizonThread(); });
        horizon_.work.cv.notify_all();
        changed = true;   // the draw set is re-planned below; whether it CHANGED decides the rebuild
    }

    // ADOPT up to three finished tiles, on a frame that rebuilds anyway.
    const bool adoptDue = rebuilding || (frameNo_ & 7u) == 0u;
    for (int adopt = 0; adoptDue && adopt < 3; ++adopt) {
    HorizonDone d;
    bool got = false;
    {
        std::lock_guard<std::mutex> l(horizon_.work.mu);
        while (!horizon_.work.done.empty() && !got) {
            d = std::move(horizon_.work.done.back());
            horizon_.work.done.pop_back();
            const auto w = horizon_.want.find(d.job.key);
            got = w != horizon_.want.end() && w->second == d.job.step;
        }
    }
    if (!got) break;
    {
        horizon_.asked.erase(d.job.key);
        HorizonTile &tile = horizon_.tiles[d.job.key];
        for (HorizonSub &sb : tile.sub) {
            if (sb.triOffset != TriPool::kInvalid) pool_.release(sb.triOffset, sb.tris);
            horizon_.tris -= sb.tris;
            sb = HorizonSub{};
        }
        horizon_.adopted = true;
        tile.level = d.job.level;
        tile.tx = d.job.tx;
        tile.tz = d.job.tz;
        tile.step = d.job.step;
        for (int s = 0; s < 4; ++s) {
            VoxMesh &m = d.mesh.m[s];
            if (m.triCount() == 0) continue;
            HorizonSub &sb = tile.sub[s];
            sb.blas = recordHorizonBuild(m, d.job.key, s);
            sb.triOffset = pool_.upload(ctx_, m.tri);
            if (sb.triOffset == TriPool::kInvalid) {
                sb = HorizonSub{};
                continue;
            }
            sb.tris = m.triCount();
            horizon_.tris += sb.tris;
        }
        changed = true;
    }
    }
    if (!changed) return false;

    // WHAT IS DRAWN, AND WHAT IS LET GO.
    auto resident = [&](long long k) { return horizon_.tiles.count(k) != 0; };
    std::unordered_set<long long> draw;
    std::unordered_set<long long> keep;
    const int t0x = int(floorf((camX - horizonM - tileM) / tileM)), t1x = int(floorf((camX + horizonM + tileM) / tileM));
    const int t0z = int(floorf((camZ - horizonM - tileM) / tileM)), t1z = int(floorf((camZ + horizonM + tileM) / tileM));
    for (int tz = t0z; tz <= t1z; ++tz)
        for (int tx = t0x; tx <= t1x; ++tx) {
            const long long tk = horizonKey(1, tx, tz);
            const float x0 = float(tx) * tileM, z0 = float(tz) * tileM;
            const bool split = nearest(x0, z0, tileM) < kHorizonSplitM;
            std::vector<long long> subs, have;
            for (int sz = 0; sz < 4; ++sz)
                for (int sx = 0; sx < 4; ++sx) {
                    const long long sk = horizonKey(0, tx * 4 + sx, tz * 4 + sz);
                    if (resident(sk)) keep.insert(sk);
                    if (farthest(x0 + float(sx) * subM, z0 + float(sz) * subM, subM) < innerM) continue;
                    subs.push_back(sk);
                    if (resident(sk)) have.push_back(sk);
                }
            if (resident(tk)) keep.insert(tk);
            if (split) {
                if (have.size() == subs.size()) draw.insert(have.begin(), have.end());
                else if (resident(tk)) draw.insert(tk);
                else draw.insert(have.begin(), have.end());
                if (have.size() == subs.size()) keep.erase(tk);   // its replacement is whole
            } else if (resident(tk)) {
                draw.insert(tk);
                for (int sz = 0; sz < 4; ++sz)
                    for (int sx = 0; sx < 4; ++sx) keep.erase(horizonKey(0, tx * 4 + sx, tz * 4 + sz));
            } else {
                draw.insert(have.begin(), have.end());
            }
        }
    for (auto it = horizon_.tiles.begin(); it != horizon_.tiles.end();) {
        if (keep.count(it->first) || horizon_.want.count(it->first)) {
            ++it;
            continue;
        }
        for (HorizonSub &sb : it->second.sub) {
            if (sb.triOffset != TriPool::kInvalid) pool_.release(sb.triOffset, sb.tris);
            horizon_.tris -= sb.tris;
        }
        it = horizon_.tiles.erase(it);
    }
    std::vector<std::pair<long long, int>> next;
    next.reserve(draw.size() * 4);
    for (long long k : draw)
        for (int s = 0; s < 4; ++s) next.push_back({k, s});
    std::sort(next.begin(), next.end());
    // a re-plan that draws what was drawn asks for no rebuild -- unless a
    // tile was adopted, whose structure is new even under the same key
    const bool same = next == horizon_.draw;
    horizon_.draw.swap(next);
    return !same || horizon_.adopted;
}

bool World::settleLingering() {
    if (farChunks <= viewChunks) return false;
    bool changed = false;
    for (auto it = chunks_.begin(); it != chunks_.end();) {
        if (wanted_.count(it->first) || nearMustLinger(it->first, lastCx_, lastCz_)) {
            ++it;
            continue;
        }
        pool_.release(it->second.triOffset, it->second.tris);
        releaseChunkGrass(it->second);
        releaseGrass(it->second);
        residentTris_ -= it->second.tris;
        it = chunks_.erase(it);
        changed = true;
        ++prof_.evicted;
    }
    for (auto it = far_.begin(); it != far_.end();) {
        // A placeholder whose detail has landed stops being wanted here.
        if (farInner_.count(it->first) && chunks_.count(it->first)) {
            farInner_.erase(it->first);
            farWanted_.erase(it->first);
        }
        if (farWanted_.count(it->first) || (wanted_.count(it->first) && !chunks_.count(it->first))) {
            ++it;
            continue;
        }
        pool_.release(it->second.triOffset, it->second.tris);
        farTris_ -= it->second.tris;
        it = far_.erase(it);
        changed = true;
    }
    return changed;
}

void World::adoptFar(std::vector<ChunkBuild> &&batch) {
    const bool deferred = beginEmitBatch();   // see flushEmits
    for (ChunkBuild &b : batch) {
        const long long key = chunkKey(b.cx, b.cz);
        FarChunk c;
        c.cx = b.cx;
        c.cz = b.cz;
        c.step = b.lodStep;
        c.tris = b.mesh.triCount();
        // the old range first -- see the note in adoptMany
        if (const auto old = far_.find(key); old != far_.end() && old->second.triOffset != TriPool::kInvalid) {
            pool_.release(old->second.triOffset, old->second.tris);
            old->second.triOffset = TriPool::kInvalid;
        }
        if (c.tris > 0) {
            c.blas = recordChunkBuild(b.mesh, key, /*far=*/true);
            c.triOffset = pool_.upload(ctx_, b.mesh.tri);
            if (c.triOffset == TriPool::kInvalid) {
                std::printf("v2: FAR CHUNK %d,%d DROPPED -- the tri pool refused %zu units" "\n",
                            b.cx, b.cz, b.mesh.tri.size());
                c.tris = 0;
                c.blas = Blas{};
            }
        }
        for (size_t i = 0; i < b.decor.size(); ++i) {
            const int slot = i < b.farSlot.size() ? b.farSlot[i] : -1;
            if (slot >= 0 &&
                (fellSlots_.count({key, slot}) || hiddenScatter_.count({key, slot})))
                continue;
            // ...and by where it stood, as reapplyDamage does: a slot only
            // names the same tree while the ground under it is unchanged.
            if (felledAt(key, b.decor[i])) continue;
            V6Instance info{};
            c.decorDesc.push_back(makeInstance(b.decor[i], &info, nullptr));
            c.decorInfo.push_back(info);
            if (b.decor[i].kind >= 0 && b.decor[i].kind < 10) ++c.decorKind[b.decor[i].kind];
        }
        farTris_ += c.tris;
        if (const auto old = far_.find(key); old != far_.end()) {
            pool_.release(old->second.triOffset, old->second.tris);
            farTris_ -= old->second.tris;
        }
        far_.insert_or_assign(key, std::move(c));
        // The same valve adoptMany closes -- see the note there. (The queued
        // emits go first: a drain may submit, and they must ride with
        // their builds.)
        if (uncompactedBytes() >= kUncompactedBudget) {
            if (deferred) flushEmits(), deferEmit_ = true;
            drainCompactions(false, kValveDrainItems);   // bounded -- see kValveDrainItems
            // NOT WITH A FRAME ON SCREEN (2026-10-08 lows pass): the forced drain waits for
            // the device, and a 13-chunk far batch crossing the hard line mid-batch was a
            // 54 ms update running in the pines. adoptMany has had this guard since 10-06;
            // in a frame the producer backs off instead (World::update's far take).
            if (!inFrameStream_ && uncompactedBytes() >= kUncompactedBudget + kValveHardOver) drainCompactions(true);
        }
    }
    if (deferred) flushEmits();
}

void World::adoptMany(std::vector<ChunkBuild> &&batch) {
    struct ReadyLeft {   // a built-ahead stage no adopt took: its patches go back
        World *w;
        ~ReadyLeft() {
            for (auto &kv : w->grassReady_) w->dropGrassStage(kv.second);
            w->grassReady_.clear();
        }
    } readyLeft{this};
    const bool deferred = beginEmitBatch();   // see flushEmits
    for (size_t k = 0; k < batch.size(); ++k) {
        ChunkBuild &b = batch[k];
        const long long key = chunkKey(b.cx, b.cz);
        // V2_ADOPT_PROF: any chunk adoption over 5 ms, section by section
        static const bool adoptProf = std::getenv("V2_ADOPT_PROF") != nullptr;
        const auto aT0 = std::chrono::steady_clock::now();
        auto aT = aT0;
        double aG = 0, aB = 0, aD = 0, aR = 0, aV = 0;
        auto aLap = [&](double &acc) {
            if (!adoptProf) return;
            const auto n = std::chrono::steady_clock::now();
            acc += std::chrono::duration<double, std::milli>(n - aT).count();
            aT = n;
        };
        Chunk c;
        c.cx = b.cx;
        c.cz = b.cz;
        c.tris = b.mesh.triCount();
        c.hasWater = b.hasWater;
        // -- THE OLD RANGE GOES BACK BEFORE THE NEW ONE IS TAKEN (user
        //    2026-10-05: "now my game is very laggy") --------------------
        // It used to be released AFTER the upload below, so a re-mesh of a
        // resident chunk held both copies for a moment -- and a re-mesh of ALL
        // of them (a live terrain reload, /remesh, a height patch) needed the
        // whole ground twice over. The pool is sized to the ring, so it could
        // not fit: grow() DOUBLED it, and a pool never shrinks. Released first,
        // the new mesh can take the old one's own range. Safe for the same
        // reason the note further down gives: one queue, so the upload into a
        // released range lands after every frame already submitted.
        const bool replacing = chunks_.find(key) != chunks_.end();   // a re-mesh: an edit, a dig, a heal
        if (const auto old = chunks_.find(key); old != chunks_.end()) releaseChunkGrass(old->second);
        if (const auto old = chunks_.find(key); old != chunks_.end() && old->second.triOffset != TriPool::kInvalid) {
            pool_.release(old->second.triOffset, old->second.tris);
            old->second.triOffset = TriPool::kInvalid;   // so the release below is a no-op
        }
        // ...and its grass patches (world_sway.cpp), and this build's in their
        // place -- the unchanged ones moved over, not built again
        {
            const auto old = chunks_.find(key);
            std::vector<GrassPatch> *prev = old != chunks_.end() ? &old->second.grass : nullptr;
            // ...and the ones a stage built ahead for this build (tickGrassStages)
            const auto st = grassReady_.find(key);
            if (!b.grass.empty()) buildGrassPatches(c, b.grass, prev, st != grassReady_.end() ? &st->second.pre : nullptr);
            if (st != grassReady_.end()) {
                dropGrassStage(st->second);   // anything not taken
                grassReady_.erase(st);
            }
            if (old != chunks_.end()) releaseGrass(old->second);
        }
        aLap(aG);
        // A CHUNK OF PURE AIR IS A REAL CHUNK. It has no faces, so there is
        // no structure to build and nothing to upload -- but it is resident,
        // and it has to say so or the streamer waits for it forever. That is
        // exactly what emptying the world exposed: every chunk came back
        // with no triangles and residency never completed.
        //
        // Legitimate long before an empty world, too: fly high enough over
        // any terrain and the chunks above it are air.
        if (c.tris > 0) {
            c.blas = recordChunkBuild(b.mesh, key);
            const auto tp = std::chrono::steady_clock::now();
            c.triOffset = pool_.upload(ctx_, b.mesh.tri);
            // -- AND A FAILED UPLOAD MUST NOT BE SILENT -----------------
            //
            // (user 2026-09-18, with a picture looking down on terrain with
            // background showing through it: "theres missing terrain
            // squares: investigate and fix".)
            //
            // upload returns kInvalid when the pool cannot find or grow a
            // run for this chunk, and nothing here looked. The chunk was
            // then marked resident carrying 0xFFFFFFFF as its offset, which
            // draws NOTHING -- a chunk-shaped hole with the sky behind it,
            // permanent until something else makes that chunk rebuild, and
            // with not one line of output to say so.
            //
            // THIS IS NOT A REPRODUCTION, IT IS A TRIPWIRE. The report
            // could not be reproduced: static renders at that spot are
            // whole, the pool was at 270 of 420 MB, and grow() always hands
            // back a contiguous block so take() cannot fail after it. So
            // this does not claim to be the cause -- it makes the one
            // failure that produces exactly that symptom announce itself
            // instead of being invisible, and leaves the chunk CONSISTENT
            // (no triangles, rather than triangles at an impossible
            // offset) so nothing downstream reads the sentinel as an
            // address.
            if (c.triOffset == TriPool::kInvalid) {
                std::printf("v2: CHUNK %d,%d DROPPED -- the tri pool refused "
                            "%zu units (%.1f of %.1f MB used). This is a hole "
                            "in the world; please report it.\n",
                            b.cx, b.cz, b.mesh.tri.size(),
                            double(pool_.usedUnits() * sizeof(uint16_t)) / 1048576.0,
                            double(pool_.capacityUnits() * sizeof(uint16_t)) / 1048576.0);
                c.tris = 0;
            }
            prof_.poolMs +=
                std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - tp)
                    .count();
        }
        ++prof_.adopted;
        aLap(aB);

        // THE BLADES (ChunkBuild::grassMesh): with the ground for a re-mesh,
        // the load, a hop, or anything within 5 chunks of the eye -- so
        // nothing near ever shows without its grass -- and otherwise a frame
        // or two later, out at the ring's edge (tickChunkGrass)
        c.grassSerial = grassSerialNext_++;
        if (b.grassMesh.triCount() > 0) {
            const int gdx = b.cx - lastCx_, gdz = b.cz - lastCz_;
            const bool edge = gdx * gdx + gdz * gdz > 5 * 5;
            if (inFrameStream_ && !replacing && edge) {
                GrassBuild gb;
                gb.key = key;
                gb.serial = c.grassSerial;
                gb.mesh = std::move(b.grassMesh);
                grassQ_.push_back(std::move(gb));
            } else {
                buildChunkGrass(c, key, b.grassMesh);
            }
        }

        for (const Placement &p : b.decor) {
            // Flowers are knee-high and are walked through, so they are
            // drawn and not collided with. Trees and rocks are both.
            Solid s;
            V6Instance info{};
            if (p.kind >= 0 && p.kind < 7) ++c.decorKind[p.kind];
            // A HIVE IS NOT WALKED INTO EITHER. It hangs several metres up
            // in a crown, so a ground collider for it would be an invisible
            // wall under the tree.
            // ...AND A FRUIT (kind 6), for the reason a cone is: it hangs in
            // a crown out of reach, and a 40 cm collider up a tree is a
            // thing to snag on rather than a thing to stand on.
            // ...AND THE CHAPARRAL (kind 9): a manzanita thicket is a
            // thing you push through in a game, not a wall -- and a heather
            // mat a hand high would otherwise be a step.
            // ...EXCEPT A FALLEN LOG OR A STUMP in the boreal set, which is
            // a trunk on the ground: stepped over, not walked through.
            // ...AND THE SHRUBS (kind 8), the same (user 2026-10-07: "im trying to
            // climb under brush and trees and plants and its blocking me") -- a
            // bush is pushed through and hit by tools, like the chaparral's.
            const bool solidFloor = p.kind == 9 && chaparralSolid(p.index);
            const bool walkThrough = (p.kind == 2 || p.kind == 4 || p.kind == 5 || p.kind == 6 || p.kind == 8 ||
                                      (p.kind == 9 && !solidFloor));
            // The slot this instance is about to take, recorded on its
            // Solid so a blow can find its way back here. solids is a
            // FILTERED subset of decorDesc, so its own index is no use.
            // ...BUT A BUSH IS STILL SOMETHING A TOOL CAN HIT: it gets its
            // Solid, marked toolOnly -- see Solid::toolOnly.
            const bool toolOnly = (p.kind == 8 || p.kind == 9) && walkThrough;
            s.ownerChunk = key;
            s.decorSlot = int32_t(c.decorDesc.size());
            c.decorDesc.push_back(makeInstance(p, &info, (walkThrough && !toolOnly) ? nullptr : &s));
            c.decorInfo.push_back(info);
            {
                // The same halfOf makeInstance subtracted -- read back off
                // the model it placed rather than recomputed, so the two
                // cannot drift. See DecorAt.
                const ModelTemplate &mt = templateFor(p.kind, p.index);
                DecorAt da{uint8_t(p.kind), uint16_t(p.index),
                           c.decorDesc.back().transform[0][3],
                           c.decorDesc.back().transform[1][3],
                           c.decorDesc.back().transform[2][3], 0.0f, 0.0f};
                // The same two lines makeInstance turns the model by.
                da.hx = halfOf((p.yaw & 1) ? mt.sz : mt.sx);
                da.hz = halfOf((p.yaw & 1) ? mt.sx : mt.sz);
                c.decorAt.push_back(da);
                // WHERE THE ORCHARD IS, so the load report can say where
                // to look. A crop hangs several metres up inside a crown
                // and is 40 cm across, which makes "is the fruit there"
                // a question a screenshot answers badly and a coordinate
                // answers exactly. Capped, so this costs one compare per
                // placement once the first few are in.
                if (p.kind == 6 && fruitSeen_.size() < 4)
                    fruitSeen_.push_back({da.x, da.y, da.z});
            }
            if ((!walkThrough || toolOnly) && s.hx > 0.0f) {
                s.toolOnly = toolOnly;
                c.solids.push_back(s);
            }
        }

        // DAMAGE OUTLIVES THE CHUNK IT IS IN.
        //
        // A chunk that comes back from the mesher is built from the
        // TEMPLATES, so every boulder in it is pristine again -- and a
        // chunk comes back for all sorts of reasons that have nothing to do
        // with the player: the streamer finishing a build that was
        // requested a while ago, a dig, a re-ring. The voxels the player
        // broke are still in damaged_, so the hole reappeared on the next
        // blow and vanished again on the next adopt, which is a boulder
        // that will not stay broken.
        //
        // The decor slots are positional and the scatter is deterministic,
        // so a slot means the same instance across a rebuild. That is what
        // makes this a re-point rather than a re-search.
        aLap(aD);
        reapplyDamage(c, key);

        residentTris_ += c.tris;
        // -- ...AND THE CHUNK IT REPLACES GIVES ITS TRIANGLES BACK --------
        //
        // (2026-09-23.) The note below said the old chunk "releases its
        // structure exactly as eviction does", and for the STRUCTURE that
        // is true -- the Blas is reference-counted. The triangle range is
        // not: it is an offset into pool_, and eviction hands it back by
        // hand (see rering). Nothing did here, so every re-mesh of a
        // resident chunk -- every hoe swing, dig, planting and heal, and
        // every wave step of a lake -- leaked the chunk's whole range and
        // counted its triangles twice. The pool grew instead of recycling,
        // and a pool that cannot grow drops a chunk: the "missing terrain
        // squares" of 2026-09-18 had no other known cause.
        //
        // Reused at once, as eviction's are: one queue, so the upload that
        // takes this range lands after every frame already submitted.
        if (const auto old = chunks_.find(key); old != chunks_.end()) {
            pool_.release(old->second.triOffset, old->second.tris);
            residentTris_ -= old->second.tris;
        }
        // REPLACE, NOT INSERT. emplace() keeps the value already at a key,
        // so a chunk that came back because it was DUG would have been
        // built, uploaded and then silently thrown away -- the hole would
        // never appear and nothing would report an error. The old chunk is
        // destroyed here -- its structure with it, its triangles above --
        // and the new one draws from the next frame.
        const size_t aDecor = c.decorDesc.size(), aGrass = c.grass.size(), aTris = c.tris;
        chunks_.insert_or_assign(key, std::move(c));
        aLap(aR);

        // THE VALVE, and it is checked HERE -- with the chunk already in
        // the world -- because a drain hands the compacted structure to
        // whichever chunk owns it, and a chunk that is not there yet gets
        // its structure thrown away and its buffer recycled underneath it.
        //
        // A MEMORY bound, not a scheduling one. It is reached by the
        // opening prime, where blocking is free, and by sustained flight in
        // one direction, where it is the price of not stalling sooner.
        // -- ...AND IT TRIES NOT TO STALL BEFORE IT STALLS --------------
        //
        // (user 2026-09-15: "just as im walking around the environment its
        // hitching".)
        //
        // THIS WENT STRAIGHT TO THE BLOCKING FORM, and `force` means
        // syncPoint, which means ctx_->submit(true) -- the main thread
        // waiting for the GPU to finish everything it has been given.
        // MEASURED on a walk: one frame at 75.6 ms, of which 70.3 was this.
        //
        // The note over kUncompactedBudget says the trade is meant to be
        // paid "in memory instead of in frames", and the valve was paying
        // in both: the budget is what bounds the memory, and then closing
        // it bought a full pipeline stall as well.
        //
        // A PLAIN DRAIN NEEDS NO STALL AT ALL. It compacts every group the
        // device has ALREADY finished -- the epoch test in the loop -- and
        // by the time a group matters the device is normally a frame or two
        // past it, so the memory comes back for nothing. Only if that frees
        // so little that we are still over budget has the valve genuinely
        // closed, and only then is a stall the honest answer.
        //
        // THE SECOND TEST IS NOT REDUNDANT. Without it this is the same
        // stall one line later; with it, the stall becomes the rare case it
        // was always described as.
        if (uncompactedBytes() >= kUncompactedBudget) {
            if (deferred) flushEmits(), deferEmit_ = true;   // they ride with their builds
            drainCompactions(false, kValveDrainItems);   // bounded -- see kValveDrainItems
            // NOT FORCED WHILE A FRAME IS ON SCREEN (2026-10-06 1% lows pass,
            // V2_ADOPT_PROF): this forced drain -- a GPU sync and the whole
            // backlog compacted at once -- was 24-39 ms inside one chunk's
            // adoption on a 9 m/s run. In frame, World::update holds the near
            // ring back instead while the backlog is over the hard line (see
            // nearHeld); the load and a hop keep the forced drain.
            if (!inFrameStream_ && uncompactedBytes() >= kUncompactedBudget + kValveHardOver) drainCompactions(true);
        }
        aLap(aV);
        if (adoptProf) {
            const double tot = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - aT0).count();
            if (tot > 5.0)
                std::printf("  adoptprof %.1f ms  grass %.1f (%zu)  blas %.1f (%zu tris)  decor %.1f (%zu)  damage+insert %.1f  valve %.1f\n",
                            tot, aG, aGrass, aB, aTris, aD, aDecor, aR, aV);
        }
    }
    if (deferred) flushEmits();
}

auto World::makeInstance(const Placement &p, V6Instance *info, Solid *solidOut) -> RtInstanceDesc {
    static const float kRot[4][9] = {
        { 1, 0, 0,  0, 1, 0,  0, 0, 1},
        { 0, 0, 1,  0, 1, 0, -1, 0, 0},
        {-1, 0, 0,  0, 1, 0,  0, 0,-1},
        { 0, 0,-1,  0, 1, 0,  1, 0, 0},
    };
    const ModelTemplate &t = templateFor(p.kind, p.index);
    // A MIRRORED placement flips the model's own x first -- R * diag(-1,1,1)
    // negates the turn's first column. See kYawMirror in player/collide.h.
    float mm[9];
    for (int i = 0; i < 9; ++i) mm[i] = kRot[p.yaw & 3][i];
    if (p.yaw & kYawMirror) {
        mm[0] = -mm[0];
        mm[3] = -mm[3];
        mm[6] = -mm[6];
    }
    const float *m = mm;
    const int fx = (p.yaw & 1) ? t.sz : t.sx;
    const int fz = (p.yaw & 1) ? t.sx : t.sz;

    // A tree standing exactly on the surface looks like it is on tiptoe, so
    // it is sunk half a metre. Rocks are sunk by category rather than by
    // height -- the big and mid boulders a metre and a half, everything
    // else half a metre -- so that a boulder reads as embedded in the
    // ground rather than set down on it. See decorSink in scene/collide.h,
    // which the scatter shares so the two cannot disagree.
    const int sink = decorSink(p.kind, p.index, t.sy, seed, p.cell);

    // SNAPPED TO THE VOXEL GRID, and it is not cosmetic.
    //
    // halfOf is half the model's width, so a model an ODD number of voxels
    // across lands on a HALF voxel -- Big_1 is 199 wide and does exactly
    // that. Its voxels then straddle the world's voxel cells, and the
    // device picks a voxel's shade by hashing floor(p / kVoxelM): one face
    // of one voxel spans two cells, draws two different greens, and the
    // moss comes out cut in half along the triangle diagonal.
    //
    // It shows on moss and not on stone because only the hashed families --
    // grass, soil, litter -- vary per cell; rock is one id and returns it.
    // The shift is at most five centimetres and nothing else can see it.
    const float tx = std::round((float(p.ci) * VOXEL_M - halfOf(fx)) / VOXEL_M) * VOXEL_M;
    const float tz = std::round((float(p.cj) * VOXEL_M - halfOf(fz)) / VOXEL_M) * VOXEL_M;
    // yOff is ZERO for everything that stands on the ground and is the
    // whole story for a pinecone, which does not: it is the height of the
    // branch the cone was perched on, measured from the tree's own base, so
    // the cone rides the tree rather than the terrain under it.
    // extraSink is what the SCATTER measured for this particular site --
    // how much further down this model has to go before its underside stops
    // showing daylight over the ground it spans. Zero on flat ground, and
    // zero for a pinecone, which is hung on a branch and never touches the
    // terrain at all. See Placement in scene/chunks.h for why it is carried
    // here rather than recomputed: this function has no height field, and
    // the collider below is derived from this same transform, so measuring
    // it once is also what stops the two disagreeing.
    const float ty = float(p.h + 1 - sink - p.extraSink + p.yOff) * VOXEL_M;

    const float cx = float(t.sx) * VOXEL_M * 0.5f, cz = float(t.sz) * VOXEL_M * 0.5f;
    RtInstanceDesc inst = {};
    writeTransform(inst, m, tx + halfOf(fx) - (m[0] * cx + m[2] * cz), ty,
                   tz + halfOf(fz) - (m[6] * cx + m[8] * cz));

    if (solidOut && t.col.solid()) {
        // The collider's centre in the model's own frame, put through the
        // transform above -- rows 0 and 2 of it, since a quarter turn about
        // Y leaves the height alone.
        const float qx = cx + t.col.cx, qz = cz + t.col.cz;
        solidOut->cx = inst.transform[0][0] * qx + inst.transform[0][2] * qz + inst.transform[0][3];
        solidOut->cz = inst.transform[2][0] * qx + inst.transform[2][2] * qz + inst.transform[2][3];
        // A quarter turn swaps the extents rather than rotating them, which
        // is the whole reason the placement is restricted to quarter turns.
        solidOut->hx = (p.yaw & 1) ? t.col.hz : t.col.hx;
        solidOut->hz = (p.yaw & 1) ? t.col.hx : t.col.hz;
        solidOut->top = inst.transform[1][3] + t.col.top;
        // Rocks and mushrooms are floors; a trunk is a wall whose top is a
        // canopy twenty metres up and must never be stood on.
        //
        // -- ...AND SO ARE THE DESERT'S TWO -----------------------------
        //
        // (user 2026-09-20: "work on the hitboxes of the cactus bushes. I
        //  cant jump over them. work on the cactus hitboxes as well, make
        //  sure they are accurate.")
        //
        // THE CACTUS AND THE SHRUB WERE FILED WITH THE TRUNKS, which is
        // what "cannot jump over" is: a not-standable solid blocks the body
        // at every height and offers nothing to land on, so a knee-high
        // scrub bush was a wall you could neither pass nor climb. A trunk
        // earns that because its top is a canopy; a bush a third of a metre
        // tall does not.
        //
        // STANDABLE ALSO MAKES THE HITBOX THE MODEL'S, which is the other
        // half of the ask. The voxel-accurate surface below (`colTop`) is
        // what a standable solid is tested against -- so a saguaro stops
        // being a box the width of its widest arm and becomes its own
        // shape, and the gaps between the arms are gaps.
        // ...AND A LOG OR A STUMP ON THE FLOOR (kind 9, chaparralSolid):
        // (user 2026-09-27: "I cant jump over a log laying in the
        // terrain".) Filed as a wall it blocked at every height, exactly as
        // the cactus did -- standable, its own voxel tops are the collider
        // and a log is something to jump over or stand on.
        solidOut->standable = (p.kind == 1 || p.kind == 3 || p.kind == 7 || p.kind == 8 ||
                               (p.kind == 9 && chaparralSolid(p.index)));
        solidOut->modelKind = int16_t(p.kind);
        solidOut->modelIndex = int16_t(p.index);
        solidOut->bouncy = (p.kind == 3);

        // The voxel-accurate surface. `col` is borrowed from the template,
        // which lives for the run; the three numbers beside it are the
        // instance transform this function just wrote, kept so the collider
        // can invert it rather than reconstructing the placement from
        // scratch and drifting away from it.
        if (!t.colTop.empty()) {
            solidOut->col = t.colTop.data();
            solidOut->msx = int16_t(t.sx);
            solidOut->msz = int16_t(t.sz);
            solidOut->yaw = uint8_t(p.yaw & (3 | kYawMirror));
            solidOut->tx = inst.transform[0][3];
            solidOut->tz = inst.transform[2][3];
            solidOut->baseY = inst.transform[1][3];
        }
        // ...AND AT THE VOXELS THEMSELVES, which is what a blow, an arrow
        // and a body all actually ask. Borrowed exactly as colTop is: the
        // templates are built once at load and never touched, and a damaged
        // instance is re-pointed at its own copy -- see refitSolid.
        if (!t.volume.empty()) {
            solidOut->vol = t.volume.data();
            solidOut->msx = int16_t(t.sx);
            solidOut->msz = int16_t(t.sz);
            solidOut->vsy = int16_t(t.sy);
            solidOut->yaw = uint8_t(p.yaw & (3 | kYawMirror));
            solidOut->tx = inst.transform[0][3];
            solidOut->tz = inst.transform[2][3];
            solidOut->baseY = inst.transform[1][3];
        }
    }

    info->triOffset = t.triOffset;
    // WHICH TABLE THIS MODEL'S SHADES ARE IN -- 0 until assignModelTables
    // has run, which is how a decor instance built before it still reads
    // the place's own table. See V6Instance::matBase.
    info->matBase = t.matBase;
    info->kind = (p.kind == 0) ? KIND_TREE : KIND_TERRAIN;
    info->tint = (p.kind == 0) ? tintFor(p.cell) : float3(1.0f, 1.0f, 1.0f);
    // -- WHICH TREE, AND WHICH HALF OF THE OAK STAND --------------------
    //
    // (user 2026-09-20: "create a darker green variant of the oak forests
    //  trees. make 50% of the trees the darker green".)
    //
    // THE HOST IS THE ONLY ONE THAT KNOWS. mesher_.oakBase is where the
    // oaks start inside pines_ (pine, birch, oak, cherry all live in that
    // one vector and all reach the shader as KIND_TREE), so the model index
    // is the only honest test and it exists only here.
    //
    // CHERRIES ARE NOT OAKS for this purpose even though they are built out
    // of them -- they start at cherryBase and are excluded, or the blossom
    // wood would go half dark and the pink would go with it.
    //
    // DECIDED ON THE CELL, so it is stable: the same tree is the same
    // variant for the life of the world and across every TLAS rebuild,
    // which is the whole reason this is not hashed in the shader. The low
    // bit of a cheap mix is a 50/50 split and costs nothing.
    info->treeFlags = 0u;
    if (p.kind == 0 && !pines_.empty()) {
        // REDUCED THE WAY templateFor REDUCES IT. That function indexes
        // with `v[index % v.size()]`, so the raw p.index is NOT a model
        // number -- it runs past the end and wraps. Testing the raw value
        // against [oakBase, cherryBase) therefore missed most of the stand,
        // which is why the first attempt showed no dark oaks at all.
        const int mi = int(size_t(p.index) % pines_.size());
        const int oak0 = mesher_.oakBase;
        const int oak1 = (mesher_.cherryBase > oak0) ? mesher_.cherryBase : int(pines_.size());
        if (mi >= oak0 && mi < oak1) {
            // -- ONE BIT, AND A HASH THAT ACTUALLY SCATTERS ---------------
            //
            // THE FIRST TWO ATTEMPTS BOTH FAILED FOR THE SAME REASON and it
            // was not the one I thought. `p.cell * 2654435761u` then taking
            // bit 13 is ONE multiply: it has poor avalanche, neighbouring
            // cells land on the same side, and the stand comes out in
            // PATCHES rather than mixed. The counter said 43% and the
            // render never changed, because every dark oak was somewhere
            // else.
            //
            // That also disproves what the previous comment here claimed --
            // that bit 1 "does not transport". It transported fine. The
            // measurement that looked like proof (flag on 484 trees moves
            // 18.1% of the frame, flag on 207 moves nothing) is exactly
            // what CLUMPING produces, and I read it as a bit-width problem.
            // Two measurements, one wrong conclusion.
            //
            // This is the lowbias32 finalizer -- three xor-shifts and two
            // odd multiplies -- which avalanches properly, so adjacent
            // cells are independent and the split is mixed at every scale.
            ++oakSeen_;
            uint32_t h = uint32_t(p.cell);
            h ^= h >> 16;
            h *= 0x7feb352du;
            h ^= h >> 15;
            h *= 0x846ca68bu;
            h ^= h >> 16;
            if ((h & 1u) != 0u) {
                info->treeFlags = 1u;   // the dark half, and nothing else
                ++oakDark_;
            }
        }
    }
    // A tree does not move, so the motion vector's static-world formula is
    // exactly right for it and there is nothing to subtract -- and nothing
    // on it flaps, so there is nothing to add either.
    // SNOW ON THE BOUGHS: a tree standing in the peaks' snowpack wears it
    // on every upward face -- see treeFlags bit 2 in Trace.cs.slang. Asked
    // at the tree's own foot, so the snowline on the trees is the snowline
    // on the ground, patches and all.
    if (p.kind == 0 && terrain.snowDepthM(float(p.ci) * VOXEL_M, float(p.cj) * VOXEL_M) >= 0.05f)
        info->treeFlags |= 4u;
    info->prevOffset = float3(0.0f, 0.0f, 0.0f);
    info->flap = float3(0.0f, 0.0f, 0.0f);

    inst.instanceMask = kMaskWorld;
    inst.instanceContributionToHitGroupIndex = 0;
    inst.flags = RtGeometryInstanceFlags::None;
    inst.accelerationStructure = t.blas.as->getGpuAddress();
    // instanceID is filled in by rebuildTlas, because it is the position in
    // the instance array and that is only known once the array is laid out.
    inst.instanceID = 0;
    return inst;
}

void World::refitSolid(Chunk &c, const Solid &so, const ModelTemplate &t, Damaged &d) {
    VoxAsset view;
    view.sx = t.sx;
    view.sy = t.sy;
    view.sz = t.sz;
    // BORROWED, NOT COPIED. A big boulder is nine megabytes and this runs on
    // every blow; swapping it in and back out again costs three pointers.
    view.a.swap(d.vol);
    static const std::vector<uint8_t> kIdentity = [] {
        std::vector<uint8_t> v(256);
        for (int i = 0; i < 256; ++i) v[size_t(i)] = uint8_t(i);
        return v;
    }();
    const auto rT0 = std::chrono::steady_clock::now();
    if (const std::vector<uint32_t> *six = solidIndexOf(t)) {
        // ascending index is ascending y, so the last write is the top
        const size_t plane = size_t(t.sx) * size_t(t.sz);
        d.colTop.assign(plane, 0);
        for (const uint32_t i : *six)
            if (view.a[i] != mat::AIR) {
                const size_t y = i / plane;
                d.colTop[i - y * plane] = int16_t(y + 1);
            }
    } else
        d.colTop = columnTops(view, kIdentity);
    const double rTops = msSince(rT0);
    const auto rT1 = std::chrono::steady_clock::now();
    const ModelCollider mc = measureCollider(view, VOXEL_M, kBodyHeightM);
    if (hitTiming()) std::printf("  hit      refit: column tops %.1f  collider %.1f ms\n", rTops, msSince(rT1));
    view.a.swap(d.vol);   // and back, before anything can observe the gap
    if (mc.hx <= 0.0f || mc.hz <= 0.0f) { dropSolid(c, so); return; }

    // Forward through the placement -- solidWorldSpace, the one copy of it,
    // which also carries a mirrored tree's flip (kYawMirror).
    const float qx = float(t.sx) * VOXEL_M * 0.5f + mc.cx;
    const float qz = float(t.sz) * VOXEL_M * 0.5f + mc.cz;
    float wcx = 0.0f, wcz = 0.0f;
    solidWorldSpace(so, qx, qz, &wcx, &wcz);
    for (Solid &sl : c.solids) {
        if (sl.decorSlot != so.decorSlot) continue;
        sl.cx = wcx;
        sl.cz = wcz;
        sl.hx = (so.yaw & 1) ? mc.hz : mc.hx;
        sl.hz = (so.yaw & 1) ? mc.hx : mc.hz;
        sl.top = so.baseY + mc.top;
        sl.col = d.colTop.data();   // ITS OWN, not the template's
        sl.vol = d.vol.data();      // ...and its own voxels, with the hole
        sl.vsy = int16_t(t.sy);
    }
}

auto World::flyerTurn(const float *was, const float *now) -> float3 {
    auto det = [](const float *a) {
        return a[0] * (a[4] * a[8] - a[5] * a[7]) - a[1] * (a[3] * a[8] - a[5] * a[6]) +
               a[2] * (a[3] * a[7] - a[4] * a[6]);
    };
    const float dw = det(was), dn = det(now);
    if (std::fabs(dw) < 1e-12f || std::fabs(dn) < 1e-12f || (dw < 0.0f) != (dn < 0.0f))
        return float3(0.0f, 0.0f, 0.0f);
    const float s = 1.0f / (std::cbrt(std::fabs(dw)) * std::cbrt(std::fabs(dn)));
    float R[9];
    for (int i = 0; i < 3; ++i)
        for (int j = 0; j < 3; ++j)   // (was * now^T)[i][j] = row i of was . row j of now
            R[i * 3 + j] = s * (was[i * 3 + 0] * now[j * 3 + 0] +
                                was[i * 3 + 1] * now[j * 3 + 1] +
                                was[i * 3 + 2] * now[j * 3 + 2]);
    // R - R^T = 2 sin(th) [k]x, and trace = 1 + 2 cos(th).
    const float wx = R[7] - R[5], wy = R[2] - R[6], wz = R[3] - R[1];
    const float w = std::sqrt(wx * wx + wy * wy + wz * wz);
    const float th = std::atan2(0.5f * w, 0.5f * (R[0] + R[4] + R[8] - 1.0f));
    if (w < 1e-7f || th < 1e-5f || th > 2.97f) return float3(0.0f, 0.0f, 0.0f);
    const float k = th / w;
    return float3(wx * k, wy * k, wz * k);
}

void World::rebuildTlasNow() {
    tlasWanted_ = false;
    refitsSinceBuild_ = 0;   // a fresh tree -- see refitTlas's refresh
    const auto tt0 = std::chrono::steady_clock::now();
    static const float kI[9] = {1, 0, 0, 0, 1, 0, 0, 0, 1};
    // -- WHAT IS ON SCREEN IN THE MOVING BANDS SURVIVES THE REBUILD ---------
    //
    // (user 2026-09-24: "in the arcade mode, when shooting, the chunks that
    //  are on the floor from the bullet impact, are flickering. they
    //  flicker everytime the player shoots." -- and "this is only a
    //  problem in the arcade mode".)
    //
    // The moving bands are RESERVED below: every slot pushed
    // masked off, at the identity, with no triangles -- and filled in again
    // only when their owners next write them (updateDebris, once a frame).
    // A rebuild that lands AFTER that in the frame therefore draws the
    // frame with every one of them missing. In the level that is every
    // round: the carve re-meshes a block and a block is a TLAS instance, so
    // the bullet drain (app_frame, after stepLoose) rebuilds the TLAS on the
    // frame the round lands, and every chip on the map vanished for exactly
    // that frame -- which Ray Reconstruction smeared into a dark ghost where
    // each one had been (v2_take_029, frames 49 and 62). The wood never saw
    // it: a chunk edit there is not a TLAS rebuild.
    //
    // So a band's live slots are copied out here and put back over the
    // reservation -- same structure, same transform, same motion vector --
    // with only the instance id renumbered. Hidden slots take the fresh
    // reservation, which is what they would have been anyway.
    struct KeptBand {
        std::vector<RtInstanceDesc> d;
        std::vector<V6Instance> i;
    };
    auto keepBand = [&](int base, int n) {
        KeptBand k;
        if (base >= 0 && size_t(base) + size_t(n) <= instanceDescs_.size() &&
            size_t(base) + size_t(n) <= instanceInfos_.size()) {
            k.d.assign(instanceDescs_.begin() + base, instanceDescs_.begin() + base + n);
            k.i.assign(instanceInfos_.begin() + base, instanceInfos_.begin() + base + n);
        }
        return k;
    };
    // THE LOOSE BAND ONLY. Its structures are uncompacted loose builds that
    // nothing swaps behind the slot's back (retire and re-mesh both write
    // the slot as they go), so last frame's address is still a live one.
    // The drop band points at HELD models, whose compaction replaces the
    // structure asynchronously -- restoring a stale address there would be
    // a device fault, not a flicker, so it keeps the reservation.
    // -- THE MOVING BANDS STAY WHERE THEY ARE ---------------------------
    //
    // Their layout -- the held slot, the arrows, the drops, the flyers,
    // the debris -- depends on nothing but whether those models exist,
    // and every slot in them is rewritten by its owner every frame
    // (setHeldInstance, the populations' publish, updateDebris). Reserving
    // them blank and copying the live ones back cost 0.8 ms a rebuild on
    // the 25 m/s walk, a rebuild nearly every frame. So while the layout
    // is the one already in the array, the prefix is simply kept.
    const Blas *bandAny = nullptr;
    if (!rocks_.empty() && rocks_[0].blas.valid()) bandAny = &rocks_[0].blas;
    else if (!pines_.empty() && pines_[0].blas.valid()) bandAny = &pines_[0].blas;
    else if (!flyers_.empty() && flyers_[0].blas.valid()) bandAny = &flyers_[0].blas;
    const int bandSig = (held_.empty() ? 0 : 1) | (flyers_.empty() ? 0 : 2) | (bandAny ? 4 : 0) |
                        (bandAny ? 0 : 0);
    const bool keepPrefix = bandSig == bandSig_ && dynEnd_ > 0 &&
                            instanceDescs_.size() >= size_t(dynEnd_) &&
                            instanceInfos_.size() >= size_t(dynEnd_) &&
                            (!bandAny || debrisSafeAs_ == bandAny->as->getGpuAddress());
    bandSig_ = bandSig;
    const KeptBand keptDebris = keepPrefix ? KeptBand{} : keepBand(debrisBase_, kDebrisInstances);
    // ...AND EVERY MOVING BAND, now that the rebuild lands at the END of
    // the frame (see rebuildTlas), after the flyers, drops and arrows have
    // been written for it: reserved blank, they would be missing from the
    // frame drawn. Their layout does not move between rebuilds -- it is
    // fixed by the model counts -- so the prefix comes back slot for slot
    // when the bases match (checked below).
    const KeptBand keptDyn = keepPrefix ? KeptBand{} : keepBand(0, dynEnd_);
    const int oldDrop = dropBase_, oldFlyer = flyerBase_, oldDebris = debrisBase_, oldDyn = dynEnd_,
              oldSway = swayBase_;
    auto restoreBand = [&](const KeptBand &k, int base) {
        if (base < 0 || k.d.empty()) return;
        for (size_t sl = 0; sl < k.d.size(); ++sl) {
            if (k.d[sl].instanceMask == 0) continue;   // hidden: the reservation is right
            const size_t idx = size_t(base) + sl;
            if (idx >= instanceDescs_.size()) break;
            const uint32_t id = instanceDescs_[idx].instanceID;
            instanceDescs_[idx] = k.d[sl];
            instanceDescs_[idx].instanceID = id;
            instanceInfos_[idx] = k.i[sl];
        }
    };
    if (keepPrefix) {
        instanceDescs_.resize(size_t(dynEnd_));
        instanceInfos_.resize(size_t(dynEnd_));
    } else {
        instanceDescs_.clear();
        instanceInfos_.clear();
    }

    tlasTreeFlagged_ = 0;
    auto push = [&](RtInstanceDesc d, V6Instance info) {
        // COUNTED HERE, not where makeInstance writes it. The host can set
        // a field and still have it not reach the GPU -- what the shader
        // reads is what ends up in THIS array, so this is the number that
        // can be compared against the oak count.
        // BIT 1 SPECIFICALLY, not `!= 0`. The first version counted any
        // non-zero and reported 484 -- which bit 0 alone satisfies, so it
        // proved nothing about the bit that actually selects the dark
        // variant. Measured: the GPU reads bit 0 fine (18.1% of the frame)
        // and bit 1 as zero, so this is where to look.
        if (info.treeFlags & 1u) ++tlasTreeFlagged_;
        d.instanceID = uint32_t(instanceInfos_.size());
        instanceDescs_.push_back(d);
        instanceInfos_.push_back(info);
    };

    // -- THE HELD ITEM IS INSTANCE ZERO, ALWAYS ------------------------
    //
    // First, before the water, and present on every rebuild from the moment
    // the model loads -- whether or not anything is in the hand. Two things
    // depend on that and both are in setHeldInstance: its descriptor is at
    // a FIXED offset, so moving it is a 64-byte write rather than a 2.7 MB
    // one; and the instance COUNT never changes, which is what an update is
    // allowed to assume. A slot that came and went would force a full
    // rebuild on every draw and put away.
    //
    // The transform is identity here and is overwritten before the first
    // trace that could see it. The mask is 0 so it cannot be hit in the
    // meantime.
    if (keepPrefix) {
        // (their owners re-upload them as ever; the whole array goes up below anyway)
        dropsDirty_ = flyersDirty_ = debrisDirty_ = true;
    } else {
    if (!held_.empty()) {
        const size_t m = size_t(heldModel_ >= 0 && heldModel_ < int(held_.size()) ? heldModel_
                                                                                  : 0);
        RtInstanceDesc held = {};
        writeTransform(held, kI, 0.0f, 0.0f, 0.0f);
        held.instanceMask = 0;
        held.accelerationStructure = held_[m].blas.as->getGpuAddress();
        V6Instance info{};
        info.triOffset = held_[m].tri;
        // -- ...AND THE TABLE THOSE TRIANGLES ARE COLOURED FROM ------
        //
        // (user 2026-09-21, the fourth report: "the hand held wheat is
        //  still turning light blue where the red voxel is".)
        //
        // THIS CARRIED triOffset AND NOT matBase, and the two are halves
        // of one answer: the first says which triangles, the second says
        // which palette they read. Left at zero the shader falls through
        // to gParams.matBase -- the WOOD's table -- see the lookup in
        // Trace.cs.slang.
        //
        // WHY ONLY ONE VOXEL WENT WRONG, which is what made this so hard
        // to see: a model's table is a byte-for-byte COPY of the wood's
        // with its private entries laid over the top. So every id the
        // wheat shares with the wood still resolved correctly and only
        // its one PRIVATE entry -- the red, at id 251 -- came out as
        // whatever the wood keeps there, which is a pale blue nothing
        // ever drew.
        //
        // WHY IT KEPT COMING BACK. setHeldInstance writes matBase only
        // when the MODEL CHANGES, so the hand was correct until the next
        // top-level rebuild -- and a rebuild happens every time a chunk
        // is adopted, which is constantly while walking. Switching item
        // and back repaired it, which is exactly why it looked
        // intermittent and why three measurements of the palette, the
        // base and the buffer all came back correct.
        info.matBase = held_[m].matBase;
        info.kind = KIND_HELD;
        info.tint = float3(1.0f, 1.0f, 1.0f);
        push(held, info);
        // ...AND SAY SO, because the bug this fixes was invisible from
        // the host: every value on THIS side was already correct and
        // only the instance the rebuild pushed was not. A zero here is
        // the defect, in one line, at the moment it would be introduced.
        if (std::getenv("V2_HELD_PROBE"))
            std::printf("[held] rebuildTlas pushed model %zu  matBase %u  tri %u%s\n",
                        m, info.matBase, info.triOffset,
                        info.matBase == 0u ? "   <== WOOD TABLE" : "");

        // -- AND THE SHAFTS, RESERVED ----------------------------------
        //
        // Every arrow slot, present from this build on and masked off until
        // something is actually in it. The count is what an update is not
        // allowed to change, so a pool that grew with the shooting would
        // force a full rebuild on every loose and every landing -- the two
        // moments in the frame least able to afford one.
        //
        // NOT KIND_HELD: a shaft in the air is an ordinary object in the
        // world. It is lit like one and it casts like one, and it is not
        // bolted to the camera, so it wants neither the tool's second ray
        // mask nor the tool's zeroed motion vector.
        //
        // KIND_FLYER, AND IT WAS KIND_TERRAIN, WHICH WAS WRONG TWICE. The
        // note that stood here said the static-world motion vector was
        // "exactly right for it, because it really does move" -- which is
        // the argument backwards. That formula IS the static world: it
        // reprojects this frame's hit point through last frame's camera and
        // so claims the surface was always where it is now. True of a tree.
        // False of a shaft crossing the screen at forty-eight metres a
        // second, which Ray Reconstruction was therefore told had never
        // moved -- and it ghosted exactly as hard as that lie is big.
        //
        // The second thing the kind buys is the one the drops below spell
        // out: an arrow is a HELD model, meshed at one unit per voxel, so
        // its instance carries VOXEL_M as a scale and its face normals come
        // out a tenth of unit length without KIND_FLYER's normalise.
        for (int i = 0; i < kArrowInstances; ++i) {
            RtInstanceDesc arrow = {};
            writeTransform(arrow, kI, 0.0f, 0.0f, 0.0f);
            arrow.instanceMask = 0;
            arrow.accelerationStructure = held_[m].blas.as->getGpuAddress();
            V6Instance ai{};
            ai.triOffset = held_[m].tri;
            // Harmless here -- setArrowInstance writes both every time a
            // shaft is shown -- but the two travel together now wherever
            // a slot is reserved, so the held case above cannot be the
            // only one anybody remembered to pair.
            ai.matBase = held_[m].matBase;
            ai.kind = KIND_FLYER;
            ai.tint = float3(1.0f, 1.0f, 1.0f);
            push(arrow, ai);
        }
    }

    // -- AND WHAT HAS BEEN DROPPED ------------------------------------
    //
    // KIND_FLYER, and not because it flies. That kind means "a transform
    // with a uniform scale in it, and it may have moved" -- which is
    // exactly a dropped item: it is a HELD model, meshed at one unit per
    // voxel, so its instance carries VOXEL_M as a scale and its normals
    // come out that factor short without the normalise KIND_FLYER buys.
    dropBase_ = -1;
    if (!held_.empty()) {
        dropBase_ = int(instanceDescs_.size());
        for (int i = 0; i < kDropInstances; ++i) {
            RtInstanceDesc dd = {};
            writeTransform(dd, kI, 0.0f, 0.0f, 0.0f);
            dd.instanceMask = 0;
            dd.accelerationStructure = held_[0].blas.as->getGpuAddress();
            V6Instance di{};
            di.triOffset = held_[0].tri;
            di.matBase = held_[0].matBase;   // see the held slot above
            di.kind = KIND_FLYER;
            di.tint = float3(1.0f, 1.0f, 1.0f);
            push(dd, di);
        }
        dropsDirty_ = true;
    }

    // -- AND THE FLOCK, RESERVED THE SAME WAY -------------------------
    //
    // AFTER the hand and its shafts and BEFORE the water, so the band is
    // contiguous and its base is the only thing setFlyerInstance has to
    // know. The base is recorded rather than computed because it depends on
    // whether anything is in the hand at all -- a `--noaxe` run puts the
    // first butterfly at instance zero -- and the two loads can happen in
    // either order.
    flyerBase_ = -1;
    if (!flyers_.empty()) {
        flyerBase_ = int(instanceDescs_.size());
        for (int i = 0; i < kFlyerInstances; ++i) {
            RtInstanceDesc fly = {};
            writeTransform(fly, kI, 0.0f, 0.0f, 0.0f);
            fly.instanceMask = 0;
            fly.accelerationStructure = flyers_[0].blas.as->getGpuAddress();
            V6Instance fi{};
            fi.triOffset = flyers_[0].tri;
            fi.matBase = flyers_[0].matBase;   // see the held slot above
            fi.kind = KIND_FLYER;
            fi.tint = float3(1.0f, 1.0f, 1.0f);
            push(fly, fi);
        }
        // Whatever the flock had written into the old band is gone with it,
        // so the next frame's publish has to go up whether or not a
        // butterfly moved. Without this a rebuild -- which is to say every
        // time the ring steps -- would leave the whole flock parked at the
        // origin, masked off, until something happened to touch it.
        flyersDirty_ = true;
    }

    // ---- and the loose band, on the same terms -----------------------
    //
    // A SLOT THAT ALWAYS EXISTS IS A REFIT. Debris appears and vanishes
    // constantly -- every swing makes some -- and growing the instance
    // array for each one would mean rebuilding the top-level structure
    // several times a second. So the band is reserved whole, masked off,
    // and each slot is filled in place.
    //
    // The placeholder structure is any real one: a slot with mask 0 is
    // never traversed, but the address still has to be valid for the build.
    debrisBase_ = -1;
    {
        const Blas *anyBlas = nullptr;
        if (!rocks_.empty() && rocks_[0].blas.valid()) anyBlas = &rocks_[0].blas;
        else if (!pines_.empty() && pines_[0].blas.valid()) anyBlas = &pines_[0].blas;
        else if (!flyers_.empty() && flyers_[0].blas.valid()) anyBlas = &flyers_[0].blas;
        if (anyBlas) {
            // KEPT, because every slot that goes empty again has to be
            // pointed back at it -- see retireDebris. The rule above is
            // not only about reservation: a mask-0 slot needs a VALID
            // address every time the structure is built, not just the
            // first time.
            debrisSafeAs_ = anyBlas->as->getGpuAddress();
            debrisBase_ = int(instanceDescs_.size());
            for (int i = 0; i < kDebrisInstances; ++i) {
                RtInstanceDesc dd = {};
                writeTransform(dd, kI, 0.0f, 0.0f, 0.0f);
                dd.instanceMask = 0;
                dd.accelerationStructure = anyBlas->as->getGpuAddress();
                V6Instance di{};
                di.triOffset = 0;
                di.kind = KIND_TERRAIN;
                di.tint = float3(1.0f, 1.0f, 1.0f);
                push(dd, di);
            }
            restoreBand(keptDebris, debrisBase_);
            // Whatever the old band held went with it, so the next frame
            // has to publish whether or not anything moved.
            debrisDirty_ = true;
        }
    }

    // ---- THE SWAY BAND (2026-10-05) -- the plants in the wind, see
    // world/world_sway.cpp. Reserved whole and masked off, like the debris:
    // which plants fill it is decided below, after the decor is copied, and
    // their pieces move by refit every frame after that.
    swayBase_ = -1;
    if (swayOn_ && debrisSafeAs_ != 0) {
        swayBase_ = int(instanceDescs_.size());
        for (int i = 0; i < kSwaySlots; ++i) {
            RtInstanceDesc sd = {};
            writeTransform(sd, kI, 0.0f, 0.0f, 0.0f);
            sd.instanceMask = 0;
            sd.accelerationStructure = debrisSafeAs_;
            V6Instance si{};
            si.kind = KIND_TERRAIN;
            si.tint = float3(1.0f, 1.0f, 1.0f);
            push(sd, si);
        }
    }

    // THE DYNAMIC PREFIX ENDS HERE, and what follows it -- the water, the
    // chunks, the decor -- is placed once and never again. Kept ACROSS a
    // rebuild when the layout is unchanged, which it is on every ring step:
    // the bands above are a fixed size and sit at the front, so a butterfly
    // in slot 40 is instance 40 before and after. Only a late model load
    // can move them, and that is what the size test catches -- everything
    // then starts again with no history, which is true, because the
    // instances it would have described are not the same instances.
    dynEnd_ = int(instanceDescs_.size());
    if (dynEnd_ == oldDyn && dropBase_ == oldDrop && flyerBase_ == oldFlyer && debrisBase_ == oldDebris &&
        swayBase_ == oldSway)
        restoreBand(keptDyn, 0);
    }  // ...the moving bands, laid out afresh -- see keepPrefix
    if (wasAt_.size() != size_t(dynEnd_)) {
        wasAt_.assign(size_t(dynEnd_), float3(0.0f, 0.0f, 0.0f));
        wasShown_.assign(size_t(dynEnd_), uint8_t(0));
    }

    // -- THE EDITOR REPLACES THE WORLD, IT DOES NOT HIDE IT ---------------
    //
    // On the stage the wood is not in the structure at all -- no water, no
    // chunks, no decor -- so the editor is genuinely a separate place
    // rather than the wood with things switched off. A ray that misses the
    // deck hits the sky, which is why the atmosphere is all that is left
    // behind it.
    //
    // The dynamic bands ABOVE this line stay, and that is deliberate: they
    // are what carries the models you came here to look at, and their fixed
    // layout is what lets an update work at all.
    //
    // The chunks stay RESIDENT while you are here. Nothing is evicted and
    // nothing re-streams, so U back into the wood is one rebuild and no
    // wait -- it costs their memory for as long as the editor is open,
    // which is the right trade for a key you press to check a model.
    // THE PAUSE ROOM USED TO REPLACE IT AS WELL, on the argument that a
    // pause menu you can see the wood through is a HUD and not a room. That
    // was overruled (user 2026-09-14: "remove the esc room from the sky.
    // instead, put the 3 balls in front of the player IN GAME") -- the three
    // buttons stand in the wood now, on the flyer band, and there is no
    // second world to swap to. buildRoom and its shell are gone with it.
    if (level_) {
        // THE LEVEL REPLACES THE WORLD TOO, for the reason above the stage
        // branch below gives: "this level is in a seperate world from the
        // main world" is a statement about what a RAY can find, and the
        // only way to mean it is for the wood not to be in the structure.
        // One instance -- the building and its slab are one asset and one
        // BLAS, because they are one place.
        // ONE INSTANCE PER BLOCK, not one for the place. The level is cut
        // into 64-voxel columns so a bullet can re-mesh what it hit without
        // re-meshing the map -- see buildLevelBlas. Each block carries its
        // own corner in the transform; an empty one has no structure and is
        // skipped, which is most of the sky above this map.
        for (size_t bi = 0; bi < levelBlocks_.size(); ++bi) {
            if (!levelBlocks_[bi].valid()) continue;
            const int bx = int(bi) % levelBX_, bz = int(bi) / levelBX_;
            RtInstanceDesc lv = {};
            writeTransform(lv, kI, kLevelAtX + float(bx * kLevelBlockVox) * VOXEL_M, kLevelAtY,
                           kLevelAtZ + float(bz * kLevelBlockVox) * VOXEL_M);
            lv.instanceMask = kMaskWorld;
            lv.accelerationStructure = levelBlocks_[bi].as->getGpuAddress();
            V6Instance info{};
            info.triOffset = levelBlockTri_[bi];
            info.kind = KIND_TERRAIN;
            info.tint = float3(1.0f, 1.0f, 1.0f);
            push(lv, info);
        }
    } else if (stage_) {
        if (stageBlas_.valid()) {
            RtInstanceDesc deck = {};
            writeTransform(deck, kI, kStageAtX, kStageAtY, kStageAtZ);
            deck.instanceMask = kMaskWorld;
            deck.accelerationStructure = stageBlas_.as->getGpuAddress();
            V6Instance info{};
            info.triOffset = stageTri_;
            info.kind = KIND_TERRAIN;
            info.tint = float3(1.0f, 1.0f, 1.0f);
            push(deck, info);
        }
    } else {
    if (waterBlas_.as) {
        RtInstanceDesc water = {};
        writeTransform(water, kI, 0.0f, 0.0f, 0.0f);
        water.instanceMask = kMaskWorld;
        water.accelerationStructure = waterBlas_.as->getGpuAddress();
        V6Instance info{};
        info.triOffset = waterTriOffset_;
        info.kind = KIND_WATER;
        info.tint = float3(1.0f, 1.0f, 1.0f);
        push(water, info);
    }

    // -- DISTANT PINECONES ARE LEFT OUT OF THE TOP LEVEL (2026-09-27) ------
    //
    // (user: "the performance dropped".) Measured on a flight: a rebuild is
    // 4.5 ms at 67.5k instances -- 2.7 assembling this list, 1.6 uploading
    // it -- and it runs on most streaming frames. Thirty thousand of those
    // instances are pinecones: a hand-sized model hung in a crown, one
    // instance each. Past six chunks (154 m) a cone is under half a pixel
    // at the internal resolution and nothing can see it, so it is not
    // listed there. Its placement, slot and collider are untouched -- this
    // is the list the device traces and nothing else, and no CPU code maps
    // a TLAS index back to a placement (the index only reaches gInstances).
    // A chunk crossing reruns the ring and rebuilds, so the cut follows you.
    auto conesOut = [&](const Chunk &c) {
        const int dx = c.cx - lastCx_, dz = c.cz - lastCz_;
        return dx * dx + dz * dz > kConeChunks * kConeChunks;
    };
    // -- THE WORLD'S INSTANCES: PLANNED ON ONE THREAD, COPIED ON MANY ------
    //
    // (user 2026-09-30: "the hitching is currently really bad".) Measured
    // on a 25 m/s walk: 57,831 instances took 2.6-2.9 ms to assemble, a
    // rebuild nearly every frame -- 50 ns an instance, 2.5 GB/s, which is
    // not the memory's limit but one core walking two arrays. So the walk
    // is split: this thread lays out where every chunk's block goes (a few
    // thousand entries, and the terrain instances written in place), the
    // arrays are sized once, and the blocks are copied -- and their ids
    // written -- side by side on the pool. The result is the array the
    // serial loop built, instance for instance, in the same order.
    //
    // A WHOLE CHUNK'S DECOR IN TWO COPIES, not one push per instance: the
    // per-instance lambda measured ~47 ns an instance -- 1.5 ms of a 1.9 ms
    // rebuild at 32k -- for what is a memcpy and an index. The id has to
    // be the array position (gInstances is indexed by it), so the new
    // range is walked once to write it.
    struct TlasJob {
        const RtInstanceDesc *d = nullptr;
        const V6Instance *in = nullptr;
        const Chunk *filter = nullptr;   // non-null: skip its cones (kind 4) -- see conesOut
        size_t n = 0;                    // instances written
        size_t dst = 0;
    };
    struct TlasOne {
        RtInstanceDesc d;
        V6Instance in;
        size_t dst;
    };
    const auto ttP = std::chrono::steady_clock::now();
    prof_.tlasBandMs += std::chrono::duration<double, std::milli>(ttP - tt0).count();
    std::vector<TlasJob> jobs;
    std::vector<TlasOne> ones;
    jobs.reserve(chunks_.size() + far_.size());
    ones.reserve(chunks_.size() + far_.size());
    size_t at = instanceDescs_.size();
    std::vector<SwayDecorRun> swayRuns;   // where each near chunk's decor lands -- see selectSway
    auto planDecor = [&](const Chunk &c) {
        TlasJob j;
        j.d = c.decorDesc.data();
        j.in = c.decorInfo.data();
        j.dst = at;
        if (!conesOut(c) || c.decorAt.size() != c.decorDesc.size() || c.decorKind[4] == 0) {
            j.n = c.decorDesc.size();
        } else {
            j.filter = &c;
            if (c.nonConeOf != c.decorDesc.size()) {   // counted once per decor set
                c.nonCone = 0;
                for (size_t i = 0; i < c.decorDesc.size(); ++i) c.nonCone += c.decorAt[i].kind != 4;
                c.nonConeOf = c.decorDesc.size();
            }
            j.n = c.nonCone;
        }
        at += j.n;
        if (j.n) {
            jobs.push_back(j);
            swayRuns.push_back({&c, j.dst, j.filter != nullptr});
        }
    };
    static const bool lookupOld = std::getenv("V2_TLAS_OLD") != nullptr;   // see the far ring's walk below
    auto planTerrain = [&](const auto &c) {
        TlasOne o{};
        // Chunk meshes are already in world space, so the transform is
        // identity -- the instance exists to carry the triangle offset, not
        // to place anything.
        writeTransform(o.d, kI, 0.0f, 0.0f, 0.0f);
        o.d.instanceMask = kMaskWorld;
        o.d.accelerationStructure = lookupOld ? c.blas.as->getGpuAddress() : c.blas.gpuAddress();   // see Blas::gpuAddress
        o.in.triOffset = c.triOffset;
        o.in.kind = KIND_TERRAIN;
        o.in.tint = float3(1.0f, 1.0f, 1.0f);
        // a map read, once a chunk -- again only if the tables were laid since
        const uint32_t tk = desertTable_ * 65537u + arcticTable_ + tropicsTable_ * 257u + 1u;
        if (c.tableAt == 0xFFFFFFFFu || c.tableKey != tk) c.tableAt = terrainTableAt(c.cx, c.cz), c.tableKey = tk;
        o.in.matBase = c.tableAt;
        o.dst = at++;
        ones.push_back(o);
    };
    for (const auto &kv : chunks_) {
        const Chunk &c = kv.second;
        // NOTHING TO POINT AT. A chunk of pure air built no structure, so
        // there is no address to give the instance -- and a TLAS entry with
        // a null one is not an empty instance, it is a fault. Its decor
        // below is still placed: a tree stands in the air above a chunk
        // with no ground in it perfectly well.
        if (c.blas.as) planTerrain(c);
        if (c.grassBlas.as && c.grassTri != TriPool::kInvalid) {   // its blades -- see Chunk::grassBlas
            TlasOne o{};
            writeTransform(o.d, kI, 0.0f, 0.0f, 0.0f);
            o.d.instanceMask = kMaskWorld;
            o.d.accelerationStructure = c.grassBlas.gpuAddress();
            o.in.triOffset = c.grassTri;
            o.in.kind = KIND_TERRAIN;
            o.in.tint = float3(1.0f, 1.0f, 1.0f);
            const uint32_t tk = desertTable_ * 65537u + arcticTable_ + tropicsTable_ * 257u + 1u;
            if (c.tableAt == 0xFFFFFFFFu || c.tableKey != tk) c.tableAt = terrainTableAt(c.cx, c.cz), c.tableKey = tk;
            o.in.matBase = c.tableAt;
            o.dst = at++;
            ones.push_back(o);
        }
        planDecor(c);
    }
    const auto ttN = std::chrono::steady_clock::now();   // V2_TLAS_PROF
    ULONG64 cyN = 0, cyF = 0;   // the thread's own cycles: preempted, or slow? (V2_TLAS_PROF)
    QueryThreadCycleTime(GetCurrentThread(), &cyN);
    // THE FAR RING, wherever the near ring is not. A key resident in both
    // is the band kFarMargin keeps overlapped, or a near chunk that has
    // just arrived over its far form -- either way the near one is drawn.
    // ONE WALK DOWN BOTH MAPS, NOT A LOOKUP A CHUNK (2026-10-06 TLAS pass):
    // far_ and chunks_ are both std::map on the same key, so the near map is
    // walked alongside -- the same test as chunks_.count, without ~3,800 tree
    // descents a rebuild. V2_TLAS_OLD=1 is the old lookup (and the old address
    // reads, see Blas::gpuAddress), for A/B.
    auto nearIt = chunks_.begin();
    for (const auto &kv : far_) {
        if (lookupOld) {
            if (chunks_.count(kv.first)) continue;
        } else {
            while (nearIt != chunks_.end() && nearIt->first < kv.first) ++nearIt;
            if (nearIt != chunks_.end() && nearIt->first == kv.first) continue;
        }
        const FarChunk &c = kv.second;
        if (c.blas.as) planTerrain(c);
        TlasJob j;
        j.d = c.decorDesc.data();
        j.in = c.decorInfo.data();
        j.n = c.decorDesc.size();
        j.dst = at;
        at += j.n;
        if (j.n) {
            jobs.push_back(j);
            swayRuns.push_back({nullptr, j.dst, false, &c, j.n});   // EVERY TREE sways -- see selectSway
        }
    }
    const auto ttF = std::chrono::steady_clock::now();   // V2_TLAS_PROF
    QueryThreadCycleTime(GetCurrentThread(), &cyF);
    tlasNearLast_ = std::chrono::duration<double, std::milli>(ttN - ttP).count();
    tlasFarLast_ = std::chrono::duration<double, std::milli>(ttF - ttN).count();
    tlasFarMcyLast_ = double(cyF - cyN) * 1e-6;
    // THE HORIZON, as updateHorizon planned it -- terrain only, no decor.
    for (const auto &[hk, hs] : horizon_.draw) {
        const auto it = horizon_.tiles.find(hk);
        if (it == horizon_.tiles.end()) continue;
        const HorizonSub &sb = it->second.sub[hs];
        if (!sb.blas.as || sb.tris == 0) continue;
        TlasOne o{};
        writeTransform(o.d, kI, 0.0f, 0.0f, 0.0f);
        o.d.instanceMask = kMaskWorld;
        o.d.accelerationStructure = sb.blas.gpuAddress();
        o.in.triOffset = sb.triOffset;
        o.in.kind = KIND_TERRAIN;
        o.in.tint = float3(1.0f, 1.0f, 1.0f);
        o.in.matBase = hs == 1 ? desertTable_ : hs == 2 ? arcticTable_ : hs == 3 ? tropicsTable_ : 0u;
        o.dst = at++;
        ones.push_back(o);
    }
    const auto ttC = std::chrono::steady_clock::now();
    prof_.tlasPlanMs += std::chrono::duration<double, std::milli>(ttC - ttP).count();
    tlasBandLast_ = std::chrono::duration<double, std::milli>(ttP - tt0).count();
    tlasPlanLast_ = std::chrono::duration<double, std::milli>(ttC - ttP).count();
    instanceDescs_.resize(at);
    instanceInfos_.resize(at);
    for (const TlasOne &o : ones) {
        instanceDescs_[o.dst] = o.d;
        instanceDescs_[o.dst].instanceID = uint32_t(o.dst);
        instanceInfos_[o.dst] = o.in;
    }
    std::atomic<int> flagged{0};
    RtInstanceDesc *const outD = instanceDescs_.data();
    V6Instance *const outI = instanceInfos_.data();
    std::for_each(std::execution::par, jobs.begin(), jobs.end(), [&](const TlasJob &j) {
        int f = 0;
        if (!j.filter) {
            std::memcpy(outD + j.dst, j.d, j.n * sizeof(RtInstanceDesc));
            std::memcpy(outI + j.dst, j.in, j.n * sizeof(V6Instance));
            for (size_t k = 0; k < j.n; ++k) {
                outD[j.dst + k].instanceID = uint32_t(j.dst + k);
                f += (outI[j.dst + k].treeFlags & 1u) != 0;
            }
        } else {
            size_t w = j.dst;
            for (size_t i = 0; i < j.filter->decorDesc.size(); ++i) {
                if (j.filter->decorAt[i].kind == 4) continue;
                outD[w] = j.d[i];
                outD[w].instanceID = uint32_t(w);
                outI[w] = j.in[i];
                f += (outI[w].treeFlags & 1u) != 0;
                ++w;
            }
        }
        if (f) flagged.fetch_add(f, std::memory_order_relaxed);
    });
    tlasTreeFlagged_ += flagged.load();
    prof_.tlasCopyMs += std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - ttC).count();
    tlasCopyLast_ = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - ttC).count();
    // THE PLANTS IN THE WIND: pick the near ones, mask their chunk instances
    // off and give them the sway band (world/world_sway.cpp)
    tlasSwayT0_ = std::chrono::steady_clock::now();
    selectSway(outD, outI, swayRuns);
    tlasSwayMs_ = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - tlasSwayT0_).count();
    }  // ...and the end of the "not on the stage" branch above.

    const auto tt1 = std::chrono::steady_clock::now();
    const uint32_t n = uint32_t(instanceDescs_.size());
    // -- THE INSTANCES GO UP THROUGH THE STAGING RING, NOT updateBuffer (2026-10-08,
    //    "where were we with the fps lows?") -----------------------------------------
    // Every TLAS spike in the 1% lows runs was this upload: 19-76 ms against an
    // average of 1.3 (V2_TLAS_PROF, running in the pines under 800-1400 MB of
    // ballast, old build and new alike). ~70k instances is ~4.5 MB of descs plus
    // the infos, and Falcor's updateBuffer takes an upload page of that size from
    // its own heap -- a committed buffer made on the spot when its pages are spent,
    // which under memory pressure is the stall. upRing_ is mapped once and recycled
    // by epoch: a memcpy and a copy, nothing allocated. Falls back to updateBuffer
    // when the ring is full. V2_TLAS_UPLOAD_OLD=1 is the old path, for A/B.
    static const bool upOld = std::getenv("V2_TLAS_UPLOAD_OLD") != nullptr;
    if (!upRing_.buf && !upRingTried_) {
        upRingTried_ = true;
        upRing_.init(device_, 128ull << 20);
    }
    auto upload = [&](Buffer *dst, const void *src, uint64_t bytes) {
        uint64_t off = 0;
        if (!upOld && bytes && upRing_.alloc(bytes, epoch_, &off)) {
            copyWide(upRing_.ptr + off, src, size_t(bytes));
            ctx_->copyBufferRegion(dst, 0, upRing_.buf.get(), off, bytes);
        } else if (bytes) {
            ctx_->updateBuffer(dst, src, 0, bytes);
        }
    };
    ensureBuffer(instanceDescBuf_, n * sizeof(RtInstanceDesc), ResourceBindFlags::ShaderResource,
                 "v2::instanceDescs");
    upload(instanceDescBuf_.get(), instanceDescs_.data(), uint64_t(n) * sizeof(RtInstanceDesc));

    if (!instanceInfo_ || instanceInfo_->getElementCount() < n) {
        // HALF AGAIN, so a ring that grows by a chunk does not reallocate
        // on every rebuild -- a committed-resource create under ~7 GB of
        // VRAM was a 10-30 ms frame (see ensureBuffer)
        instanceInfo_ = device_->createStructuredBuffer(
            sizeof(V6Instance), std::max(n + n / 2, 1u), ResourceBindFlags::ShaderResource,
            Falcor::MemoryType::DeviceLocal);
        instanceInfo_->setName("v2::instances");
    }
    if (n > 0) upload(instanceInfo_.get(), instanceInfos_.data(), uint64_t(n) * sizeof(V6Instance));

    const auto tt2 = std::chrono::steady_clock::now();
    RtAccelerationStructureBuildInputs inputs = {};
    inputs.kind = RtAccelerationStructureKind::TopLevel;
    // No compaction here, unlike the bottom-level structures: this is
    // rebuilt every time the ring moves, and the compaction pass costs a
    // second flush for a structure that is a few megabytes at most.
    //
    // ALLOW_UPDATE, so the held item can be moved with a refit instead of a
    // rebuild -- see setHeldInstance for the measurement that makes that
    // the difference between affordable and not. It is asked for only when
    // there is something to move: the flag costs a little build time and a
    // little traversal speed on a structure that would otherwise never be
    // updated, and a world with nothing in the hand should not pay it.
    inputs.flags = RtAccelerationStructureBuildFlags::PreferFastTrace;
    if (!held_.empty() || !flyers_.empty())
        inputs.flags = inputs.flags | RtAccelerationStructureBuildFlags::AllowUpdate;
    inputs.descCount = n;
    inputs.instanceDescs = instanceDescBuf_->getGpuAddress();
    // -- AND THE UPLOAD HAS TO LAND BEFORE THE BUILD READS IT (2026-09-23) --
    //
    // Found by the D3D12 debug layer, once --debug could print what it says
    // (see App::drainInfoQueue): every top-level build read this buffer in
    // COPY_DEST, straight after the updateBuffer that filled it. Falcor
    // transitions what a SHADER binds; a build takes the buffer by GPU
    // address, so nothing moved it and nothing ordered the copy before the
    // read. NVIDIA's driver let it through -- which is why it never showed
    // as a crash -- but it is a hazard the specification does not promise
    // to survive, and the symptom it would have is a top level built from
    // half-written instances for one frame: a flicker nobody could pin.
    ctx_->resourceBarrier(instanceDescBuf_.get(), Falcor::Resource::State::NonPixelShader);

    const auto pre = RtAccelerationStructure::getPrebuildInfo(device_.get(), inputs);
    ensureBuffer(tlasScratch_, pre.scratchDataSize, ResourceBindFlags::UnorderedAccess,
                 "v2::tlasScratch");
    // Its own buffer rather than sharing the build's: an update is issued
    // in the middle of a frame that may also have rebuilt, and the driver
    // is entitled to still be reading the build scratch.
    // ...and EITHER MOVER, matching the flag above it. This asked only
    // about the hand, which was the whole truth until something else in
    // this world moved: an --out render loads no viewmodel at all, so a
    // flock published into a structure with no update scratch was a refit
    // that returned at its first line and sixty-four butterflies that were
    // never in the picture.
    if (!held_.empty() || !flyers_.empty())
        ensureBuffer(tlasUpdateScratch_, pre.updateScratchDataSize,
                     ResourceBindFlags::UnorderedAccess, "v2::tlasUpdateScratch");

    // The structure object wraps a buffer and does not own it, so a grown
    // buffer means a new object as well.
    if (!tlasBuffer_ || tlasBuffer_->getSize() < pre.resultDataMaxSize) {
        tlasBuffer_ = device_->createBuffer(pre.resultDataMaxSize + pre.resultDataMaxSize / 2,   // headroom -- see instanceInfo_
                                            ResourceBindFlags::AccelerationStructure,
                                            Falcor::MemoryType::DeviceLocal);
        tlasBuffer_->setName("v2::tlas");
        tlas_ = nullptr;
    }
    if (!tlas_) {
        RtAccelerationStructure::Desc d;
        d.setKind(RtAccelerationStructureKind::TopLevel);
        d.setBuffer(tlasBuffer_, 0, tlasBuffer_->getSize());
        tlas_ = RtAccelerationStructure::create(device_, d);
    } else {
        ctx_->uavBarrier(tlasBuffer_.get());
        ctx_->uavBarrier(tlasScratch_.get());
    }

    RtAccelerationStructure::BuildDesc bd = {};
    bd.inputs = inputs;
    bd.source = nullptr;
    bd.dest = tlas_.get();
    bd.scratchData = tlasScratch_->getGpuAddress();
    ctx_->buildAccelerationStructure(bd, 0, nullptr);
    ctx_->uavBarrier(tlasBuffer_.get());
    {
        const auto tt3 = std::chrono::steady_clock::now();
        prof_.tlasAsmMs += std::chrono::duration<double, std::milli>(tt1 - tt0).count();
        prof_.tlasUpMs += std::chrono::duration<double, std::milli>(tt2 - tt1).count();
        prof_.tlasBuildMs += std::chrono::duration<double, std::milli>(tt3 - tt2).count();
        prof_.tlasInstances = n;
        // V2_TLAS_PROF: any rebuild over 5 ms, stage by stage (2026-10-06 1% lows pass)
        static const bool tp = std::getenv("V2_TLAS_PROF") != nullptr;
        const double tot = std::chrono::duration<double, std::milli>(tt3 - tt0).count();
        if (tp && tot > 5.0)
            std::printf("  tlasprof %.1f ms  assemble %.1f (bands %.1f plan %.1f [near %.1f far %.1f = %.2f Mcycles] copy %.1f sway %.1f)  upload %.1f  build %.1f  n %u\n", tot,
                        std::chrono::duration<double, std::milli>(tt1 - tt0).count(), tlasBandLast_, tlasPlanLast_,
                        tlasNearLast_, tlasFarLast_, tlasFarMcyLast_, tlasCopyLast_, tlasSwayMs_,
                        std::chrono::duration<double, std::milli>(tt2 - tt1).count(),
                        std::chrono::duration<double, std::milli>(tt3 - tt2).count(), n);
        tlasSwayMs_ = 0.0;
    }
    prof_.tlasMs +=
        std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - tt0)
            .count();
    ++prof_.tlasCalls;
}

// ---------------------------------------------------------------------------
// THE BLADES -- see ChunkBuild::grassMesh and Chunk::grassBlas.
// ---------------------------------------------------------------------------
void World::buildChunkGrass(Chunk &c, long long key, const VoxMesh &m) {
    if (m.triCount() == 0) return;
    const auto t0 = std::chrono::steady_clock::now();
    c.grassBlas = recordChunkBuild(m, key, /*far=*/false, /*part=*/1);
    const auto t1 = std::chrono::steady_clock::now();
    c.grassTri = pool_.upload(ctx_, m.tri);
    bladeRecMs_ += std::chrono::duration<double, std::milli>(t1 - t0).count();   // V2_DEBRIS_PROF -- see update
    bladeUpMs_ += std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t1).count();
    c.grassTris = m.triCount();
    if (c.grassTri == TriPool::kInvalid) {   // the tripwire adoptMany has, for the blades
        std::printf("v2: CHUNK %d,%d GRASS DROPPED -- the tri pool refused %zu units\n", c.cx, c.cz, m.tri.size());
        c.grassBlas = Blas{};
        c.grassTris = 0;
    }
}

void World::releaseChunkGrass(Chunk &c) {
    if (c.grassTri != TriPool::kInvalid) pool_.release(c.grassTri, c.grassTris);
    c.grassTri = TriPool::kInvalid;
    c.grassTris = 0;
}

// One a frame, two when they queue (a run): each is a chunk's blades, built
// only if that adoption of the chunk is still the one in the world.
//
// -- THE BLADES NEVER CAME WHILE THE GROUND STREAMED (user 2026-10-08: "the grass
//    doesnt load at all and it looks like dirt, and then it loads in", and a
//    video flying over Tahoe: the plateau ahead bare until the flight stopped) --
// The budget check broke out whenever the ground had built anything this frame
// and one more would pass kBuildTrisFrame -- and a detail chunk is 100-230 k
// triangles on its own, so while chunks arrived (every frame of a flight) NO
// blades were built at all, past the 5 chunks that get theirs with the ground.
// Now: ONE ALWAYS GOES, as the note above says it should; the rest come out of
// the budget (twice it with a backlog of twelve); four a frame from 25 queued;
// and the NEAREST the ring's centre goes first, not the oldest -- a flight that
// turns leaves the queue's head behind it.
bool World::tickChunkGrass() {
    if (grassQ_.empty()) return false;
    const size_t queued = grassQ_.size();
    // ONE HEAVY BUILD A FRAME (2026-10-08 lows pass -- see the far ring's rule in
    // World::update): a frame that adopted a near chunk builds no blades unless twelve
    // are waiting; the next frame without one takes them. V2_ONE_HEAVY=0: as before.
    static const bool kOneHeavy = !(std::getenv("V2_ONE_HEAVY") && std::atoi(std::getenv("V2_ONE_HEAVY")) == 0);
    if (kOneHeavy && inFrameStream_ && lastAdopted_ > 0 && queued <= 12) return false;
    int budget = streamOld() ? (queued > 6 ? 2 : 1) : (queued > 24 ? 4 : (queued > 6 ? 2 : 1));
    if (!inFrameStream_) budget = 1 << 20;   // the load, a hop: all of it
    const size_t cap = queued > 12 && !streamOld() ? 2 * buildTrisCap() : buildTrisCap();
    bool any = false;
    // THE STALE ONES OUT IN ONE PASS, freed off the main thread (2026-10-08 lows pass):
    // erasing each from the middle of the queue as the scan met it, and freeing its
    // blades' mesh here, was a 14.7 ms update with 0.2 ms of building in it
    {
        std::vector<GrassBuild> dead;
        size_t w = 0;
        for (size_t r = 0; r < grassQ_.size(); ++r) {
            const auto it = chunks_.find(grassQ_[r].key);
            if (it == chunks_.end() || it->second.grassSerial != grassQ_[r].serial || it->second.grassBlas.as)
                dead.push_back(std::move(grassQ_[r]));
            else {
                if (w != r) grassQ_[w] = std::move(grassQ_[r]);
                ++w;
            }
        }
        grassQ_.resize(w);
        if (!dead.empty()) std::thread([d = std::move(dead)]() mutable { d.clear(); }).detach();
    }
    while (budget > 0 && !grassQ_.empty()) {
        // the nearest (all still wanted: the stale ones went above)
        size_t pick = grassQ_.size();
        long long best = -1;
        for (size_t q = 0; q < grassQ_.size(); ++q) {
            const auto it = chunks_.find(grassQ_[q].key);
            if (it == chunks_.end()) continue;
            const long long dx = it->second.cx - lastCx_, dz = it->second.cz - lastCz_;
            const long long d2 = dx * dx + dz * dz;
            if (best < 0 || d2 < best) { best = d2; pick = q; }
        }
        if (best < 0) break;   // nothing left that is still wanted
        // OUT OF WHAT THE FRAME'S BUILD BUDGET HAS LEFT -- after the first
        if (any && inFrameStream_ && !buildBudgetOff() &&
            buildTrisFrame_ + grassQ_[pick].mesh.triCount() > cap)
            break;
        GrassBuild g = std::move(grassQ_[pick]);
        grassQ_.erase(grassQ_.begin() + ptrdiff_t(pick));
        buildChunkGrass(chunks_.find(g.key)->second, g.key, g.mesh);
        any = true;
        --budget;
    }
    return any;
}

}  // namespace v2
