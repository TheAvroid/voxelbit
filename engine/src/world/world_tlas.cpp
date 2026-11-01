// ---------------------------------------------------------------------------
// world_tlas.cpp -- the top-level structure, laid out from the bands that are
// left: the tool in the hand, the arrows, the drops, the flyer band (life,
// particles, rounds, the menus), the debris -- and the arcade's level or stage.
//
// THE TERRAIN'S BANDS ARE GONE (2026-10-09, "rip it all"): no chunks, no far
// ring, no horizon, no decor, no sway, no water plane. A new voxel store adds
// its instances after the moving bands, where the chunks used to go.
// ---------------------------------------------------------------------------
#include <thread>
#include "world/world.h"

namespace v2 {

void World::rebuildTlasNow() {
    static const bool kWhy = std::getenv("V2_TLAS_WHY") != nullptr;
    if (kWhy) {
        static std::map<std::string, int> why;
        static auto since = std::chrono::steady_clock::now();
        ++why[tlasWhy_ && *tlasWhy_ ? tlasWhy_ : "?"];
        if (std::chrono::steady_clock::now() - since > std::chrono::seconds(10)) {
            std::string line;
            for (const auto &kv : why) line += "  " + kv.first + " " + std::to_string(kv.second);
            std::printf("tlas why (10 s):%s\n", line.c_str());
            std::fflush(stdout);
            why.clear();
            since = std::chrono::steady_clock::now();
        }
    }
    tlasWhy_ = "";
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
    if (!flyers_.empty() && flyers_[0].blas.valid()) bandAny = &flyers_[0].blas;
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
    const int oldDrop = dropBase_, oldFlyer = flyerBase_, oldDebris = debrisBase_, oldDyn = dynEnd_;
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
        info.kind = heldInWorld_ ? KIND_FLYER : KIND_HELD;   // (in the fist in F5 -- see setHeldInstance)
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
        // -- ...AND THE LEFT HAND, ONE SLOT (user 2026-10-12: the torch in the left hand) --
        //
        // Reserved like the shafts, masked off until setOffHandInstance shows it. MASK_HELD so the camera's held
        // trace wins its pixel exactly as it does the right hand's; KIND_FLYER and not KIND_HELD, because the
        // tracer's held reprojection (V6Params::heldPrev0) is the RIGHT hand's pose -- this one is tracked by
        // place() through prevOffset like a shaft.
        offHandIdx_ = int(instanceDescs_.size());
        {
            RtInstanceDesc oh = {};
            writeTransform(oh, kI, 0.0f, 0.0f, 0.0f);
            oh.instanceMask = 0;
            oh.accelerationStructure = held_[m].blas.as->getGpuAddress();
            V6Instance oi{};
            oi.triOffset = held_[m].tri;
            oi.matBase = held_[m].matBase;
            oi.kind = KIND_FLYER;
            oi.tint = float3(1.0f, 1.0f, 1.0f);
            push(oh, oi);
        }
        // -- ...AND THE ROD'S LINE, A ROW A SLOT (user 2026-10-24) -- reserved like the left hand's, masked off until
        //    setLinePieceInstance shows one
        linePieceIdx_ = int(instanceDescs_.size());
        for (int i = 0; i < kLinePieceInstances; ++i) {
            RtInstanceDesc lp = {};
            writeTransform(lp, kI, 0.0f, 0.0f, 0.0f);
            lp.instanceMask = 0;
            lp.accelerationStructure = held_[m].blas.as->getGpuAddress();
            V6Instance li{};
            li.triOffset = held_[m].tri;
            li.matBase = held_[m].matBase;
            li.kind = KIND_FLYER;
            li.tint = float3(1.0f, 1.0f, 1.0f);
            push(lp, li);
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
        if (!flyers_.empty() && flyers_[0].blas.valid()) anyBlas = &flyers_[0].blas;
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

    dynEnd_ = int(instanceDescs_.size());
    if (dynEnd_ == oldDyn && dropBase_ == oldDrop && flyerBase_ == oldFlyer && debrisBase_ == oldDebris)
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
    }

    // -- THE TREES (world/treestream.h): the KEPT band after everything else, in
    //    the wood only -- see setTreeBand. Rewritten whole only when it moved
    //    (the prefix changed length) or a model's structure did (compaction).
    const uint32_t n0 = uint32_t(instanceDescs_.size());
    const uint32_t nt = (!level_ && !stage_) ? uint32_t(treeDescs_.size()) : 0u;
    bool treeAll = treeUpAll_;
    if (nt) {
        bool moved = treeBase_ != int(n0);
        for (int m : treeModels_) {
            const uint64_t a = (m >= 0 && m < int(flyers_.size()) && flyers_[size_t(m)].blas.as)
                                   ? flyers_[size_t(m)].blas.as->getGpuAddress() : 0;
            if (size_t(m) < treeAsSeen_.size() && treeAsSeen_[size_t(m)] != a) moved = true;
        }
        if (moved) {
            treeBase_ = int(n0);
            treeAsSeen_.assign(flyers_.size(), 0);
            for (int m : treeModels_)
                if (m >= 0 && m < int(flyers_.size()) && flyers_[size_t(m)].blas.as)
                    treeAsSeen_[size_t(m)] = flyers_[size_t(m)].blas.as->getGpuAddress();
            for (size_t s = 0; s < treeDescs_.size(); ++s) writeTreeSlot(s);
            treeAll = true;
        }
    } else {
        treeAll = true;   // the band was not in this build: it goes up whole next time
        treeBase_ = -1;
    }

    const auto tt1 = std::chrono::steady_clock::now();
    // ...AND THE GROUND BAND after it (world/groundmesh.h), whole every build
    const uint32_t ng = (!level_ && !stage_) ? uint32_t(groundDescs_.size()) : 0u;
    // THE BAND PACKED (treeRuns_): the descs hold only its runs; the infos keep every slot's place
    // (a new packing moves every desc, but no info -- an info sits at its SLOT: only the descs go up
    // whole; the infos, ~20 MB of them, only where written -- they overflowed the upload ring)
    std::vector<std::pair<uint32_t, uint32_t>> freshRuns;
    const int repacked = nt ? repackTrees(&freshRuns) : 0;
    const bool descsAll = repacked == 2;
    const uint32_t np = nt ? treePacked_ : 0u;
    const uint32_t n = n0 + np + ng;          // descs: the top level's instances
    const uint32_t ni = n0 + nt + ng;         // infos: indexed by instance ID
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
    auto upload = [&](Buffer *dst, const void *src, uint64_t bytes, uint64_t at = 0) {
        uint64_t off = 0;
        if (!upOld && bytes && upRing_.alloc(bytes, epoch_, &off)) {
            copyWide(upRing_.ptr + off, src, size_t(bytes));
            ctx_->copyBufferRegion(dst, at, upRing_.buf.get(), off, bytes);
        } else if (bytes) {
            ctx_->updateBuffer(dst, src, at, bytes);
        }
    };
    {
        const Buffer *was = instanceDescBuf_.get();
        ensureBuffer(instanceDescBuf_, n * sizeof(RtInstanceDesc), ResourceBindFlags::ShaderResource,
                     "v2::instanceDescs");
        if (instanceDescBuf_.get() != was) treeAll = true;   // a new buffer holds nothing yet
    }
    // (on the deck, the flyer band goes up with only the deck's own slots showing -- see withStageMask)
    withStageMask([&] { upload(instanceDescBuf_.get(), instanceDescs_.data(), uint64_t(n0) * sizeof(RtInstanceDesc)); });

    if (!instanceInfo_ || instanceInfo_->getElementCount() < ni) {
        // HALF AGAIN, so a ring that grows by a chunk does not reallocate
        // on every rebuild -- a committed-resource create under ~7 GB of
        // VRAM was a 10-30 ms frame (see ensureBuffer)
        instanceInfo_ = device_->createStructuredBuffer(
            sizeof(V6Instance), std::max(ni + ni / 2, 1u), ResourceBindFlags::ShaderResource,
            Falcor::MemoryType::DeviceLocal);
        instanceInfo_->setName("v2::instances");
        treeAll = true;
    }
    if (n0 > 0) upload(instanceInfo_.get(), instanceInfos_.data(), uint64_t(n0) * sizeof(V6Instance));
    // THE TREE BAND: whole, or only the slot ranges written since the last build
    if (nt) {
        auto band = [&](size_t a, size_t b) {
            if (b <= a) return;
            uploadTreeDescs(a, b, [&](uint64_t at, const void *src, uint64_t bytes) {
                upload(instanceDescBuf_.get(), src, bytes, at);
            });
            upload(instanceInfo_.get(), &treeInfos_[a], uint64_t(b - a) * sizeof(V6Instance),
                   uint64_t(n0 + a) * sizeof(V6Instance));
        };
        if (treeAll) {
            band(0, nt);
        } else {
            if (descsAll)
                uploadTreeDescs(0, nt, [&](uint64_t at, const void *src, uint64_t bytes) {
                    upload(instanceDescBuf_.get(), src, bytes, at);
                });
            else   // (runs added at the end: theirs whole, their empty slots too)
                for (const auto &r : freshRuns)
                    uploadTreeDescs(r.first, r.second, [&](uint64_t at, const void *src, uint64_t bytes) {
                        upload(instanceDescBuf_.get(), src, bytes, at);
                    });
            std::sort(treeDirty_.begin(), treeDirty_.end());
            size_t a = 0, b = 0;
            for (const auto &r : treeDirty_) {
                const size_t ra = std::min<size_t>(size_t(std::max(r.first, 0)), nt), rb = std::min<size_t>(size_t(std::max(r.second, 0)), nt);
                if (rb <= ra) continue;
                if (b > a && ra <= b + 64) { b = std::max(b, rb); continue; }   // close enough: one copy
                band(a, b);
                a = ra, b = rb;
            }
            band(a, b);
        }
        treeDirty_.clear();
        treeUpAll_ = false;
    }
    if (ng) {
        for (uint32_t i = 0; i < ng; ++i) groundDescs_[i].instanceID = n0 + nt + i;
        upload(instanceDescBuf_.get(), groundDescs_.data(), uint64_t(ng) * sizeof(RtInstanceDesc),
               uint64_t(n0 + np) * sizeof(RtInstanceDesc));
        upload(instanceInfo_.get(), groundInfos_.data(), uint64_t(ng) * sizeof(V6Instance),
               uint64_t(n0 + nt) * sizeof(V6Instance));
    }
    tlasCount_ = n;
    // V2_TLAS_COUNT: what a rebuild is built over, every 60th (a MEASURING print, 2026-10-11)
    static const bool kCount = std::getenv("V2_TLAS_COUNT") != nullptr;
    if (kCount) {
        static int nb = 0;
        if (nb++ % 60 == 0)
            std::printf("[tlas] build %d: %u instances = prefix %u + tree band %u packed of %u (%d drawn, %zu runs) + ground %u\n",
                        nb, n, n0, np, nt, int(treeDrawn_), treeRuns_.size(), ng);
    }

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
    inputs.descCount = n;   // the prefix and the tree band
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

}  // namespace v2

namespace v2 {

// ONE SLOT OF THE TREE BAND, written into the kept arrays: a filled slot is
// its model at its place; an empty one is hidden (mask 0) but still names a
// LIVE structure -- a build reads every instance's bounds, mask or not
// (v2-hidden-instance-needs-live-blas).
void World::writeTreeSlot(size_t s, bool keepPlace) {
    if (treeLive_.size() < treeDescs_.size()) treeLive_.resize(treeDescs_.size(), 0u);
    long long d = 0;
    writeTreeSlotOn(s, keepPlace, &d, &treeUncovered_);
    treeLiveN_ = size_t((long long)treeLiveN_ + d);
}

// THE WHOLE BAND REWRITTEN ON EVERY CORE (user 2026-10-30: "do a fly over on lake tahoe and measure whats causing the
// hitching": a re-base -- every 4096 m of flight -- rewrote all 5.1 M slots on one thread, 70-120 ms, with the trees
// drawn twice as far). Each thread its own slots; the shared count and list merged after
void World::writeTreeSlots(const std::vector<uint32_t> &which) {
    if (which.empty()) return;
    if (treeLive_.size() < treeDescs_.size()) treeLive_.resize(treeDescs_.size(), 0u);
    const unsigned nt = std::max(1u, std::min(16u, std::thread::hardware_concurrency()));
    const size_t per = (which.size() + nt - 1) / nt;
    std::vector<long long> delta(nt, 0);
    std::vector<std::vector<uint32_t>> unc(nt);
    std::vector<std::thread> ts;
    for (unsigned t = 0; t < nt; ++t)
        ts.emplace_back([&, t] {
            const size_t a = size_t(t) * per, b = std::min(which.size(), a + per);
            for (size_t i = a; i < b; ++i) writeTreeSlotOn(which[i], false, &delta[t], &unc[t]);
        });
    for (auto &t : ts) t.join();
    for (unsigned t = 0; t < nt; ++t) {
        treeLiveN_ = size_t((long long)treeLiveN_ + delta[t]);
        treeUncovered_.insert(treeUncovered_.end(), unc[t].begin(), unc[t].end());
    }
}

void World::writeTreeSlotOn(size_t s, bool keepPlace, long long *liveDelta, std::vector<uint32_t> *uncovered) {
    static const float kTurn[4][9] = {{1, 0, 0, 0, 1, 0, 0, 0, 1},
                                      {0, 0, 1, 0, 1, 0, -1, 0, 0},
                                      {-1, 0, 0, 0, 1, 0, 0, 0, -1},
                                      {0, 0, -1, 0, 1, 0, 1, 0, 0}};
    RtInstanceDesc d = {};
    V6Instance info{};
    info.kind = KIND_TREE;
    info.tint = float3(1.0f, 1.0f, 1.0f);
    const TreeSlot &ts = treeSlots_[s];
    const HeldModel *hm = (ts.model >= 0 && ts.model < int(flyers_.size())) ? &flyers_[size_t(ts.model)] : nullptr;
    if (hm && !hm->released && hm->blas.as) {
        // ...LEANING IN THE WIND (swayTrees): x and z gain lean * y -- a shear from the base,
        // which stays where it stands
        float R[9];
        std::memcpy(R, kTurn[ts.turn & 3], sizeof R);
        if (s < treeLeanX_.size()) R[1] += treeLeanX_[s], R[7] += treeLeanZ_[s];
        const float ox = s < treeOffX_.size() ? treeOffX_[s] : 0.0f, oz = s < treeOffZ_.size() ? treeOffZ_[s] : 0.0f;
        writeTransform(d, R, ts.x + ox, ts.y, ts.z + oz);
        d.instanceMask = kMaskWorld;
        d.accelerationStructure = hm->blas.as->getGpuAddress();
        info.triOffset = hm->tri;
        info.matBase = hm->matBase;
        if (size_t(ts.model) < grassModelFlag_.size() && grassModelFlag_[size_t(ts.model)]) info.treeFlags |= 8u;   // a blade
    } else {
        static const float kI[9] = {1, 0, 0, 0, 1, 0, 0, 0, 1};
        static const float kZ[9] = {0, 0, 0, 0, 0, 0, 0, 0, 0};
        // V2_PARK (a MEASURING switch, 2026-10-11): where an empty slot is parked -- 0 a whole tree's box
        // 10 km down (as it was), 1 shrunk to a point there, 2 shrunk to a point inside the scene
        static const int kPark = std::getenv("V2_PARK") ? std::atoi(std::getenv("V2_PARK")) : 0;
        if (kPark == 1) writeTransform(d, kZ, 0.0f, -10000.0f, 0.0f);
        else if (kPark == 2) writeTransform(d, kZ, 0.0f, 2000.0f, 0.0f);
        else writeTransform(d, kI, 0.0f, -10000.0f, 0.0f);
        d.instanceMask = 0;
        for (int m : treeModels_)   // any tree model's structure: they are never released
            if (m >= 0 && m < int(flyers_.size()) && flyers_[size_t(m)].blas.as) {
                d.accelerationStructure = flyers_[size_t(m)].blas.as->getGpuAddress();
                break;
            }
    }
    // AN EMPTIED SLOT UNDER A REFIT KEEPS ITS PLACE (2026-10-11): parked 10 km down, a refit (which
    // keeps the last build's tree and only grows its boxes) stretched a box from the eye to the park
    // and every ray waded through it -- measured, 21-frame runs of 50 ms traces. Hidden where it stood,
    // its box does not move.
    if (keepPlace && d.instanceMask == 0 && s < treeDescs_.size() && treeDescs_[s].instanceMask != 0) {
        std::memcpy(d.transform, treeDescs_[s].transform, sizeof d.transform);
        d.accelerationStructure = treeDescs_[s].accelerationStructure;
    }
    d.instanceID = uint32_t(std::max(treeBase_, 0)) + uint32_t(s);
    treeDescs_[s] = d;
    treeInfos_[s] = info;
    const uint8_t live = d.instanceMask != 0 ? 1u : 0u;
    if (live != treeLive_[s]) {
        *liveDelta += live ? 1 : -1;
        if (live && (s >= treePos_.size() || treePos_[s] < 0)) uncovered->push_back(uint32_t(s));
    }
    treeLive_[s] = live;
}

// THE RUNS OF THE BAND THAT HOLD SOMETHING (see treeRuns_): drawn slots, joined across gaps of
// up to kGap empty ones (an empty slot inside a run is drawn nowhere -- mask 0 -- as before)
int World::repackTrees(std::vector<std::pair<uint32_t, uint32_t>> *fresh) {
    // ON (measured 2026-10-11: walking 68,883 instances a rebuild against 203,404, p99 18.0 vs 18.8 ms; flying
    // the rebuild pass off the median; the image the same). V2_TLAS_PACK=0: every slot, as before.
    static const bool kPack = !(std::getenv("V2_TLAS_PACK") && std::atoi(std::getenv("V2_TLAS_PACK")) == 0);
    // V2_TLAS_KEEP=0: packed afresh at every change, as before 2026-10-28 (see treeRuns_)
    static const bool kKeep = !(std::getenv("V2_TLAS_KEEP") && std::atoi(std::getenv("V2_TLAS_KEEP")) == 0);
    constexpr size_t kGap = 64;
    const size_t n = treeDescs_.size();
    if (treeLive_.size() != n) treeLive_.resize(n, 0u);
    // -- RUNS ADDED AT THE END: the slots drawn since the last build that no run holds, joined across kGap empty
    //    ones (never into a run that is there), each run's descs after the last
    if (kPack && kKeep && treePos_.size() == n && !treeRuns_.empty()) {
        std::vector<uint32_t> &u = treeUncovered_;
        std::sort(u.begin(), u.end());
        u.erase(std::unique(u.begin(), u.end()), u.end());
        std::vector<std::pair<uint32_t, uint32_t>> add;
        size_t addN = 0;
        for (size_t i = 0; i < u.size();) {
            const uint32_t a = u[i];
            if (a >= n || !treeLive_[a] || treePos_[a] >= 0) { ++i; continue; }
            uint32_t last = a;
            for (++i; i < u.size() && u[i] - last <= kGap; ++i) {
                bool clear = true;   // (no slot of a run between)
                for (uint32_t q = last + 1; q <= u[i] && clear; ++q) clear = treePos_[q] < 0;
                if (!clear) break;
                if (treeLive_[u[i]]) last = u[i];
            }
            add.push_back({a, last + 1});
            addN += last + 1 - a;
        }
        u.clear();
        const size_t packed = size_t(treePacked_) + addN;
        if (packed <= treeLiveN_ + treeLiveN_ / 4 + 4096) {   // (holes under a quarter: kept)
            if (add.empty()) return 0;
            for (const auto &r : add) {
                for (uint32_t q = r.first; q < r.second; ++q) treePos_[q] = int32_t(treePacked_++);
                treeRuns_.insert(std::upper_bound(treeRuns_.begin(), treeRuns_.end(), r), r);
                if (fresh) fresh->push_back(r);
            }
            return 1;
        }
    }
    treeUncovered_.clear();
    // -- PACKED AFRESH, in slot order
    std::vector<std::pair<uint32_t, uint32_t>> runs;
    if (!kPack) {
        if (n) runs.push_back({0u, uint32_t(n)});
    } else {
        size_t t = 0;
        while (t < n) {
            while (t < n && !treeLive_[t]) ++t;
            if (t >= n) break;
            const size_t a = t;
            size_t last = t;
            for (++t; t < n && t - last <= kGap; ++t)
                if (treeLive_[t]) last = t;
            runs.push_back({uint32_t(a), uint32_t(last + 1)});
            t = last + 1;
        }
    }
    size_t liveN = 0;   // (the count kept honest at every fresh pack)
    for (size_t t = 0; t < n; ++t) liveN += treeLive_[t];
    treeLiveN_ = liveN;
    if (runs == treeRuns_ && treePos_.size() == n) {
        bool inOrder = true;   // (the same runs, already at their slot-order places)
        uint32_t p = 0;
        for (const auto &r : treeRuns_) {
            if (r.second > r.first && treePos_[r.first] != int32_t(p)) { inOrder = false; break; }
            p += r.second - r.first;
        }
        if (inOrder) return 0;
    }
    treeRuns_.swap(runs);
    treePos_.assign(n, -1);
    uint32_t p = 0;
    for (const auto &r : treeRuns_)
        for (uint32_t q = r.first; q < r.second; ++q) treePos_[q] = int32_t(p++);
    treePacked_ = p;
    return 2;
}

// the descs of slots [a, b) that are in the top level, each run's piece at its packed place
// (put: byte offset in the desc buffer, source, bytes)
void World::uploadTreeDescs(size_t a, size_t b, const std::function<void(uint64_t, const void *, uint64_t)> &put) {
    if (b <= a || treeBase_ < 0 || treeRuns_.empty()) return;
    auto it = std::upper_bound(treeRuns_.begin(), treeRuns_.end(), std::make_pair(uint32_t(a), UINT32_MAX));
    if (it != treeRuns_.begin()) --it;
    for (; it != treeRuns_.end() && it->first < b; ++it) {
        const size_t pa = std::max<size_t>(a, it->first), pb = std::min<size_t>(b, it->second);
        if (pb <= pa) continue;
        put(uint64_t(size_t(treeBase_) + size_t(treePos_[pa])) * sizeof(RtInstanceDesc), &treeDescs_[pa],
            uint64_t(pb - pa) * sizeof(RtInstanceDesc));
    }
}

void World::swayTrees(const std::vector<int> &slots, const std::vector<float> &lx, const std::vector<float> &lz,
                      const std::vector<float> &ox, const std::vector<float> &oz) {
    const size_t n = treeSlots_.size();
    if (treeLeanX_.size() < n) treeLeanX_.resize(n, 0.0f), treeLeanZ_.resize(n, 0.0f);
    if (treeOffX_.size() < n) treeOffX_.resize(n, 0.0f), treeOffZ_.resize(n, 0.0f);
    if (swayStamp_.size() < n) swayStamp_.resize(n, 0u);
    ++swayGen_;
    std::vector<int> touched;
    touched.reserve(slots.size() + swayLast_.size());
    for (size_t i = 0; i < slots.size() && i < lx.size() && i < lz.size(); ++i) {
        const int s = slots[i];
        if (s < 0 || size_t(s) >= n || treeSlots_[size_t(s)].model < 0) continue;
        const float dx = lx[i] - treeLeanX_[size_t(s)], dz = lz[i] - treeLeanZ_[size_t(s)];
        treeLeanX_[size_t(s)] = lx[i], treeLeanZ_[size_t(s)] = lz[i];
        const float nox = i < ox.size() ? ox[i] : 0.0f, noz = i < oz.size() ? oz[i] : 0.0f;
        const float mox = nox - treeOffX_[size_t(s)], moz = noz - treeOffZ_[size_t(s)];
        treeOffX_[size_t(s)] = nox, treeOffZ_[size_t(s)] = noz;
        writeTreeSlot(size_t(s));
        treeInfos_[size_t(s)].prevOffset = float3(mox, 0.0f, moz);   // the shift since the last call
        // THE MOTION AS A TURN ABOUT THE BASE (TraceRadiance: flap = axis * angle, taking a
        // point now back to where it was): a point y up moved (dx, dz) * y, which is the
        // small turn (-dz, 0, dx)
        treeInfos_[size_t(s)].flap = float3(-dz, 0.0f, dx);
        swayStamp_[size_t(s)] = swayGen_;
        touched.push_back(s);
    }
    for (int s : swayLast_)   // stopped swaying: no motion to report any more
        if (size_t(s) < n && swayStamp_[size_t(s)] != swayGen_) {
            treeInfos_[size_t(s)].flap = float3(0.0f, 0.0f, 0.0f);
            treeInfos_[size_t(s)].prevOffset = float3(0.0f, 0.0f, 0.0f);
            touched.push_back(s);
        }
    swayLast_.assign(touched.begin(), touched.end());
    if (touched.empty()) return;
    std::sort(touched.begin(), touched.end());
    // INTO THE LIVE BAND, ranges a few slots apart as one copy (the rebuild path's rule)
    const bool live = treeBase_ >= 0 && instanceDescBuf_ && instanceInfo_ && ctx_ && treePos_.size() == n &&
                      instanceInfo_->getElementCount() >= uint32_t(treeBase_) + uint32_t(n);
    auto put = [&](size_t a, size_t b) {
        if (b <= a) return;
        if (!live) { treeDirty_.push_back({int(a), int(b)}); return; }
        auto up = [&](Buffer *dst, const void *src, uint64_t bytes, uint64_t at) {
            uint64_t off = 0;
            if (upRing_.buf && upRing_.alloc(bytes, epoch_, &off)) {
                copyWide(upRing_.ptr + off, src, size_t(bytes));
                ctx_->copyBufferRegion(dst, at, upRing_.buf.get(), off, bytes);
            } else {
                ctx_->updateBuffer(dst, src, at, bytes);
            }
        };
        uploadTreeDescs(a, b, [&](uint64_t at, const void *src, uint64_t bytes) { up(instanceDescBuf_.get(), src, bytes, at); });
        up(instanceInfo_.get(), &treeInfos_[a], uint64_t(b - a) * sizeof(V6Instance),
           uint64_t(size_t(treeBase_) + a) * sizeof(V6Instance));
    };
    size_t a = size_t(touched[0]), b = a + 1;
    for (size_t i = 1; i < touched.size(); ++i) {
        const size_t t = size_t(touched[i]);
        if (t < b) continue;
        if (t <= b + 16) { b = t + 1; continue; }
        put(a, b);
        a = t, b = t + 1;
    }
    put(a, b);
}

void World::setGroundBand(const std::vector<GroundInst> &band) {
    static const float kI[9] = {1, 0, 0, 0, 1, 0, 0, 0, 1};
    groundDescs_.resize(band.size());
    groundInfos_.resize(band.size());
    for (size_t i = 0; i < band.size(); ++i) {
        RtInstanceDesc d = {};
        writeTransform(d, kI, band[i].x, 0.0f, band[i].z);
        d.instanceMask = kMaskGround;
        d.accelerationStructure = band[i].blas;
        groundDescs_[i] = d;
        V6Instance info{};
        info.kind = KIND_GROUNDLOD;
        info.tint = float3(1.0f, 1.0f, 1.0f);
        info.triOffset = uint32_t(band[i].slot);
        groundInfos_[i] = info;
    }
    rebuildTlas("ground band");
}

bool World::putTreeRangeLive(size_t a, size_t b) {
    const size_t n = treeDescs_.size();
    const bool live = treeBase_ >= 0 && instanceDescBuf_ && instanceInfo_ && ctx_ && treePos_.size() == n &&
                      instanceInfo_->getElementCount() >= uint32_t(treeBase_) + uint32_t(n);
    if (!live) return false;
    if (b <= a) return true;
    auto up = [&](Buffer *dst, const void *src, uint64_t bytes, uint64_t at) {
        uint64_t off = 0;
        if (upRing_.buf && upRing_.alloc(bytes, epoch_, &off)) {
            copyWide(upRing_.ptr + off, src, size_t(bytes));
            ctx_->copyBufferRegion(dst, at, upRing_.buf.get(), off, bytes);
        } else {
            ctx_->updateBuffer(dst, src, at, bytes);
        }
    };
    uploadTreeDescs(a, b, [&](uint64_t at, const void *src, uint64_t bytes) { up(instanceDescBuf_.get(), src, bytes, at); });
    up(instanceInfo_.get(), &treeInfos_[a], uint64_t(b - a) * sizeof(V6Instance),
       uint64_t(size_t(treeBase_) + a) * sizeof(V6Instance));
    return true;
}

void World::setTreeBand(const std::vector<TreeSlot> &slots, const std::vector<std::pair<int, int>> &dirty, bool all,
                        bool soft) {
    // THE FEW-SLOT CHANGE (2026-10-11, user: "the game hitches when a tree falls down"): one worked
    // tree's model swapped (a blow's mesh landing, the fell's stump, a felled tree gone) came through the
    // whole band below -- the ~700k slots copied and each one looked up in the model list -- 13.5 ms of
    // the fell's frame on its own. When the band's length cannot change (no slot past its end filled,
    // its last slot still filled) only the dirty slots are copied and looked at.
    const auto tb0 = std::chrono::steady_clock::now();   // (the hitch trace: a publish over 5 ms says why, below)
    const size_t had = treeDescs_.size();
    size_t high = 0;
    bool newModel = false;
    // ROOM FOR THE WHOLE BAND, ONCE (the hitch trace 2026-10-12: a mushroom region growing the band by 35 slots
    // reallocated and copied ~860k instance descs -- ~55 MB -- and the per-slot arrays: 23 ms of one frame)
    if (treeDescs_.capacity() < slots.size()) {
        treeDescs_.reserve(slots.size()), treeInfos_.reserve(slots.size()), treeSlots_.reserve(slots.size());
        treeLeanX_.reserve(slots.size()), treeLeanZ_.reserve(slots.size());
        treeOffX_.reserve(slots.size()), treeOffZ_.reserve(slots.size());
    }
    // ...AND THE BAND GROWING AT ITS TAIL IS A FEW-SLOT CHANGE TOO (2026-10-12, user: "what were the 45 ms
    // hitches?"): the mushrooms and hives end the band, so a mushroom region filled past its end grew it -- and
    // that took the whole path below: ~800k slots copied, each looked up in the model LIST (a linear find), then
    // every slot rewritten: 35 ms of one walking frame. Only the dirty ranges change (TreeStream's contract;
    // a re-base sends `all`), so they are copied, and the band only lengthens to the last of them filled.
    bool few = !all && !treeSlots_.empty() && treeSlots_.size() == had && slots.size() >= had;
    if (few) {
        high = had;
        for (const auto &r : dirty)
            for (int s = std::max(r.first, int(had)); s < std::min(r.second, int(slots.size())); ++s)
                if (slots[size_t(s)].model >= 0) high = std::max(high, size_t(s) + 1);   // the band grows to it
        if (high > had) treeSlots_.resize(high);   // (the new tail starts empty; its dirty slots are copied below)
        for (const auto &r : dirty)
            for (int s = std::max(r.first, 0); s < std::min(r.second, int(high)); ++s) {
                const TreeSlot &ts = slots[size_t(s)];
                treeDrawn_ += int(ts.model >= 0) - int(treeSlots_[size_t(s)].model >= 0);
                treeSlots_[size_t(s)] = ts;
                if (ts.model >= 0 && !std::binary_search(treeModels_.begin(), treeModels_.end(), ts.model)) {
                    treeModels_.insert(std::lower_bound(treeModels_.begin(), treeModels_.end(), ts.model), ts.model);
                    newModel = true;
                }
            }
    } else {
        // the band runs to the last filled slot
        for (size_t s = slots.size(); s > 0; --s)
            if (slots[s - 1].model >= 0) { high = s; break; }
        treeSlots_.assign(slots.begin(), slots.begin() + ptrdiff_t(high));
        // the models in use, and where their structures are now (a flag a model, not a find a slot)
        std::vector<uint8_t> listed(flyers_.size() + 1, 0);
        for (int m : treeModels_)
            if (m >= 0 && size_t(m) < listed.size()) listed[size_t(m)] = 1;
        for (const TreeSlot &ts : treeSlots_)
            if (ts.model >= 0 && (size_t(ts.model) >= listed.size() || !listed[size_t(ts.model)])) {
                treeModels_.push_back(ts.model);
                if (size_t(ts.model) < listed.size()) listed[size_t(ts.model)] = 1;
                newModel = true;
            }
        if (newModel) std::sort(treeModels_.begin(), treeModels_.end());
    }
    treeAsSeen_.assign(flyers_.size(), 0);
    for (int m : treeModels_)
        if (m >= 0 && m < int(flyers_.size()) && flyers_[size_t(m)].blas.as)
            treeAsSeen_[size_t(m)] = flyers_[size_t(m)].blas.as->getGpuAddress();
    treeDescs_.resize(high);
    treeInfos_.resize(high);
    // A SLOT GIVEN ANOTHER TREE STANDS UP STRAIGHT until the sway takes it (swayTrees)
    treeLeanX_.resize(high, 0.0f), treeLeanZ_.resize(high, 0.0f);
    treeOffX_.resize(high, 0.0f), treeOffZ_.resize(high, 0.0f);
    for (const auto &r : dirty)
        for (int s = std::max(r.first, 0); s < std::min(r.second, int(high)); ++s)
            treeLeanX_[size_t(s)] = treeLeanZ_[size_t(s)] = treeOffX_[size_t(s)] = treeOffZ_[size_t(s)] = 0.0f;
    // OPT-IN, MEASURED WORSE (2026-10-11, walking at the user's spot, 3820x1990 FG off): refit on
    // p99 22.5 ms against 18.9 off -- the loosened boxes cost the trace more than the rebuilds saved.
    // V2_BAND_REFIT=1 turns it on for an A/B.
    static const bool kBandRefit = std::getenv("V2_BAND_REFIT") && std::atoi(std::getenv("V2_BAND_REFIT")) == 1;
    constexpr int kSoftRebuildFrames = 30;
    bool softOk = soft && kBandRefit && !tlasWanted_ && !all && !newModel && !treeUpAll_ && treeBase_ >= 0 &&
                  high == had && refitsSinceBuild_ < kSoftRebuildFrames;
    // ...and not when a PARKED slot (empty at the last build, 10 km down) is given something: under a
    // refit its box would stretch from the park up to it
    for (const auto &r : dirty) {
        if (!softOk) break;
        for (int s = std::max(r.first, 0); s < std::min(r.second, int(high)) && softOk; ++s)
            if (treeSlots_[size_t(s)].model >= 0 && size_t(s) < treeDescs_.size() && treeDescs_[size_t(s)].instanceMask == 0 &&
                treeDescs_[size_t(s)].transform[1][3] < -9000.0f)
                softOk = false;
    }
    // (a new model in a FEW-slot change needs only its own slots written: a slot's instance reads its own
    //  model, and an empty slot's stand-in structure is any tree model's -- never released. With no base
    //  yet the next build writes every slot anyway -- it sees the band "moved")
    if (all || (!few && (newModel || treeBase_ < 0))) {
        // ...ONLY THE SLOTS THAT HOLD A TREE OR DID (user 2026-10-30, the flight's re-base hitches): an empty slot that
        // was empty is parked where it was -- 10 km down at fixed metres, no origin in it -- so ~85 % of the 5.1 M were
        // rewritten to what they already said. Every slot while there is no base yet (the first band) or past the old end
        std::vector<uint32_t> which;
        which.reserve(high / 4);
        const bool every = treeBase_ < 0;
        for (size_t s = 0; s < high; ++s)
            if (every || s >= had || treeSlots_[s].model >= 0 || (s < treeLive_.size() && treeLive_[s]) ||
                treeDescs_[s].accelerationStructure == 0)
                which.push_back(uint32_t(s));
        writeTreeSlots(which);
        // ...AND ONLY THEY GO UP (the same flight: "all" sent every slot's info, ~330 MB through the 128 MB ring -- it
        // overflowed to updateBuffer, the stall the ring was made to end): the written slots as ranges, joined across
        // short gaps, the way a few-slot change's are
        if (every) {
            treeUpAll_ = true;
            treeDirty_.clear();
        } else {
            treeDirty_.clear();
            for (size_t i = 0; i < which.size();) {
                const uint32_t a = which[i];
                uint32_t b = a + 1;
                for (++i; i < which.size() && which[i] <= b + 64; ++i) b = which[i] + 1;
                treeDirty_.push_back({int(a), int(b)});
            }
        }
    } else {
        for (const auto &r : dirty) {
            const size_t a = std::min(size_t(std::max(r.first, 0)), high), b = std::min(size_t(std::max(r.second, 0)), high);
            for (size_t s = a; s < b; ++s) writeTreeSlot(s, softOk);
            if (b > a) treeDirty_.push_back({int(a), int(b)});
        }
        if (high > had) {   // the band grew: its new tail
            for (size_t s = had; s < high; ++s) writeTreeSlot(s);
            treeDirty_.push_back({int(had), int(high)});
        }
    }
    if (!few) {
        treeDrawn_ = 0;
        for (const TreeSlot &ts : treeSlots_) treeDrawn_ += ts.model >= 0;
    }
    {
        const double ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - tb0).count();
        if (ms > 5.0) {
            size_t nd = 0;
            for (const auto &r : dirty) nd += size_t(std::max(0, r.second - r.first));
            std::printf("band: %.1f ms -- %zu -> %zu slots, %zu dirty in %zu range(s), %s%s%s\n", ms, had, high, nd, dirty.size(),
                        all ? "ALL" : few ? "few" : "full", newModel ? ", a new model" : "", treeBase_ < 0 ? ", no base" : "");
        }
    }
    // -- A SOFT CHANGE IS REFIT, NOT REBUILT (2026-10-11, the optimisation pass): every 1.5 m of
    //    walking the swaying grass re-picks its disc and a crown kit opens or closes -- measured
    //    running at 9 m/s, a full top-level build in ~5% of frames at 2.2-3.4 ms of GPU each. None
    //    of those moves anything far (a blade's slot is taken by a newcomer at the disc's other
    //    rim, 30 m at most; a kit swaps a tree's structure in place), so the refit every frame
    //    already does takes them -- the creatures swap their structures that way every frame. Their
    //    boxes loosen a little, so a rebuild is still taken once kSoftRebuildFrames refits have
    //    passed. A region coming or going (far moves) always rebuilds. OFF by default -- see kBandRefit.
    if (softOk) {
        bool ok = true;
        for (const auto &r : treeDirty_) ok = ok && putTreeRangeLive(size_t(r.first), size_t(r.second));
        if (ok) {
            treeDirty_.clear();
            return;
        }
    }
    rebuildTlas(all ? "tree band (all)" : newModel ? "tree band (a new model)" : soft ? "tree band (soft)" : "tree band");
}

}  // namespace v2
