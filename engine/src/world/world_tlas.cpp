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
#include "platform/gpumark.h"   // (a name on each structure build for the crash report)
// (V2_FAR_LOG, MEASURING: the ghosts made / written at a build / given a tree before it, and far trees changed where
//  they stood with no ghost -- since the last far build; printed with it)
static std::atomic<uint32_t> gGhostMade{0}, gGhostDone{0}, gGhostEarly{0}, gFarChanged{0};

namespace v2 {
extern bool gHomeRoom;   // (the player's own room is up as the stage -- world_level.cpp buildStage)


void World::rebuildTlasNow() {
    flushFlyerInstancesNow();   // (the band's one upload a frame -- see flushFlyerInstances)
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
    const std::string whyNow = tlasWhy_ && *tlasWhy_ ? tlasWhy_ : "?";   // (V2_TLAS_PROF: who asked, on a slow one)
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
            // (the player's room: its white dimmed to an albedo that keeps the corners -- see buildStage's gHomeRoom;
            //  V2_HOME_ALBEDO=<0..1> tries another)
            static const float kHomeAlbedo = [] { const char *e = std::getenv("V2_HOME_ALBEDO"); return e && *e ? std::clamp(float(std::atof(e)), 0.0f, 1.0f) : 0.77f; }();
            const float t = gHomeRoom ? kHomeAlbedo : 1.0f;
            info.tint = float3(t, t, t);
            push(deck, info);
        }
    }

    // -- ...AND THE TREES' PLACE KEPT STILL (user 2026-11-24, live-watched: 160-260 ms frames ~20 s after every spawn,
    //    "all-trees" -- 592 MB re-sent): the prefix growing by a few instances (a band's pieces) moved treeBase_, and the
    //    trees' 7.3 M slots were written and sent whole. Padded with instances nothing can meet (mask 0) to the next
    //    kTreeBaseStep, it moves only when it crosses one. V2_TLAS_PREFIX_PAD=0: unpadded, as before
    if (!level_ && !stage_) {
        static const bool kPad = !(std::getenv("V2_TLAS_PREFIX_PAD") && std::atoi(std::getenv("V2_TLAS_PREFIX_PAD")) == 0);
        constexpr size_t kTreeBaseStep = 4096;
        if (kPad) {
            const size_t want = (instanceDescs_.size() + kTreeBaseStep - 1) / kTreeBaseStep * kTreeBaseStep;
            RtInstanceDesc pad = {};   // (mask 0, no structure: never met -- as the held item's slot before it loads)
            while (instanceDescs_.size() < want) push(pad, V6Instance{});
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
        // -- A MODEL'S STRUCTURE MOVED: ONLY ITS TREES ARE WRITTEN AGAIN (user 2026-11-24, live-watched: 160-260 ms
        //    frames ~20 s after every spawn at the cabin -- "all-trees", 592 MB sent, 448 MB past the ring -- as a mushroom
        //    region came in). One model's structure moving (its compaction, a few frames after it is built) re-wrote and
        //    re-sent all 7.3 M slots; the slots drawing that model are the only ones it changes. The prefix moving (every
        //    slot's place) still writes them all. V2_TLAS_MOVED_ALL=1: any change writes them all, as before
        static const bool kMovedAll = std::getenv("V2_TLAS_MOVED_ALL") != nullptr;
        std::vector<int> changedModels;
        for (int m : treeModels_) {
            const uint64_t a = (m >= 0 && m < int(flyers_.size()) && flyers_[size_t(m)].blas.as)
                                   ? flyers_[size_t(m)].blas.as->getGpuAddress() : 0;
            if (size_t(m) < treeAsSeen_.size() && treeAsSeen_[size_t(m)] != a) changedModels.push_back(m);
        }
        if (std::getenv("V2_TLAS_PROF") && (moved || !changedModels.empty()))
            std::printf("  tlasprof moved: prefix %d -> %u%s, %zu tree model(s) with a new structure address%s\n", treeBase_, n0,
                        moved ? " (EVERY slot)" : "", changedModels.size(), (!moved && !kMovedAll) ? " -- only their slots" : "");
        if (!moved && !changedModels.empty() && !kMovedAll && treeBase_ >= 0) {
            std::vector<uint8_t> isCh(flyers_.size(), 0u);
            for (int m : changedModels) {
                isCh[size_t(m)] = 1;
                treeAsSeen_[size_t(m)] = flyers_[size_t(m)].blas.as ? flyers_[size_t(m)].blas.as->getGpuAddress() : 0;
            }
            std::vector<uint32_t> which;
            for (size_t q = 0; q < treeSlots_.size() && q < treeDescs_.size(); ++q) {
                const int m = treeSlots_[q].model;
                if (m >= 0 && size_t(m) < isCh.size() && isCh[size_t(m)]) which.push_back(uint32_t(q));
            }
            // (A FAR TREE'S MODEL among them: the far structure holds the OLD address, whose memory the compaction lets
            //  go -- built this frame, as the whole rewrite always had it. The near layers' models -- the mushrooms here --
            //  are not in it)
            bool farToo = false;
            for (uint32_t q : which)
                if (isFarSlot(q)) { farToo = true; break; }
            if (farToo) {
                if (farInFlight_) farAsyncPoll(/*wait=*/true);
                farNow_ = true;
            }
            writeTreeSlots(which);
            for (size_t i = 0; i < which.size();) {   // (as ranges, joined across short gaps -- setTreeBand's way)
                const uint32_t a = which[i];
                uint32_t b = a + 1;
                for (++i; i < which.size() && which[i] <= b + 64; ++i) b = which[i] + 1;
                treeDirty_.push_back({int(a), int(b)});
            }
        } else if (!changedModels.empty()) {
            moved = true;
        }
        if (moved) {
            // (every slot written again -- a background far build in flight finishes and is swapped in first)
            if (farInFlight_) farAsyncPoll(/*wait=*/true);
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
    // (the uploads' GPU scope -- the 11-23 hitch push: what the copies of a far build's frame cost the GPU)
    std::optional<Falcor::ScopedProfilerEvent> upScope;
    if (ctx_) upScope.emplace(ctx_, "tlasup");
    // THE GROUND'S MESH (world/groundmesh.h): its tiles' instances in their own gap after the prefix -- see the split
    const uint32_t ng = (!level_ && !stage_) ? uint32_t(std::min<size_t>(groundDescs_.size(), size_t(kGroundCap))) : 0u;
    // THE BAND, PACKED -- the near layers into this buffer, the far trees into their own (repackTrees keeps both)
    // (a far build due this frame: the ghosts are written as their slots now are, first -- before the pack and the uploads)
    // (V2_TLAS_PROF: the "upload" stage by its parts -- the ghosts, the pack, the near set's rescan; the rest is the copies)
    auto upMs = [](std::chrono::steady_clock::time_point a) {
        return std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - a).count();
    };
    double upGhostMs = 0.0, upPackMs = 0.0, upRescanMs = 0.0;
    if (nt && !farGhosts_.empty() && farDue()) finalizeFarGhosts();
    upGhostMs = upMs(tt1);
    std::vector<std::pair<uint32_t, uint32_t>> freshRuns;
    const int repacked = nt ? repackTrees(&freshRuns) : 0;
    upPackMs = upMs(tt1) - upGhostMs;
    const bool rescanned = nt && reanchorPending_;
    if (nt && reanchorPending_) tlasRescanNear();   // (after the pack: the runs hold every drawn slot)
    upRescanMs = upMs(tt1) - upGhostMs - upPackMs;
    reanchorPending_ = false;
    const bool descsAll = repacked == 2;
    const uint32_t np = nt ? treePacked_ : 0u;
    const uint32_t npB = nt ? packedB_ : 0u;
    bool farBufNew = false;   // (a new far buffer holds nothing: its descs go up whole)
    const uint32_t descBase = n0 + uint32_t(kGroundCap) + uint32_t(kNearCap);
    const uint32_t n = descBase + np;         // descs: this structure's instances
    const uint32_t ni = n0 + nt + ng;         // infos: indexed by instance ID
    bandDescBase_ = descBase, tlasN0_ = n0;
    static const bool upOld = std::getenv("V2_TLAS_UPLOAD_OLD") != nullptr;
    if (!upRing_.buf && !upRingTried_) {
        upRingTried_ = true;
        upRing_.init(device_, kUpRingBytes);
    }
    uint64_t upBytes = 0, upSlowBytes = 0;   // (V2_TLAS_PROF: what went up, and how much of it past the ring)
    int upCalls = 0;
    auto upload = [&](Buffer *dst, const void *src, uint64_t bytes, uint64_t at = 0) {
        uint64_t off = 0;
        upBytes += bytes, ++upCalls;
        if (!upOld && bytes && upRing_.alloc(bytes, epoch_, &off)) {
            copyWide(upRing_.ptr + off, src, size_t(bytes));
            ctx_->copyBufferRegion(dst, at, upRing_.buf.get(), off, bytes);
        } else if (bytes) {
            upSlowBytes += bytes;
            ctx_->updateBuffer(dst, src, at, bytes);
        }
    };
    {
        const Buffer *was = instanceDescBuf_.get();
        // ROOM FOR THE WHOLE NEAR BAND FROM THE START (the streaming core, 2026-11-15 -- "fixed memory pools": "tlasprof
        // why 'ground band' sent 474.5 MB ... all-trees 1", a 50-70 ms frame a few seconds into every flight). The buffer
        // was made for what the band held at the load and grown by half when the near layers outgrew it -- and a new
        // buffer holds nothing, so EVERY tree's desc and info went up again, half a gigabyte, most of it past the ring.
        // With the far trees in their own buffer the near band can never hold more than the slots outside their range
        // (the pools, the flowers, shrubs, rocks and mushrooms: ~420,000 slots, 27 MB), so that is what it is made for,
        // once. V2_CORE_OLD=1 (or no split): grown as before
        static const bool kDescGrow = std::getenv("V2_CORE_OLD") != nullptr;
        uint32_t nRoom = n;
        if (!kDescGrow && farLo_ < farHi_ && nt > uint32_t(farHi_ - farLo_)) nRoom = std::max(n, descBase + (nt - uint32_t(farHi_ - farLo_)));
        // ...WITH ROOM TO GROW FROM THE FIRST (user 2026-11-24, live-watched: 160-260 ms ~20 s after EVERY spawn --
        // "tlasprof why 'tree band' sent 592 MB ... all-trees 1", with no "moved"): ensureBuffer grows a buffer by half,
        // but MAKES it to the byte -- so the first mushroom region past the band's end (+200 slots) outgrew the load's
        // buffer, a new one "holds nothing yet", and every tree's desc and info went up again. kDescSlack descs (4 MB)
        // over what it needs, so growth in play fits. V2_TLAS_DESC_SLACK=0: to the byte, as before
        static const uint32_t kDescSlack = std::getenv("V2_TLAS_DESC_SLACK") ? uint32_t(std::atoi(std::getenv("V2_TLAS_DESC_SLACK"))) : 65536u;
        if (!instanceDescBuf_ || instanceDescBuf_->getSize() < size_t(nRoom) * sizeof(RtInstanceDesc)) nRoom += kDescSlack;
        ensureBuffer(instanceDescBuf_, size_t(nRoom) * sizeof(RtInstanceDesc), ResourceBindFlags::ShaderResource,
                     "v2::instanceDescs");
        if (instanceDescBuf_.get() != was) treeAll = true, nearGapClean_ = false;   // a new buffer holds nothing yet
        const Buffer *wasF = farDescBuf_.get();
        ensureBuffer(farDescBuf_, size_t(std::max({npB, farReserve_, 1u << 20})) * sizeof(RtInstanceDesc), ResourceBindFlags::ShaderResource,
                     "v2::farDescs");   // (room for a million from the start: a load is not a string of regrowths)
        farBufNew = farDescBuf_.get() != wasF;
    }
    // the moving bands' reservations (or, kept, whatever they last held)
    const double upPre0 = upMs(tt1);   // (V2_TLAS_PROF's finer parts -- the 11-23 hitch push)
    withStageMask([&] { upload(instanceDescBuf_.get(), instanceDescs_.data(), uint64_t(n0) * sizeof(RtInstanceDesc)); });

    if (!instanceInfo_ || instanceInfo_->getElementCount() < ni) {
        // +50%: this is re-created whenever the list outgrows it, and a
        // committed-resource create under ~7 GB of VRAM is the same 10-30 ms
        // spike the pooled chunk buffers were fixed for.
        // (+1/32 since 2026-11-22, at least 64 K -- the VRAM ledger, making room for the 2x tree distance: the list is
        //  mostly the tree band, a fixed 6.3 M slots made at load, so +50% was ~190 MB that nothing ever used; what
        //  does grow in play -- the loose pieces, the flyers -- is thousands)
        instanceInfo_ = device_->createStructuredBuffer(
            sizeof(V6Instance), std::max(ni + std::max(ni / 32, 65536u), 1u), ResourceBindFlags::ShaderResource,
            Falcor::MemoryType::DeviceLocal);
        instanceInfo_->setName("v2::instances");
        treeAll = true;
    }
    if (n0 > 0) upload(instanceInfo_.get(), instanceInfos_.data(), uint64_t(n0) * sizeof(V6Instance));
    // the tree band: every slot when the base moved, the changed runs otherwise
    const double upBand0 = upMs(tt1);
    if (nt) {
        const auto putDesc = [&](bool inFar, uint64_t at, const void *src, uint64_t bytes) {
            // (THE FAR BUILD IN THE BACKGROUND reads the far descs as they were: a far run waits for the swap)
            if (inFar && farInFlight_) {
                const size_t s0 = size_t(static_cast<const RtInstanceDesc *>(src) - treeDescs_.data());
                farDescPending_.push_back({uint32_t(s0), uint32_t(s0 + size_t(bytes / sizeof(RtInstanceDesc)))});
                return;
            }
            upload(inFar ? farDescBuf_.get() : instanceDescBuf_.get(), src, bytes, at);
        };
        auto band = [&](size_t a, size_t b) {
            if (b <= a) return;
            uploadTreeDescs(a, b, putDesc);
            upload(instanceInfo_.get(), &treeInfos_[a], uint64_t(b - a) * sizeof(V6Instance),
                   uint64_t(n0 + a) * sizeof(V6Instance));
        };
        tlasProfFlags_ = (treeAll ? 1 : 0) | (descsAll ? 2 : 0) | (treeDescsAll_ ? 4 : 0) | (farBufNew ? 8 : 0);
        if (treeAll) {
            band(0, nt);
        } else {
            if (descsAll || treeDescsAll_) {   // (...or a re-base moved them all -- rebaseTreeBand)
                // EACH BAND IN ONE COPY (the 11-23 hitch push: a fresh pack -- holes over a quarter after a far build's
                // ghosts went -- sent every desc again as one copy a run, 145-170 MB in 1,500-3,800 copies, 11-14 ms of
                // the frame): packed afresh, each band is one run of places from its start, so its runs are gathered
                // into one stretch of the ring on every core and sent at once. Past the ring's room: as before
                bool gathered = !upOld && upRing_.buf;
                for (int bandI = 0; bandI < 2 && gathered; ++bandI) {
                    const bool farB = bandI == 1;
                    const uint32_t cntB = farB ? packedB_ : treePacked_;
                    if (!cntB) continue;
                    std::vector<std::pair<uint32_t, uint32_t>> bandRuns;
                    for (const auto &r : treeRuns_)
                        if (isFarSlot(r.first) == farB && r.second > r.first && r.first < nt) bandRuns.push_back({r.first, uint32_t(std::min<size_t>(r.second, nt))});
                    if (farB && farInFlight_) {   // (the background far build reads them: they wait for its swap)
                        farDescPending_.insert(farDescPending_.end(), bandRuns.begin(), bandRuns.end());
                        continue;
                    }
                    const uint64_t bytes = uint64_t(cntB) * sizeof(RtInstanceDesc);
                    uint64_t off = 0;
                    if (!upRing_.alloc(bytes, epoch_, &off)) {
                        if (bandI == 0) gathered = false;   // (nothing sent yet: the old way for both)
                        else for (const auto &r : bandRuns) uploadTreeDescs(r.first, r.second, putDesc);
                        continue;
                    }
                    auto *dstD = reinterpret_cast<RtInstanceDesc *>(upRing_.ptr + off);
                    const unsigned nth = unsigned(std::max<size_t>(1, std::min<size_t>(std::min(16u, std::thread::hardware_concurrency()), bandRuns.size() / 64 + 1)));
                    auto part = [&](unsigned t) {
                        for (size_t i = bandRuns.size() * t / nth; i < bandRuns.size() * (t + 1) / nth; ++i) {
                            const auto &r = bandRuns[i];
                            const int32_t pk = treePos_[r.first];
                            if (pk < 0 || uint64_t(pk) + (r.second - r.first) > cntB) continue;
                            std::memcpy(dstD + pk, &treeDescs_[r.first], size_t(r.second - r.first) * sizeof(RtInstanceDesc));
                        }
                    };
                    if (nth == 1) part(0);
                    else {
                        std::vector<std::thread> ts;
                        for (unsigned t = 0; t < nth; ++t) ts.emplace_back(part, t);
                        for (auto &t : ts) t.join();
                    }
                    ctx_->copyBufferRegion(farB ? farDescBuf_.get() : instanceDescBuf_.get(),
                                           uint64_t(farB ? 0u : bandDescBase_) * sizeof(RtInstanceDesc), upRing_.buf.get(), off, bytes);
                    upBytes += bytes, ++upCalls;
                }
                if (!gathered) uploadTreeDescs(0, nt, putDesc);
            } else if (farBufNew)
                uploadTreeDescs(size_t(std::max(farLo_, 0)), std::min<size_t>(size_t(std::max(farHi_, 0)), nt), putDesc);
            else   // (runs added at the end: theirs whole, their empty slots too)
                for (const auto &r : freshRuns) uploadTreeDescs(r.first, r.second, putDesc);
            // (the empty ghosts of a background far build's request: their descs, not their infos -- finalizeFarGhosts)
            if (!(descsAll || treeDescsAll_ || farBufNew))
                for (const auto &r : farDescOnly_) uploadTreeDescs(r.first, std::min<size_t>(r.second, nt), putDesc);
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
        farDescOnly_.clear();
        treeUpAll_ = false;
        treeDescsAll_ = false;
    }
    {   // the ground's gap, whole: its tiles, then reservations
        RtInstanceDesc fill = {};
        static const float kIg[9] = {1, 0, 0, 0, 1, 0, 0, 0, 1};
        writeTransform(fill, kIg, 0.0f, -10000.0f, 0.0f);
        fill.instanceMask = 0;
        fill.accelerationStructure = ng ? groundDescs_[0].accelerationStructure : fillerAs();
        std::vector<RtInstanceDesc> gd(size_t(kGroundCap), fill);
        for (uint32_t i = 0; i < ng; ++i) {
            groundDescs_[i].instanceID = n0 + nt + i;
            gd[i] = groundDescs_[i];
        }
        upload(instanceDescBuf_.get(), gd.data(), uint64_t(kGroundCap) * sizeof(RtInstanceDesc), uint64_t(n0) * sizeof(RtInstanceDesc));
        if (ng)
            upload(instanceInfo_.get(), groundInfos_.data(), uint64_t(ng) * sizeof(V6Instance),
                   uint64_t(n0 + nt) * sizeof(V6Instance));
    }
    const double upNear0 = upMs(tt1);
    uploadNearCopies(!nearGapClean_);
    const double upNear1 = upMs(tt1);
    farCount_ = npB;
    if (treeAll) farNow_ = true;   // (the instance IDs moved, or every slot was written again)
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
    upScope.reset();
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
    v2::gpuMark(ctx_, L"v2 build: near TLAS rebuild (rebuildTlasNow)");
    {
        FALCOR_PROFILE(ctx_, "nearbuild");
        ctx_->buildAccelerationStructure(bd, 0, nullptr);
    }
    ctx_->uavBarrier(tlasBuffer_.get());
    // ...AND THE FAR TREES', when they changed -- see the split (world.h)
    if (farDue())   // (world.h -- the frame's slice asked too)
        buildFarTlas();
    {
        const auto tt3 = std::chrono::steady_clock::now();
        prof_.tlasAsmMs += std::chrono::duration<double, std::milli>(tt1 - tt0).count();
        prof_.tlasUpMs += std::chrono::duration<double, std::milli>(tt2 - tt1).count();
        prof_.tlasBuildMs += std::chrono::duration<double, std::milli>(tt3 - tt2).count();
        prof_.tlasInstances = n;
        // V2_TLAS_PROF: any rebuild over 5 ms, stage by stage (2026-10-06 1% lows pass)
        static const bool tp = std::getenv("V2_TLAS_PROF") != nullptr;
        const double tot = std::chrono::duration<double, std::milli>(tt3 - tt0).count();
        if (tp && tot > 5.0) {
            std::printf("  tlasprof why '%s'  sent %.1f MB in %d (%.1f MB past the ring)  all-trees %d  all-descs %d  re-based %d  new far buffer %d  nt %u\n",
                        whyNow.c_str(), double(upBytes) / 1048576.0, upCalls, double(upSlowBytes) / 1048576.0, tlasProfFlags_ & 1,
                        (tlasProfFlags_ >> 1) & 1, (tlasProfFlags_ >> 2) & 1, (tlasProfFlags_ >> 3) & 1, nt);
            std::printf("  tlasprof ring: %zu live ranges, head %.1f MB, tail %.1f MB, oldest epoch %llu, device done %llu, now %llu\n", upRing_.live.size(),
                        double(upRing_.head) / 1048576.0, upRing_.live.empty() ? 0.0 : double(upRing_.live.front().off) / 1048576.0,
                        (unsigned long long)(upRing_.live.empty() ? 0 : upRing_.live.front().epoch), (unsigned long long)deviceDone_,
                        (unsigned long long)epoch_);
            std::printf("  tlasprof %.1f ms  assemble %.1f (bands %.1f plan %.1f [near %.1f far %.1f = %.2f Mcycles] copy %.1f sway %.1f)  upload %.1f (ghosts %.1f pack %.1f rescan%s %.1f)  build %.1f  n %u\n", tot,
                        std::chrono::duration<double, std::milli>(tt1 - tt0).count(), tlasBandLast_, tlasPlanLast_,
                        tlasNearLast_, tlasFarLast_, tlasFarMcyLast_, tlasCopyLast_, tlasSwayMs_,
                        std::chrono::duration<double, std::milli>(tt2 - tt1).count(), upGhostMs, upPackMs,
                        rescanned ? "" : " (none)", upRescanMs,
                        std::chrono::duration<double, std::milli>(tt3 - tt2).count(), n);
            std::printf("  tlasprof upload parts: to the prefix %.1f | prefix %.1f | band %.1f | to near %.1f | near copies %.1f | after %.1f ms\n",
                        upPre0, upBand0 - upPre0, upNear0 - upBand0, 0.0, upNear1 - upNear0,
                        std::chrono::duration<double, std::milli>(tt2 - tt1).count() - upNear1);
        }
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
    if (nearMask_.size() < treeDescs_.size())
        nearMask_.resize(treeDescs_.size(), 0u), nearIn_.resize(treeDescs_.size(), 0u), farStaleMark_.resize(treeDescs_.size(), 0u),
            nearPos_.resize(treeDescs_.size(), -1), farGhost_.resize(treeDescs_.size(), 0u);
    long long d = 0;
    writeTreeSlotOn(s, keepPlace, &d, &treeUncovered_, &nearList_);
    treeLiveN_ = size_t((long long)treeLiveN_ + d);
}

// THE WHOLE BAND REWRITTEN ON EVERY CORE (user 2026-10-30: "do a fly over on lake tahoe and measure whats causing the
// hitching": a re-base -- every 4096 m of flight -- rewrote all 5.1 M slots on one thread, 70-120 ms, with the trees
// drawn twice as far). Each thread its own slots; the shared count and list merged after
bool World::rebaseTreeBand(float dx, float dz, const std::vector<std::pair<uint32_t, uint32_t>> *ranges) {
    static const bool kOld = std::getenv("V2_REBASE_OLD") != nullptr;
    if (kOld || treeBase_ < 0 || treeSlots_.empty() || treeDescs_.size() != treeSlots_.size()) return false;
    // (every tree moves: a background far build in flight finishes and is swapped in first -- the re-base builds in the frame)
    if (farInFlight_) farAsyncPoll(/*wait=*/true);
    const size_t n = treeSlots_.size();
    const unsigned nt = std::max(1u, std::min(16u, std::thread::hardware_concurrency()));
    // (THE SLOTS THAT HOLD SOMETHING, when TreeStream says which -- sorted runs of slots, see its re-base: three quarters
    //  of the tree layer are free blocks. A slot left out is written whole from TreeStream's own, already moved, when
    //  it is next given a tree -- setTreeBand)
    std::vector<std::pair<uint32_t, uint32_t>> all(1, {0u, uint32_t(n)});
    const std::vector<std::pair<uint32_t, uint32_t>> &rb = ranges && !ranges->empty() ? *ranges : all;
    size_t total = 0;
    for (const auto &r : rb) total += std::min<size_t>(r.second, n) - std::min<size_t>(r.first, n);
    std::vector<size_t> cut(nt + 1, rb.size());
    {
        size_t acc = 0, q = 0;
        for (unsigned k = 0; k < nt; ++k) {
            cut[k] = q;
            const size_t want = total * (k + 1) / nt;
            while (q < rb.size() && acc < want) acc += std::min<size_t>(rb[q].second, n) - std::min<size_t>(rb[q].first, n), ++q;
        }
        cut[nt] = rb.size();
    }
    std::vector<std::thread> ts;
    for (unsigned t = 0; t < nt; ++t)
        ts.emplace_back([&, t] {
            for (size_t q = cut[t]; q < cut[t + 1]; ++q)
                for (size_t i = std::min<size_t>(rb[q].first, n); i < std::min<size_t>(rb[q].second, n); ++i) {
                    treeSlots_[i].x -= dx, treeSlots_[i].z -= dz;
                    treeDescs_[i].transform[0][3] -= dx, treeDescs_[i].transform[2][3] -= dz;   // (a parked one too: it is hidden)
                }
        });
    for (auto &t : ts) t.join();
    {   // what the far structure was built with, kept for a changed tree (farStale_): in the same frame
        std::lock_guard<std::mutex> lk(farStaleMx_);
        for (auto &kv : farStale_) kv.second.transform[0][3] -= dx, kv.second.transform[2][3] -= dz;
    }
    for (size_t p = 0; p < nearMirror_.size(); ++p)   // the near copies (their lean and offset are relative: kept)
        nearMirror_[p].transform[0][3] -= dx, nearMirror_[p].transform[2][3] -= dz;
    nearGapClean_ = false;   // (the gap goes up whole)
    if (anchorX_ < 1e29f) anchorX_ -= dx, anchorZ_ -= dz;   // (the near set stays the near set)
    treeDescsAll_ = true;
    farNow_ = true;
    rebuildTlas("a re-base");
    return true;
}

void World::writeTreeSlots(const std::vector<uint32_t> &which) {
    if (which.empty()) return;
    if (treeLive_.size() < treeDescs_.size()) treeLive_.resize(treeDescs_.size(), 0u);
    if (nearMask_.size() < treeDescs_.size())
        nearMask_.resize(treeDescs_.size(), 0u), nearIn_.resize(treeDescs_.size(), 0u), farStaleMark_.resize(treeDescs_.size(), 0u),
            nearPos_.resize(treeDescs_.size(), -1), farGhost_.resize(treeDescs_.size(), 0u);
    // A COUNT THAT COULD CROSS ITS LINE IN THIS PASS (kStaleNow / kForceBuild -> farNow_, which changes how the slots after it
    // are marked): one thread, in slot order, as the plain path does -- so the threaded one below only ever runs where no
    // slot's handling can depend on another's, and its journals give exactly what one thread would
    if (size_t(std::max(0, staleN_.load())) + which.size() >= size_t(kStaleNow) ||
        size_t(std::max(0, forcedN_.load())) + which.size() >= size_t(kForceBuild)) {
        long long dl = 0;
        for (uint32_t s : which) writeTreeSlotOn(s, false, &dl, &treeUncovered_, &nearList_);
        treeLiveN_ = size_t((long long)treeLiveN_ + dl);
        return;
    }
    const unsigned nt = std::max(1u, std::min(16u, std::thread::hardware_concurrency()));
    const size_t per = (which.size() + nt - 1) / nt;
    std::vector<long long> delta(nt, 0);
    std::vector<std::vector<uint32_t>> unc(nt), nearAdd(nt);
    std::vector<SlotJournal> jrs(nt);
    std::vector<std::thread> ts;
    // (EACH THREAD ITS OWN COUNT, LISTS AND JOURNAL, handed over once at its end -- 2026-12-02, the lossless pass: per-slot
    //  writes to neighbouring longs / vector headers from every core fought over cache lines (false sharing), and the far
    //  bookkeeping took farStaleMx_ and shared atomics per slot -- why the threaded write measured slower than one thread.
    //  Same slots, merged in slot order: the same result)
    for (unsigned t = 0; t < nt; ++t)
        ts.emplace_back([&, t] {
            const size_t a = size_t(t) * per, b = std::min(which.size(), a + per);
            long long dl = 0;
            std::vector<uint32_t> ul, nl;
            SlotJournal jl;
            for (size_t i = a; i < b; ++i) writeTreeSlotOn(which[i], false, &dl, &ul, &nl, &jl);
            delta[t] = dl, unc[t] = std::move(ul), nearAdd[t] = std::move(nl), jrs[t] = std::move(jl);
        });
    for (auto &t : ts) t.join();
    for (unsigned t = 0; t < nt; ++t) {
        treeLiveN_ = size_t((long long)treeLiveN_ + delta[t]);
        treeUncovered_.insert(treeUncovered_.end(), unc[t].begin(), unc[t].end());
        nearList_.insert(nearList_.end(), nearAdd[t].begin(), nearAdd[t].end());
        applySlotJournal(jrs[t]);
    }
}

// /bandbench [k] (2026-12-02, the lossless pass's measure -- a jet flight is too uneven to compare two runs): k live far slots,
// each pass moved 10 cm (stale) or back (clean) so the far bookkeeping runs for real, written by one thread (A) and by
// writeTreeSlots (B) in turn, A A B B A A B B; the time of each, and a fingerprint of the bookkeeping after each pass -- A's
// and B's after the same move must match. Leaves the slots where they were (an even number of moves)
std::string World::benchBandWrite(int k) {
    std::vector<uint32_t> which;
    for (size_t s = 0; s < treeSlots_.size() && int(which.size()) < k; s += 3)
        if (s < treeLive_.size() && treeLive_[s] && isFarSlot(s)) which.push_back(uint32_t(s));
    if (which.size() < 64) return "bandbench: too few live far slots yet";
    auto print = [&]() {
        uint64_t h = 1469598103934665603ull;
        auto mix = [&](uint64_t v) { h = (h ^ v) * 1099511628211ull; };
        for (uint32_t s : which) {
            mix(s < farStaleMark_.size() ? farStaleMark_[s] : 255);
            mix(s < nearMask_.size() ? nearMask_[s] : 255);
            mix(s < farGhost_.size() ? farGhost_[s] : 255);
            const auto it = farStale_.find(s);
            mix(it == farStale_.end() ? 0 : uint64_t(std::lround(it->second.transform[0][3] * 1000.0f)));
            uint32_t bits;
            std::memcpy(&bits, &treeDescs_[s].transform[0][3], 4), mix(bits);
            mix(treeInfos_[s].treeFlags);
        }
        mix(farStale_.size()), mix(uint64_t(staleN_.load())), mix(uint64_t(forcedN_.load())), mix(treeLiveN_);
        return h;
    };
    double ms[2] = {0.0, 0.0};
    uint64_t fp[8] = {};
    for (int r = 0; r < 8; ++r) {
        const float dx = (r % 2 == 0) ? 0.1f : -0.1f;
        for (uint32_t s : which) treeSlots_[s].x += dx;
        staleN_ = 0, forcedN_ = 0;   // (the bench only: no pass may cross a line -- see writeTreeSlots)
        const int m = (r / 2) % 2;
        const auto t0 = std::chrono::steady_clock::now();
        if (m == 0) {
            long long dl = 0;
            for (uint32_t s : which) writeTreeSlotOn(s, false, &dl, &treeUncovered_, &nearList_);
            treeLiveN_ = size_t((long long)treeLiveN_ + dl);
        } else {
            writeTreeSlots(which);
        }
        ms[m] += std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count();
        fp[r] = print();
    }
    const bool same = fp[0] == fp[2] && fp[1] == fp[3] && fp[4] == fp[6] && fp[5] == fp[7];
    char out[256];
    std::snprintf(out, sizeof out, "bandbench: %zu slots -- one thread %.2f ms a pass (%.2f us a slot), threaded %.2f ms (%.2f us), x%.1f, result %s",
                  which.size(), ms[0] / 4.0, 1000.0 * ms[0] / 4.0 / double(which.size()), ms[1] / 4.0,
                  1000.0 * ms[1] / 4.0 / double(which.size()), ms[0] / std::max(ms[1], 1e-6), same ? "IDENTICAL" : "DIFFERENT");
    std::printf("%s\n", out);
    std::fflush(stdout);
    return out;
}

// THE JOURNAL APPLIED (see World::SlotJournal): what writeTreeSlotOn would have done to the shared far bookkeeping, at once
void World::applySlotJournal(SlotJournal &j) {
    if (!j.touched.empty() || !j.ghosts.empty() || !j.staleAdd.empty() || !j.staleErase.empty()) {
        std::lock_guard<std::mutex> lk(farStaleMx_);
        for (const auto &t : j.touched) farTouchedList_.push_back(t.first), farReqDesc_.emplace(t.first, t.second);
        for (uint32_t g : j.ghosts) farGhosts_.push_back(g);
        for (const auto &a : j.staleAdd) farStale_.emplace(a.first, a.second);
        for (uint32_t e : j.staleErase) farStale_.erase(e);
    }
    if (j.ghostMade) gGhostMade.fetch_add(j.ghostMade, std::memory_order_relaxed);
    if (j.ghostEarly) gGhostEarly.fetch_add(j.ghostEarly, std::memory_order_relaxed);
    if (j.farChanged) gFarChanged.fetch_add(j.farChanged, std::memory_order_relaxed);
    if (j.refillN) farRefillN_.fetch_add(j.refillN, std::memory_order_relaxed);
    if (j.waitN) farWaitN_.fetch_add(j.waitN, std::memory_order_relaxed);
    if (j.staleN && staleN_.fetch_add(j.staleN) + j.staleN >= kStaleNow) farNow_ = true;
    if (j.forcedN && forcedN_.fetch_add(j.forcedN) + j.forcedN >= kForceBuild) farNow_ = true;
    if (j.farSoft) farSoft_ = true;
    if (j.farLazy) farLazy_ = true;
}

void World::writeTreeSlotOn(size_t s, bool keepPlace, long long *liveDelta, std::vector<uint32_t> *uncovered,
                            std::vector<uint32_t> *nearAdd, SlotJournal *jr) {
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
        static const bool kNoWide = std::getenv("V2_NO_WIDE") != nullptr;   // (MEASURING: the far trees at their own size)
        if (ts.wide && !kNoWide) {   // (a far thinned tree, as wide as the ones it stands for -- TreeSlot::wide)
            const float sw = TreeSlot::wideXZ(ts.wide), sh = TreeSlot::wideY(ts.wide);
            R[0] *= sw, R[3] *= sw, R[6] *= sw, R[2] *= sw, R[5] *= sw, R[8] *= sw;
            R[1] *= sh, R[4] *= sh, R[7] *= sh;
        }
        // (...but a slot of the TREE LAYER is written upright: this is its far view, built once -- the lean goes on
        //  its near copy every frame, uploadNearCopies)
        const bool farS = isFarSlot(s);
        if (!farS && s < treeLeanX_.size()) R[1] += treeLeanX_[s], R[7] += treeLeanZ_[s];
        const float ox = (!farS && s < treeOffX_.size()) ? treeOffX_[s] : 0.0f, oz = (!farS && s < treeOffZ_.size()) ? treeOffZ_[s] : 0.0f;
        writeTransform(d, R, ts.x + ox, ts.y, ts.z + oz);
        d.instanceMask = kMaskWorld;
        d.accelerationStructure = hm->blas.as->getGpuAddress();
        info.triOffset = hm->tri;
        info.matBase = hm->matBase;
        if (size_t(ts.model) < grassModelFlag_.size() && grassModelFlag_[size_t(ts.model)]) info.treeFlags |= 8u;   // a blade
        for (int pf = 0; pf < 4; ++pf)   // (its plant layer's fade class -- setPlantFadeRange)
            if (int(s) >= plantFadeLo_[pf] && int(s) < plantFadeHi_[pf]) info.treeFlags |= plantFadeFlags_[pf];
        // ...A BOULDER'S SIZE, for its own fade (TraceRadiance treeFarSkipM, user 2026-11-28: "at a distance the LODs are
        // noticable"): bits 8..11 its largest side in half metres (1..15)
        if ((info.treeFlags & 4u) != 0u) {
            const float m = 0.1f * float(std::max(hm->sx, std::max(hm->sy, hm->sz)));
            info.treeFlags |= uint32_t(std::clamp(int(std::lround(2.0f * m)), 1, 15)) << 8;
        }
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
    const uint8_t live = d.instanceMask != 0 ? 1u : 0u;
    // (THE FAR BUILD IN THE BACKGROUND, in flight: a far slot whose desc changes is remembered with the desc that build
    //  took -- its marks are taken again against it at the swap; see World::farAsyncSwap)
    if (farInFlight_ && isFarSlot(s) && s < farTouched_.size() && !sameFarDesc(treeDescs_[s], d)) {
        if (jr) {   // (the threaded write: this slot is this thread's alone -- the list and the map later, applySlotJournal)
            if (!farTouched_[s]) farTouched_[s] = 1, jr->touched.push_back({uint32_t(s), treeDescs_[s]});
        } else {
            std::lock_guard<std::mutex> lk(farStaleMx_);
            if (!farTouched_[s]) {
                farTouched_[s] = 1;
                farTouchedList_.push_back(uint32_t(s));
                farReqDesc_.emplace(uint32_t(s), treeDescs_[s]);
            }
        }
    }
    // A TREE-LAYER SLOT is in the far structure whenever it is drawn, and has a COPY in the near one while it stands
    // within kNearR + kNearPad of the anchor -- see the split (world.h). And a slot that is NOT what the far structure
    // was built with any more (farStaleMark_: 1 it came since, 2 it changed or went -- what was built kept in farStale_)
    // is drawn right all the same: the rays pass through the old instance (kTreeFarStale in its info) and the tree as
    // it is now gets a copy too, wherever it stands -- so the build can wait. Written back to what was built, it is
    // forgotten.
    if (isFarSlot(s) && s < nearMask_.size()) {
        const float ex = ts.x - anchorX_, ez = ts.z - anchorZ_;
        const float rN = kNearR + kNearPad;
        const bool isNear = live && ex * ex + ez * ez < rN * rN;
        const RtInstanceDesc &o = treeDescs_[s];
        uint8_t &mk = farStaleMark_[s];
        // A GHOST (world.h at farGhost_): a far tree that went, out past kFarSoftM, is left exactly as built -- still
        // drawn -- until the next far build writes this slot (finalizeFarGhosts). Given a tree again before that, the
        // slot is written as any other (its old instance passed through, below)
        if (s < farGhost_.size()) {
            if (farGhost_[s]) {
                if (!live) return;
                farGhost_[s] = 0;
                if (jr) ++jr->ghostEarly;
                else gGhostEarly.fetch_add(1u, std::memory_order_relaxed);
            } else if (mk == 0 && !live && o.instanceMask != 0 && !farDueNow()) {
                const float wx = o.transform[0][3] - anchorX_, wz = o.transform[2][3] - anchorZ_;
                if (wx * wx + wz * wz >= kFarSoftM * kFarSoftM) {
                    static const bool kRefillUrgent = std::getenv("V2_FAR_REFILL_URGENT") != nullptr;   // (once, not every slot)
                    farGhost_[s] = 1;
                    if (jr) {
                        jr->ghosts.push_back(uint32_t(s));
                        ++jr->ghostMade;
                        ++(kRefillUrgent ? jr->waitN : jr->refillN);
                        jr->farSoft = true;
                        return;
                    }
                    std::lock_guard<std::mutex> lk(farStaleMx_);
                    farGhosts_.push_back(uint32_t(s));
                    gGhostMade.fetch_add(1u, std::memory_order_relaxed);
                    (kRefillUrgent ? farWaitN_ : farRefillN_).fetch_add(1u, std::memory_order_relaxed);   // (still drawn: not urgent)
                    farSoft_ = true;
                    return;
                }
            }
        }
        if (mk == 0) {
            // (a build already due this frame takes it as it is -- nothing to mark. A MASS change -- a re-base moves every
            //  tree -- builds at once: millions of stale instances would each cost a ray a retrace, the 11-13 crash)
            if (!sameFarDesc(o, d) && !farDueNow()) {
                if (o.instanceMask != 0 && jr) {   // (the threaded write: the map and the counts at the join)
                    jr->staleAdd.push_back({uint32_t(s), o});
                    mk = 2;
                    const float wx = o.transform[0][3] - anchorX_, wz = o.transform[2][3] - anchorZ_;
                    if (wx * wx + wz * wz >= kFarSoftM * kFarSoftM) ++jr->farChanged;
                    ++jr->staleN;
                } else if (o.instanceMask != 0) {
                    std::lock_guard<std::mutex> lk(farStaleMx_);
                    farStale_.emplace(uint32_t(s), o);
                    mk = 2;
                    {
                        const float wx = o.transform[0][3] - anchorX_, wz = o.transform[2][3] - anchorZ_;
                        if (wx * wx + wz * wz >= kFarSoftM * kFarSoftM) gFarChanged.fetch_add(1u, std::memory_order_relaxed);
                    }
                    if (staleN_.fetch_add(1) + 1 >= kStaleNow) farNow_ = true;
                } else {
                    mk = 1;
                }
            }
        } else if (mk == 1) {
            if (!live) mk = 0;
        } else if (jr) {   // (the threaded write: nobody writes the map during it -- read freely, the erase at the join)
            const auto it = farStale_.find(uint32_t(s));
            if (it == farStale_.end() || sameFarDesc(it->second, d)) {
                if (it != farStale_.end()) jr->staleErase.push_back(uint32_t(s));
                mk = 0;
            }
        } else {
            std::lock_guard<std::mutex> lk(farStaleMx_);
            const auto it = farStale_.find(uint32_t(s));
            if (it == farStale_.end() || sameFarDesc(it->second, d)) {
                if (it != farStale_.end()) farStale_.erase(it);
                mk = 0;
            }
        }
        bool forced = false;
        if (mk != 0) {
            if (live && !isNear) {
                // (a copy draws it as it is now; past kForceBuild new ones the far structure is built) -- ...BUT A TREE THAT
                // CAME (mk 1) OUT PAST kFarSoftM waits for the next far build instead, undrawn a moment: a region streaming
                // in kilometres off is not missed, and its copies were tens of thousands rebuilt in the near structure
                // every frame of a load (2.5 ms -- user 2026-11-13: "why is the game running so poorly now")
                if (mk == 2 || nearPos_[s] >= 0 || ex * ex + ez * ez < kFarSoftM * kFarSoftM) {
                    forced = true;
                    if (nearPos_[s] < 0) {
                        if (jr) ++jr->forcedN;
                        else if (forcedN_.fetch_add(1) + 1 >= kForceBuild) farNow_ = true;
                    }
                } else if (jr) {
                    jr->farSoft = true;
                    ++((s < farRefill_.size() && farRefill_[s]) ? jr->refillN : jr->waitN);
                } else {
                    farSoft_ = true;
                    // (a region already drawn, filled in finer: not urgent -- markFarRefill; a new one is)
                    if (s < farRefill_.size() && farRefill_[s]) farRefillN_.fetch_add(1u, std::memory_order_relaxed);
                    else farWaitN_.fetch_add(1u, std::memory_order_relaxed);
                }
            }
            // (a build is owed only for a change the hole does not cover: one inside it -- a crown kit open as the eye
            //  passes, a tree being felled -- is not seen in the far structure at all, and tlasRescanNear asks for the
            //  build when the hole has moved off it)
            bool inHole = isNear;
            if (!live && o.instanceMask != 0) {
                const float wx = o.transform[0][3] - anchorX_, wz = o.transform[2][3] - anchorZ_;
                inHole = wx * wx + wz * wz < rN * rN;
            } else if (!live) {
                inHole = true;   // (gone before this write: asked for then)
            }
            if (!inHole) {
                if (jr) jr->farLazy = true;
                else farLazy_ = true;
            }
            if (mk == 2) info.treeFlags |= kTreeFarStale;
        }
        nearMask_[s] = (isNear || forced) ? uint8_t(d.instanceMask) : uint8_t(0);
        // (looked at again at the upload: a copy to place or move, or one to let go)
        if ((nearMask_[s] != 0 || nearPos_[s] >= 0) && !nearIn_[s]) nearIn_[s] = 1, nearAdd->push_back(uint32_t(s));
    }
    treeDescs_[s] = d;
    treeInfos_[s] = info;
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
    // -- ...AND A BAND GROWN AT ITS TAIL KEEPS ITS PACKING (user 2026-11-24, live-watched: a 171 ms frame -- "just now" --
    //    after a mushroom region filled 207 slots past the band's end, 7,333,177 -> 7,333,384): the table one size short
    //    sent all 7.3 M slots to be PACKED AFRESH below, every desc re-sent and the far structure built in the frame. The
    //    new tail is empty in the table (-1) and its live slots are already in treeUncovered_ (writeTreeSlotOn), so the
    //    runs-added path takes them as any other. A shrunk band, or a jump past kTailGrow, still packs afresh.
    //    V2_TLAS_TAIL_REPACK=1: every growth packs afresh, as before
    static const bool kTailRepack = std::getenv("V2_TLAS_TAIL_REPACK") != nullptr;
    constexpr size_t kTailGrow = 65536;
    if (kPack && kKeep && !kTailRepack && !treeRuns_.empty() && treePos_.size() < n && treePos_.size() + kTailGrow >= n)
        treePos_.resize(n, -1);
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
            for (++i; i < u.size() && u[i] - last <= kGap && isFarSlot(u[i]) == isFarSlot(a); ++i) {   // (never across the tree layer's edge)
                bool clear = true;   // (no slot of a run between)
                for (uint32_t q = last + 1; q <= u[i] && clear; ++q) clear = treePos_[q] < 0;
                if (!clear) break;
                if (treeLive_[u[i]]) last = u[i];
            }
            add.push_back({a, last + 1});
            addN += last + 1 - a;
        }
        u.clear();
        const size_t packed = size_t(treePacked_) + size_t(packedB_) + addN;
        if (packed <= treeLiveN_ + treeLiveN_ / 4 + 4096) {   // (holes under a quarter: kept)
            if (add.empty()) return 0;
            for (const auto &r : add) {
                uint32_t &pk = isFarSlot(r.first) ? packedB_ : treePacked_;   // (each band packs on its own)
                for (uint32_t q = r.first; q < r.second; ++q) treePos_[q] = int32_t(pk++);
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
        const uint32_t cut[4] = {0u, uint32_t(std::min<size_t>(size_t(std::max(farLo_, 0)), n)), uint32_t(std::min<size_t>(size_t(std::max(farHi_, 0)), n)), uint32_t(n)};
        for (int c = 0; c < 3; ++c)
            if (cut[c + 1] > cut[c]) runs.push_back({cut[c], cut[c + 1]});
    } else {
        size_t t = 0;
        while (t < n) {
            while (t < n && !treeLive_[t]) ++t;
            if (t >= n) break;
            const size_t a = t;
            size_t last = t;
            for (++t; t < n && t - last <= kGap && isFarSlot(t) == isFarSlot(a); ++t)
                if (treeLive_[t]) last = t;
            runs.push_back({uint32_t(a), uint32_t(last + 1)});
            t = last + 1;
        }
    }
    size_t liveN = 0;   // (the count kept honest at every fresh pack)
    for (size_t t = 0; t < n; ++t) liveN += treeLive_[t];
    treeLiveN_ = liveN;
    if (runs == treeRuns_ && treePos_.size() == n) {
        bool inOrder = true;   // (the same runs, already at their slot-order places -- each band's own count)
        uint32_t p[2] = {0u, 0u};
        for (const auto &r : treeRuns_) {
            uint32_t &pp = p[isFarSlot(r.first) ? 1 : 0];
            if (r.second > r.first && treePos_[r.first] != int32_t(pp)) { inOrder = false; break; }
            pp += r.second - r.first;
        }
        if (inOrder) return 0;
    }
    treeRuns_.swap(runs);
    treePos_.assign(n, -1);
    uint32_t p[2] = {0u, 0u};
    for (const auto &r : treeRuns_) {
        uint32_t &pp = p[isFarSlot(r.first) ? 1 : 0];
        for (uint32_t q = r.first; q < r.second; ++q) treePos_[q] = int32_t(pp++);
    }
    treePacked_ = p[0], packedB_ = p[1];
    return 2;
}

// the descs of slots [a, b) that are in the top level, each run's piece at its packed place
// (put: byte offset in the desc buffer, source, bytes)
void World::uploadTreeDescs(size_t a, size_t b, const std::function<void(bool, uint64_t, const void *, uint64_t)> &put) {
    if (b <= a || treeBase_ < 0 || treeRuns_.empty()) return;
    auto it = std::upper_bound(treeRuns_.begin(), treeRuns_.end(), std::make_pair(uint32_t(a), UINT32_MAX));
    if (it != treeRuns_.begin()) --it;
    for (; it != treeRuns_.end() && it->first < b; ++it) {
        const size_t pa = std::max<size_t>(a, it->first), pb = std::min<size_t>(b, it->second);
        if (pb <= pa) continue;
        const bool inFar = isFarSlot(pa);   // (a run is one band's: the far trees' buffer from 0, the near band after its gaps)
        put(inFar, uint64_t((inFar ? size_t(0) : size_t(bandDescBase_)) + size_t(treePos_[pa])) * sizeof(RtInstanceDesc), &treeDescs_[pa],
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
    // ...ONCE (the streaming core, 2026-11-15: "[swayprof] ... world 0.68 ms a frame | 0 slots a frame"). The list kept
    // for the next call was everything touched -- the slots that stopped as well as the ones that moved -- so a slot that
    // stopped was "stopped" again every frame after: its info zeroed and SENT again, for the rest of the game, and the
    // list only ever grew -- every tree, bush and blade the eye had ever passed within 150 m of. A walk's few thousand;
    // a flight's hundreds of thousands, written and uploaded every frame. Only what moved THIS call can stop at the next.
    // V2_CORE_OLD=1: the whole list, as before
    static const bool kSwayLastOld = std::getenv("V2_CORE_OLD") != nullptr;
    const size_t movedN = touched.size();
    for (int s : swayLast_)   // stopped swaying: no motion to report any more
        if (size_t(s) < n && swayStamp_[size_t(s)] != swayGen_) {
            treeInfos_[size_t(s)].flap = float3(0.0f, 0.0f, 0.0f);
            treeInfos_[size_t(s)].prevOffset = float3(0.0f, 0.0f, 0.0f);
            touched.push_back(s);
        }
    swayLast_.assign(touched.begin(), kSwayLastOld ? touched.end() : touched.begin() + ptrdiff_t(movedN));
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
        // (a swaying tree is a NEAR one: its desc goes up as its copy, uploadNearCopies -- its far view is masked off)
        uploadTreeDescs(a, b, [&](bool inFar, uint64_t at, const void *src, uint64_t bytes) {
            if (!inFar) up(instanceDescBuf_.get(), src, bytes, at);
        });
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

// -- THE TOP LEVEL IN TWO: the far trees' side (see the split at treePacked_, world.h) ---------------------------------
void World::setFarTreeRange(int lo, int hi) {
    static const bool kSplit = !(std::getenv("V2_TLAS_SPLIT") && std::atoi(std::getenv("V2_TLAS_SPLIT")) == 0);
    if (!kSplit) lo = hi = 0;
    if (lo == farLo_ && hi == farHi_) return;
    if (farInFlight_) farAsyncPoll(/*wait=*/true);   // (every slot placed again: a background build in flight first)
    farLo_ = lo, farHi_ = hi;
    // (every slot is placed again: the bands' packing, the near set, both structures)
    treeRuns_.clear();
    treePos_.clear();
    treePacked_ = packedB_ = 0;
    std::fill(nearMask_.begin(), nearMask_.end(), uint8_t(0));
    std::fill(nearIn_.begin(), nearIn_.end(), uint8_t(0));
    nearList_.clear();
    std::fill(nearPos_.begin(), nearPos_.end(), int32_t(-1));
    nearMirror_.clear();   // (made again, every place free, at the next upload)
    std::fill(farGhost_.begin(), farGhost_.end(), uint8_t(0));
    farGhosts_.clear();
    {
        std::lock_guard<std::mutex> lk(farStaleMx_);
        std::fill(farStaleMark_.begin(), farStaleMark_.end(), uint8_t(0));
        farStale_.clear();
    }
    treeBase_ = -1;   // (rebuildTlasNow writes every slot again at this)
    farNow_ = true;
    if (!treeDescs_.empty()) rebuildTlas("the far trees' range");
}

// a structure for a masked-off reservation (any one that is never released)
uint64_t World::fillerAs() const {
    for (int m : treeModels_)
        if (m >= 0 && m < int(flyers_.size()) && flyers_[size_t(m)].blas.as) return flyers_[size_t(m)].blas.as->getGpuAddress();
    if (!flyers_.empty() && flyers_[0].blas.valid()) return flyers_[0].blas.as->getGpuAddress();
    if (!held_.empty() && held_[0].blas.valid()) return held_[0].blas.as->getGpuAddress();
    if (!groundDescs_.empty()) return groundDescs_[0].accelerationStructure;
    return 0;
}

// THE GHOSTS WRITTEN AS THEIR SLOTS NOW ARE (world.h at farGhost_) -- called in the frame of a far build, before the pack
// and the uploads; the build is then owed this frame (farNow_), so nothing here is marked stale
void World::finalizeFarGhosts() {
    std::vector<uint32_t> g;
    {
        std::lock_guard<std::mutex> lk(farStaleMx_);
        g.swap(farGhosts_);
    }
    if (g.empty()) return;
    // (a build this frame -- farGhostNow_, not farNow_: it may go to the background build, which a forced one may not)
    farGhostNow_ = true;
    // (ON EVERY CORE, AND AS RUNS -- the streaming core, 2026-11-15: a far build after a stretch of flight writes the
    //  ghosts of every region left behind, thousands of them one writeTreeSlot at a time on this thread -- "ghosts 9-13 ms"
    //  of a rebuild, every forty frames of a flight -- and each as a one-slot range for the upload to sort and join.
    //  writeTreeSlots is the band's own way of writing many (each core its share); V2_CORE_OLD=1: one at a time)
    static const bool kGhostOld = std::getenv("V2_CORE_OLD") != nullptr;
    std::vector<uint32_t> which;
    which.reserve(g.size());
    // (IN SLOT ORDER WITHOUT A SORT -- the 11-23 hitch push: 150-460 thousand ghosts a build in a flight, sorted and each
    //  counted with an atomic, were most of a background build's request: many -> the marks of the far range read in
    //  order, a word at a time; few -> as before)
    const size_t gLo = size_t(std::max(farLo_, 0)), gHi = std::min({size_t(std::max(farHi_, 0)), farGhost_.size(), treeDescs_.size()});
    if (g.size() > 20000 && gHi > gLo) {
        const uint8_t *m = farGhost_.data();
        size_t s = gLo;
        for (; s < gHi && (s & 7u); ++s)
            if (m[s]) which.push_back(uint32_t(s));
        for (; s + 8 <= gHi; s += 8) {
            uint64_t w;
            std::memcpy(&w, m + s, 8);
            if (!w) continue;
            for (size_t k = 0; k < 8; ++k)
                if (m[s + k]) which.push_back(uint32_t(s + k));
        }
        for (; s < gHi; ++s)
            if (m[s]) which.push_back(uint32_t(s));
        for (uint32_t q : which) farGhost_[q] = 0;
        // (a ghost outside the far range -- none should be -- as before)
        for (uint32_t q : g)
            if (q < farGhost_.size() && q < treeDescs_.size() && farGhost_[q]) farGhost_[q] = 0, which.push_back(q);
        if (!std::is_sorted(which.begin(), which.end())) std::sort(which.begin(), which.end());
    } else {
        for (uint32_t s : g) {
            if (s >= treeDescs_.size() || s >= farGhost_.size() || !farGhost_[s]) continue;
            farGhost_[s] = 0;
            which.push_back(s);
        }
        std::sort(which.begin(), which.end());
    }
    gGhostDone.fetch_add(uint32_t(which.size()), std::memory_order_relaxed);
    if (which.empty()) return;
    // THE FAR BUILD IN THE BACKGROUND (farAsync_): the structure bound until its swap still draws these ghosts as built,
    // so their infos stay on the GPU as they are -- the new ones wait in farHeldInfo_ and go up at the swap (their descs
    // go up now: the build's input)
    const bool hold = farAsyncCan(packedB_) && !farNow_;
    if (hold) {
        // ...AND A GHOST EMPTY NOW -- nearly every one (its region let go; 150-460 thousand a build in a flight) -- has only
        // its DESC changed, masked and parked as writeTreeSlotOn parks an empty slot: its info stays as it is, what the
        // bound structure draws it with, and nothing in the new one can reach it (masked) -- no info written, held or sent
        // (they were 20-35 ms of a request's frame and of its swap's, written whole and held). A ghost given a tree (rare):
        // written whole, its new info held for the swap
        if (treeLive_.size() < treeDescs_.size()) treeLive_.resize(treeDescs_.size(), 0u);
        uint64_t anyAs = 0;
        for (int m : treeModels_)   // (any tree model's structure: they are never released -- as writeTreeSlotOn)
            if (m >= 0 && m < int(flyers_.size()) && flyers_[size_t(m)].blas.as) {
                anyAs = flyers_[size_t(m)].blas.as->getGpuAddress();
                break;
            }
        RtInstanceDesc park = {};
        static const float kI[9] = {1, 0, 0, 0, 1, 0, 0, 0, 1};
        writeTransform(park, kI, 0.0f, -10000.0f, 0.0f);
        park.instanceMask = 0;
        park.accelerationStructure = anyAs;
        // (on every core, each its share -- each slot its own; the counts and lists merged after)
        const unsigned nth = unsigned(std::max<size_t>(1, std::min<size_t>(std::min(16u, std::thread::hardware_concurrency()), which.size() / 4096 + 1)));
        std::vector<std::vector<uint32_t>> wholeT(nth), nearT(nth);
        std::vector<long long> deltaT(nth, 0);
        auto part = [&](unsigned t) {
            const size_t a = which.size() * t / nth, b = which.size() * (t + 1) / nth;
            for (size_t i = a; i < b; ++i) {
                const uint32_t s = which[i];
                const TreeSlot &ts = treeSlots_[s];
                const bool empty = !(ts.model >= 0 && ts.model < int(flyers_.size()) && !flyers_[size_t(ts.model)].released &&
                                     flyers_[size_t(ts.model)].blas.as);
                if (!empty || !anyAs) {
                    wholeT[t].push_back(s);
                    continue;
                }
                RtInstanceDesc d = park;
                d.instanceID = uint32_t(std::max(treeBase_, 0)) + s;
                treeDescs_[s] = d;
                if (treeLive_[s]) treeLive_[s] = 0, --deltaT[t];
                if (s < nearMask_.size() && (nearMask_[s] || nearPos_[s] >= 0)) {
                    nearMask_[s] = 0;
                    if (!nearIn_[s]) nearIn_[s] = 1, nearT[t].push_back(s);
                }
            }
        };
        if (nth == 1) part(0);
        else {
            std::vector<std::thread> ts;
            for (unsigned t = 0; t < nth; ++t) ts.emplace_back(part, t);
            for (auto &t : ts) t.join();
        }
        std::vector<uint32_t> whole;
        long long liveDelta = 0;
        for (unsigned t = 0; t < nth; ++t) {
            whole.insert(whole.end(), wholeT[t].begin(), wholeT[t].end());
            nearList_.insert(nearList_.end(), nearT[t].begin(), nearT[t].end());
            liveDelta += deltaT[t];
        }
        treeLiveN_ = size_t((long long)treeLiveN_ + liveDelta);
        // (their descs go up at this frame's rebuild -- the build's input -- and not their infos, which did not change)
        {
            std::vector<uint32_t> emp;
            emp.reserve(which.size() - whole.size());
            size_t wi = 0;
            std::sort(whole.begin(), whole.end());
            for (uint32_t s : which) {
                while (wi < whole.size() && whole[wi] < s) ++wi;
                if (wi < whole.size() && whole[wi] == s) continue;
                emp.push_back(s);
            }
            if (!emp.empty()) {
                uint32_t a = emp[0], b = a + 1;
                for (size_t i = 1; i < emp.size(); ++i) {
                    if (emp[i] == b) { ++b; continue; }
                    farDescOnly_.push_back({a, b});
                    a = emp[i], b = a + 1;
                }
                farDescOnly_.push_back({a, b});
            }
        }
        if (!whole.empty()) {
            std::vector<V6Instance> oldInfo;
            oldInfo.reserve(whole.size());
            for (uint32_t s : whole) oldInfo.push_back(treeInfos_[s]);
            if (whole.size() < 512) {
                for (uint32_t s : whole) writeTreeSlot(s);
            } else {
                writeTreeSlots(whole);
            }
            for (size_t i = 0; i < whole.size(); ++i) {
                farHeldInfo_.push_back({whole[i], treeInfos_[whole[i]]});
                treeInfos_[whole[i]] = oldInfo[i];
            }
        }
        which.swap(whole);   // (only the ones written whole go up as changed runs below; the empty ones' descs are listed)
        if (which.empty()) return;
    } else if (kGhostOld || which.size() < 512) {
        for (uint32_t s : which) writeTreeSlot(s);
    } else {
        writeTreeSlots(which);
    }
    uint32_t a = which[0], b = a + 1;
    for (size_t i = 1; i < which.size(); ++i) {
        if (which[i] == b) { ++b; continue; }
        treeDirty_.push_back({int(a), int(b)});
        a = which[i], b = a + 1;
    }
    treeDirty_.push_back({int(a), int(b)});
}

// THE NEAR SET TAKEN AGAIN round the anchor (it moved kNearHyst): every drawn tree-layer slot has a copy or not by its
// place now. The far structure is not touched -- it holds every tree either way (and one that changed since its build
// keeps its copy wherever the hole goes: farStaleMark_). Called from rebuildTlasNow after the pack.
void World::tlasRescanNear() {
    if (farLo_ >= farHi_ || treeDescs_.empty()) return;
    const size_t n = treeDescs_.size();
    if (nearMask_.size() < n)
        nearMask_.resize(n, 0u), nearIn_.resize(n, 0u), farStaleMark_.resize(n, 0u), nearPos_.resize(n, -1), farGhost_.resize(n, 0u);
    // (every drawn slot of the layer is looked at -- millions: each core its share of the runs, the few that changed
    //  sides listed and then written here)
    auto r0 = std::lower_bound(treeRuns_.begin(), treeRuns_.end(), std::make_pair(uint32_t(farLo_), 0u));
    auto r1 = r0;
    while (r1 != treeRuns_.end() && r1->first < uint32_t(farHi_)) ++r1;
    const size_t nr = size_t(r1 - r0);
    const float rN = kNearR + kNearPad;
    if (nr > 0) {
        const unsigned nth = unsigned(std::max<size_t>(1, std::min<size_t>(std::min(16u, std::thread::hardware_concurrency()), nr / 64 + 1)));
        std::vector<std::vector<uint32_t>> flip(nth);
        auto scan = [&](unsigned t) {
            const size_t a = nr * t / nth, b = nr * (t + 1) / nth;
            for (size_t i = a; i < b; ++i) {
                const auto &run = *(r0 + ptrdiff_t(i));
                for (size_t s = run.first; s < run.second && s < n; ++s) {
                    bool isNear = false;
                    if (s < treeLive_.size() && treeLive_[s]) {
                        const float ex = treeSlots_[s].x - anchorX_, ez = treeSlots_[s].z - anchorZ_;
                        // (...or it changed since the far structure's build and its copy stands for it -- writeTreeSlotOn)
                        const bool inR = ex * ex + ez * ez < rN * rN;
                        isNear = inR || (farStaleMark_[s] != 0 && nearMask_[s] != 0);
                        if (!inR && farStaleMark_[s] != 0) farLazy_ = true;   // (the hole has moved off a changed tree: a build is owed)
                    }
                    if (isNear != (nearMask_[s] != 0)) flip[t].push_back(uint32_t(s));
                }
            }
        };
        if (nth == 1) scan(0);
        else {
            std::vector<std::thread> ts;
            for (unsigned t = 0; t < nth; ++t) ts.emplace_back(scan, t);
            for (auto &t : ts) t.join();
        }
        for (unsigned t = 0; t < nth; ++t)
            for (uint32_t s : flip[t]) {
                if (nearMask_[s] == 0) nearMask_[s] = uint8_t(treeDescs_[s].instanceMask);
                else nearMask_[s] = 0;
                if (!nearIn_[s]) nearIn_[s] = 1, nearList_.push_back(s);
            }
    }
    {   // ...and off a tree that went (no slot of the runs' any more: its old instance where it was built)
        std::lock_guard<std::mutex> lk(farStaleMx_);
        for (const auto &kv : farStale_) {
            if (kv.second.instanceMask == 0) continue;
            const float wx = kv.second.transform[0][3] - anchorX_, wz = kv.second.transform[2][3] - anchorZ_;
            if (!(wx * wx + wz * wz < rN * rN)) { farLazy_ = true; break; }
        }
    }
}

// THE NEAR TREES' COPIES into their gap, EACH AT ITS OWN PLACE (nearPos_): the slots looked at since the last call
// (nearList_ -- written, swayed, near or not by the rescan, let go by a far build) are placed, moved or let go, and only
// the places that changed go up (the sway: a few thousand a frame; the whole gap only when `whole` -- a new buffer).
// A copy is the slot's desc with the wind's lean on it (its far view is upright).
void World::uploadNearCopies(bool whole) {
    if (!instanceDescBuf_ || !ctx_) return;
    if (uint64_t(tlasN0_ + uint32_t(kGroundCap) + uint32_t(kNearCap)) * sizeof(RtInstanceDesc) > instanceDescBuf_->getSize()) return;
    RtInstanceDesc fill = {};
    {
        static const float kI[9] = {1, 0, 0, 0, 1, 0, 0, 0, 1};
        writeTransform(fill, kI, 0.0f, -10000.0f, 0.0f);
        fill.instanceMask = 0;
        fill.accelerationStructure = fillerAs();
    }
    if (nearMirror_.size() != size_t(kNearCap)) {   // (made: every place free)
        nearMirror_.assign(size_t(kNearCap), fill);
        nearSlotAt_.assign(size_t(kNearCap), ~0u);
        nearFreeIdx_.clear();
        nearHigh_ = 0;
        nearFillAs_ = fill.accelerationStructure;
        std::fill(nearPos_.begin(), nearPos_.end(), int32_t(-1));
        whole = true;
    }
    if (fill.accelerationStructure != nearFillAs_) {   // (the reservations' structure went: they name another)
        nearFillAs_ = fill.accelerationStructure;
        for (size_t i = 0; i < nearMirror_.size(); ++i)
            if (nearSlotAt_[i] == ~0u) nearMirror_[i] = fill;
        whole = true;
    }
    auto letGo = [&](uint32_t p) {
        const uint32_t s = nearSlotAt_[p];
        if (s < nearPos_.size()) nearPos_[s] = -1;
        nearSlotAt_[p] = ~0u;
        nearMirror_[p] = fill;
        nearFreeIdx_.push_back(p);
        nearDirty_.push_back(p);
    };
    if (treeDescs_.size() < nearSeenN_)   // (the band got shorter: copies of slots past its end go)
        for (uint32_t p = 0; p < nearHigh_; ++p)
            if (nearSlotAt_[p] != ~0u && nearSlotAt_[p] >= treeDescs_.size()) letGo(p);
    nearSeenN_ = treeDescs_.size();
    uint32_t full = 0;
    for (uint32_t s : nearList_) {
        if (s < nearIn_.size()) nearIn_[s] = 0;
        if (s >= treeDescs_.size() || s >= nearPos_.size()) continue;
        const bool want = s < nearMask_.size() && nearMask_[s] != 0 && s < treeLive_.size() && treeLive_[s];
        int32_t &p = nearPos_[s];
        if (want) {
            if (p < 0) {
                if (!nearFreeIdx_.empty()) p = int32_t(nearFreeIdx_.back()), nearFreeIdx_.pop_back();
                else if (nearHigh_ < uint32_t(kNearCap)) p = int32_t(nearHigh_++);
                else { ++full; continue; }
                nearSlotAt_[size_t(p)] = s;
            }
            RtInstanceDesc d = treeDescs_[s];   // (upright there: the wind's lean is this copy's -- see writeTreeSlotOn)
            if (s < treeLeanX_.size()) d.transform[0][1] += treeLeanX_[s], d.transform[2][1] += treeLeanZ_[s];
            if (s < treeOffX_.size()) d.transform[0][3] += treeOffX_[s], d.transform[2][3] += treeOffZ_[s];
            d.instanceMask = nearMask_[s];
            nearMirror_[size_t(p)] = d;
            nearDirty_.push_back(uint32_t(p));
        } else if (p >= 0) {
            letGo(uint32_t(p));
        }
    }
    nearList_.clear();
    if (full) {   // (the gap is full: the far structure is built -- it holds them all -- and its build lets the copies go)
        farNow_ = true;
        static int told = 0;
        if (told < 4) ++told, std::printf("v2: near copies full (%d) -- %u wait for the far build\n", kNearCap, full);
    }
    auto put = [&](uint32_t a, uint32_t b) {
        const uint64_t bytes = uint64_t(b - a) * sizeof(RtInstanceDesc);
        const uint64_t at = uint64_t(tlasN0_ + uint32_t(kGroundCap) + a) * sizeof(RtInstanceDesc);
        uint64_t off = 0;
        if (upRing_.buf && upRing_.alloc(bytes, epoch_, &off)) {
            copyWide(upRing_.ptr + off, &nearMirror_[a], size_t(bytes));
            ctx_->copyBufferRegion(instanceDescBuf_.get(), at, upRing_.buf.get(), off, bytes);
        } else {
            ctx_->updateBuffer(instanceDescBuf_.get(), &nearMirror_[a], at, bytes);
        }
    };
    if (whole) {
        put(0u, uint32_t(kNearCap));
    } else if (!nearDirty_.empty()) {
        std::sort(nearDirty_.begin(), nearDirty_.end());
        uint32_t a = nearDirty_[0], b = a + 1;
        for (size_t i = 1; i < nearDirty_.size(); ++i) {
            const uint32_t q = nearDirty_[i];
            if (q < b) continue;
            if (q <= b + 32) { b = q + 1; continue; }   // (close enough: one copy)
            put(a, b);
            a = q, b = q + 1;
        }
        put(a, b);
    }
    nearDirty_.clear();
    nearUsed_ = nearHigh_ - uint32_t(nearFreeIdx_.size());
    nearGapClean_ = true;
}

// THE FAR TREES' STRUCTURE, built whole from their packed descs (farDescBuf_, farCount_ of them; none: one reservation).
// Not updatable -- it is only ever built -- so it is the smaller, faster-traced kind.
void World::buildFarTlas() {
    if (!ctx_ || !device_) return;
    FrameBudget::Scope job(gFrameBudget, kJobFarTrees, /*counts=*/false);   // (booked -- platform/framebudget.h)
    if (!farAsyncTried_) farAsyncInit();
    // (THE FAR BUILD IN THE BACKGROUND: one in flight -- only a forced build comes here (farDue), and it waits for that one
    //  to finish and be swapped in first, then is built here as before)
    if (farInFlight_) {
        if (!farNow_) return;
        farAsyncPoll(/*wait=*/true);
    }
    const uint32_t cnt = (!level_ && !stage_) ? farCount_ : 0u;
    // V2_FAR_LOG=1 (a MEASURING switch): each build of the far trees' structure, and what asked
    static const bool kFarLog = std::getenv("V2_FAR_LOG") != nullptr;
    if (kFarLog) {
        std::printf("far tlas: build at frame %llu -- %u instances, %s%s, %zu changed in the hole, %d frames since the last\n",
                    (unsigned long long)frameNo_, cnt, farNow_ ? "NOW" : "", farSoft_ ? " soft" : "", farStale_.size(),
                    farFramesSince_);
        std::printf("far ghosts: %u made, %u written at this build, %u given a tree early, %u far changed in place, %zu waiting\n",
                    gGhostMade.exchange(0u), gGhostDone.exchange(0u), gGhostEarly.exchange(0u), gFarChanged.exchange(0u),
                    farGhosts_.size());
        {   // (...and the trees that CAME since the last build and waited for this one undrawn: no copy)
            size_t waited = 0;
            for (size_t q = 0; q < farStaleMark_.size() && q < nearPos_.size(); ++q) waited += (farStaleMark_[q] == 1 && nearPos_[q] < 0) ? 1 : 0;
            std::printf("far waited: %zu trees came and waited undrawn, %u copies held\n", waited, unsigned(nearUsed_));
        }
        {   // (...and how many of the packed far slots hold a tree -- the 11-23 hitch push: the build pays for every slot)
            size_t packed = 0, live = 0;
            for (const auto &r : treeRuns_) {
                if (!isFarSlot(r.first)) continue;
                for (uint32_t q = r.first; q < r.second && q < treeSlots_.size(); ++q) packed += 1, live += treeSlots_[q].model >= 0 ? 1 : 0;
            }
            std::printf("far slots: %zu packed, %zu hold a tree (%.0f%%), %zu runs\n", packed, live, packed ? 100.0 * double(live) / double(packed) : 0.0,
                        treeRuns_.size());
        }
        std::fflush(stdout);
    }
    if (!farDescBuf_) ensureBuffer(farDescBuf_, sizeof(RtInstanceDesc), ResourceBindFlags::ShaderResource, "v2::farDescs");
    if (cnt == 0) {   // (an empty one: a single reservation nothing can hit)
        RtInstanceDesc fill = {};
        static const float kI[9] = {1, 0, 0, 0, 1, 0, 0, 0, 1};
        writeTransform(fill, kI, 0.0f, -10000.0f, 0.0f);
        fill.instanceMask = 0;
        fill.accelerationStructure = fillerAs();
        ctx_->updateBuffer(farDescBuf_.get(), &fill, 0, sizeof fill);
    }
    RtAccelerationStructureBuildInputs inputs = {};
    inputs.kind = RtAccelerationStructureKind::TopLevel;
    // (MinimizeMemory TRIED here 2026-11-22, twice the far trees on the jet path: the same 1116 MB result and the same
    //  scratch on the 4070's driver -- no saving for a top level)
    // (PreferFastBuild TRIED 2026-11-23, the hitch push: the far build's frame +31.7 ms over its median against +34.2 --
    //  ~7%, not worth the trace)
    inputs.flags = RtAccelerationStructureBuildFlags::PreferFastTrace;
    inputs.descCount = std::max(cnt, 1u);
    // NEVER GROWN IN PLAY ONCE MADE FOR THE RESERVE (user 2026-11-14 "game crashed": DEVICE REMOVED, HUNG -- V2_DRED put it
    // in THIS build, the frame after a 4th re-base, 2,740,110 instances on a 2,188,605 reserve: the result buffer had grown
    // to 561 MB and the scratch to 269 MB mid-flight while the 4070's budget fell to 9.8 GB with 8.4 in use). Past what the
    // buffers were made for, the build takes the first that many and leaves the rest out until the thinning
    // (TreeStream::update -- over the reserve, the regions that thin go first) brings the count back under. A missing far
    // tree for a second beats a GPU that stops. V2_FAR_GROW=1: grown as before
    static const bool kFarGrow = std::getenv("V2_FAR_GROW") != nullptr;
    // THE FAR BUILD IN THE BACKGROUND: its TWO structures, made once (the first build -- behind the loading screen), each
    // for farAsyncCap_ = V2_FAR_ASYNC_SHARE (0.55) of the reserve's buffer (dia100: 5.69 M x1.125 -> 3.52 M instances,
    // ~610 MB each -- one at the reserve's whole size was 1089 MB; 0.6 measured +300 MB on the 4070, 11-23). TreeStream thins the far trees to fit them
    // (World::farStreamCap): the densest view (4.5 M) a little thinner, the middle of the map (2.9 M) as it was
    if (farAsyncOn() && farReserve_ > 0 && !tlasFarBufs_[0]) {
        const uint32_t full = farReserve_ + farReserve_ / 8;
        static const double kShare = std::getenv("V2_FAR_ASYNC_SHARE") ? std::atof(std::getenv("V2_FAR_ASYNC_SHARE")) : 0.55;
        uint32_t cap = uint32_t(double(full) * std::clamp(kShare, 0.1, 1.0));
        cap = std::min(full, std::max(cap, std::min(full, 2000000u)));   // (a small map: room for all of it)
        RtAccelerationStructureBuildInputs s = inputs;
        s.descCount = cap;
        const auto pb = RtAccelerationStructure::getPrebuildInfo(device_.get(), s);
        const auto ta = std::chrono::steady_clock::now();
        for (int i = 0; i < 2; ++i) {
            tlasFarBufs_[i] = device_->createBuffer(pb.resultDataMaxSize, ResourceBindFlags::AccelerationStructure, Falcor::MemoryType::DeviceLocal);
            tlasFarBufs_[i]->setName(i ? "v2::tlasFar1" : "v2::tlasFar0");
            RtAccelerationStructure::Desc d;
            d.setKind(RtAccelerationStructureKind::TopLevel);
            d.setBuffer(tlasFarBufs_[i], 0, tlasFarBufs_[i]->getSize());
            tlasFarAs_[i] = RtAccelerationStructure::create(device_, d);
        }
        farAsyncCap_ = cap, farBufFor_ = cap, farCur_ = 0;
        tlasFarBuffer_ = tlasFarBufs_[0];
        tlasFar_ = tlasFarAs_[0];
        std::printf("far tlas: two structures for the background build, %.0f MB each, %u instances each (%.2f of the reserve's %u), in %.1f ms\n",
                    double(pb.resultDataMaxSize) / 1048576.0, cap, double(cap) / double(full), full,
                    std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - ta).count());
    }
    if (farAsyncCap_ > 0 && inputs.descCount > farAsyncCap_) {   // (the background build's: never grown -- TreeStream thins)
        static uint64_t cappedA = 0;
        if (cappedA++ % 120 == 0)
            std::printf("far tlas: %u far trees, built %u -- the two structures' size (%llu builds capped)\n", cnt, farAsyncCap_,
                        (unsigned long long)cappedA);
        inputs.descCount = farAsyncCap_;
    }
    if (!kFarGrow && farAsyncCap_ == 0 && farReserve_ > 0 && farBufFor_ >= farReserve_ && tlasFarBuffer_ && inputs.descCount > farBufFor_) {
        static uint64_t capped = 0;
        if (capped++ % 120 == 0)
            std::printf("far tlas: %u far trees, built %u -- the buffers' size, not grown in play (%llu builds capped)\n", cnt,
                        farBufFor_, (unsigned long long)capped);
        inputs.descCount = farBufFor_;
    }
    inputs.instanceDescs = farDescBuf_->getGpuAddress();
    ctx_->resourceBarrier(farDescBuf_.get(), Falcor::Resource::State::NonPixelShader);
    // (the sizes for as many as the layer will hold when that is known -- farReserve_: made once, not at every build of a load)
    RtAccelerationStructureBuildInputs sized = inputs;
    // (+1/8 OVER THE RESERVE, user 2026-11-13 "it crashed again": the 17:32 crash came 1 s after the result buffer grew in
    //  play -- 2,194,223 instances on a 2,188,635 reserve, the ghosts' share over it -- a second 492 MB made while the old
    //  one lived, on a 4070 at 8.7 of 9.9 GB. The headroom is ~50 MB; the growth stays for a real overrun)
    sized.descCount = std::max(inputs.descCount, farReserve_ + farReserve_ / 8);
    const auto pre = RtAccelerationStructure::getPrebuildInfo(device_.get(), sized);
    // (THE SCRATCH FOR WHAT IS BUILT, not the reserve: sized for the reserve it was 172 MB from the first build of a load,
    //  the video memory the 11-13 DEVICE REMOVED runs were short of -- and growing it is cheap, 2-12 ms, where the
    //  result buffer's growth was 26-44 ms and stays reserved)
    const auto preNow = RtAccelerationStructure::getPrebuildInfo(device_.get(), inputs);
    if (!tlasFarScratch_ || tlasFarScratch_->getSize() < preNow.scratchDataSize) {
        const auto ta = std::chrono::steady_clock::now();
        // ...MADE ONCE AT THE SIZE PLAY REACHES, BEHIND THE LOADING SCREEN (the 11-23 hitch push: grown +1/4 at a time it was
        // made nine times a load, the last two or three in play -- 218 MB in 80 ms, 277 MB in 89 ms on the 4070, and the
        // user's earth.logs: 222-281 MB in 29-84 ms, once or twice a session). The first build sizes it for
        // kFarScratchShare of the reserve (dia100: 5.69 M -> 3.1 M instances, ~310 MB; play peaks at 2.6-2.9 M, 277-281 MB)
        // -- the same peak, just reached at the load. Past it, grown as before. V2_FAR_SCRATCH_SHARE=0: grown from small
        static const double kFarScratchShare = std::getenv("V2_FAR_SCRATCH_SHARE") ? std::atof(std::getenv("V2_FAR_SCRATCH_SHARE")) : 0.55;
        uint64_t want = preNow.scratchDataSize + preNow.scratchDataSize / 4;
        if (!tlasFarScratch_ && farReserve_ > 0 && kFarScratchShare > 0.0) {
            RtAccelerationStructureBuildInputs peak = inputs;
            peak.descCount = std::max(inputs.descCount, uint32_t(double(farReserve_) * kFarScratchShare));
            // (the background build's two structures: as many as they hold -- the scratch is never grown in play then)
            if (farAsyncCap_ > 0) peak.descCount = std::max(peak.descCount, farAsyncCap_);
            want = std::max(want, RtAccelerationStructure::getPrebuildInfo(device_.get(), peak).scratchDataSize);
        }
        tlasFarScratch_ = device_->createBuffer(want, ResourceBindFlags::UnorderedAccess, Falcor::MemoryType::DeviceLocal);
        tlasFarScratch_->setName("v2::tlasFarScratch");
        std::printf("far tlas: new scratch, %.0f MB, in %.1f ms (%u instances, %u reserved)\n", double(tlasFarScratch_->getSize()) / 1048576.0,
                    std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - ta).count(), cnt, farReserve_);
    }
    if (farAsyncCap_ == 0 && (!tlasFarBuffer_ || tlasFarBuffer_->getSize() < pre.resultDataMaxSize)) {   // (one structure, as before)
        const auto ta = std::chrono::steady_clock::now();
        tlasFarBuffer_ = device_->createBuffer(pre.resultDataMaxSize + (farReserve_ >= inputs.descCount ? 0 : pre.resultDataMaxSize / 4),
                                               ResourceBindFlags::AccelerationStructure, Falcor::MemoryType::DeviceLocal);
        tlasFarBuffer_->setName("v2::tlasFar");
        farBufFor_ = sized.descCount;   // (what it holds -- the cap above)
        tlasFar_ = nullptr;
        std::printf("far tlas: new result buffer, %.0f MB, in %.1f ms (%u instances, %u reserved)\n", double(tlasFarBuffer_->getSize()) / 1048576.0,
                    std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - ta).count(), cnt, farReserve_);
    }
    // -- THE FAR BUILD IN THE BACKGROUND (farAsync_): asked for here, sent to the compute queue at the next frame's top ----
    // (this frame's far descs went up before this -- the build's input; the bound structure goes on being traced)
    if (!farNow_ && farAsyncCan(inputs.descCount)) {
        farTarget_ = 1 - farCur_;
        farFlightCnt_ = inputs.descCount;
        farFlightDesc_ = farDescBuf_, farFlightScratch_ = tlasFarScratch_;
        farFlightFrame_ = frameNo_;
        // (the slots marked as changed since the bound one's build: taken again against this one at the swap)
        farReqMarked_.clear();
        {
            const size_t lo = size_t(std::max(farLo_, 0)), hi = std::min(size_t(std::max(farHi_, 0)), farStaleMark_.size());
            const uint8_t *m = farStaleMark_.data();
            size_t s = lo;
            for (; s < hi && (s & 7u); ++s)
                if (m[s]) farReqMarked_.push_back(uint32_t(s));
            for (; s + 8 <= hi; s += 8) {
                uint64_t w;
                std::memcpy(&w, m + s, 8);
                if (!w) continue;
                for (size_t k = 0; k < 8; ++k)
                    if (m[s + k]) farReqMarked_.push_back(uint32_t(s + k));
            }
            for (; s < hi; ++s)
                if (m[s]) farReqMarked_.push_back(uint32_t(s));
        }
        if (farTouched_.size() < treeDescs_.size()) farTouched_.resize(treeDescs_.size(), 0u);
        farInFlight_ = true, farKickPending_ = true;
        farNow_ = false, farSoft_ = false, farLazy_ = false, farGhostNow_ = false;
        farFramesSince_ = 0;
        farWaitN_ = 0;
        farRefillN_ = uint32_t(farGhosts_.size());   // (the ghosts left: still drawn)
        std::fill(farRefill_.begin(), farRefill_.end(), uint8_t(0));
        if (!farGhosts_.empty()) farSoft_ = true;   // (ghosts made since this build's frame began: the next one)
        ++farAsyncBuilds_;
        return;
    }
    // (built here, in the frame after all: ghosts' infos held for a background build go up with this one)
    if (!farHeldInfo_.empty()) {
        std::vector<uint32_t> up;
        up.reserve(farHeldInfo_.size());
        for (const auto &h : farHeldInfo_) treeInfos_[h.first] = h.second, up.push_back(h.first);
        farHeldInfo_.clear();
        uploadInfoSlots(up);
    }
    if (farAsyncOn()) ++farAsyncSync_;
    if (!tlasFar_) {
        RtAccelerationStructure::Desc d;
        d.setKind(RtAccelerationStructureKind::TopLevel);
        d.setBuffer(tlasFarBuffer_, 0, tlasFarBuffer_->getSize());
        tlasFar_ = RtAccelerationStructure::create(device_, d);
    } else {
        ctx_->uavBarrier(tlasFarBuffer_.get());
        ctx_->uavBarrier(tlasFarScratch_.get());
    }
    RtAccelerationStructure::BuildDesc bd = {};
    bd.inputs = inputs;
    bd.source = nullptr;
    bd.dest = tlasFar_.get();
    bd.scratchData = tlasFarScratch_->getGpuAddress();
    v2::gpuMark(ctx_, L"v2 build: far trees TLAS (buildFarTlas)");
    // (NOT given a GPU scope of its own: the profiler reads its times frames late and lists only the last frame's events,
    //  so a build every ~40 frames never shows -- measured 11-23 by difference instead: a far build's frame's "tlas" less
    //  its uploads (tlasup) and the near build = ~33 ms of GPU for 2.6 M instances on the 4070)
    ctx_->buildAccelerationStructure(bd, 0, nullptr);
    ctx_->uavBarrier(tlasFarBuffer_.get());
    farNow_ = false, farSoft_ = false, farLazy_ = false, farGhostNow_ = false;
    forcedN_ = 0;
    staleN_ = 0;
    {   // EVERY SLOT IS AS BUILT AGAIN: the old instances' marks off their infos, the copies that stood for a changed tree
        // let go (the next near-structure build drops them -- asked for here)
        std::lock_guard<std::mutex> lk(farStaleMx_);
        // ONE COPY A RUN OF SLOTS, NOT ONE A SLOT (user 2026-11-13: "also the game crashed" -- DEVICE REMOVED, HUNG, on the
        // frame of a re-base in a fast flight, and the 08:16 crash before it): a re-base moves every tree, kStaleNow
        // (65,536) of them are marked before the build is called for, and each mark came off here with its own
        // updateBuffer -- 67,649 copies in one command list, the GPU 2,060 into them when Windows gave up on it (V2_DRED=1:
        // "FAULTED ON CopyBufferRegion"; a 1,500 m/s flight over dia50 died at a re-base every time, frame generation on or
        // off). Now the marked slots are sorted and sent as runs -- gaps up to 4,096 slots are sent with them when there
        // are many (the mirror is what the buffer should hold anyway): a re-base is a handful of copies
        std::vector<uint32_t> marked;
        marked.reserve(farStale_.size());
        for (const auto &kv : farStale_) {
            const size_t s = kv.first;
            if (s >= treeInfos_.size()) continue;
            treeInfos_[s].treeFlags &= ~kTreeFarStale;
            marked.push_back(uint32_t(s));
        }
        // (as runs, the gap they are joined over the smallest that keeps it to ~2048 copies -- uploadInfoSlots; a fixed 4096
        //  over 200 thousand strewn marks sent most of the layer, ~370 MB -- the 11-23 hitch push)
        if (treeBase_ >= 0 && instanceInfo_ && !marked.empty()) uploadInfoSlots(marked);
        farStale_.clear();
        std::fill(farStaleMark_.begin(), farStaleMark_.end(), uint8_t(0));
        const float rN = kNearR + kNearPad;
        bool dropped = false;
        for (uint32_t p = 0; p < nearHigh_ && p < nearSlotAt_.size(); ++p) {
            const uint32_t s = nearSlotAt_[p];
            if (s >= nearMask_.size() || nearMask_[s] == 0 || s >= treeSlots_.size()) continue;
            const float ex = treeSlots_[s].x - anchorX_, ez = treeSlots_[s].z - anchorZ_;
            if (!(ex * ex + ez * ez < rN * rN)) {
                nearMask_[s] = 0, dropped = true;
                if (!nearIn_[s]) nearIn_[s] = 1, nearList_.push_back(s);
            }
        }
        if (dropped) rebuildTlas("the far trees built");
    }
    farFramesSince_ = 0;
    farBuiltN_ = cnt;
    ++farBuildCount_;
    farWaitN_ = 0;
    farRefillN_ = uint32_t(farGhosts_.size());   // (the ghosts left: still drawn)
    std::fill(farRefill_.begin(), farRefill_.end(), uint8_t(0));
    if (!farGhosts_.empty()) farSoft_ = true;   // (ghosts made since this build's frame began: the next one)
    ++prof_.tlasFarBuilds;
    prof_.tlasFarInstances = cnt;
    prof_.tlasFarHeld = uint32_t(nearUsed_);
}

// ===========================================================================================================================
// THE FAR BUILD IN THE BACKGROUND (user 2026-11-23: the hitch push -> "yes"; see farAsync_ in world.h)
// ===========================================================================================================================
// The compute queue, its one list and allocator (one build in flight at a time), its fence. World's graphics queue and
// fence are Falcor's -- borrowed, not released. Destroyed FIRST of the far structures' members (declared after them): a
// build still in flight is waited for before its buffers go.
struct World::FarAsync {
    ID3D12Device5 *dev = nullptr;
    ID3D12CommandQueue *gfxQ = nullptr;   // (Falcor's)
    ID3D12Fence *gfxFence = nullptr;      // (World's fence_, Falcor's)
    ID3D12CommandQueue *q = nullptr;
    ID3D12CommandAllocator *alloc = nullptr;
    ID3D12GraphicsCommandList4 *list = nullptr;
    ID3D12Fence *fence = nullptr;
    HANDLE ev = nullptr;
    uint64_t signaled = 0;
    void waitFor(uint64_t v, DWORD ms) const {
        if (!fence || fence->GetCompletedValue() >= v) return;
        if (SUCCEEDED(fence->SetEventOnCompletion(v, ev))) WaitForSingleObject(ev, ms);
    }
    ~FarAsync() {
        waitFor(signaled, 10000);
        if (list) list->Release();
        if (alloc) alloc->Release();
        if (fence) fence->Release();
        if (q) q->Release();
        if (dev) dev->Release();
        if (ev) CloseHandle(ev);
    }
};

bool World::farAsyncOn() const { return farAsync_ != nullptr; }

void World::farAsyncInit() {
    farAsyncTried_ = true;
    // ...OFF BY DEFAULT NOW (user 2026-11-24: "theres patches of trees unloading and loading again" from the jet; with
    // V2_FAR_ASYNC=0 in earth.bat, the same flight: "ITS looking better"): the background build's hand-over leaves a
    // refilled region's far trees out for a while -- a gap still to find. The far build is in the frame again, one
    // structure (its hitches back), until it is. V2_FAR_ASYNC=1: in the background
    if (!(std::getenv("V2_FAR_ASYNC") && std::atoi(std::getenv("V2_FAR_ASYNC")) == 1)) return;
    if (!device_ || !ctx_ || !fence_ || device_->getType() != Falcor::Device::Type::D3D12) return;
    auto fa = std::make_shared<FarAsync>();
    ID3D12Device *d = device_->getNativeHandle().as<ID3D12Device *>();
    if (!d || FAILED(d->QueryInterface(IID_PPV_ARGS(&fa->dev)))) return;
    fa->gfxQ = ctx_->getLowLevelData()->getCommandQueueNativeHandle().as<ID3D12CommandQueue *>();
    fa->gfxFence = fence_->getNativeHandle().as<ID3D12Fence *>();
    if (!fa->gfxQ || !fa->gfxFence) return;
    D3D12_COMMAND_QUEUE_DESC qd = {};
    qd.Type = D3D12_COMMAND_LIST_TYPE_COMPUTE;
    qd.Priority = D3D12_COMMAND_QUEUE_PRIORITY_NORMAL;
    if (FAILED(fa->dev->CreateCommandQueue(&qd, IID_PPV_ARGS(&fa->q)))) return;
    fa->q->SetName(L"v2 far trees' background build");
    if (FAILED(fa->dev->CreateCommandAllocator(D3D12_COMMAND_LIST_TYPE_COMPUTE, IID_PPV_ARGS(&fa->alloc)))) return;
    if (FAILED(fa->dev->CreateCommandList(0, D3D12_COMMAND_LIST_TYPE_COMPUTE, fa->alloc, nullptr, IID_PPV_ARGS(&fa->list)))) return;
    fa->list->Close();
    if (FAILED(fa->dev->CreateFence(0, D3D12_FENCE_FLAG_NONE, IID_PPV_ARGS(&fa->fence)))) return;
    fa->ev = CreateEventW(nullptr, FALSE, FALSE, nullptr);
    if (!fa->ev) return;
    farAsync_ = std::move(fa);
    std::printf("far tlas: built in the background on a compute queue (V2_FAR_ASYNC=0: in the frame, as before)\n");
    std::fflush(stdout);
}

// may this build go to the background: the queue there, the first build done (in the frame), none in flight, the other
// structure no longer read by a frame on the GPU, and it fits
bool World::farAsyncCan(uint32_t cnt) const {
    return farAsync_ && tlasFarBufs_[1] && farBuildCount_ > 0 && !farInFlight_ && cnt > 0 && cnt <= farAsyncCap_ &&
           !level_ && !stage_ && deviceDone_ >= farFreeAt_[1 - farCur_];
}

// THE FRAME'S TOP (World::frameMark): the last frame's work -- the request's far descs went up in it -- is all submitted;
// the fence is told, the compute queue waits on it, builds into the other structure, signals its own fence
void World::farAsyncKick() {
    if (!farAsync_ || !ctx_ || !fence_) { farKickPending_ = farNeedSignal_ = false; return; }
    const uint64_t v = epoch_;
    ctx_->signal(fence_.get(), epoch_);
    ++epoch_;
    farNeedSignal_ = false;
    if (!farKickPending_) return;
    farKickPending_ = false;
    FarAsync &fa = *farAsync_;
    if (FAILED(fa.alloc->Reset()) || FAILED(fa.list->Reset(fa.alloc, nullptr))) {   // (cannot: built in the frame instead)
        farAsyncCancel();
        return;
    }
    D3D12_BUILD_RAYTRACING_ACCELERATION_STRUCTURE_DESC b = {};
    b.Inputs.Type = D3D12_RAYTRACING_ACCELERATION_STRUCTURE_TYPE_TOP_LEVEL;
    b.Inputs.Flags = D3D12_RAYTRACING_ACCELERATION_STRUCTURE_BUILD_FLAG_PREFER_FAST_TRACE;   // (as the frame's own build)
    b.Inputs.NumDescs = farFlightCnt_;
    b.Inputs.DescsLayout = D3D12_ELEMENTS_LAYOUT_ARRAY;
    b.Inputs.InstanceDescs = farFlightDesc_->getGpuAddress();
    b.DestAccelerationStructureData = tlasFarAs_[farTarget_]->getGpuAddress();
    b.ScratchAccelerationStructureData = farFlightScratch_->getGpuAddress();
    fa.list->BuildRaytracingAccelerationStructure(&b, 0, nullptr);
    D3D12_RESOURCE_BARRIER uav = {};
    uav.Type = D3D12_RESOURCE_BARRIER_TYPE_UAV;
    fa.list->ResourceBarrier(1, &uav);
    fa.list->Close();
    fa.q->Wait(fa.gfxFence, v);
    ID3D12CommandList *ls[] = {fa.list};
    fa.q->ExecuteCommandLists(1, ls);
    fa.q->Signal(fa.fence, ++fa.signaled);
    farFlightIdx_ = fa.signaled;
}

// done? swapped in -- or, wait: finished (or, never sent, dropped) before a forced build. true when none is in flight after
bool World::farAsyncPoll(bool wait) {
    if (!farInFlight_) return true;
    if (farKickPending_) {   // (asked for this frame, not sent yet)
        if (!wait) return false;
        farAsyncCancel();
        return true;
    }
    FarAsync &fa = *farAsync_;
    if (fa.fence->GetCompletedValue() < farFlightIdx_) {
        if (!wait) return false;
        const auto t0 = std::chrono::steady_clock::now();
        fa.waitFor(farFlightIdx_, 10000);
        farAsyncWaitMs_ += std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count();
        if (fa.fence->GetCompletedValue() < farFlightIdx_) {   // (10 s and not done: the GPU is gone -- say so, swap nothing)
            std::printf("far tlas: the background build did not finish in 10 s\n");
            std::fflush(stdout);
            return false;
        }
    }
    farAsyncSwap();
    return true;
}

// THE SWAP: the new structure bound from this frame on; what was held for it now, against it
void World::farAsyncSwap() {
    const auto tSwap0 = std::chrono::steady_clock::now();
    struct SwapTime {   // (V2_TLAS_PROF: a swap over 3 ms, said -- the 11-23 hitch push)
        std::chrono::steady_clock::time_point t0;
        size_t marked, held, pending;
        ~SwapTime() {
            static const bool tp = std::getenv("V2_TLAS_PROF") != nullptr;
            const double ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count();
            if (tp && ms > 3.0)
                std::printf("  farswap %.1f ms -- %zu marked, %zu ghosts held, %zu desc runs waited\n", ms, marked, held, pending);
        }
    } swapTime{tSwap0, farReqMarked_.size(), farHeldInfo_.size(), farDescPending_.size()};
    FarAsync &fa = *farAsync_;
    fa.gfxQ->Wait(fa.fence, farFlightIdx_);   // (done already -- the queue told as well, before this frame's work)
    const int old = farCur_;
    farCur_ = farTarget_;
    farTarget_ = -1;
    tlasFar_ = tlasFarAs_[farCur_];
    tlasFarBuffer_ = tlasFarBufs_[farCur_];
    // (the old one was traced up to the frames before this one: free once the fence passes the epoch told at the next
    //  frame's top -- farAsyncKick)
    farFreeAt_[old] = epoch_;
    farNeedSignal_ = true;
    std::vector<uint32_t> up;
    // the ghosts written at the request: their new infos (a slot written again since keeps what that wrote)
    for (const auto &h : farHeldInfo_) {
        if (!(h.first < farTouched_.size() && farTouched_[h.first])) treeInfos_[h.first] = h.second;
        up.push_back(h.first);
    }
    farHeldInfo_.clear();
    {   // the slots marked at the request, taken again against THIS build (what it was given: the desc then)
        std::lock_guard<std::mutex> lk(farStaleMx_);
        // (farStale_ made again, not erased from a slot at a time -- 140-220 thousand marked a build in a flight: its
        //  entries for the request's slots go, those made in flight -- against this build already -- stay; bit 2 of
        //  farTouched_ says "marked at the request" meanwhile)
        for (uint32_t s : farReqMarked_)
            if (s < farTouched_.size()) farTouched_[s] |= 2u;
        std::unordered_map<uint32_t, RtInstanceDesc> keep;
        keep.reserve(farStale_.size() / 4 + 16);
        for (const auto &kv : farStale_)
            if (!(kv.first < farTouched_.size() && (farTouched_[kv.first] & 2u))) keep.emplace(kv.first, kv.second);
        for (uint32_t s : farReqMarked_) {
            if (s >= treeDescs_.size() || s >= farStaleMark_.size()) continue;
            const bool touched = s < farTouched_.size() && (farTouched_[s] & 1u);
            const auto rd = touched ? farReqDesc_.find(s) : farReqDesc_.end();
            const RtInstanceDesc &now = treeDescs_[s];
            uint8_t mk = 0;
            if (touched && rd != farReqDesc_.end() && !sameFarDesc(rd->second, now)) mk = rd->second.instanceMask != 0 ? 2 : 1;
            farStaleMark_[s] = mk;
            if (mk == 2) {
                keep[s] = rd->second;
                treeInfos_[s].treeFlags |= kTreeFarStale;
            } else {
                treeInfos_[s].treeFlags &= ~kTreeFarStale;
            }
            up.push_back(s);
            if (s < farTouched_.size()) farTouched_[s] = 0;
        }
        farStale_.swap(keep);
        for (uint32_t s : farTouchedList_)
            if (s < farTouched_.size()) farTouched_[s] = 0;
        farTouchedList_.clear();
        farReqDesc_.clear();
        farReqMarked_.clear();
    }
    uploadInfoSlots(up);
    // the copies that stood for trees this build holds, let go outside the hole (as a build in the frame does -- not one
    // still marked: it changed again since the request)
    const float rN = kNearR + kNearPad;
    bool dropped = false;
    for (uint32_t p = 0; p < nearHigh_ && p < nearSlotAt_.size(); ++p) {
        const uint32_t s = nearSlotAt_[p];
        if (s >= nearMask_.size() || nearMask_[s] == 0 || s >= treeSlots_.size()) continue;
        if (s < farStaleMark_.size() && farStaleMark_[s] != 0) continue;
        const float ex = treeSlots_[s].x - anchorX_, ez = treeSlots_[s].z - anchorZ_;
        if (!(ex * ex + ez * ez < rN * rN)) {
            nearMask_[s] = 0, dropped = true;
            if (!nearIn_[s]) nearIn_[s] = 1, nearList_.push_back(s);
        }
    }
    // the far descs that waited: up with the next rebuild (as changed runs)
    for (const auto &r : farDescPending_) treeDirty_.push_back({int(r.first), int(r.second)});
    const bool descsWaited = !farDescPending_.empty();
    farDescPending_.clear();
    if (dropped || descsWaited) rebuildTlas(dropped ? "the far trees built (background)" : "the far descs that waited");
    farFlightDesc_ = nullptr, farFlightScratch_ = nullptr;
    farInFlight_ = false;
    forcedN_ = 0;
    staleN_ = int(farStale_.size());
    farBuiltN_ = farFlightCnt_;
    ++farBuildCount_;   // (TreeStream's ghost blocks free now -- farBuilds)
    ++prof_.tlasFarBuilds;
    prof_.tlasFarInstances = farFlightCnt_;
    prof_.tlasFarHeld = uint32_t(nearUsed_);
    if (farAsyncBuilds_ <= 3 || farAsyncBuilds_ % 50 == 0) {
        std::printf("far tlas: background build %llu -- %u instances, swapped in %llu frames after it was asked for (%llu built in the frame)\n",
                    (unsigned long long)farAsyncBuilds_, farFlightCnt_, (unsigned long long)(frameNo_ - farFlightFrame_),
                    (unsigned long long)farAsyncSync_);
        std::fflush(stdout);
    }
}

// a request never sent (a forced build in its own frame): as if not asked -- what was held goes up now; the marks were
// never touched; the far descs that waited go up now (the build in the frame reads them)
void World::farAsyncCancel() {
    farInFlight_ = false, farKickPending_ = false;
    std::vector<uint32_t> up;
    for (const auto &h : farHeldInfo_) {
        if (!(h.first < farTouched_.size() && farTouched_[h.first])) treeInfos_[h.first] = h.second;
        up.push_back(h.first);
    }
    farHeldInfo_.clear();
    uploadInfoSlots(up);
    for (uint32_t s : farTouchedList_)
        if (s < farTouched_.size()) farTouched_[s] = 0;
    farTouchedList_.clear();
    farReqDesc_.clear();
    farReqMarked_.clear();
    if (!farDescPending_.empty()) {
        uploadFarDescRuns(farDescPending_);
        farDescPending_.clear();
    }
    farFlightDesc_ = nullptr, farFlightScratch_ = nullptr;
    if (farAsyncBuilds_ > 0) --farAsyncBuilds_;
    farNow_ = true;   // (the build it stood for is still owed: in the frame)
}

// treeInfos_ of these slots up (sorted, joined as runs)
void World::uploadInfoSlots(std::vector<uint32_t> &slots) {
    if (slots.empty() || !instanceInfo_ || !ctx_ || treeBase_ < 0) return;
    if (!std::is_sorted(slots.begin(), slots.end())) std::sort(slots.begin(), slots.end());   // (the marks come sorted)
    const uint64_t cap = instanceInfo_->getElementCount();
    auto put = [&](uint32_t r0, uint32_t r1) {
        if (r1 > treeInfos_.size()) r1 = uint32_t(treeInfos_.size());
        const uint64_t e0 = uint64_t(treeBase_) + r0, e1 = std::min<uint64_t>(uint64_t(treeBase_) + r1, cap);
        if (e1 <= e0) return;
        const uint64_t bytes = (e1 - e0) * sizeof(V6Instance);
        uint64_t off = 0;
        if (upRing_.buf && upRing_.alloc(bytes, epoch_, &off)) {
            copyWide(upRing_.ptr + off, &treeInfos_[r0], size_t(bytes));
            ctx_->copyBufferRegion(instanceInfo_.get(), e0 * sizeof(V6Instance), upRing_.buf.get(), off, bytes);
        } else {
            ctx_->updateBuffer(instanceInfo_.get(), &treeInfos_[r0], e0 * sizeof(V6Instance), bytes);
        }
    };
    // (THE GAP JOINED OVER: the smallest that keeps it to ~2048 copies -- one copy a slot was the 11-13 crash, and a fixed
    //  4096 over 200 thousand slots strewn through the 5.8 M of the layer sent most of it, ~370 MB)
    const auto runsAt = [&](uint32_t gap) {
        size_t n = 1;
        uint32_t r1 = slots[0] + 1;
        for (size_t i = 1; i < slots.size(); ++i) {
            const uint32_t q = slots[i];
            if (q < r1) continue;
            if (q > r1 + gap) ++n;
            r1 = q + 1;
        }
        return n;
    };
    uint32_t gap = 64;
    while (gap < (1u << 20) && runsAt(gap) > 2048) gap *= 2;
    uint32_t r0 = slots[0], r1 = r0 + 1;
    for (size_t i = 1; i < slots.size(); ++i) {
        const uint32_t q = slots[i];
        if (q < r1) continue;
        if (q <= r1 + gap) { r1 = q + 1; continue; }
        put(r0, r1);
        r0 = q, r1 = q + 1;
    }
    put(r0, r1);
}

// far slot runs' descs up to farDescBuf_ now (a cancelled request's: the build in the frame reads them)
void World::uploadFarDescRuns(const std::vector<std::pair<uint32_t, uint32_t>> &runs) {
    if (!farDescBuf_ || !ctx_) return;
    for (const auto &r : runs)
        uploadTreeDescs(r.first, r.second, [&](bool inFar, uint64_t at, const void *src, uint64_t bytes) {
            if (!inFar) return;
            if (at + bytes > farDescBuf_->getSize()) return;
            ctx_->updateBuffer(farDescBuf_.get(), src, at, bytes);
        });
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
    uploadTreeDescs(a, b, [&](bool inFar, uint64_t at, const void *src, uint64_t bytes) {
        if (inFar && !farDescBuf_) return;
        if (inFar && farInFlight_) {   // (the background far build reads them -- see rebuildTlasNow's putDesc)
            const size_t s0 = size_t(static_cast<const RtInstanceDesc *>(src) - treeDescs_.data());
            farDescPending_.push_back({uint32_t(s0), uint32_t(s0 + size_t(bytes / sizeof(RtInstanceDesc)))});
            return;
        }
        up(inFar ? farDescBuf_.get() : instanceDescBuf_.get(), src, bytes, at);
    });
    up(instanceInfo_.get(), &treeInfos_[a], uint64_t(b - a) * sizeof(V6Instance),
       uint64_t(size_t(treeBase_) + a) * sizeof(V6Instance));
    return true;
}

void World::setTreeMotion(const std::vector<std::pair<int, float3>> &moves, const std::vector<int> &stop) {
    const size_t n = treeInfos_.size();
    std::vector<int> touched;
    touched.reserve(moves.size() + stop.size());
    for (int s : stop)
        if (s >= 0 && size_t(s) < n) treeInfos_[size_t(s)].prevOffset = float3(0.0f, 0.0f, 0.0f), touched.push_back(s);
    for (const auto &m : moves)
        if (m.first >= 0 && size_t(m.first) < n) treeInfos_[size_t(m.first)].prevOffset = m.second, touched.push_back(m.first);
    if (touched.empty()) return;
    std::sort(touched.begin(), touched.end());
    size_t a = size_t(touched[0]), b = a + 1;
    for (size_t k = 1; k <= touched.size(); ++k) {
        if (k < touched.size() && size_t(touched[k]) <= b) {
            b = std::max(b, size_t(touched[k]) + 1);
            continue;
        }
        if (!putTreeRangeLive(a, b)) return;   // (no live band: the next whole write carries them -- standing still)
        if (k < touched.size()) a = size_t(touched[k]), b = a + 1;
    }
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
        // A RE-BASE (`all`: every tree moved in local metres) IS A CLEAN BUILD OF THE FAR STRUCTURE, ASKED FOR BEFORE THE
        // SLOTS ARE WRITTEN (user 2026-11-13: "also the game crashed" -- DEVICE REMOVED, HUNG; a 1,500 m/s flight over
        // dia50 died at a re-base every run, and never with V2_TLAS_SPLIT=0): written first, the slots met farNow_ still
        // off, so the first kStaleNow (65,536) trees were marked as changed -- each a tree the far rays hop past -- and
        // given a copy in the near structure, 65-78 thousand copies from all over the map into one frame, and only THEN
        // was the build called for. Now it is called for first: nothing is marked, no copy is made, the ghosts and the
        // marks there were are dropped (every slot they stood for is written again below), and the build takes the
        // slots as they are
        if (all && farLo_ < farHi_ && treeBase_ >= 0) {
            farNow_ = true;
            std::lock_guard<std::mutex> lk(farStaleMx_);
            std::fill(farStaleMark_.begin(), farStaleMark_.end(), uint8_t(0));
            farStale_.clear();
            std::fill(farGhost_.begin(), farGhost_.end(), uint8_t(0));
            farGhosts_.clear();
            staleN_ = 0;
        }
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
        // ...ON EVERY CORE WHEN IT IS MANY (hitch watch 2026-12-01, flying at 40-400 m/s: "band: 31-55 ms -- 30-37 k dirty"
        // -- each slot written one by one on the frame's thread, ~1 us apiece, the biggest part of the flight's 85-110 ms
        // frames). 4096+ dirty slots go through writeTreeSlots (its threads; keepPlace is only ever set by the soft refit,
        // off by default -- kept on the old one-by-one path). V2_BAND_WRITE_OLD=1 = the old way
        static const bool kWriteOld = std::getenv("V2_BAND_WRITE_OLD") != nullptr;
        size_t nDirty = 0;
        for (const auto &r : dirty) nDirty += size_t(std::max(0, std::min(r.second, int(high)) - std::max(r.first, 0)));
        // (MEASURED WORSE LIVE 2026-12-01 19:00: ~8 k dirty took 31-36 ms threaded against ~15 ms one by one -- the threads
        //  contend inside writeTreeSlotOn. OFF until that is found: V2_BAND_WRITE_MT=1 tries it)
        // (2026-12-02, the lossless pass: each thread's far bookkeeping now in its own journal, applied at the join in slot order
        //  (World::SlotJournal) -- /bandbench: the result IDENTICAL to one thread, but a slot's write is only ~0.07 us, so the 16
        //  threads' start costs more than they save (15 k slots 2.6 vs 1.0 ms, 40 k 3.7 vs 2.9). Still OFF; V2_BAND_WRITE_MT=1 tries it)
        static const bool kWriteMt = std::getenv("V2_BAND_WRITE_MT") && std::atoi(std::getenv("V2_BAND_WRITE_MT")) == 1;
        if (kWriteMt && !kWriteOld && !softOk && nDirty >= 4096) {
            std::vector<uint32_t> which;
            which.reserve(nDirty);
            for (const auto &r : dirty) {
                const size_t a = std::min(size_t(std::max(r.first, 0)), high), b = std::min(size_t(std::max(r.second, 0)), high);
                for (size_t s = a; s < b; ++s) which.push_back(uint32_t(s));
                if (b > a) treeDirty_.push_back({int(a), int(b)});
            }
            std::sort(which.begin(), which.end());
            which.erase(std::unique(which.begin(), which.end()), which.end());   // (ranges may overlap: one writer a slot)
            writeTreeSlots(which);
        } else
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
