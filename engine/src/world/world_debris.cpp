// ---------------------------------------------------------------------------
// world_debris.cpp -- World's every loose piece once a frame (the read-back), the axe, a placement coming away.
//
// The BODIES only. World is declared in world/world.h, which keeps every
// member, every comment and every default argument -- read that first.
// tools/outline.py moved the long bodies here on 2026-10-04, so an edit to one
// of them recompiles this file instead of the whole engine.
// ---------------------------------------------------------------------------
#include "world/world.h"
#include "player/hingestress.h"
#include "world/pinegen.h"   // (each species' green wood -- pgGreenDensity, physics.bat)   // (Blast's stress solver on the hinge -- V2_RAW_PHYSICS)
#include "world/world_wind.h"   // (the fresh Jolt trees' wind on the crown -- see joltTreesOld)

namespace v2 {

// THE VOXEL MEMORY TAKES A PIECE (user 2026-10-12: "keep track of exactly how many voxels were absorbed by the
// player ... keep this voxel memory for any voxel absorbed"): every solid voxel of it, by what the piece is made
// of -- a tree's wood and its leaves told apart by the palette, the soil's sand and snow by their materials. A
// piece with no voxels kept counts its voxel total as its kind.
// CHUNKS THE PLAYER HAS TAKEN since the frame last asked (ForestApp's bubble -- user 2026-12-07); not the bot's
int gChunksTaken = 0;

void World::creditAbsorbed(int slot) {
    if (slot < 0 || slot >= kDebrisInstances) return;
    const Debris &d = debris_[slot];
    if (!d.toBot) ++gChunksTaken;
    const int kind = d.asString ? kVkString : d.wheat ? kVkWheat : d.asFoliage ? kVkLeaves : d.meat ? kVkMeat : d.takesAs == kDebrisWood ? kVkWood : d.takesAs == kDebrisStone ? kVkStone
                   : d.takesAs == kDebrisSoil ? kVkDirt : d.takesAs == kDebrisSoft ? kVkPlant : -1;
    if (kind < 0) return;
    uint64_t n[kVoxKinds] = {};
    // A SPIDER WEB'S SILK IS STRING (user 2026-10-13: "when collected should count towards the string voxels to craft a
    // bow"), whatever the piece was taken as -- a broken web's pieces are a felled tree's (World::shatterWeb): its id,
    // on the web's own table (setWebSilkModel)
    int silkId = -1;
    if (webSilkModel_ >= 0 && webSilkModel_ < int(flyers_.size())) {
        const HeldModel &wm = flyers_[size_t(webSilkModel_)];
        if (wm.ids.size() > 1 && wm.matBase == d.matBase && wm.ids[1] != mat::AIR) silkId = wm.ids[1];
    }
    // A TREE'S FOLIAGE BY ITS COLOUR (user 2026-10-14: "the foilage voxels on trees should count towards the foilage voxel
    // count in the e menu"): the streamed trees are flyer models, minted NOT as conifers (addFlyerModel -- an animal's
    // green is no leaf), so palette.isFoliage is false on every crown and every leaf went to the wood (a save read wood
    // 187525, leaves 0). The flag stays as it is -- the felling reads it (the collider, the sever, the shatter's seeds);
    // only the memory asks the colour, by forModelColor's own rule: green-dominant, or a petal. A private entry (the
    // piece's table, d.matBase) is read off the model that owns that table.
    uint8_t leafId[256] = {};
    if (kind == kVkWood && !d.vox.empty()) {
        const HeldModel *own = nullptr;
        if (d.matBase != 0u)
            for (const HeldModel &fm : flyers_)
                if (fm.matBase == d.matBase) { own = &fm; break; }
        for (int id = 1; id < 256; ++id) {
            bool leaf = palette.isFoliage(uint8_t(id)) || palette.isBlossom(uint8_t(id));
            bool priv = false;
            if (own)
                for (const auto &pe : own->priv)
                    if (pe.first == uint8_t(id)) {
                        const Vec3 &a = pe.second.albedo;   // (linear: the channels keep their order)
                        leaf = a.y > a.x && a.y > a.z;
                        priv = true;
                        break;
                    }
            std::array<uint8_t, 3> c{};
            if (!priv && !leaf && palette.authoredColor(uint8_t(id), &c)) leaf = c[1] > c[0] && c[1] > c[2];
            leafId[id] = leaf ? 1u : 0u;
        }
    }
    if (!d.vox.empty()) {
        for (const uint8_t m : d.vox) {
            if (m == mat::AIR) continue;
            if (int(m) == silkId) {
                ++n[kVkString];
                continue;
            }
            int k = kind;
            if (kind == kVkWood && leafId[m]) k = kVkLeaves;
            // (the caves' COAL, taken with the rock round it: its ids on that tile's table -- World::noteCoalId)
            else if (kind == kVkStone && !coalIds_.empty() && coalIds_.count(uint64_t(d.matBase) << 8 | m)) k = kVkCoal;
            // (a piece on the earth swatch's table is dirt: its ids are that table's, not the wood's sand or snow)
            else if (kind == kVkDirt)
                k = (earthMatBase != 0u && d.matBase == earthMatBase) ? kVkDirt : isSand(m) ? kVkSand : isSnow(m) ? kVkSnow : kVkDirt;
            ++n[k];
        }
    } else {
        n[kind] = uint64_t(maxi(d.voxels, 0));
    }
    uint64_t *mem = d.toBot ? botMem_ : voxMem_;   // (the bot's own pocket, for what flew to him -- see botCollect)
    for (int k = 0; k < kVoxKinds; ++k) mem[k] += n[k];
    static const bool kLog = std::getenv("V2_VOXMEM_LOG") != nullptr;   // a TEST knob: each piece the memory takes
    if (kLog)
        std::printf("[voxmem] slot %d takes %d%s: %llu voxels as %s, %llu string (%d kept, %d counted)\n", slot, int(d.takesAs),
                    d.meat ? " meat" : "", static_cast<unsigned long long>(n[kind] + (kind == kVkWood ? n[kVkLeaves] : 0)),
                    voxKindName(kind), static_cast<unsigned long long>(n[kVkString]), int(d.vox.size()), d.voxels),
            std::fflush(stdout);
}

bool World::botPieceNear(const Vec3 &at, float r, uint8_t takes, Vec3 *out, bool *whole) const {
    float bd = r * r;
    bool found = false;
    *whole = false;
    for (int i = 0; i < kDebrisInstances; ++i) {
        const Debris &d = debris_[i];
        if (!d.live || d.absorbing || d.takesAs != takes || d.meat || d.scenery) continue;
        const float dx = d.pos.x - at.x, dz = d.pos.z - at.z, d2 = dx * dx + dz * dz;
        if (d2 > r * r) continue;
        if (d.felled || d.unseen) {   // (lying whole, or its pieces not shown yet: it is coming)
            *whole = true;
            continue;
        }
        if (d.voxels > kAbsorbSize && !d.loot) continue;   // (too big to take -- updateDebris' own carryable)
        if (d2 < bd) bd = d2, *out = d.pos, found = true;
    }
    return found;
}

// THE MEAT VOXEL'S MATERIAL: what the voxel memory's own meat voxel resolved to. Its kept `vol` holds the model's
// PALETTE ENTRIES, not materials -- `ids` maps them (read as a material, entry 1 was rock: the "white voxels")
bool World::voxKindMaterial(int kind, uint8_t *id, uint32_t *matBase) const {
    if (kind < 0 || kind >= kVoxKinds) return false;
    const int m = voxKindModel_[kind];
    if (m < 0 || m >= int(flyers_.size())) return false;
    const HeldModel &fm = flyers_[size_t(m)];
    for (uint8_t e : fm.vol)
        if (e != 0 && e < fm.ids.size() && fm.ids[e] != mat::AIR) {
            *id = fm.ids[e];
            *matBase = fm.matBase;
            return true;
        }
    return false;
}

bool World::modelVoxelIds(int model, std::vector<uint8_t> *ids, uint32_t *matBase) const {
    if (model < 0 || model >= int(flyers_.size())) return false;
    const HeldModel &fm = flyers_[size_t(model)];
    if (fm.vol.empty()) return false;
    ids->assign(fm.vol.size(), mat::AIR);
    for (size_t i = 0; i < fm.vol.size(); ++i) {
        const uint8_t e = fm.vol[i];   // the voxel's palette ENTRY (see meatMaterial)
        if (e == 0 || e >= fm.ids.size()) return false;
        (*ids)[i] = fm.ids[e];
    }
    *matBase = fm.matBase;
    return true;
}

bool World::meatShades(uint8_t *ids, uint32_t *matBase) const {
    const int m = meatTexModel_;
    if (m < 0 || m >= int(flyers_.size())) return false;
    const HeldModel &fm = flyers_[size_t(m)];
    if (fm.vol.size() < size_t(kMeatShades)) return false;
    for (int i = 0; i < kMeatShades; ++i) {
        const uint8_t e = fm.vol[size_t(i)];   // the swatch's i-th voxel: its palette ENTRY (see meatMaterial)
        if (e == 0 || e >= fm.ids.size() || fm.ids[e] == mat::AIR) return false;
        ids[i] = fm.ids[e];
    }
    *matBase = fm.matBase;
    return true;
}

int World::meatLoose() const {
    int n = 0;
    for (const Debris &d : debris_) n += d.live && d.meat;
    return n;
}

int World::retireMeatOlderThan(Physics &ph, double nowMs, double ageMs) {
    // ...SINKING INTO THE GROUND, NOT BLINKING OUT (user 2026-11-09: "have the chunks sink into the ground, instead of just
    // disspaering instantly" -- "the meat chunks I mean"): a piece past ageMs is handed to the corpse's own sink (the
    // hurtT0 branch of updateDebris -- out of the solver, drawn down over kCorpseSinkMs, retired once under)
    int n = 0;
    for (int i = 0; i < kDebrisInstances; ++i) {
        Debris &d = debris_[i];
        if (!d.live || !d.meat || d.sinkT0 > -1e8 || nowMs - d.bornMs <= ageMs) continue;
        d.hurtT0 = nowMs;          // (into the corpse branch)
        d.sinkT0 = nowMs;          // ...sinking from now
        d.sinkFrom = d.pos;
        if (d.phys >= 0) ph.setSimulated(d.phys, false);
        ++n;
    }
    return n;
}

// ROADKILL SINKS AWAY (user 2026-11-12: "the meat from the roadkill is not dissapearing"): meat with a short life of its
// own (meatLifeOverride -- a vehicle's kill) is handed to the corpse's sink two seconds before that life is up (the
// general expiry would blink it out); a hunt's meat (kFelledLifeMs) is left alone
// A RAW TREE'S LEAN (physics.bat, V2_RAW_PHYSICS -- user 2026-11-28: "2", the lean): each tree's own, fixed by where it
// stands -- 3-8 degrees off true, toward a direction of its own. Its felled body carries its weight that far off its foot
// (finishStreamFell -> Physics::leanMass), and its hinge's stress solve loads it there (the streamed-fell check)
// ...FACING THE PLAYER (user 2026-11-28: "I want you to make the lean happen facing the player"): its way is back along
// the swing (swing = the axe's direction, player to tree), toward whoever cut it; its own direction only with no swing
static void rawLeanOf(float cx, float cz, const Vec3 &swing, float *angRad, float *dirRad) {
    uint32_t hh = uint32_t(int32_t(std::floor(cx * 10.0f))) * 0x9E3779B1u ^ uint32_t(int32_t(std::floor(cz * 10.0f))) * 0x85EBCA77u;
    hh ^= hh >> 15, hh *= 0x2C1B3C6Du, hh ^= hh >> 12;
    const float u0 = float(hh & 0xFFFFu) / 65535.0f, u1 = float((hh >> 16) & 0xFFFFu) / 65535.0f;
    *angRad = (3.0f + 5.0f * u0) * 0.017453293f, *dirRad = u1 * 6.2831853f;
    if (swing.x * swing.x + swing.z * swing.z > 1e-8f) *dirRad = std::atan2(-swing.z, -swing.x);
}

int World::sinkExpiredMeat(Physics &ph, double nowMs) {
    int n = 0;
    for (int i = 0; i < kDebrisInstances; ++i) {
        Debris &d = debris_[i];
        if (!d.live || !d.meat || d.sinkT0 > -1e8 || d.lifeMs <= 0.0 || d.lifeMs >= kFelledLifeMs) continue;
        if (nowMs - d.bornMs <= d.lifeMs - 2000.0) continue;
        d.hurtT0 = nowMs;          // (into the corpse branch)
        d.sinkT0 = nowMs;          // ...sinking from now
        d.sinkFrom = d.pos;
        if (d.phys >= 0) ph.setSimulated(d.phys, false);
        ++n;
    }
    return n;
}

// ONE AT A TIME, QUICKLY (user 2026-11-26, physics.bat: "make it where instead of the chunks dissapearing all at once...
// it dissapears one at a time. quickly"): a tree's ~900 pieces are born on one frame, so their lifetime ran out on one
// frame and the whole pile vanished. On Jolt (physics.bat) at most kExpirePerFrame pieces whose time is up are retired a
// frame, in slot order (their build order -- a ripple through the pile), the rest wait their turn: ~900 in 5 s at 60 fps.
// Plain constant-initialised file statics -- blink takes them live
// A TREE HUNG ON ANOTHER BEFORE IT IS 10 DEGREES OVER (user 2026-12-07, physics.bat: "the tree leaned on a tree and never
// broke"): a 30 m tree turning 0.46 rad/s stopped dead at 5.1 degrees against a neighbour and stood whole 12 s, till the
// clock -- updateDebris' turn hit forgets its peak above kRawHitTilt. Its own peak here, kept whatever the tilt (per slot,
// by the body's birth), so a stop dead after a real tip is the hit it was. Plain file statics -- blink takes them
static double gHungBorn[kDebrisInstances] = {};
static float gHungPeakW[kDebrisInstances] = {};
static double gExpireFrameMs = -1.0;
static int gExpireThisFrame = 0;
constexpr int kExpirePerFrame = 3;
// ...FROM THE TOP DOWN (user 2026-11-26: "when the chunks start dissapearing.... chunks float. maybe only make it where
// the tree chunks dissapear from the top down"): each frame the kExpirePerFrame HIGHEST pieces whose time is up are the
// ones retired -- a pile is taken off its top, never out from under what lies on it. (And what did rest on a piece that
// goes is woken -- JoltWorld::releaseBody -- so it settles instead of hanging.)
static int gExpirePick[kExpirePerFrame] = {-1, -1, -1};
static int gExpirePickN = 0;

void World::updateDebris(Physics &ph, const Vec3 &eye, double nowMs,
                      const std::function<float(float, float)> &terrainAt) {
    pumpCorpse(ph, nowMs);   // a big corpse's pieces still waiting to be built -- see corpseQ_
    pumpStreamMeshes();      // a worked tree's mesh, made off the frame -- see StreamHurt::meshF
    pumpPendingFells(ph);    // ...and a fell's heavy half -- see computeStreamFell
    // (on Jolt: this frame's expiries, the highest first -- see gExpirePick)
    // (...and on PhysX too where V2_EXPIRE_TOPDOWN=1 -- physics.bat's, user 2026-11-28: "when the tree chunks dissapear from
    //  sitting for a minute... have them dissapear one at a time, from the top down. this was implemented on jolt already")
    static const bool kTopDown = std::getenv("V2_EXPIRE_TOPDOWN") && std::atoi(std::getenv("V2_EXPIRE_TOPDOWN")) == 1;
    gExpirePickN = 0;
    if (ph.onJolt() || kTopDown) {
        float pickY[kExpirePerFrame];
        for (int i = 0; i < kDebrisInstances; ++i) {
            const Debris &d = debris_[i];
            if (!d.live || d.absorbing || d.hurtT0 > -1e8) continue;
            // (a WHOLE felled body too big to carry -- one that never broke -- has no clock: see the sweep below)
            if (d.felled && !d.loot && d.voxels > kAbsorbSize && d.lifeMs <= 0.0) continue;
            const double life = d.lifeMs > 0.0 ? d.lifeMs : ((d.felled || d.scenery) ? kFelledLifeMs : kDebrisLifeMs);
            if (nowMs - d.bornMs <= life) continue;
            int at = gExpirePickN;
            while (at > 0 && pickY[at - 1] < d.pos.y) --at;
            if (at >= kExpirePerFrame) continue;
            for (int k = std::min(gExpirePickN, kExpirePerFrame - 1); k > at; --k) gExpirePick[k] = gExpirePick[k - 1], pickY[k] = pickY[k - 1];
            gExpirePick[at] = i, pickY[at] = d.pos.y;
            if (gExpirePickN < kExpirePerFrame) ++gExpirePickN;
        }
    }
    // THE CLOCK THE CORPSE FADE READS. setDebrisInstance is handed no time
    // of its own -- it is called from here and from the spawn -- so the one
    // place that has it every frame keeps it. See corpseFade.
    //
    // AND HOW LONG SINCE THE LAST ONE, for anything below that applies a
    // RATE rather than a one-shot -- see kFellLeanAcc. Clamped, so a stall
    // or the first frame cannot deliver a second of torque in one tick.
    //
    // IT HAS TO BE TAKEN HERE AND NOWHERE ELSE. `lastDebrisMs_` is written
    // by shatterFlyer as well, and a first-match edit that put this there
    // instead left updateDebris reading a dt of zero every frame -- so the
    // lean assist below was dead code whose trace was byte-identical to the
    // build before it. Two writers of one clock, and only one of them is
    // per-frame.
    debrisDt_ = (lastDebrisMs_ > 0.0 && nowMs > lastDebrisMs_)
                    ? minf(0.05f, float((nowMs - lastDebrisMs_) * 0.001))
                    : 0.0f;
    lastDebrisMs_ = nowMs;
    sweepLoose();    // free what the device has finished with
    pumpFellMeshes();   // a big felled tree's two meshes -- see FellMeshJob
    // (no re-mesher since the terrain went)    // ...and take whatever the re-mesher finished

    // How many collision windows may be rebuilt this frame -- see the
    // re-centre block below for why there is a ceiling on it at all.
    // ...AND A FEW OF THE CHUNKS A SHATTER LEFT WAITING -- see
    // shatterQueue_. Before the sweep below, so a piece built this frame is
    // live for the rest of it; and once per frame, so the cost is a known
    // eight bodies rather than however many a tree happened to make.
    const auto ud0 = std::chrono::steady_clock::now();
    drainShatterQueue(ph, nowMs);
    const auto ud1 = std::chrono::steady_clock::now();
    // ...AND EVERYTHING THAT CHANGED UNDER A FROZEN PIECE SINCE LAST FRAME.
    applyThaws(ph);
    // -- NOTHING FLOATS: A SLEEPING PIECE WITH NOTHING UNDER IT IS WOKEN -------------------------------------------------
    // (user 2026-12-13: "make sure to apply this fix on the trees and anything else. chunks should settle, not float" --
    //  the physics watch had 166 of the cabin's 634 pieces FLOATING, most "asleep; held by NOTHING; under it nothing
    //  within 3 m".) A body asleep is not simulated, so whatever took its floor away -- a static dropped without waking
    //  (applyThaws), a hand-over that left it asleep -- leaves it where it hung. A quarter of the slots every 125 ms (each
    //  one twice a second): asleep, not held, and nothing under it within its reach (supportBelow, the watch's own test)
    //  -> woken, and re-floored this pass (winNow). It falls to whatever is under it, or settles and sleeps again.
    {
        static int sweep = 0;
        static double sweepMs = -1e18;
        if (nowMs - sweepMs >= 125.0) {
            sweepMs = nowMs;
            const int part = sweep++ & 3;
            int woke = 0;
            for (int i = part; i < kDebrisInstances; i += 4) {
                Debris &d = debris_[i];
                if (!d.live || d.unseen || d.absorbing || d.frozen || d.phys < 0) continue;
                const int st = ph.stateOf(d.phys);
                if (st < 0 || !(st & 1) || (st & 2)) continue;   // (awake, or kinematic -- held by its owner)
                // (down its middle AND its four corners: an L of a chunk, or one bridging a gap, has its support off
                //  the middle -- one ray finding anything leaves it be)
                Vec3 bl{0, 0, 0}, bh{0, 0, 0};
                if (!ph.boundsOf(d.phys, &bl, &bh)) continue;
                const float reach = (d.pos.y - bl.y) + 0.35f;
                const float ix = 0.1f * (bh.x - bl.x), iz = 0.1f * (bh.z - bl.z);
                const Vec3 from[5] = {d.pos, Vec3{bl.x + ix, d.pos.y, bl.z + iz}, Vec3{bh.x - ix, d.pos.y, bl.z + iz},
                                      Vec3{bl.x + ix, d.pos.y, bh.z - iz}, Vec3{bh.x - ix, d.pos.y, bh.z - iz}};
                bool held = false;
                for (int k = 0; k < 5 && !held; ++k) held = ph.supportBelow(d.phys, from[k], reach) != 0;
                if (held) continue;
                ph.wake(d.phys);
                d.winNow = true;
                d.stillT0 = -1.0;
                ++woke;
            }
            static int said = 0;
            if (woke > 0 && said++ < 20)
                std::printf("  debris   %d piece(s) asleep over nothing -- woken to fall%c", woke, 10), std::fflush(stdout);
        }
    }
    const auto ud2 = std::chrono::steady_clock::now();
    udDrainMs_ = std::chrono::duration<double, std::milli>(ud1 - ud0).count();
    udThawMs_ = std::chrono::duration<double, std::milli>(ud2 - ud1).count();
    udLoopT0_ = ud2;
    whyMoving_ = whyOnNothing_ = whyOnMoving_ = 0;

    int winBudget = kWinRebuildsPerFrame;
    // V2_DEBRIS_PROF: where the per-piece loop's time goes, on any frame it
    // spends more than 10 ms (a big tree's 880 pieces landing).
    static const bool dprof = std::getenv("V2_DEBRIS_PROF") != nullptr;
    double dpA = 0.0, dpWin = 0.0, dpB = 0.0, dpRest = 0.0, dpShare = 0.0, dpCube = 0.0;
    int dpN = 0, dpShareN = 0, dpCubeN = 0;
    using DpClock = std::chrono::steady_clock;
    const auto dpT0 = DpClock::now();
    for (int i = 0; i < kDebrisInstances; ++i) {
        Debris &d = debris_[i];
        if (!d.live) continue;
        if (d.rideOn >= 0 && stepRide(ph, i, nowMs)) continue;   // a beehive on its falling tree (rideHive)
        ++dpN;
        auto dpT = dprof ? DpClock::now() : DpClock::time_point{};
        auto dpLap = [&](double &acc) {
            if (!dprof) return;
            const auto n = DpClock::now();
            acc += std::chrono::duration<double, std::milli>(n - dpT).count();
            dpT = n;
        };

        if (!d.absorbing) {
            // Where the solver put it.
            ph.poseOf(d.phys, &d.pos, d.quat);

            // ...AND IT MAY SLEEP NOW. Once per body and never again --
            // see kDebrisSettleMs. This only stops FORBIDDING sleep;
            // whether the piece actually sleeps is PhysX's call, and a
            // piece still rolling downhill will not.
            if (!d.sleepy && d.phys >= 0 && nowMs - d.bornMs > kDebrisSettleMs) {
                // A TREE'S PIECES SLEEP AT THE TREE'S THRESHOLD -- see
                // kLootSleepThresh. ...AND SO DOES EVERY LOOSE BODY BUT A FELLED TREE (user 2026-10-13: "there really
                // should be one shared physics system across the game"): at the chip's tenth of it a rock's cut-off
                // half or a meat piece went on rocking on its face
                ph.allowSleep(d.phys, d.felled ? kDebrisSleepThresh : kLootSleepThresh);
                d.sleepy = true;
            }
            // ...AND ONCE IT HAS SETTLED ON SOMETHING FIXED, IT LEAVES THE
            // SOLVER -- see kFreezeAfterMs. A tree's pieces only (`loot`),
            // and not while it is still hidden behind its tree.
            // ...AND A CORPSE'S PIECES TOO (user 2026-10-06: "when the red life
            // chunks hit the ground they stutter on the ground. this was an issue
            // in the past with the nuketown chunks"): the freeze below was the
            // nuketown cure and only loot had it, so a corpse piece -- scenery,
            // not loot -- went on shivering in the solver where it lay.
            // (a MEAT piece is not one any more: it is loot, and rests as a felled tree's piece does -- user
            //  2026-10-13, see World::spawnCorpsePiece)
            const bool corpsePiece = d.hurtT0 > -1e8 && d.sinkT0 < -1e8;
            // -- A CORPSE PIECE IS SET ON THE GROUND THE MOMENT IT REACHES IT --
            //
            // (user 2026-10-06: "the broken red chunks from the life are still
            // glitching in the ground breifly"). The freeze below waits for
            // 150 ms of stillness, and until then a small hull chatters on the
            // ground patch -- or, a one-voxel slab, sinks into it (see the
            // sawtooth measured in the corpse branch). So once the piece's
            // bottom is at the ground, coming down or barely moving, or is in
            // it at any speed, it is put exactly on the ground -- the walk's
            // own floor, holes and all -- and held there. A piece still flying,
            // bouncing up or rolling fast is the solver's until it slows.
            // -- A MEAT PIECE IS A TREE'S PIECE ON THE GROUND (user 2026-10-13: "the red meat chunks are not behaving
            //    properly. when they fall on the ground, they freeze, instead of remaining a rigid body ... the tree chunks
            //    work perfectly, so model the mechanics after them"): no landing freeze of its own any more -- it rests,
            //    sleeps and freezes by the rule below, as a tree's piece does, and is built as one (spawnCorpsePiece:
            //    makeLooseBody's voxel boxes, not a hull). What is its own is the pop, so the wait before it comes to you
            //    starts when it is DOWN: the first moment it is slow, past its pop's first fifth of a second.
            if (d.meat && d.restT0 < -1e8 && !d.unseen && d.phys >= 0 && nowMs - d.bornMs > 200.0) {
                Vec3 lv{0, 0, 0}, av{0, 0, 0};
                if (!ph.velocityOf(d.phys, &lv, &av) || lv.x * lv.x + lv.y * lv.y + lv.z * lv.z < 0.5f * 0.5f) d.restT0 = nowMs;
                if (d.frozen) d.restT0 = nowMs;
            }
            // V2_MEAT_PROBE=1 (a TEST knob): a meat piece's state every half second -- and none is collected, so they
            // can be watched lying there
            static const bool kMeatProbe = std::getenv("V2_MEAT_PROBE") != nullptr;
            if (kMeatProbe && d.meat && int(nowMs / 500.0) != int((nowMs - 16.0) / 500.0)) {
                Vec3 bl{0, 0, 0}, bh{0, 0, 0};
                const bool hasB = d.phys >= 0 && ph.boundsOf(d.phys, &bl, &bh);
                Vec3 lv{0, 0, 0}, av{0, 0, 0};
                if (d.phys >= 0) ph.velocityOf(d.phys, &lv, &av);
                const float g = terrainAt ? terrainAt(d.pos.x, d.pos.z) : 0.0f;
                std::printf("[meat] slot %3d age %5.1f s  x %8.3f y %8.3f z %8.3f  over ground %+.3f  frozen %d landed %d bounds %d  "
                            "v %.2f w %.2f  state %d  %d vox\n",
                            int(i), (nowMs - d.bornMs) / 1000.0, double(d.pos.x), double(d.pos.y), double(d.pos.z),
                            double(d.pos.y - d.halfM[1] - g), int(d.frozen), int(d.restT0 > -1e8), int(hasB),
                            double(std::sqrt(lv.x * lv.x + lv.y * lv.y + lv.z * lv.z)),
                            double(std::sqrt(av.x * av.x + av.y * av.y + av.z * av.z)), d.phys >= 0 ? ph.stateOf(d.phys) : -1, d.voxels);
            }
            // (NOT ON JOLT -- user 2026-11-26, physics.bat: "nothing is scripted, everything is raw physics": a corpse
            //  piece lies where the solver puts it, not snapped onto the ground and frozen there)
            if (corpsePiece && !d.frozen && !d.unseen && d.phys >= 0 && (level_ || terrainAt) &&
                nowMs - d.hurtT0 > 60.0 && !ph.onJolt() && !rawPhysics()) {
                Vec3 bl{0, 0, 0}, bh{0, 0, 0};
                if (ph.boundsOf(d.phys, &bl, &bh)) {
                    const auto groundAt = [&](float x, float z) {
                        return level_ ? levelFloorBelowM(x, bh.y, z) : caveOrTerrainM(x, bh.y, z, terrainAt);
                    };
                    const float ix = maxf(0.0f, 0.5f * (bh.x - bl.x) - 0.02f);
                    const float iz = maxf(0.0f, 0.5f * (bh.z - bl.z) - 0.02f);
                    const float cx = 0.5f * (bl.x + bh.x), cz = 0.5f * (bl.z + bh.z);
                    // the HIGHEST ground under it: it lies on the top of the
                    // columns it overlaps, never sunk into the tallest of them
                    float g = groundAt(cx, cz);
                    g = maxf(g, groundAt(cx - ix, cz - iz));
                    g = maxf(g, groundAt(cx + ix, cz - iz));
                    g = maxf(g, groundAt(cx - ix, cz + iz));
                    g = maxf(g, groundAt(cx + ix, cz + iz));
                    const float gap = bl.y - g;
                    Vec3 lv{0, 0, 0}, av{0, 0, 0};
                    ph.velocityOf(d.phys, &lv, &av);
                    const float sp2 = lv.x * lv.x + lv.y * lv.y + lv.z * lv.z;
                    const bool inside = gap < -0.04f;
                    const bool landed = gap < 0.03f && lv.y < 0.6f && sp2 < 1.5f * 1.5f;
                    if (std::isfinite(g) && g > -1e6f && (inside || landed)) {
                        d.pos.y += g - bl.y;
                        ph.stopBody(d.phys);
                        ph.makeKinematic(d.phys);
                        ph.placeAt(d.phys, d.pos, d.quat);
                        d.frozen = true;
                        ++frozenNow_;
                        if (d.restT0 < -1e8) d.restT0 = nowMs;
                    }
                }
            }
            // ...EVERY LOOSE BODY, NOT A TREE'S PIECES ONLY (user 2026-10-13: "one shared physics system across the
            // game. you can make the tree tilt an exception for now"): a chip, a rock's cut-off half, a meat piece, a
            // cut plant -- still for kFreezeAfterMs on something fixed, it leaves the solver as a tree's piece does,
            // and a change to the world under it thaws it again (applyThaws). A felled tree is the exception: its
            // tilt and its break are its own.
            if (!d.felled && !d.absorbing && !d.frozen && !d.unseen && d.phys >= 0) {
                Vec3 lv{0, 0, 0}, av{0, 0, 0};
                ph.velocityOf(d.phys, &lv, &av);
                // ...STILL BY WHERE IT GOT TO, NOT BY HOW FAST THE SOLVER SAYS IT IS GOING (user 2026-10-13: "when the
                // rock gets cut in half, it just rocks back and forth ... the red meat chunks also do this"): a piece
                // measured at 0.16 m/s moved 1 cm in four seconds, another rocked at 2 rad/s and went nowhere -- the
                // solver fighting a contact, which the speed test reads as motion for as long as it lasts. Under 2 cm
                // and 3 degrees in half a second is still, whatever the speed; a piece really rolling away is not.
                if (nowMs - d.netRefT >= 500.0) {
                    const float ddx = d.pos.x - d.netRef.x, ddy = d.pos.y - d.netRef.y, ddz = d.pos.z - d.netRef.z;
                    const float dq = fabsf(d.quat[0] * d.netRefQ[0] + d.quat[1] * d.netRefQ[1] + d.quat[2] * d.netRefQ[2] +
                                           d.quat[3] * d.netRefQ[3]);
                    d.netStill = d.netRefT > -1e8 && ddx * ddx + ddy * ddy + ddz * ddz < 0.02f * 0.02f && dq > 0.99966f;   // cos(1.5 deg)
                    d.netRef = d.pos;
                    for (int k = 0; k < 4; ++k) d.netRefQ[k] = d.quat[k];
                    d.netRefT = nowMs;
                }
                // -- ...AND BY ITS MIDDLE, NOT ITS TURN (user 2026-10-13: "can you completely remove this rocking effect
                //    from unstatic objects from the game"): a body rocking on an edge -- a meat piece landed on its
                //    corner, a rock's cut-off half on its stump -- turns back and forth while its middle hardly moves, and
                //    gravity re-pushes every swing harder than any damping takes out, so waiting for the TURN to stop kept
                //    it rocking. Its middle slower than kFreezeLin for kRestMs on support: it rests where it is. One
                //    rolling or sliding away has a middle that moves; a pop's top passes in 30 ms.
                const bool moving = !d.netStill && lv.x * lv.x + lv.y * lv.y + lv.z * lv.z > kFreezeLin * kFreezeLin;
                (void)av;
                // ...AND A BODY TURNING IN PLACE IS BRAKED (same ask): one going nowhere while it turns is spinning on a
                // contact point or rocking -- the default solver has no torsional friction, so a meat piece spun at
                // 20 rad/s on one spot for eleven seconds. Under 0.4 m/s along, past its first half second, its
                // angular damping rises (kBrakeAngDamp) until it rests; one really rolling keeps its speed and its spin.
                {
                    const bool brake = nowMs - d.bornMs > 500.0 && lv.x * lv.x + lv.y * lv.y + lv.z * lv.z < 0.4f * 0.4f;
                    if (brake != d.braked) {
                        ph.setAngularDamping(d.phys, brake ? kBrakeAngDamp : Physics::defaultAngularDamping());
                        d.braked = brake;
                    }
                }
                if (moving) {
                    d.stillT0 = -1.0;
                    ++whyMoving_;
                } else if (d.stillT0 < 0.0) {
                    d.stillT0 = nowMs;
                } else if (ph.onJolt() || rawPhysics()) {
                    // NO FREEZE ON JOLT (nor under V2_RAW_PHYSICS -- PhysX sleeps it as Jolt does) (user 2026-11-26, physics.bat: "nothing is scripted, everything is raw physics" --
                    // and the physics watch caught it: every floating chunk was FROZEN, several "held by NOTHING"; the
                    // went-nowhere test froze a tree's pieces where the tree had stood while they waited to be let go).
                    // A resting body is left to the solver: Jolt puts it to sleep and wakes it when what holds it goes
                    (void)0;
                } else if (nowMs - d.stillT0 > (corpsePiece ? 150.0 : kRestMs)) {   // a corpse lies only 1.5 s
                    const float reach =
                        maxf(d.halfM[0], maxf(d.halfM[1], d.halfM[2])) + 0.35f;
                    const int sup = ph.supportBelow(d.phys, d.pos, reach);
                    // ...OR IT HAS GONE NOWHERE FOR HALF A SECOND (netStill): it is held, whatever holds it -- a piece
                    // wedged between two boxes has nothing straight under its middle for the ray to find, and sat there
                    // with the solver pushing it both ways for good. A falling body drops 0.3 m in that half second.
                    if (sup == 1 || sup == 3 || d.netStill) {   // the world, or a frozen piece
                        ph.makeKinematic(d.phys);
                        d.frozen = true;
                        ++frozenNow_;
                    } else {
                        d.stillT0 = nowMs;   // not on anything fixed yet: ask again
                        if (sup == 0) ++whyOnNothing_;
                        else ++whyOnMoving_;   // 2: a piece still free to move
                    }
                }
            }

            // (Jolt: a piece a kilometre under the world has left it for good -- it goes, instead of falling forever with
            //  a window cut round it every few metres: the 11-26 piles that lost their ground, "NO GROUND" at y -10 km)
            // (NOT A PIECE STILL HIDDEN behind its tree -- `unseen` pieces are parked out of sight down there, and this took
            //  the next tree's pieces before they were ever shown: 20 "fell out of the world" at once, physics.bat 11-26)
            if ((ph.onJolt() || rawPhysics()) && d.pos.y < -1000.0f && !d.absorbing && !d.unseen) {
                static int told = 0;
                if (told++ < 20) std::printf("  debris   slot %d fell out of the world (y %.0f) -- retired%c", int(i), double(d.pos.y), 10);
                retireDebris(ph, i);
                continue;
            }
            // ...and a floor under it wherever the ground patch does not
            // reach. A BACKSTOP, not a contact: it only fires when a piece
            // is already well below the surface, which means it has left
            // the part of the world the simulation covers.
            // A FLOOR WHEREVER THE GROUND PATCH DOES NOT REACH -- a
            // backstop, not a contact: it only fires when a piece is
            // already well below the surface, which means it has left the
            // part of the world the simulation covers.
            //
            // NOT FOR A TREE. This clamps the body's ORIGIN by the body's
            // half height, and a tree's half height is thirteen metres --
            // it would hold the thing in the sky. A felled tree's origin is
            // its butt end, which is on the ground where it was cut.
            // ...AND IT ASKS ABOUT THE HOLE, NOT ABOUT THE WALL BESIDE
            // IT (user 2026-09-14, twice: "when diging deep tin the ground
            // dirt voxels teleport to the surface instantly").
            //
            // MEASURED, WITH --shaft-test. A chip cut four metres down sat
            // still for fourteen frames and then went from 26.52 m to
            // 31.20 m in ONE -- and 31.20 m is the RIM plus the chip's own
            // half height, which is this clamp firing with the ground under
            // the wall it had rolled against. One column is the wrong
            // question to ask on behalf of a body that has width: a pick
            // bite is three voxels across and a chip is nearly two, so the
            // column under its origin is not reliably the column it is
            // standing in.
            //
            // SO THE LOWEST GROUND IT OVERLAPS. This is a backstop for a
            // body that has fallen out of the world, and the two ways of
            // being wrong are not equal -- see the same argument over
            // groundPatch. Too low is a chip that stays in a pit half a
            // metre longer than it might have; too high is the report.
            //
            // AND AT LEAST TWO VOXELS OUT, because half of a chip is one
            // and a half and the shaft it was cut from is three: probing
            // its own width alone can miss the hole it is in.
            // -- ...AND INDOORS IT IS A DIFFERENT QUESTION ------------
            //
            // ASKED OF THE WORLD ITSELF, NOT THROUGH THE CALLBACK. The
            // level is World's own asset, so routing this back out to a
            // lambda in App that then calls a World method was a loop
            // through the one object that already had the answer -- and
            // the lambda could only be handed (x, z), which is precisely
            // the information that is NOT sufficient inside a building.
            // See levelFloorBelowM for what that cost.
            // ...AND NOT FOR A LONG ONE EITHER (see kLongBodyM). The
            // exclusion above is written for the felled tree -- "its half
            // height is thirteen metres, and clamping a body's ORIGIN by
            // that holds it in the sky" -- and that argument is about
            // LENGTH, not about being a tree. A 3.4 m light pole clamped by
            // its 1.7 m half height hangs exactly as wrongly.
            // (not a corpse piece sinking away on purpose -- see kCorpseSinkMs)
            // (NOT ON JOLT OVER THE VOXEL GROUND: the solver has the real ground there, and a teleport is a script --
            //  user 2026-11-26, "nothing is scripted" -- and was the piece seen bobbing up and down: the backstop's loop)
            // (NOT ON JOLT AT ALL -- user 2026-11-26: "nothing is scripted": a teleport is a script. A piece that goes
            //  through the ground falls, and is retired a kilometre down)
            if (!d.felled && !d.longBody && d.sinkT0 < -1e8 && (level_ || terrainAt) && !ph.onJolt() && !rawPhysics()) {
                const float px = maxf(d.halfM[0], VOXEL_M * 2.0f);
                const float pz = maxf(d.halfM[2], VOXEL_M * 2.0f);
                // THE LOWEST FLOOR IT OVERLAPS, at its own corners -- the
                // shaft-test argument, unchanged: one column is the wrong
                // question on behalf of a body that has width.
                const auto at = [&](float x, float z) {
                    return level_ ? levelFloorBelowM(x, d.pos.y, z) : caveOrTerrainM(x, d.pos.y, z, terrainAt);
                };
                float g = at(d.pos.x, d.pos.z);
                g = minf(g, at(d.pos.x - px, d.pos.z - pz));
                g = minf(g, at(d.pos.x + px, d.pos.z - pz));
                g = minf(g, at(d.pos.x - px, d.pos.z + pz));
                g = minf(g, at(d.pos.x + px, d.pos.z + pz));
                const float floorY = g + d.halfM[1];
                // THE SAME HALF METRE FOR EVERY BODY (user 2026-10-13: "the meat chunks are STILL rocking/jittering on
                // the ground. where the tree chunks do not ... mimic the red meat chunks after the felled tree chunks"):
                // meat had 3 cm here, from when its pieces were hulls that could cook to no collider. halfM[1] is the
                // piece's UPRIGHT half height, so a piece lying on its side always read "under the ground" by more than
                // 3 cm -- this lifted it every frame and it fell back: the jitter. Its pieces are a tree's boxes now
                // (spawnLootBody) and rest on their collider, as a tree's do; this is only the backstop again.
                constexpr float slack = 0.5f;
                // ...BY ITS REAL BOTTOM, NOT ITS UPRIGHT HALF HEIGHT (same ask): a long piece lying on its side read as
                // sunk by its own length, and the old lift put its middle a half height up -- thrown, to fall back. Its
                // collider's bounds say where its bottom is: half a metre under the lowest ground under it it has truly
                // fallen through, and it is set down with that bottom ON the ground and its fall stopped. (Not less: the
                // solver's 0.4 m height field and the 10 cm ground part by 10-20 cm on a slope, and a piece resting on
                // the field caught at 10 cm was set up, dropped back and caught again -- bobbing.)
                Vec3 bl{0, 0, 0}, bh{0, 0, 0};
                const bool hasBounds = ph.boundsOf(d.phys, &bl, &bh);
                const bool sunk = hasBounds ? bl.y < g - slack : d.pos.y < floorY - slack;
                if (sunk) {
                    if (hasBounds) {
                        d.pos.y += g - bl.y;
                        ph.placeAt(d.phys, d.pos, d.quat);
                        ph.stopBody(d.phys);
                    } else {
                        ph.clampAbove(d.phys, floorY);
                    }
                    ph.poseOf(d.phys, &d.pos, d.quat);
                    ++floorClamps_;
                    // ...AND IT HAS LEFT ITS COLLIDERS, SO IT GETS NEW ONES WHERE IT IS -- now, past the budget. A piece
                    // that fell through in place never moved far enough to re-cut its window, and the backstop caught
                    // it and let it fall again, 0.4 m up and down, for good.
                    d.winLo = d.winHi = Vec3{0.0f, 0.0f, 0.0f};
                    d.winCentre = Vec3{d.pos.x + 1e4f, d.pos.y, d.pos.z};
                    d.winNow = true;
                    static const bool kFloorWhy = std::getenv("V2_FLOOR_WHY") != nullptr;
                    static int told = 0;
                    if (kFloorWhy && told++ < 40) {
                        TerrainMemo memo;
                        const int ci = int(std::floor(d.pos.x / VOXEL_M)), cj = int(std::floor(d.pos.z / VOXEL_M));
                        std::printf("  floorwhy slot %d at (%.2f %.2f %.2f): floor %.2f, walk top %.2f, body top %.2f, boulder base near %d, "
                                    "window was %d%c",
                                    int(i), double(d.pos.x), double(d.pos.y), double(d.pos.z), double(floorY),
                                    double(float(terrainTopAt(ci, cj, memo) + 1) * VOXEL_M), double(float(bodyTerrainTopAt(ci, cj, memo) + 1) * VOXEL_M),
                                    terrain.boulderBaseNear ? terrain.boulderBaseNear(ci, cj, kFellGroundStep) : -1, d.window, 10);
                    }
                }
            }
            // ---- THE HINGE FIRES ON THE FRAME IT LANDS ---------------
            //
            // Not at the cut. A trunk severed halfway up has to DROP onto
            // its own stump first -- see the note over the stop in
            // fellTree -- and only then go over. "Landed" is the frame its
            // descent is arrested: it was born falling, so a downward speed
            // that is no longer downward means something is underneath it.
            //
            // The 100 ms floor is so the very first frame, before gravity
            // has moved it at all, is not read as a landing; a tree cut at
            // the base has nothing to fall and arms on the next one.
            // THE CLASSIC FALL HINGES AT THE CUT ITSELF, at once: waiting to
            // "land" first dropped a trunk cut at chest height 1.3 m onto
            // the ground before it tipped (--fell-test: y 251.40 -> 250.05
            // in the first half second), which is not how a tree goes.
            const bool atOnce = classicFell() && d.topples;
            // -- ON JOLT IT IS RAW PHYSICS: A HINGE OF WOOD, NOT A TILT -------------------------------------------------
            // (user 2026-11-26: "take the tree off of the tilt and put it on the universal jolt physics engine" / "nothing
            // is scripted, everything is raw physics"). What a feller leaves standing is a strip of uncut wood on the side
            // it falls to: the trunk turns on that strip and nothing else. So the body is hinged to the world at the front
            // of its cut, about tipAxis, free only the way it falls (and a hair back); the swing's push starts it and from
            // there gravity, the ground and whatever it hits do all of it. The wood TEARS -- the hinge goes -- when the
            // trunk has gone over far enough (57 degrees) or when something pulls on it harder than six times its weight (it lands,
            // it is caught in another crown). No assist, no kinematic tilt, no landing script.
            // -- THE TREES ON JOLT, FROM SCRATCH (user 2026-11-28: "reset the integration" -> "only on physics.bat" ->
            //    "Rewrite from scratch" -> "just worry about the trees") ------------------------------------------------
            // Three rules and nothing else: (1) a cut tree is a body standing on its stump -- no hinge of wood, no push:
            // gravity, its own lean and what it touches decide whether it goes; (2) the WIND on its crown, a drag force from
            // the wind field (below) -- what takes a balanced tree over, as in a real felling; (3) it breaks when its fall is
            // stopped hard (the impact watch further down, a measurement). Off: the 11-26 hinge, as before
            // (OPT-IN until it fells a tree -- its first --fell-test, 11-28: a 200 t tree on a flat cut stood 25 s in a 5 m/s
            //  wind; V2_JOLT_TREES_FRESH=1 turns it on)
            static const bool kTreesOld = !(std::getenv("V2_JOLT_TREES_FRESH") && std::atoi(std::getenv("V2_JOLT_TREES_FRESH")) == 1);
            if (ph.onJolt() && !kTreesOld && d.felled && d.tipArmed && d.topples) {
                d.tipArmed = false;   // (no hinge, no push -- the hinge block below and the nudge after it never run)
                if (fellWhy()) std::printf("  fellwhy  JOLT fresh: slot %d stands on its stump, %.0f kg -- gravity and the wind\n", int(i), double(ph.massOf(d.phys)));
            }
            if (ph.onJolt() && !kTreesOld && d.felled && d.topples && !d.breakNow && debrisDt_ > 0.0f) {
                // THE WIND ON THE CROWN: F = 1/2 rho Cd A |v| v, v the wind less the crown's own motion, at three quarters of
                // the tree's height; A its frontal area, half its height by its width. Only while it still stands mostly up
                // (over 45 degrees down the wind no longer has a crown to catch)
                const float uyW = 1.0f - 2.0f * (d.quat[0] * d.quat[0] + d.quat[2] * d.quat[2]);
                Vec3 lo{0, 0, 0}, hi{0, 0, 0};
                if (uyW > 0.7f && ph.boundsOf(d.phys, &lo, &hi)) {
                    const float hgt = hi.y - lo.y, wid = maxf(hi.x - lo.x, hi.z - lo.z);
                    const Vec3 at{0.5f * (lo.x + hi.x), lo.y + 0.75f * hgt, 0.5f * (lo.z + hi.z)};
                    const Vec3 w = windField().sample(at.x, at.y, at.z);
                    Vec3 lin{0, 0, 0}, ang{0, 0, 0};
                    ph.velocityOf(d.phys, &lin, &ang);
                    const float vx = w.x - lin.x, vz = w.z - lin.z, vm = std::sqrt(vx * vx + vz * vz);
                    constexpr float kRho = 1.2f, kCd = 0.8f;
                    const float k = 0.5f * kRho * kCd * (0.5f * hgt * wid) * vm * debrisDt_;   // (x v = the impulse this frame)
                    ph.impulseAt(d.phys, Vec3{k * vx, 0.0f, k * vz}, at);
                    static int said = 0;
                    if (fellWhy() && said < 20)
                        std::printf("  fellwhy  JOLT fresh: slot %d state %d (1 asleep 2 kinematic 4 no gravity, -1 none), uy %.3f%c", int(i),
                                    ph.stateOf(d.phys), double(uyW), 10);
                    if (fellWhy() && said++ < 20)
                        std::printf("  fellwhy  JOLT fresh: slot %d wind %.1f m/s on a %.0f x %.0f m crown, %.0f N\n", int(i),
                                    double(vm), double(hgt), double(wid), double(k * vm / debrisDt_));
                }
            }
            // ...AND ON PHYSX, THE RAW FELL (user 2026-12-08: "the chunks are still flying in the air" -> "a hinge that tears"
            // -> "yea do 1"): v2_edit_034's 50 m tree slid off its cut and its butt struck its own stump at 70 degrees -- the
            // blow tripled its spin and its pieces flew. The same strip of wood as Jolt's, through Physics::addHinge (PhysX's
            // revolute joint, pxAddHinge); its own stump out of its window while it holds (joltOwnStumpOff_, set at the cut).
            // kPxHinge = false: the raw fell with no hinge, as before
            constexpr bool kPxHinge = true;
            // -- ...BUT ONLY ONCE THE BUTT HAS DROPPED ONTO ITS STUMP (user 2026-12-08, a photo: "when the tree is broken at
            //    the hidge, it floats above the trunk at the bottom, have it drop and hit the bottom trunk"). The joint was
            //    made on the cut's own frame, so it held the trunk where it was cut -- the kerf's height over the stump, in
            //    the air. Now the trunk falls first, on gravity and its stump (still in its window), and the hinge is made
            //    where it lands: it has dropped and stopped dropping; or it had nothing to drop (0.4 s, still); or it is
            //    already going over (5 degrees) -- 3 s at the most
            bool pxSeated = true;
            if (kPxHinge && rawPhysics() && !ph.onJolt() && d.felled && d.tipArmed && d.topples) {
                static float gPxFoot0[kDebrisInstances];
                static double gPxFootBorn[kDebrisInstances];
                float q3[9];
                quatMat3(d.quat, q3);
                float footY = 1e30f;
                for (const VoxBox &b : d.boxes) footY = minf(footY, d.pos.y + q3[3] * b.cx + q3[4] * b.cy + q3[5] * b.cz - b.hy);
                if (gPxFootBorn[i] != d.bornMs) gPxFootBorn[i] = d.bornMs, gPxFoot0[i] = footY;
                Vec3 lvS{0, 0, 0}, avS{0, 0, 0};
                ph.velocityOf(d.phys, &lvS, &avS);
                const float dropped = gPxFoot0[i] - footY;
                const float uyS = 1.0f - 2.0f * (d.quat[0] * d.quat[0] + d.quat[2] * d.quat[2]);
                const double ageS = nowMs - d.bornMs;
                pxSeated = (dropped > 0.02f && lvS.y > -0.05f) || (ageS > 400.0 && dropped < 0.01f && std::fabs(lvS.y) < 0.02f) ||
                           uyS < 0.9962f || ageS > 3000.0;
                if (pxSeated)
                    std::printf("  fellwhy  PHYSX the butt came down %.2f m onto its stump in %.2f s (%.1f degrees over) -- hinged there%c",
                                double(dropped), ageS / 1000.0, double(std::acos(std::clamp(uyS, -1.0f, 1.0f)) * 57.29578f), 10);
            }
            if ((ph.onJolt() || (kPxHinge && rawPhysics())) && d.felled && d.tipArmed && d.topples && pxSeated) {
                Vec3 c{0, 0, 0}, lo{0, 0, 0}, hi{0, 0, 0};
                if (ph.centreOfMass(d.phys, &c) && ph.boundsOf(d.phys, &lo, &hi)) {
                    // (PhysX: THE WAY IT LEANS, not the swing's -- nothing pushes it, so it goes where its weight is: from the
                    //  butt's middle to the centre of mass, flat. The swing's way only when it stands dead upright)
                    if (!ph.onJolt()) {
                        float q3[9];
                        quatMat3(d.quat, q3);
                        float footY = 1e30f;
                        for (const VoxBox &b : d.boxes) footY = minf(footY, d.pos.y + q3[3] * b.cx + q3[4] * b.cy + q3[5] * b.cz - b.hy);
                        float bx = 0.0f, bz = 0.0f, bw = 0.0f;
                        for (const VoxBox &b : d.boxes) {
                            if (d.pos.y + q3[3] * b.cx + q3[4] * b.cy + q3[5] * b.cz - b.hy > footY + 0.3f) continue;
                            const float w = b.hx * b.hy * b.hz;
                            bx += w * (d.pos.x + q3[0] * b.cx + q3[1] * b.cy + q3[2] * b.cz);
                            bz += w * (d.pos.z + q3[6] * b.cx + q3[7] * b.cy + q3[8] * b.cz);
                            bw += w;
                        }
                        if (bw > 0.0f) {
                            const float lx = c.x - bx / bw, lz = c.z - bz / bw, ll = std::sqrt(lx * lx + lz * lz);
                            if (ll > 0.02f) d.tipAxis = Vec3{lz / ll, 0.0f, -lx / ll};   // (fall = (-tip.z, 0, tip.x) = the lean)
                        }
                    }
                    const Vec3 fall{-d.tipAxis.z, 0.0f, d.tipAxis.x};   // tipAxis x up: where +angle takes the top
                    // THE HINGE IS JUST BEHIND THE WEIGHT, so gravity takes the tree over (user 2026-11-26: "some trees just
                    // stay up right and dont fall at all"). It was 0.4 m AHEAD of the centre of mass, at the front of the
                    // butt: the weight then sat behind the hinge, gravity held the tree back on its stop, and only the
                    // swing's push could carry it over -- a tree leaning back the least bit settled on the stop, slept and
                    // stood for good (trees 4 and 7 of the first session: no tear, no fall). A feller's notch does the same
                    // thing: it puts the weight on the side it falls to.
                    // ...BUT ON THE TRUNK'S OWN FRONT EDGE, NOT INSIDE IT. A hinge in the middle of the butt (tried: 5 cm
                    // behind the weight) turns the front half of the butt DOWN into the stump, 5 cm under the cut: the
                    // --fell-test pine stopped dead at 2.9 degrees. And the first hinge was 0.4 m ahead of the middle off
                    // the WHOLE TREE's width, crown and all -- inside a thick butt, where its front jammed on the stump
                    // the same way, under the 20 degree gate on tearing: the trees that stood. So: the farthest point of
                    // the butt's own boxes along the fall, 2 cm in from the bark -- the strip a feller leaves.
                    float m3[9];
                    quatMat3(d.quat, m3);
                    float lowY = 1e30f;
                    for (const VoxBox &b : d.boxes) lowY = minf(lowY, d.pos.y + m3[3] * b.cx + m3[4] * b.cy + m3[5] * b.cz - b.hy);
                    float front = -1e30f;
                    for (const VoxBox &b : d.boxes) {
                        const float wy = d.pos.y + m3[3] * b.cx + m3[4] * b.cy + m3[5] * b.cz;
                        if (wy - b.hy > lowY + 0.3f) continue;   // (the butt: boxes within 0.3 m of its foot)
                        const float wx = d.pos.x + m3[0] * b.cx + m3[1] * b.cy + m3[2] * b.cz;
                        const float wz = d.pos.z + m3[6] * b.cx + m3[7] * b.cy + m3[8] * b.cz;
                        const float reach = b.hx * std::fabs(m3[0] * fall.x + m3[6] * fall.z) +
                                            b.hy * std::fabs(m3[1] * fall.x + m3[7] * fall.z) +
                                            b.hz * std::fabs(m3[2] * fall.x + m3[8] * fall.z);
                        front = maxf(front, wx * fall.x + wz * fall.z + reach);
                    }
                    // -- NO PUSH AT ALL (user 2026-11-26: "I want raw physics across everything" / "this needs to be a key
                    // principle... nothing is scripted"): the strip is 15 cm BEHIND the weight, so gravity alone takes it
                    // over -- it creeps the first degrees and goes faster and faster, as a felled tree does. Its own stump
                    // is out of its window while it hangs (joltOwnStumpOff_), so the butt cannot jam on it; `front` is kept
                    // for the report. (Before: the strip at the bark, the weight behind it, a spin to carry it over)
                    const float cF = c.x * fall.x + c.z * fall.z;
                    // (PhysX: the strip AT THE BUTT'S FRONT, 2 cm in from the bark -- or 15 cm behind the weight when that is
                    //  nearer: a leaning tree's weight can stand metres past its butt, and a strip out there is in the air)
                    const float rootR = ph.onJolt() || front < -1e29f ? -0.15f : minf(-0.15f, (front - 0.02f) - cF);
                    const Vec3 pivot{c.x + fall.x * rootR, lowY < 1e29f ? lowY : lo.y, c.z + fall.z * rootR};
                    const float kg = ph.massOf(d.phys);
                    // THE STRIP HOLDS THE BUTT ON THE STUMP UNTIL THE TREE IS MOST OF THE WAY DOWN, as a real hinge of uncut
                    // wood does (user 2026-11-26: "it needs to mirror real life") -- 77 degrees, not 57: torn earlier, the
                    // butt slid off the stump while the trunk was still high in the air
                    // (PhysX: 25x its weight, not 6 -- its joint force reads higher than Jolt's lambda: the 12-08 fell-test tore at
                    //  37 degrees under 6.6x, a free butt then sliding over a stump it no longer saw. The 77 degrees tears it)
                    const float holdsG = ph.onJolt() ? 6.0f : 25.0f;
                    const int hid = ph.addHinge(d.phys, pivot, d.tipAxis, -0.05f, 1.9f, holdsG * kg * 9.81f, 1.35f);
                    // (PhysX: ITS OWN STUMP LEAVES ITS WINDOW NOW, not at the cut -- the drop above landed on it; while it
                    //  hangs on the strip the butt turns on the stump's front edge and would jam on its top. Back at 77 degrees)
                    if (!ph.onJolt() && hid >= 0 && d.srcChunk == kStreamTreeOwner) {
                        const auto sit = streamHurt_.find(d.srcSlot);
                        if (sit != streamHurt_.end()) joltOwnStumpOff_.push_back({d.srcSlot, int(sit->second.stumpSo.decorSlot)});
                        d.winLo = d.winHi = Vec3{0.0f, 0.0f, 0.0f};   // (its window cut again, without the stump)
                    }
                    // THE SWING'S PUSH OFF THE STUMP, enough to carry the weight over the strip: the weight sits rootR
                    // behind it and h over it, so it has to rise sqrt(h^2 + r^2) - h; a trunk about its foot is about a
                    // rod about its end (I = 4/3 m R^2). Never less than the old kTiltKick, a third more than it needs
                    const float hgt = maxf(0.1f, c.y - pivot.y), rr = std::sqrt(hgt * hgt + rootR * rootR);
                    const float need = std::sqrt(2.0f * 9.81f * (rr - hgt) / (1.3333f * rr * rr));
                    // ...AND ONLY JUST ENOUGH OF IT (user 2026-11-26: "it needs to mirror real life"): a felled tree does
                    // not leave the stump at a swing's speed -- the wedge gets the weight over the strip and from there it
                    // CREEPS, a few degrees in the first second or two, and gravity takes it faster and faster: 4-7 s to
                    // the ground for a 30 m tree. kTiltKick (0.35 rad/s) had it 10 degrees over in half a second and down
                    // in 2.3. So: 1.3x what carries the weight over the strip, nothing more
                    const float kick = 0.0f;   // (nothing scripted: no push -- see the strip above)
                    (void)need;
                    if (fellWhy() || !ph.onJolt())
                        std::printf("  fellwhy  %s hinge %d at (%.2f %.2f %.2f), %.0f kg, strip %.2f m ahead of the weight "
                                    "(%.1f m up), push %.2f rad/s, falls to (%.2f %.2f)\n", ph.onJolt() ? "JOLT" : "PHYSX",
                                    hid, double(pivot.x), double(pivot.y), double(pivot.z), double(kg), double(rootR),
                                    double(hgt), double(kick), double(fall.x), double(fall.z));
                }
                d.tipArmed = false;
            }
            // ...AND ITS STUMP COMES BACK ONCE THE WOOD HAS TORN (57 degrees -- the butt then slides off it) or it breaks
            if ((ph.onJolt() || rawPhysics()) && d.felled && d.srcChunk == kStreamTreeOwner && !joltOwnStumpOff_.empty()) {
                const float uyS = 1.0f - 2.0f * (d.quat[0] * d.quat[0] + d.quat[2] * d.quat[2]);
                auto it = joltOwnStumpOff_.begin();
                while (it != joltOwnStumpOff_.end() && it->first != d.srcSlot) ++it;
                if (it != joltOwnStumpOff_.end() && !d.tipArmed && (uyS < 0.22f || d.breakNow)) {   // (77 deg: the tear)
                    joltOwnStumpOff_.erase(it);
                    d.winLo = d.winHi = Vec3{0.0f, 0.0f, 0.0f};   // (its window is cut again, the stump in it)
                }
            }
            if (d.felled && d.tipArmed && pxSeated && (atOnce || nowMs - d.bornMs > 100.0)) {   // (pxSeated: a PhysX tree waits to land)
                Vec3 lin{0, 0, 0}, ang{0, 0, 0};
                if (ph.velocityOf(d.phys, &lin, &ang) && (atOnce || lin.y > -0.35f)) {
                    if (classicFell() && d.topples) {
                        startTilt(ph, d);   // THE CLASSIC TILT AND FALL -- see tiltTick
                    } else if (!fellRaw()) {
                        // ABOUT ITS FOOT -- see Physics::spinAbout
                        // (not under V2_FELL_RAW -- physics.bat's, user 2026-11-28: "remove the scripted fall": no push)
                        ph.spinAbout(d.phys, d.tipAxis, kFellNudge, fellFoot(ph, d.phys, d.pos), false);
                    }
                    d.tipArmed = false;
                }
            }
            if (d.felled && d.tilt == 1 && debrisDt_ > 0.0f) tiltTick(ph, d, terrainAt);
            // HELD AT ITS IMPACT and no pieces have come for it: back to the
            // solver, at rest -- see tiltTick's landing
            if (d.impactHeld && nowMs - d.tiltLandMs > 1500.0) {
                d.impactHeld = false;
                ph.setKinematic(d.phys, false);
                ph.stopBody(d.phys);
            }
            // ...AND IT KEEPS LEANING UNTIL IT IS COMMITTED -- see
            // kFellLeanAcc for why the opening of the fall needs help and
            // the rest of it does not.
            // NOT GATED ON tipArmed. That flag stays TRUE for the whole
            // descent -- it is cleared on the frame the fall is ARRESTED,
            // which is what applies the landing hinge -- so `!tipArmed`
            // here meant "only once it has already landed" and the assist
            // never ran at all. Measured: the trace was identical to the
            // frame before the change, which is the only reason it was
            // caught.
            // ...AND ONLY FOR A BODY THAT IS BALANCED ON ITS CUT -- see
            // Debris::topples. This was every felled body, pushed about the
            // DEFAULT axis when it had none of its own: a cut cactus could
            // not turn against its stump, read as stuck, and the branch
            // below lifted it 0.3 m every second -- the jitter.
            // (...nor under V2_FELL_RAW -- physics.bat, user 2026-11-28: "remove the scripted fall": gravity and contacts only)
            if (rawPhysics() && fellWhy() && d.felled && d.topples) {
                const double ageS = (nowMs - d.bornMs) / 1000.0;
                const int sec = int(ageS);
                if (sec < 15 && sec != d.tiltSaid) {
                    d.tiltSaid = sec;
                    const float uyT = 1.0f - 2.0f * (d.quat[0] * d.quat[0] + d.quat[2] * d.quat[2]);
                    std::printf("  fellwhy  RAW tilt: slot %d at %d s -- %.1f degrees off upright%c", int(i), sec,
                                double(std::acos(std::max(-1.0f, std::min(1.0f, uyT))) * 57.29578f), 10);
                    if (sec == 2 || sec == 6) {   // (what holds it up)
                        Vec3 cm{0, 0, 0}, lo{0, 0, 0}, hi{0, 0, 0}, lv{0, 0, 0}, av{0, 0, 0};
                        ph.centreOfMass(d.phys, &cm);
                        ph.boundsOf(d.phys, &lo, &hi);
                        ph.velocityOf(d.phys, &lv, &av);
                        std::printf("  fellwhy  RAW hold: state %d (1 asleep 2 kinematic 4 no gravity), %.0f kg, com (%.2f %.2f %.2f), "
                                    "bounds (%.2f %.2f %.2f)..(%.2f %.2f %.2f), v %.3f w %.3f%c", ph.stateOf(d.phys),
                                    double(ph.massOf(d.phys)), double(cm.x), double(cm.y), double(cm.z), double(lo.x), double(lo.y),
                                    double(lo.z), double(hi.x), double(hi.y), double(hi.z), double(length(lv)), double(length(av)), 10);
                        ph.printTouching(d.phys, 0.05f, 12);
                    }
                }
            }
            if (d.felled && d.topples && debrisDt_ > 0.0f && !classicFell() && !ph.onJolt() && !fellRaw()) {   // (no assist on Jolt)
                const float uyNow =
                    1.0f - 2.0f * (d.quat[0] * d.quat[0] + d.quat[2] * d.quat[2]);
                static const float leanAcc = [] {
                    const char *e = std::getenv("V2_FELL_LEAN");
                    const float v = e ? float(std::atof(e)) : -1.0f;
                    return v >= 0.0f ? v : kFellLeanAcc;
                }();
                // -- ...HARDER FOR AS LONG AS IT IS NOT GOING ------------------
                //
                // (user 2026-09-22: "make sure no trees get stuck in the air
                //  after being cut down ... theyre not tilting over when they
                //  get stuck".)
                //
                // kFellLeanAcc is gentle on purpose (see its note: past ~0.6
                // it throws a tree that would have gone anyway). But a butt
                // that lands wedged on the hillside's steps holds against it
                // indefinitely -- measured on --fell-test --oak --spawn 3:
                // 4.5 degrees at 1.5 s, 4.9 at 5 s, spin 0.01, and with the
                // push raised to 2 it went straight over and came to rest on
                // the slope. So the push only grows while the tree is near
                // vertical AND not turning, by kFellLeanRamp per stuck
                // second, and falls back the moment it moves. A tree that
                // tips on its own never sees it.
                if (uyNow > kFellCommitUp) {
                    // STUCK IS TURNING TOO SLOWLY THE WAY IT IS PUSHED,
                    // SMOOTHED. Two measures failed first, both traced:
                    //   * the raw spin: every push makes a wedged trunk
                    //     twitch past any threshold, which reset the ramp as
                    //     fast as it grew (0.6 -> 2.2 -> 0.7, over and over);
                    //   * progress in the lean's cosine: near vertical the
                    //     cosine barely moves, so it called eight of twelve
                    //     healthy falls "stuck" at 1-4 degrees in their first
                    //     second and sent them downhill.
                    // The spin ALONG tipAxis, low-passed over kFellStuckTau,
                    // separates them: a tree that is going passes kFellStuckW
                    // within a fifth of a second, a wedged one sits at
                    // 0.002-0.04 however it twitches. Stuck time builds under
                    // it and drains at twice the rate over it.
                    {
                        Vec3 lv{0, 0, 0}, av{0, 0, 0};
                        ph.velocityOf(d.phys, &lv, &av);
                        const float wt = av.x * d.tipAxis.x + av.y * d.tipAxis.y +
                                         av.z * d.tipAxis.z;
                        d.leanW += (wt - d.leanW) * minf(1.0f, debrisDt_ / kFellStuckTau);
                        d.leanStuckS = d.leanW < kFellStuckW
                                           ? d.leanStuckS + debrisDt_
                                           : maxf(0.0f, d.leanStuckS - 2.0f * debrisDt_);
                    }
                    // -- ...AND IF THE WAY IT WAS PUSHED IS BLOCKED, DOWNHILL --
                    //
                    // A tree goes the way the swing sends it, and on a steep
                    // slope that can be straight up the hill: the coarse boxes
                    // round its butt dig into the rising ground and nothing
                    // will turn it. Measured on --fell-test --oak --spawn 3:
                    // 9.5 degrees at 4 s with the push at 3.3 rad/s^2 and the
                    // spin 0.002 -- every bit of it taken by the contact. So
                    // after kFellTurnS of that it falls the way a real tree on
                    // a slope does, down the fall line of the ground under
                    // it; on the flat, a quarter turn from where it was
                    // failing, and again each time that fails too.
                    if (d.leanStuckS > kFellTurnS && terrainAt) {
                        Vec3 bl{0, 0, 0}, bh{0, 0, 0};
                        const bool hasB = ph.boundsOf(d.phys, &bl, &bh);
                        const float bx = hasB ? 0.5f * (bl.x + bh.x) : d.pos.x;
                        const float bz = hasB ? 0.5f * (bl.z + bh.z) : d.pos.z;
                        const float e = 2.0f;
                        const float gx = terrainAt(bx + e, bz) - terrainAt(bx - e, bz);
                        const float gz = terrainAt(bx, bz + e) - terrainAt(bx, bz - e);
                        const float gl = sqrtf(gx * gx + gz * gz);
                        // The way it falls now, from the axis it spins about.
                        Vec3 f{d.tipAxis.z, 0.0f, -d.tipAxis.x};
                        const char *how = "a quarter turn round";
                        if (!d.leanTurned && gl > 0.2f) {   // a real slope: downhill
                            f = Vec3{-gx / gl, 0.0f, -gz / gl};
                            how = "down the slope";
                        } else if (!d.leanTurned) {         // flat: turn
                            f = Vec3{-f.z, 0.0f, f.x};
                        } else {
                            // -- STILL STUCK AFTER BEING TURNED: LIFT IT CLEAR --
                            //
                            // The last case, traced on --fell-test --oak
                            // --spawn 3: jammed at ~10 degrees whichever way
                            // it was pushed, at the full kFellLeanMax. The
                            // butt is 0.9 m collider cells, wider than the
                            // trunk, sat across the 0.4 m steps the window's
                            // ground is made of, with its edges caught on the
                            // risers. kFellUnjamM up takes it off them, and
                            // the push -- still pointed downhill -- turns it
                            // before it lands again.
                            ph.liftBy(d.phys, kFellUnjamM);
                            how = "downhill again, lifted clear of the ground it was caught on";
                        }
                        d.tipAxis = Vec3{-f.z, 0.0f, f.x};
                        d.leanTurned = true;
                        d.leanStuckS = 0.0f;
                        d.leanW = 0.0f;
                        std::printf("  fell     stuck at %.1f degrees -- tipping it %s\n",
                                    double(acosf(minf(1.0f, uyNow)) * 57.29578f), how);
                        if (fellWhy()) {
                            Vec3 cm{0, 0, 0};
                            ph.centreOfMass(d.phys, &cm);
                            std::printf("  fellwhy  bounds (%.2f %.2f %.2f)..(%.2f %.2f %.2f)  com (%.2f %.2f %.2f)  "
                                        "ground under com %.2f, under the box middle %.2f\n",
                                        double(bl.x), double(bl.y), double(bl.z), double(bh.x), double(bh.y),
                                        double(bh.z), double(cm.x), double(cm.y), double(cm.z),
                                        double(terrainAt(cm.x, cm.z)), double(terrainAt(bx, bz)));
                            float dd = -1.0f;
                            const int ty = ph.typeBelow(Vec3{cm.x, bl.y - 0.02f, cm.z}, 5.0f, &dd);
                            std::printf("  fellwhy  under the foot: geometry type %d at %.2f m; the body rests on %d "
                                        "(1 static, 3 kinematic, 2 simulated); %d statics live\n",
                                        ty, double(dd), ph.supportBelow(d.phys, cm, 20.0f), ph.liveStatics());
                            std::vector<int> ids;
                            ph.staticsNear(Vec3{cm.x, bl.y + 0.3f, cm.z}, 1.2f, &ids);
                            for (const int id : ids) {
                                int owner = -1;
                                bool ownerFelled = false;
                                for (int k = 0; k < kDebrisInstances; ++k)
                                    if (debris_[k].live && debris_[k].window == id) {
                                        owner = k;
                                        ownerFelled = debris_[k].felled;
                                    }
                                std::printf("  fellwhy  at the foot: static %d, the window of debris %d%s (this is %d)\n", id,
                                            owner, ownerFelled ? " (felled)" : "", int(&d - &debris_[0]));
                            }
                        }
                        std::fflush(stdout);
                    }
                    const float acc =
                        minf(kFellLeanMax, leanAcc + kFellLeanRamp * d.leanStuckS);
                    ph.spinAbout(d.phys, d.tipAxis, acc * debrisDt_, fellFoot(ph, d.phys, d.pos), true);
                }
            }

            dpLap(dpA);
            // ...AND THE SOLID WORLD FOLLOWS IT DOWN.
            //
            // A window built once at the stump is a window the far end of
            // the tree leaves in the first second of the fall. The bounds
            // are asked every frame -- they are free, PhysX keeps them --
            // and the window is rebuilt only when the body has actually
            // reached the edge of what it covers.
            // A SHATTER PIECE NEVER CUTS A WINDOW OF ITS OWN -- see
            // shareWindow. While it is inside the one it holds nothing
            // happens; once it is not, it joins whichever shared window
            // covers it now, or cuts one that the next piece can join.
            // Joining is free; only a cut spends the frame's budget.
            if (d.sharesWin && d.frozen) {
                // KINEMATIC: statics do not touch it, so it needs no floor
                // until it thaws -- see applyThaws, which re-cuts one then.
            } else if (d.sharesWin) {
                Vec3 bl{0, 0, 0}, bh{0, 0, 0};
                const bool inside =
                    d.window >= 0 && ph.boundsOf(d.phys, &bl, &bh) && bl.x >= d.winLo.x &&
                    bl.y >= d.winLo.y && bl.z >= d.winLo.z && bh.x <= d.winHi.x &&
                    bh.y <= d.winHi.y && bh.z <= d.winHi.z;
                if (inside) {
                    d.winCentre = d.pos;
                } else {
                    const int tried0 = winSharedTried_;
                    const auto swT = std::chrono::steady_clock::now();
                    shareWindow(ph, i, nowMs, winBudget > 0);
                    dpShare += msSince(swT);
                    ++dpShareN;
                    if (winSharedTried_ != tried0) --winBudget;   // tried, found or not
                }
            } else if (d.felled || d.longBody) {
                Vec3 bl{0, 0, 0}, bh{0, 0, 0};
                if (ph.boundsOf(d.phys, &bl, &bh) &&
                    (bl.x < d.winLo.x || bl.y < d.winLo.y || bl.z < d.winLo.z ||
                     bh.x > d.winHi.x || bh.y > d.winHi.y || bh.z > d.winHi.z)) {
                    d.winLo = Vec3{bl.x - kStaticPadM, bl.y - kStaticPadM, bl.z - kStaticPadM};
                    d.winHi = Vec3{bh.x + kStaticPadM, bh.y + kStaticPadM, bh.z + kStaticPadM};
                    winCrownBody_ = (rawPhysics() && d.felled && d.topples) ? d.phys : -1;   // (appendCrownBoxes)
                    const int nw = buildSolidWindow(ph, d.winLo, d.winHi, d.felled,
                                                    /*reachGround=*/true, &d.winLo,
                                                    /*skipStumps=*/false, d.srcChunk,
                                                    d.topples ? d.srcSlot : -1);
                    winCrownBody_ = -1;
                    dropWindow(ph, d.window);   // it may be shared
                    d.window = nw;
                    d.winNow = false;
                }
            }

            // -- ...AND SO DOES EVERY OTHER FALLING PIECE ------------
            //
            // (user 2026-09-17, on the level: "the chunks ... proceed to
            //  endlessly fall forever".)
            //
            // A CHIP'S WINDOW WAS BUILT ONCE, AT THE HOLE, AND NEVER
            // AGAIN. It is 3.2 m of solid world around where the piece was
            // cut, which is everything a chip that drops onto the floor
            // below needs -- and nothing at all for one that falls further
            // than that. Past the edge of its own window a body has no
            // collider anywhere near it, so it accelerates through every
            // floor, wall and roof in its path until the backstop above
            // catches it. In the wood that is invisible: the terrain clamp
            // is only a metre or two down. In a building it is the whole
            // bug -- there is real geometry it should have landed on.
            //
            // The felled branch above has had this since trees were felled
            // and the argument is identical: a window the body has left is
            // not a window. The difference is only how the test is put --
            // a tree is long and is tracked by its bounds, a chip is small
            // and its centre is enough.
            //
            // BUDGETED, because buildWindow samples 32,768 cells and sixty
            // pieces coming off a wall at once would spend all of it in one
            // frame. Two a frame is plenty: a body only leaves its window
            // after falling a metre, which at terminal speed is several
            // frames apart, and a piece that waits one frame for its
            // collider falls 5 mm further than it should have.
            else {
                const float dx = d.pos.x - d.winCentre.x;
                const float dy = d.pos.y - d.winCentre.y;
                const float dz = d.pos.z - d.winCentre.z;
                // -- ...UNLESS IT IS STILL INSIDE A WINDOW THAT KNOWS ITS
                //    OWN BOUNDS. A shatter piece is handed a window many
                //    metres across (see revealShatter), and trading that
                //    for a private 3.2 m cube the first time the piece
                //    rolls a metre is how a felled oak's 896 pieces would
                //    each end up with one again. winHi > winLo only for a
                //    window cut to a box; buildWindow's cube leaves it zero.
                Vec3 bl{0, 0, 0}, bh{0, 0, 0};
                const bool inside =
                    d.window >= 0 && d.winHi.x > d.winLo.x &&
                    ph.boundsOf(d.phys, &bl, &bh) && bl.x >= d.winLo.x &&
                    bl.y >= d.winLo.y && bl.z >= d.winLo.z && bh.x <= d.winHi.x &&
                    bh.y <= d.winHi.y && bh.z <= d.winHi.z;
                if (inside) {
                    d.winCentre = d.pos;
                } else if ((winBudget > 0 || d.winNow) &&
                           dx * dx + dy * dy + dz * dz > kWinRecentreM * kWinRecentreM) {
                    const auto bwT = std::chrono::steady_clock::now();
                    const int nw = buildWindow(ph, d.pos);
                    dpCube += msSince(bwT);
                    ++dpCubeN;
                    // ONLY IF THE NEW ONE IS REAL. buildWindow returns -1
                    // where there is nothing solid nearby, and swapping a
                    // good window for that would take the floor out from
                    // under a piece that was resting on it.
                    if (nw >= 0) {
                        dropWindow(ph, d.window);   // it may be shared
                        d.window = nw;
                        d.winCentre = d.pos;
                        // A CUBE, NOT A BOX -- so the inside test above
                        // stops applying to it.
                        d.winLo = d.winHi = Vec3{0.0f, 0.0f, 0.0f};
                        if (!d.winNow) --winBudget;
                    } else {
                        // Nothing near it: re-centre the bookkeeping anyway
                        // so this is not re-asked every frame for a piece
                        // falling through open air.
                        d.winCentre = d.pos;
                    }
                    d.winNow = false;
                }
            }

            dpLap(dpWin);
            // ...AND A FELLED TREE GETS A FLOOR TEST TOO, MEASURED RIGHT.
            //
            // Not the one that was here before -- that one is described
            // below and it was the bug. This asks the SHAPES where they
            // are, through their world bounds, instead of asking the
            // actor's origin: a felled tree's origin is the model's
            // corner, which is metres below the wood and, once the tree is
            // down, metres to one side of it as well.
            //
            // It fires only when the whole body is under the ground, which
            // is not a contact the solver has lost -- it is a body that
            // has gone THROUGH the floor, and the only cure is to put it
            // back. MEASURED with --float-test: an undermined pine tumbled
            // to 170 degrees and then fell 40 m in two seconds at 27 m/s.
            // A LONG BODY NEEDS THIS AS MUCH AS A TREE DOES, and inside
            // the level it has to ask the LEVEL where the floor is: this
            // used to read terrainAt unconditionally, which in nuketown is
            // the wood 640 m below and is never reached, so the backstop
            // could not fire at all.
            if ((terrainAt || level_) && (d.felled || d.longBody)) {
                Vec3 lo{0, 0, 0}, hi{0, 0, 0};
                if (ph.boundsOf(d.phys, &lo, &hi)) {
                    // The ground under the body's own footprint, at its
                    // corners and middle -- a 26 m trunk lies across a lot
                    // of hillside and the lowest of it is what matters.
                    // -- AND IT IS THE LOWEST, WHICH IS WHAT THE LINE
                    //    ABOVE ALREADY SAID -------------------------------
                    //
                    // (user 2026-09-17: "I cut down a tree and it fell right
                    //  through the terrain ... and then it teleported to the
                    //  top of another tree.")
                    //
                    // THE COMMENT SAID LOWEST AND THE CODE TOOK THE HIGHEST.
                    // Both halves of that are wrong and they compound:
                    //
                    //   * the TRIGGER fires when the body is under the
                    //     highest ground its bounding box touches, which on
                    //     any slope is true long before the body is
                    //     actually under the world;
                    //   * the LIFT then puts it at that highest ground -- so
                    //     a trunk lying at the foot of a rise is thrown up
                    //     to the top of the rise, in one frame, which is
                    //     the teleport in the report.
                    //
                    // A 14 m bounding box on a hillside spans several metres
                    // of relief, so the two readings are not close. Lowest
                    // makes the trigger mean what it says (the WHOLE body is
                    // under the world) and the lift conservative.
                    const auto ground = [&](float x, float z) {
                        return level_ ? levelFloorBelowM(x, hi.y, z)
                                      : (terrainAt ? terrainAt(x, z) : -1.0e9f);
                    };
                    float g = ground(lo.x, lo.z);
                    g = minf(g, ground(hi.x, lo.z));
                    g = minf(g, ground(lo.x, hi.z));
                    g = minf(g, ground(hi.x, hi.z));
                    g = minf(g, ground((lo.x + hi.x) * 0.5f, (lo.z + hi.z) * 0.5f));
                    // The TOP of it has to be under the ground, not just
                    // the bottom: a trunk resting in a hollow has its
                    // underside below the ground at the corners of its own
                    // bounding box, every frame, and lifting for that is
                    // the bobbing all over again.
                    // ...AND IT COMES BACK OUT, AND THEN IT STAYS PUT.
                    //
                    // Two attempts at doing this with forces alone are
                    // worth recording, because both oscillate. Lifting to
                    // the TRIGGER height leaves the body buried with its
                    // top just under the surface, so it fires again the
                    // next frame -- 4 m/s of rise, forever. Lifting to put
                    // its UNDERSIDE on the surface throws a 26 m trunk
                    // nine metres into the air, and it falls through again.
                    //
                    // The honest reading is that a body which has gone
                    // through the floor is one the solver has already lost:
                    // PhysX's CCD is a linear sweep and says nothing about
                    // ROTATION, and a 26 m trunk turning at 2.5 rad/s has
                    // ends moving at thirty metres a second whatever its
                    // centre is doing. So it is put back on the surface and
                    // parked there. A felled tree is scenery by then, and
                    // scenery that lies still beats scenery that tumbles
                    // through the world.
                    if (hi.y < g - kUnderWorldM && !ph.onJolt() && !rawPhysics()) {   // (not on Jolt / V2_RAW_PHYSICS: a teleport -- "nothing is scripted")
                        ph.liftBy(d.phys, g - lo.y);
                        ph.makeKinematic(d.phys);
                        ph.poseOf(d.phys, &d.pos, d.quat);
                    }
                }
            }

            // ---- AND WHEN IT HAS COME DOWN, IT COMES APART ------------
            //
            // (user 2026-09-19: "when the tree lands on the ground it
            //  breaks up into smaller chunks that can then be absorbed by
            //  the player".)
            //
            // THE BREAK CLOCK LIVES IN THIS SWEEP AND NOT IN THE SOLVER
            // STEP, which is v1's own correction: a severed trunk resting
            // on its own stump is asleep inside a second, and a test that
            // only ran for a moving body could never fire on the one case
            // it exists for. Every body is visited here whatever its state.
            //
            // NOT WHILE IT IS STILL GOING OVER. tipArmed means the hinge
            // has not fired yet -- the tree has dropped onto its cut face
            // and is about to be rolled over -- so the dwell restarts while
            // it is set. v1 spent a long note on detecting impact from the
            // velocity trace because it had nothing better; here the engine
            // already knows, because landing is exactly what clears this.
            //
            // WOOD ONLY. fellTree gives `felled` to anything it brings down
            // including an undercut boulder, and a boulder that shatters
            // into collectable chunks when it lands is a different feature
            // nobody asked for.
            // -- ...AND A CUT MUSHROOM BREAKS UP THE SAME WAY --------
            //
            // (user 2026-09-19: "when the mushroom break from its stem
            //  have it follow the break apart rule like a felled tree".)
            //
            // kDebrisSoft IS THE MUSHROOM -- see the swing that spawns it,
            // where `soft` picks that id and --kill-test prints it as
            // "mushroom -- either tool takes it". It is the one severed
            // thing in the engine that is small and still scenery, and it
            // was excluded from this branch by the takesAs test alone.
            //
            // NOT `felled`, WHICH IS THE PART TO BE CAREFUL WITH. That
            // flag means "this was a standing tree that came down" and it
            // drives the tilt tracking below -- fellPeak, tipArmed, the
            // uprightness test. A cap has none of that history, so it is
            // admitted on the material instead and simply never trips the
            // tilt branch; what carries it into the shatter is `byCalm`
            // (it came to rest) or `byTime` (the backstop), which is the
            // felled tree's own rule minus the one clause about falling.
            //
            // IT CAN REACH REST because a mushroom is already exempt from
            // the auto-collect -- see the note over that exemption, which
            // is the ask that stopped caps being flown into your hands.
            // -- ...BUT A CORPSE IS ALREADY IN PIECES ---------------
            //
            // (user 2026-09-19: "when killing life in the desert, the red
            //  peices upon death turn back into the lifes former voxels
            //  instead of dissapearing. are the desert life on different
            //  mechanics then the rest of the world?")
            //
            // THEY ARE NOT, AND IT IS NOT THE DESERT. --kill-test in the
            // PINE prints it: "broke into 2 pieces of ~4 voxels", four
            // times, on bodies that are corpse pieces of a rabbit. The
            // desert is where it was seen because the sand is open and its
            // animals are small, not because anything there is special.
            //
            // WHAT GOES WRONG. shatterFlyer already breaks a killed animal
            // into eight octants, and those octants are kDebrisSoft -- so
            // the branch above admitted them and broke each one AGAIN. The
            // pieces of a piece are built by makeLooseBody, which starts
            // from a fresh Debris{}, and that resets `hurtT0`. hurtT0 is
            // what draws the red (see corpseFade) AND what routes a body to
            // the corpse expiry a few hundred lines down -- so the new
            // pieces lose the blood, come back wearing the animal's own
            // palette, and inherit a felled chunk's SIXTY SECOND life
            // instead of retiring half a second after they settle. That is
            // "turn back into the lifes former voxels instead of
            // dissapearing", exactly.
            //
            // It also undid markScenery: the chunks are born `loot`, which
            // is v1's "the player seems to absorb the life when it breaks
            // into chunks" all over again.
            //
            // hurtT0 IS THE WHOLE TEST -- the same words the corpse branch
            // uses, and the same field. A mushroom has none and goes on
            // breaking; an animal has one and is already as broken as it
            // gets.
            // -- EVERYTHING FELLED, WHATEVER IT IS MADE OF (2026-09-23) --
            //
            // (user: "EVERYTHING that breaks from the static environment
            //  should obey the same rules".)
            //
            // "WOOD ONLY" above is superseded twice over: by the five
            // second clock, which the user asked to apply "to everything
            // that breaks from the static terrain", and now by this. A cut
            // cactus was SOFT, so it was sent down the cut-plant branch --
            // which waits for it to tip past kFellTiltUp -- and a cactus
            // that never tipped came apart at the twenty-second backstop.
            // A slab cut off a boulder was STONE and never came apart.
            // The material still says which tool cuts it; it no longer says
            // when the thing breaks.
            const bool wood = d.felled;
            const bool corpse = d.hurtT0 > -1e8;
            // -- EVERYTHING THAT CAME OFF THE STATIC WORLD -------------
            //
            // (user 2026-09-20: "apply the 5 second timer to everything
            //  that breaks from the static terrain".)
            //
            // `severed` is stamped at spawnDebris, which the codebase
            // already calls the one door that rule can be enforced at --
            // so a slab of hillside a blow cut loose and a chunk knocked
            // off a boulder break up on the same clock a felled tree does,
            // and neither needed a call site of its own here.
            //
            // NOT THE PIECES OF ONE. The three internal callers that make
            // a body out of something that has ALREADY broken -- the dice
            // job, the bulb's octants, the level's bullet chips -- pass
            // severed=false, or a chunk would break into chunks for as
            // long as the arithmetic allowed.
            //
            // AND A FLOOR AT kAbsorbSize. Under 600 voxels the player can
            // already pocket the thing whole, so breaking it buys nothing
            // and spends debris slots, which are the scarcest thing in
            // this file -- see kFellSlotsShare.
            //
            // ...UNLESS IT IS SCENERY, which the player cannot pocket at
            // any size -- so the floor's reason does not hold, and a cut
            // mushroom cap under 600 voxels was left on the cut-plant
            // branch: that waits for a tilt past kFellTiltUp, and a cap
            // that landed upright sat there until the 20 s backstop -- the
            // cut cactus's bug over again. It takes the tree's five seconds
            // now. A corpse is scenery too, but it is not `severed` and
            // never gets here.
            const bool severed =
                d.severed && (d.voxSolid > kAbsorbSize || d.scenery);
            // ON JOLT A HINGED TREE IS STILL WATCHED FOR ITS IMPACT AFTER ITS PIECES ARE SUBMITTED -- the block below stops
            // asking once they are (noBreak), and they are submitted at the cut (kShatterLeadMs), so it never saw the hit
            // and the tree lay whole to the 20 s backstop. The same readings, its own copy.
            if (ph.onJolt() && d.felled && d.topples && d.noBreak && !d.breakNow) {
                Vec3 lv{0, 0, 0}, av{0, 0, 0};
                const bool got = ph.velocityOf(d.phys, &lv, &av);
                const float uy = 1.0f - 2.0f * (d.quat[0] * d.quat[0] + d.quat[2] * d.quat[2]);
                const float down = (got && lv.y < 0.0f) ? -lv.y : 0.0f;
                if (uy > kFellTiltUp) {
                    d.fellPeak = 0.0f;
                    d.hitT0 = -1e9;
                } else {
                    if (down > d.fellPeak) d.fellPeak = down;
                    const bool arrested = d.fellPeak > kFellHitVy && down < d.fellPeak * kFellHitFrac;
                    if (!arrested) d.hitT0 = -1e9;
                    else if (d.hitT0 < -1e8) d.hitT0 = nowMs;
                }
                const bool moving = got && (lv.x * lv.x + lv.y * lv.y + lv.z * lv.z > kFellCalmLin * kFellCalmLin ||
                                            av.x * av.x + av.y * av.y + av.z * av.z > kFellCalmAng * kFellCalmAng);
                if (moving || d.tipArmed || d.calmT0 < -1e8) d.calmT0 = nowMs;
                // STILL STANDING ON ITS HINGE AND NOT GOING: said once, with what it touches (user 2026-11-26: "the tree
                // tilts slightly then stops" -- see joltOwnStumpOff_ for the cause found)
                if (!moving && uy > kFellTiltUp && ph.liveHinges() > 0) {
                    static double saidBorn = -1.0;   // (once a tree: WHAT HOLDS IT)
                    if (saidBorn != d.bornMs && nowMs - d.bornMs > 1500.0) {
                        saidBorn = d.bornMs;
                        std::printf("  fell     JOLT STUCK on its hinge: slot %d, %.1f degrees over at %.1f s, spin %.3f rad/s, %d hinge(s) live; "
                                    "it touches:%c", int(i), double(std::acos(std::clamp(uy, -1.0f, 1.0f)) * 57.29578f),
                                    (nowMs - d.bornMs) / 1000.0, double(std::sqrt(av.x * av.x + av.y * av.y + av.z * av.z)),
                                    ph.liveHinges(), 10);
                        ph.printTouching(d.phys, 0.05f, 10);
                        std::fflush(stdout);
                    }
                }
                const double age = nowMs - d.bornMs;
                // (on the frame the ground takes it -- not kFellHitMs after, which was the tree seen to stop first)
                // ...AND ONLY WHEN IT IS DOWN (user 2026-11-26, "the trees are breaking into chunks to quickly" -> "breaks
                // in mid-air"): an arrest on the way down -- the butt kicking off the stump as the hinge tears, a clip of
                // something half way (two hinges tore under ~100,000 kN at 46-53 degrees) -- read as the impact. So it
                // counts only with the trunk ON the ground: from the weight out towards the crown, some point of its
                // axis within 1.5 m of the ground under it. One that comes to rest on a log or a rock still breaks when
                // it lies still (byCalm).
                // ...OR WELL OVER: a trunk that lands on a pile, a log or a rock is down too, and lay there whole
                // (6 s, 11-26) waiting to be within 1.5 m of the ground; the false arrests were all at 46-57 degrees,
                // round the hinge's tear, so past 65 degrees a hit is a landing
                bool down2 = !terrainAt || uy < 0.4226f;
                if (terrainAt) {
                    Vec3 cm{0, 0, 0};
                    float m3[9];
                    quatMat3(d.quat, m3);
                    const Vec3 ax{m3[1], m3[4], m3[7]};   // the trunk's own up
                    const float reachM = float(d.vsy) * VOXEL_M * 0.5f;
                    if (ph.centreOfMass(d.phys, &cm))
                        for (int k = 0; k <= 4 && !down2; ++k) {
                            const float s = reachM * float(k) / 4.0f;
                            const Vec3 p{cm.x + ax.x * s, cm.y + ax.y * s, cm.z + ax.z * s};
                            down2 = p.y - terrainAt(p.x, p.z) < 1.5f;
                        }
                }
                // ...AND IT SETTLES FIRST (user 2026-11-26: "let the tree settle more before it breaks into chunks"): from
                // the hit it lies, bounces and rolls whole -- and breaks once it has slowed (0.5 m/s, 0.3 rad/s), 0.4 s
                // down at the least, 2.5 s at the most. (Its seconds down are kept in leanStuckS, the lean assist's,
                // which never runs on Jolt.)
                if (d.hitT0 > -1e8 && down2 && d.leanStuckS <= 0.0f) d.leanStuckS = 1e-4f;   // (landed)
                if (d.leanStuckS > 0.0f) d.leanStuckS += debrisDt_;
                const bool settled = got && lv.x * lv.x + lv.y * lv.y + lv.z * lv.z < 0.25f &&
                                     av.x * av.x + av.y * av.y + av.z * av.z < 0.09f;
                const bool byHit = d.leanStuckS > 0.0f && ((d.leanStuckS > 0.4f && settled) || d.leanStuckS > 2.5f);
                const bool byCalm = uy <= kFellTiltUp && age > kFellMinMs && nowMs - d.calmT0 > kFellCalmMs;
                if (byHit || byCalm) {
                    d.breakNow = true;
                    fellWhy_ = byHit ? "impact" : "it went quiet";
                    std::printf("  fell     JOLT break on %s at %.2f s, %.0f degrees over, fall %.1f m/s (now %.1f), %.2f s down%s\n",
                                byHit ? "impact" : "rest", age / 1000.0, double(std::acos(std::clamp(uy, -1.0f, 1.0f)) * 57.29578f),
                                double(d.fellPeak), double(down), double(d.leanStuckS), settled ? ", settled" : "");
                }
            }
            // (...AND A RAW FELLED TREE IS STILL WATCHED AFTER ITS PIECES ARE BUILT -- user 2026-12-07, the launch: they are
            //  built while it falls now and swapped in on the step it hits -- see byClock below)
            if ((wood || severed || (d.takesAs == kDebrisSoft && !corpse)) &&
                (!d.noBreak || (rawPhysics() && !ph.onJolt() && d.felled && d.topples && !d.breakNow))) {
                Vec3 lv{0, 0, 0}, av{0, 0, 0};
                // A BODY THE SOLVER WILL NOT ANSWER FOR IS NOT MOVING --
                // PhysX sleeps a settled body, and asleep is the state this
                // is waiting for. Same reading the corpse rest test takes.
                const bool got = ph.velocityOf(d.phys, &lv, &av);
                // -- THE IMPACT, WHICH IS THE ANSWER -------------------
                //
                // See kFellHitVy. The trunk's own +Y out of its quaternion:
                // while that is within kFellTiltUp of vertical the tree is
                // still on its stump and any arrest is the cut face, not
                // the ground -- so the peak is thrown away rather than
                // merely ignored, or the seat would leave a peak behind
                // that the first frame of the real fall reads as an arrest.
                const float uy =
                    1.0f - 2.0f * (d.quat[0] * d.quat[0] + d.quat[2] * d.quat[2]);
                const float down = (got && lv.y < 0.0f) ? -lv.y : 0.0f;
                // (V2_RAW_PHYSICS's felled trees -- physics.bat, the lean's first fall: it broke "on impact" at 24 degrees, mid-
                //  fall -- its butt caught on the stump's edge as it went over, a check of 0.8 m/s. A raw tree starts over slowly
                //  and pivots on its stump; only past 60 degrees, from 2 m/s, is a stop its landing. One that hangs up short
                //  still breaks once it lies quiet -- byCalm)
                const bool rawFell = rawPhysics() && d.felled;
                const float tiltUp = rawFell ? 0.5f : kFellTiltUp, hitVy = rawFell ? 2.0f : kFellHitVy;
                // ...AND ON ANYTHING ELSE IT HITS (user 2026-11-28: "make sure the felled trees hit other trees and break
                // when hitting other object"): a tree going over only turns faster until something stops it -- the
                // ground, a neighbour's trunk or crown, a boulder. Its turn falling under half its fastest (from a real
                // fall, kRawHitW, past kRawHitTilt) for kFellHitMs is a hit, wherever it is; the butt catching on its
                // stump checks its drop, not its turn
                // -- A TALL TREE HUNG UP IN ITS NEIGHBOURS (user 2026-12-07, physics.bat: "when the tree tilted, it froze
                //    in the air ... the physics needs to be more natural") ---------------------------------------------
                // A 48 m fir went over, came to rest across its neighbours 4 m up -- the thud said its fall had stopped --
                // and lay there WHOLE, asleep, for minutes. Two readings missed it: (1) the turn's peak had to pass 0.25
                // rad/s, and a 48 m trunk caught at 20 degrees turns ~0.19 (a tall tree turns slowly: its TOP is what
                // moves fast) -- so the peak is the top's speed now, kRawHitTipV over the trunk's length; (2) a hit was
                // forgotten on any frame it did not read -- a trunk lying on springy crowns shivers, the turn flickers
                // over half its peak, and the 60 ms (kFellHitMs) never ran out. A hit now holds once seen, until the tree
                // stands back up past ~10 degrees. Measurement only: what stops it is still the solver
                bool rawTurnHit = false;
                constexpr float kRawHitTipV = 3.0f, kRawHitTilt = 0.985f;   // (m/s at the top; ~10 degrees)
                if (rawFell && got) {
                    const float w = std::sqrt(av.x * av.x + av.y * av.y + av.z * av.z);
                    const float lenM = maxf(1.0f, float(d.vsy) * VOXEL_M);
                    if (uy > kRawHitTilt) d.fellPeakW = 0.0f;
                    else {
                        d.fellPeakW = maxf(d.fellPeakW, w);
                        rawTurnHit = d.fellPeakW * lenM > kRawHitTipV && w < 0.2f * d.fellPeakW;   // (STOPPED, not slowed -- 12-07: a 32 m fir
                        //  slowed by a neighbour's limbs, 0.37 -> 0.16 rad/s at 14 degrees, read as a hit at half and broke standing in the air)
                    }
                    {   // HUNG ON A NEIGHBOUR (gHungPeakW): it tipped for real -- its top past kRawHitTipV -- and has STOPPED DEAD,
                        // turning under a tenth of its fastest with its middle all but still. Wherever it is: that stop is its blow
                        if (gHungBorn[i] != d.bornMs) gHungBorn[i] = d.bornMs, gHungPeakW[i] = 0.0f;
                        gHungPeakW[i] = maxf(gHungPeakW[i], w);
                        const float sp2 = lv.x * lv.x + lv.y * lv.y + lv.z * lv.z;
                        if (!rawTurnHit && gHungPeakW[i] * lenM > kRawHitTipV && w < 0.1f * gHungPeakW[i] && sp2 < 0.3f * 0.3f) {
                            rawTurnHit = true;
                            if (d.hitT0 < -1e8)
                                std::printf("  fell     HUNG: slot %d stopped dead at %.1f deg over (turn %.3f of its fastest %.3f rad/s) -- "
                                            "that is its hit%c", int(i), double(std::acos(std::clamp(uy, -1.0f, 1.0f)) * 57.29578f),
                                            double(w), double(gHungPeakW[i]), 10);
                        }
                    }
                    // THE FALL, TRACED (user 2026-12-07: "when the tree tilts over, it launches itself"): every felled tree's
                    // first 15 s, four lines a second -- tilt, motion, its weight's height over the ground -- and a KICK line
                    // with what it touches on any step its speed or turn JUMPS UP (gravity adds ~0.2 m/s a step; a contact
                    // that throws it adds metres). Report only
                    {
                        static double trBorn[kDebrisInstances], trLast[kDebrisInstances];
                        static float trV[kDebrisInstances], trW[kDebrisInstances];
                        static int trKicks[kDebrisInstances];
                        const float sp = std::sqrt(lv.x * lv.x + lv.y * lv.y + lv.z * lv.z);
                        if (trBorn[i] != d.bornMs) {
                            trBorn[i] = d.bornMs;
                            trLast[i] = -1e9;
                            trV[i] = sp;
                            trW[i] = w;
                            trKicks[i] = 0;
                        }
                        const double ageS = (nowMs - d.bornMs) / 1000.0;
                        const float tiltDeg = std::acos(std::clamp(uy, -1.0f, 1.0f)) * 57.29578f;
                        Vec3 cmT{0, 0, 0};
                        const bool cmOk = ph.centreOfMass(d.phys, &cmT);
                        const float overG = (cmOk && terrainAt) ? cmT.y - terrainAt(cmT.x, cmT.z) : -1.0f;
                        if (ageS < 20.0 && (sp > trV[i] + 1.5f || w > trW[i] + 0.4f) && trKicks[i] < 6) {
                            ++trKicks[i];
                            std::printf("  fell     KICK: slot %d at %.2f s, %.0f deg over -- speed %.2f -> %.2f m/s (up %.2f), turn %.3f -> %.3f rad/s, "
                                        "weight %.1f m over the ground, %.0f kg; it touches:%c", int(i), ageS, double(tiltDeg),
                                        double(trV[i]), double(sp), double(lv.y), double(trW[i]), double(w), double(overG),
                                        double(ph.massOf(d.phys)), 10);
                            ph.printTouching(d.phys, 0.05f, 12);
                            std::fflush(stdout);
                        }
                        if (ageS < 15.0 && nowMs - trLast[i] >= 250.0) {
                            trLast[i] = nowMs;
                            std::printf("  fell     trace slot %d %.2f s: %.1f deg over, v (%.2f %.2f %.2f) %.2f m/s, turn %.3f rad/s, weight %.1f m up%c",
                                        int(i), ageS, double(tiltDeg), double(lv.x), double(lv.y), double(lv.z), double(sp), double(w),
                                        double(overG), 10);
                        }
                        trV[i] = sp;
                        trW[i] = w;
                    }
                    // THROWN (the same report: "a tree was cut down, it went flying through the air"): a felled tree
                    // going UP fast has had energy put into it -- said once a tree, with what it touches, to find from where
                    if (lv.y > 6.0f) {
                        static double thrownBorn = -1.0;
                        if (thrownBorn != d.bornMs) {
                            thrownBorn = d.bornMs;
                            std::printf("  fell     THROWN: slot %d (%d voxels) going up %.1f m/s, %.1f m/s across, turning %.2f rad/s, "
                                        "%.0f degrees over, %.1f s after its cut; it touches:%c", int(i), d.voxels, double(lv.y),
                                        double(std::sqrt(lv.x * lv.x + lv.z * lv.z)), double(w),
                                        double(std::acos(std::clamp(uy, -1.0f, 1.0f)) * 57.29578f), (nowMs - d.bornMs) / 1000.0, 10);
                            ph.printTouching(d.phys, 0.05f, 12);
                            std::fflush(stdout);
                        }
                    }
                }
                if (rawFell && d.hitT0 > -1e8 && uy <= kRawHitTilt) {
                    // (a hit seen holds -- see above)
                } else if (uy > tiltUp && !rawTurnHit) {
                    d.fellPeak = 0.0f;
                    d.hitT0 = -1e9;
                } else if (rawTurnHit) {
                    if (d.hitT0 < -1e8) d.hitT0 = nowMs;
                } else {
                    if (down > d.fellPeak) d.fellPeak = down;
                    bool arrested = d.fellPeak > hitVy &&
                                    down < d.fellPeak * kFellHitFrac;
                    // (...and ON THE GROUND -- user 2026-09-19: "the fellen tree should break upon impact with the terrain".
                    //  The raw fall's second test broke at 62 degrees, still going over -- a neighbour's crown, or the butt
                    //  kicking off its stump, checked it. Down is its centre of mass within kRawLandM of the ground under it:
                    //  a tree lying on its side, crown and all)
                    if (arrested && rawFell) {
                        constexpr float kRawLandM = 4.0f;
                        Vec3 cm{0, 0, 0};
                        if (ph.centreOfMass(d.phys, &cm) && cm.y - terrainAt(cm.x, cm.z) > kRawLandM) arrested = false;
                    }
                    if (!arrested) d.hitT0 = -1e9;
                    else if (d.hitT0 < -1e8) d.hitT0 = nowMs;
                }
                // -- ...AND GOING QUIET, WHICH IS ONLY THE FALLBACK ----
                //
                // For a tree that never falls fast enough to arm the test
                // above -- one cut flush with the ground has nothing to
                // drop and topples without ever leaving its own footprint.
                const bool moving =
                    got && (lv.x * lv.x + lv.y * lv.y + lv.z * lv.z >
                                kFellCalmLin * kFellCalmLin ||
                            av.x * av.x + av.y * av.y + av.z * av.z >
                                kFellCalmAng * kFellCalmAng);
                if (moving || d.tipArmed || d.calmT0 < -1e8) d.calmT0 = nowMs;
                const double age = nowMs - d.bornMs;
                // (raw: ON the step the hit is read -- the blow turns a rigid pole's fall into spin inside ONE step, and two
                //  more of it handed the butt's pieces 20 m/s, user 2026-12-07)
                bool byHit = d.hitT0 > -1e8 && nowMs - d.hitT0 > (rawFell ? -1.0 : kFellHitMs);
                // -- A RAW TREE BREAKS ONCE IT HAS COME TO REST FROM ITS HIT, NOT IN THE MIDDLE OF IT (user 2026-12-07:
                //    "that tree just froze at the end again" / "the tree should never freeze") ----------------------
                // Traced: a 28 m fir struck a rise at 73 degrees and broke 130 ms later, mid-bounce -- 4 m/s and turning
                // -- and whatever its pieces were handed, the swap showed: the bounce's spin flung the butt's pieces (the
                // launch), the fall's speed drove them all into the ground at once (the freeze). Whole, it bounces, rolls
                // and stops as the solver has it; it breaks when it has (0.5 m/s, 0.3 rad/s -- as on Jolt), 0.4 s after the
                // hit at the least and 2.5 s at the most, and its pieces carry what little it is still doing
                if (false && rawFell && d.hitT0 > -1e8) {   // (OFF the same morning: the rest before the break read as a freeze -- "tree still froze at the end before breaking")
                    const bool still = got && lv.x * lv.x + lv.y * lv.y + lv.z * lv.z < 0.25f &&
                                       av.x * av.x + av.y * av.y + av.z * av.z < 0.09f;
                    byHit = (nowMs - d.hitT0 > 400.0 && still) || nowMs - d.hitT0 > 2500.0;
                }
                // -- ...AND IT HAS TO BE DOWN ----------------------
                //
                // (user 2026-09-19: "sometimes the tree breaks into chunks
                //  too early ... the fellen tree should break upon impact
                //  with the terrain.")
                //
                // `byCalm` asked two questions -- is it a second old, has
                // it been still for four hundred milliseconds -- and NOT
                // the one that matters, which is whether it has fallen. A
                // trunk that hangs up on its neighbour, or that is cut and
                // merely settles back onto its own stump, satisfies both
                // within 1.3 seconds while it is still standing in the air.
                // That is the early break.
                //
                // uy is the trunk's own +Y and the tilt test above already
                // computes it: over kFellTiltUp the tree is still upright
                // and every other branch here treats it as not yet fallen.
                // The quiet fallback now agrees with them.
                //
                // THE BACKSTOP KEEPS ITS OWN RULE. byTime is there for the
                // cases nothing else catches -- a tree wedged upright for
                // twenty seconds is not going to fall, and leaving it whole
                // forever is worse than breaking it where it stands.
                const bool over = uy <= kFellTiltUp;
                const bool byCalm =
                    over && age > kFellMinMs && nowMs - d.calmT0 > kFellCalmMs;
                const bool byTime = age > kFellBreakMs;
                // -- AND THE CLOCK IS WHAT ACTUALLY DECIDES -- see
                //    kBreakAfterMs ------------------------------------
                //
                // The three readings above are KEPT AND STILL COMPUTED,
                // and they are the report rather than the trigger now:
                // `fellWhy_` is the only thing that can tell a tree that
                // broke where it landed from one that broke standing in
                // the air, and --fell-test reads it. Deleting them would
                // cost the diagnosis and save nothing -- this is four
                // floats of arithmetic on a body that breaks once.
                // -- ...AND THE CLOCK IS FOR THE THINGS THAT FALL -------
                //
                // "Everything that breaks from the static terrain" is the
                // ask, and a felled tree, a severed hillside and a chunk
                // off a boulder are all that -- they come loose, they
                // fall, and five seconds later they break up.
                //
                // A CUT PLANT IS NOT ONE OF THOSE, and --wheat-test said
                // so the moment the clock went in: the sheaves used to
                // appear about a second after the swing and now appeared
                // five seconds after it, so the "still there a second
                // later" check went from 64 pieces to 1. Nothing was
                // broken -- the pieces had simply not been made yet -- but
                // standing over harvested wheat for five seconds waiting
                // for it to become pickable is a worse answer than the one
                // this replaced, and the wheat break has already been
                // reported four times.
                //
                // So the soft bodies -- wheat, mushrooms, a carcass --
                // keep the prompt trigger, which was never the unreliable
                // one: they have nothing to fall, so "it went quiet" fires
                // for them at once and always has. Said out loud because
                // it is narrower than the words of the ask.
                const bool falls = wood || severed;
                // ON JOLT A HINGED TREE BREAKS WHEN IT HITS, measured off its own fall (byHit: the drop arrested), or
                // once it lies over and still (byCalm) -- not on a clock. (world_shatter's onTheClock holds its pieces
                // until then; kFellBreakMs stays the backstop for one hung up for good.)
                // (...AND ON PHYSX UNDER V2_RAW_PHYSICS -- physics.bat, user 2026-11-28: "the 5-second break clock is scripted ...
                //  take care of this as well": a felled tree breaks when its fall is stopped hard, or lies over and still)
                if ((ph.onJolt() || rawPhysics()) && d.felled && d.topples && (byHit || byCalm) && !d.breakNow) {
                    d.breakNow = true;
                    if (fellWhy())
                        std::printf("  fellwhy  JOLT break on %s at %.2f s, fall %.1f m/s\n", byHit ? "impact" : "rest",
                                    age / 1000.0, double(d.fellPeak));
                }
                // -- ...AND ONE BODY DOES NOT WAIT -- see Debris::breakNow.
                //    A stump is born inside the ground it is standing in
                //    and has no floor backstop to hold it there, so five
                //    seconds of lying about is five seconds of sinking.
                // -- STARTED EARLY, SO IT IS READY ON TIME ------------
                //
                // (user 2026-09-22: "the cherry trees seem to be on a
                //  delay", and "make it match the pine forests
                //  physics/chunking mechanics".)
                //
                // THE DELAY WAS THE DRAIN, AND IT SCALED WITH THE TREE.
                // Measured, standing whole after the clock ran out: a pine
                // 300 ms, a small birch 150, a big birch 600, a cherry and
                // an oak 850. Every one of those is the time it takes to
                // BUILD the pieces, and a big tree has twice as many as a
                // pine -- so the woods with the biggest trees were the
                // woods that looked broken, which is exactly the pair that
                // got reported.
                //
                // AND THE FIVE SECONDS BEFORE IT ARE DEAD. The tree is
                // lying there whole, doing nothing, with its voxels
                // settled. So the partition and the drain are moved INTO
                // that window -- started kShatterLeadMs before the clock --
                // and the swap still happens at exactly five seconds, for
                // every tree, whatever its size. The work is the same work;
                // it just happens while nobody is waiting for it.
                const bool byClock = falls
                                         ? (d.breakNow ||
                                            // (...but a SEVERED body that does not go over -- a cut-loose piece of the cabin,
                                            //  a rock -- is on the clock on raw too: user 2026-12-13, "the cabin should break
                                            //  into chunks shortly after it gets seperated from its base, similar to the
                                            //  trees". The spawn's tower came loose whole, stood 1.6 deg over, never broke.)
                                            ((!(rawPhysics() && d.felled) || d.topples || d.severed) &&   // (raw: no clock for a felled tree -- above;
                                             // ...but a raw tree going over has its pieces BUILT at once, as everywhere else, and
                                             // HELD until it hits (world_shatter's onTheClock) -- so the swap is the step it hits)
                                             age > kBreakAfterMs - kShatterLeadMs))
                                         : (byHit || byCalm || byTime);
                if (byClock && !d.noBreak) {
                    // WHAT THE TREE WAS DOING WHEN THE CLOCK RAN OUT.
                    // A tree that broke on IMPACT and one that sat there
                    // wedged look identical from outside, and only the
                    // second is the report this answers. v1 keeps the
                    // same tap for the same reason.
                    fellWhy_ = byHit ? "impact" : (byCalm ? "it went quiet"
                                                         : (byTime ? "backstop" : "5 s"));
                    // A REFUSAL IS A WAIT, NOT A FAILURE. shatterFelled
                    // returns 0 when there is no room for the pieces; the
                    // dwell is restarted so it is asked again rather than
                    // every frame, and the tree stays whole in the meantime.
                    {
                        // -- AND THIS IS A SUBMIT NOW, NOT THE WORK ----
                        //
                        // The phase report used to be printed here, around
                        // a call that did all 175 ms of it. It is in
                        // pumpShatter now, because timing this call would
                        // measure a memcpy: what it does is copy the volume
                        // and hand it to a thread. See shatterFelled.
                        //
                        // A NON-ZERO RETURN STILL MEANS "DO NOT ASK AGAIN",
                        // which is the only thing this branch ever read out
                        // of it -- it means "accepted" rather than
                        // "finished" now, and `noBreak` is set either way.
                        const auto st0 = std::chrono::steady_clock::now();
                        const int made = shatterFelled(ph, i, nowMs);
                        const double sms = std::chrono::duration<double, std::milli>(
                                               std::chrono::steady_clock::now() - st0)
                                               .count();
                        if (made > 0 && sms > shatterSubmitMs_) {
                            shatterSubmitMs_ = sms;
                            std::printf("  shatter  submit %.1f ms (the volume copy)\n", sms);
                            std::fflush(stdout);
                        }
                        // -- ...AND IT IS STILL DRAWN THIS FRAME ------------
                        //
                        // (user 2026-09-22: "everytime I hit the tree as it
                        //  is falling, it flickers".)
                        //
                        // This `continue` used to skip the publish at the
                        // bottom of the loop, and on its own that was
                        // harmless: last frame's instance was still in the
                        // array. Not on a frame that REBUILT the top level
                        // -- rebuildTlas writes every debris slot back to
                        // mask 0 and trusts this loop to show each one again
                        // -- and a hit on a falling trunk is exactly that
                        // frame: the re-mesh rebuilds, and the hit cancels
                        // the tree's in-flight pieces (cancelShatter), which
                        // lifts noBreak, which brings it straight back here
                        // to submit again. So the trunk was the one body not
                        // re-shown, for one frame per blow. Captured with
                        // --fell-live V2_FELL_LIVE_SHOTS: the frame after a
                        // hit had no tree in it at all.
                        if (made > 0) {
                            setDebrisInstance(i, d.pos, d.quat);
                            continue;
                        }
                    }
                    d.calmT0 = nowMs;
                    d.hitT0 = -1e9;
                }
            }
            // THE BACKSTOP THAT WAS HERE BEFORE, AND THE TRACE IS WHY NOT.
            //
            // There was one: six points down the trunk axis, lift the body
            // if the worst of them was far enough under the terrain. It was
            // measuring the body's ORIGIN, and for a felled tree that is the
            // model's base corner -- which sits well BELOW the ground by
            // construction, because the collider starts at the CUT and the
            // cut is over a metre up the trunk. So a tree that had landed
            // perfectly looked, to the backstop, like one that had sunk, and
            // it was hoisted back into the air.
            //
            // Headless trace (App::runFellTest), 60 Hz, a felled pine:
            //
            //      400 ms   y 29.96   falling at 4.0 m/s
            //      500 ms   y 29.93   LANDED -- spin damped 0.23 -> 0.06
            //     1000 ms   y 31.24   lifted 1.4 m, falling again
            //     1500 ms   y 31.28   ...and again, every half second
            //
            // That sawtooth IS "it bobs up and down in place". The ground
            // height field catches the tree perfectly well on its own -- the
            // landing at 500 ms is it doing exactly that -- and what the
            // tree needed was to be left alone.
        }

        dpLap(dpB);
        // ---- and then it comes to you ---------------------------------
        //
        // ...UNLESS IT IS A MUSHROOM, WHICH IS THE ONE THING HERE THAT IS
        // SMALL AND STILL SCENERY. This is the whole of "when cutting the
        // mushroom from the static terrain it just flies": a severed cap is
        // a couple of hundred voxels, comfortably under kAbsorbSize, so it
        // fell correctly for half a second and was then made KINEMATIC and
        // flown into the player's hands on a curve. Nothing was wrong with
        // the fall -- what looked like broken physics was the collect.
        //
        // A felled tree is excluded on the same grounds and by the flag
        // beside this one; see kDebrisSoft for why a mushroom needs its own
        // rather than borrowing `felled`, which also means KIND_TREE
        // shading and a mesh whose shades are NOT resolved per voxel.
        // ...AND IT HAS TO BE WITHIN REACH, IF THIS ONE WAS GIVEN A REACH.
        //
        // (user 2026-09-15: "dont have the chipped chunk caused by the
        // arrow get absorbed by the player. only when the player is close
        // enough to absorbe the chunk".)
        //
        // THERE WAS NO DISTANCE TEST HERE AT ALL, and until the arrow
        // there was no need of one: every chip in the game was made by a
        // tool, and swinging a tool puts you beside what you hit. A shaft
        // is the first thing that can knock a piece off something across
        // the clearing, and the piece flew the whole way back.
        //
        // HORIZONTAL, so standing on a ledge above a chip does not put it
        // out of reach -- the player's eye is 1.6 m over their feet and the
        // reach was 1.6 m when this was written, which made a chip at your
        // toes a borderline case measured in 3D. See kArrowAbsorbM.
        const float adx = d.pos.x - eye.x, adz = d.pos.z - eye.z;
        bool inReach = d.absorbR >= kAbsorbAnywhere ||
                       (d.absorbR >= 0.0f &&
                        adx * adx + adz * adz <= d.absorbR * d.absorbR);
        // (NOT WHILE THE PLAYER IS DEAD -- absorbPaused: their own meat stays where they broke apart)
        inReach = inReach && !absorbPaused;
        // (a kill's meat: the tree's reach, and taken the moment its pop LANDS -- user 2026-10-13: "they need to get
        //  absorbed by the player quicker, just like the tree chunks"; see World::spawnCorpsePiece)
        // ...AND NOW AS A TREE'S PIECE IS, landed or not (user 2026-10-13: "halve the time it takes for the chunks to be
        // absorbed ... the tree absorption speed is perfect. have the meat match the trees mechanics"): it waited to
        // LAND first and then kAbsorbWaitMs -- about twice a tree piece's. Now kAbsorbWaitMs after its birth, in reach.
        if (d.meat) inReach = inReach && !std::getenv("V2_MEAT_PROBE");
        // ...NOR IN A LEVEL (user 2026-11-10: "dont let the player pick up the meat chunks on fps.bat"): a fight's meat
        // lies where it fell and sinks away (retireMeatOlderThan)
        if (d.meat && level_) inReach = false;
        // ...AND SIZE MUST NOT REFUSE A PIECE OF A TREE YOU FELLED. See
        // Debris::loot, which is the whole of that exemption.
        const bool carryable = d.voxels <= kAbsorbSize || d.loot;
        // ...OR THE BOT'S, if the player is not taking it (see botCollect): wood within a felled tree's reach of him
        bool toBot = false;
        if (botCollect && !inReach && !d.absorbing && (d.takesAs == kDebrisWood || d.takesAs == kDebrisStone) && !d.meat) {
            const float bdx = d.pos.x - botCollectAt.x, bdz = d.pos.z - botCollectAt.z;
            toBot = bdx * bdx + bdz * bdz <= kFellLootReachM * kFellLootReachM;
        }
        // ...AND NOT WHILE IT IS STILL UNSEEN. A shatter's pieces are built
        // hidden and held kinematic until revealShatter shows the whole
        // batch at once (see Debris::unseen). Absorbing one in that window
        // flies an invisible body to the player and retires it out from
        // under the reveal, which is a retired slot the reveal then writes
        // to. The half-second kAbsorbWaitMs used to hide this; absorbNow
        // waives that wait, so the real condition has to be said.
        if (!d.absorbing && !d.unseen && (inReach || toBot) && !d.felled && !d.scenery && carryable &&
            nowMs - d.bornMs > (d.absorbNow ? 0.0 : kAbsorbWaitMs)) {
            // ON JOLT IT IS DRAWN IN BY A FORCE, NOT FLOWN ON A CURVE (user 2026-11-26: "nothing is scripted" -- the flight
            // below is a scripted curve; taken where it lay instead, it VANISHED: 2026-11-28 "when I absorb items, they
            // dissapear instead of smoothly levitating to the player" -> "I want a raw implementation again" -> v2_edit_004,
            // "the chunks are still dissapearing"): the piece stays a dynamic body the solver moves, and only FORCES act on
            // it -- a field round the chest (see the absorbing block below): a spring toward it, damping, and its weight held
            // up. No pose, no velocity is ever set; it is credited when it arrives
            if (ph.onJolt()) {
                thawAt(d.pos, maxf(d.halfM[0], maxf(d.halfM[1], d.halfM[2])));
                if (d.frozen) { d.frozen = false; --frozenNow_; }
                d.absorbing = true;
                d.toBot = toBot;
                d.absorbT0 = nowMs;
                d.from = d.pos;
                ph.setSimulated(d.phys, true);
                ph.wake(d.phys);
                {   // ([absorb] the first 40 pulls, said -- 2026-11-28 "the absorption mechanic is still absent")
                    static int said = 0;
                    if (said++ < 40)
                        std::printf("[absorb] start slot %d: %.2f m off the eye, %.1f kg, state %d (1 asleep 2 kinematic 4 no gravity), felled %d\n",
                                    int(i), double(std::sqrt((d.pos.x - eye.x) * (d.pos.x - eye.x) + (d.pos.y - eye.y) * (d.pos.y - eye.y) +
                                                             (d.pos.z - eye.z) * (d.pos.z - eye.z))),
                                    double(ph.massOf(d.phys)), ph.stateOf(d.phys), int(d.felled)), std::fflush(stdout);
                }
                continue;
            }
            d.absorbing = true;
            d.toBot = toBot;
            d.absorbT0 = nowMs;
            d.from = d.pos;
            // BACK IN THE SIMULATION FIRST -- a shatter piece can be
            // collected on the frame it is shown, while it is still waiting
            // its turn in wake_ with simulation disabled, and a kinematic
            // body the solver is not running cannot be flown. See
            // Physics::setPose, which is where that used to crash.
            ph.setSimulated(d.phys, true);
            // ...AND WHAT WAS LYING ON IT MUST BE FREE TO FALL -- see
            // kFreezeAfterMs. It is kinematic from here either way.
            thawAt(d.pos, maxf(d.halfM[0], maxf(d.halfM[1], d.halfM[2])));
            if (d.frozen) { d.frozen = false; --frozenNow_; }
            // The solver stops owning it. It is on a curve now, not in a
            // fall, and the two would argue.
            ph.makeKinematic(d.phys);
            // -- ...AND IT STOPS TOUCHING ANYTHING (2026-09-23) ----------
            //
            // (user: "when cutting a mushroom down from its stem, it gets
            //  slingshot everywhere".)
            //
            // A KINEMATIC BODY IS NOT A GHOST -- the shatter learned this
            // as "the shake" (see Physics::setSimulated) and the absorb had
            // the same bug. PhysX gives a kinematic body infinite mass, so
            // a chip on its curve to the player SHOVED whatever it went
            // through, as hard as it was flying. Every bite of a stem is
            // born in the cut, right under the cap, and flies from there.
            // Measured with --fell-test (V2_FELL_KIND=3): all five bites
            // leaving together threw a 0.7 m cap at 7.3 m/s and flipped it
            // to 164 degrees; at a swing's pace, two in flight shoved it
            // sideways at 1.9 m/s until it fell off its stump.
            //
            // OUT OF THE SIMULATION is the flag that means it: the pose is
            // still set every frame below (setPose teleports a body the
            // solver is not running), and it makes no contacts. The pose
            // it is drawn at is d.pos, which the curve writes, so nothing
            // on screen depends on the solver from here. Not undone: the
            // flight ends in retireDebris, and wake_ skips a body that is
            // absorbing.
            ph.setSimulated(d.phys, false);
        }

        if (d.absorbing && ph.onJolt()) {   // (the field -- see where it began: forces only, the solver flies it)
            ph.poseOf(d.phys, &d.pos, d.quat);
            const Vec3 to = d.toBot ? Vec3{botCollectAt.x, botCollectAt.y - d.halfM[1], botCollectAt.z}
                                    : Vec3{eye.x, eye.y + kAbsorbY - d.halfM[1], eye.z};
            const float tx = to.x - d.pos.x, ty = to.y - d.pos.y, tz = to.z - d.pos.z;
            const float dist = std::sqrt(tx * tx + ty * ty + tz * tz);
            const double flownMs = nowMs - d.absorbT0;
            // (at the chest after it has been SEEN to come -- a swing's chip is born ~1 m off it -- or held up 4 s: taken)
            if ((flownMs > kAbsorbFlyMs * 0.7 && dist < 0.55f + maxf(d.halfM[0], maxf(d.halfM[1], d.halfM[2]))) || flownMs > 4000.0) {
                {
                    static int said = 0;
                    if (said++ < 40)
                        std::printf("[absorb] taken slot %d after %.0f ms, %.2f m off the chest (%s), from %.2f m\n", int(i), flownMs, dist,
                                    flownMs > 4000.0 ? "TIMED OUT" : "arrived",
                                    double(std::sqrt((d.from.x - to.x) * (d.from.x - to.x) + (d.from.y - to.y) * (d.from.y - to.y) +
                                                     (d.from.z - to.z) * (d.from.z - to.z)))), std::fflush(stdout);
                }
                creditAbsorbed(i);
                retireDebris(ph, i);
                continue;
            }
            // A SPRING-DAMPER FIELD: a = k (chest - p) - c v + g up, its pull eased in over 300 ms (it lifts first, then
            // comes), held to kFieldMaxA -- applied as this step's impulse m a dt at the body's centre
            constexpr float kFieldK = 18.0f;        // (1/s^2: ~0.7 s to the chest from a few metres)
            constexpr float kFieldC = 8.5f;         // (1/s: ~critical for k -- it arrives without swinging past)
            constexpr float kFieldMaxA = 60.0f;     // (m/s^2)
            const float ramp = minf(1.0f, float(flownMs / 300.0));
            Vec3 lin{0.0f, 0.0f, 0.0f}, ang{0.0f, 0.0f, 0.0f};
            ph.velocityOf(d.phys, &lin, &ang);
            float ax = ramp * kFieldK * tx - kFieldC * lin.x;
            float ay = ramp * kFieldK * ty - kFieldC * lin.y + kGravity;
            float az = ramp * kFieldK * tz - kFieldC * lin.z;
            const float am = std::sqrt(ax * ax + ay * ay + az * az);
            if (am > kFieldMaxA) ax *= kFieldMaxA / am, ay *= kFieldMaxA / am, az *= kFieldMaxA / am;
            const float mdt = ph.massOf(d.phys) * (debrisDt_ > 0.0f ? debrisDt_ : 1.0f / 60.0f);
            ph.impulseAt(d.phys, Vec3{ax * mdt, ay * mdt, az * mdt}, d.pos);
            // ...AND DRAWN WHERE IT IS (2026-11-28, "the absorption mechanic is still absent": the field flew every piece to
            // the chest -- [absorb] arrived in 0.5-1.2 s -- but this `continue` skipped the instance update at the loop's end,
            // so on screen it stood where it lay and blinked out on arrival)
            {
                const float wq[4] = {d.quat[0], d.quat[1], d.quat[2], d.quat[3]};
                setDebrisInstance(i, d.pos, wq);
            }
            continue;
        }
        if (d.absorbing) {
            const double kk = (nowMs - d.absorbT0) / kAbsorbFlyMs;
            const float k = kk >= 1.0 ? 1.0f : (kk <= 0.0 ? 0.0f : float(kk));
            const float e = k * k * (3.0f - 2.0f * k);   // leaves gently, arrives fast
            const Vec3 to = d.toBot ? Vec3{botCollectAt.x, botCollectAt.y - d.halfM[1], botCollectAt.z}
                                    : Vec3{eye.x, eye.y + kAbsorbY - d.halfM[1], eye.z};
            d.pos.x = d.from.x + (to.x - d.from.x) * e;
            d.pos.y = d.from.y + (to.y - d.from.y) * e + sinf(e * 3.14159265f) * 0.3f;
            d.pos.z = d.from.z + (to.z - d.from.z) * e;
            ph.setPose(d.phys, d.pos, d.quat);
            if (k >= 1.0f) {
                creditAbsorbed(i);   // into the voxel memory, every voxel of it -- see VoxKind
                retireDebris(ph, i);
                continue;
            }
        }
        // ---- ...OR IT RUNS OUT OF TIME -------------------------------
        //
        // A MUSHROOM LASTS AS LONG AS A FELLED TREE. A chip's thirty
        // seconds is the lifetime of something you were going to pick up
        // anyway; a cap is never collected now, so at that figure it would
        // simply blink out of the wood while you stood next to it -- the one
        // complaint this engine has heard more than once.
        //
        // WHAT IT COSTS: one of kDebrisInstances' sixty-four slots for half
        // an hour, and there is no eviction -- a full band means spawnPiece
        // returns -1 and the next thing cut loose does not fall at all. That
        // is the same bargain a felled tree already makes, and a player cuts
        // mushrooms in ones rather than dozens; it is recorded here because
        // the failure would look like NOTHING FLOATS breaking rather than
        // like a full slot table.
        // ---- ...OR IT IS A CORPSE AND THE RED HAS RUN OUT ------------
        //
        // (user 2026-09-15: "when the life is killed, it should stay red
        // while it breaks into peices, then it should dissapear completely
        // as it drops the raw steak as it does currently".)
        //
        // THE PIECES GO WITH THE FLASH, which is v1's own sequence and its
        // own words: "the sparks are the death, so nothing is left behind
        // to collect ... they have been tumbling since the hit, red for as
        // long as HURT ran". Without this the corpse lay in the wood for
        // the full scenery lifetime -- half an hour of grey lumps where an
        // animal used to be, long after the red that explained them.
        //
        // hurtT0 IS THE WHOLE TEST and only a shattered animal has one --
        // see corpseFade, where the same field draws the red. An ordinary
        // chip of stone keeps its sentinel and its thirty seconds.
        // ...AND THEN IT LIES THERE FOR HALF A SECOND -----------------
        //
        // (user 2026-09-15: "have it turn red, split into peices, then rest
        // on the ground for half a second where it then dissapears".)
        //
        // THREE BEATS, NOT TWO. The first cut retired the pieces when the
        // RED ran out, which is 500 ms after the blow -- and 500 ms after
        // the blow they are still in the air, so they blinked out mid-fall
        // and read as an animal going through the floor. The red is the
        // first beat; landing is the second; the half second asked for here
        // is the third and it starts when the tumbling stops.
        //
        // REST IS MEASURED, not timed: a piece thrown off a bank falls
        // further than one dropped on the flat, and waiting a fixed span
        // would catch the first mid-air and leave the second lying. The
        // solver already knows -- see Physics::velocityOf.
        else if (d.hurtT0 > -1e8) {
            // -- A CORPSE IS PLACED ON THE GROUND, NOT DROPPED ON IT -----
            //
            // (user 2026-09-15: "it clips straight through the ground ...
            // then rest on the ground for half a second".)
            //
            // THE SOLVER CANNOT HOLD THESE UP AND THE TRACE SAYS SO. An
            // octant of an animal is frequently a ONE-VOXEL SLAB, and a
            // convex hull that thin cooks to nothing -- so the piece has no
            // collider at all. It does not land: it falls through the
            // world until the backstop in this same function catches it
            // half a metre down, puts it back, and it falls again.
            // Measured, one piece of a rabbit, every frame:
            //
            //     f0   y 37.34  under -0.04  speed 0.33
            //     f10  y 36.98  under +0.32  speed 3.66
            //     f40  y 37.39  under -0.09  speed 0.33
            //     f50  y 37.03  under +0.27  speed 3.66
            //
            // A 0.4 m sawtooth that never decays, a third of a metre of it
            // inside the hillside. That is the clipping, and no amount of
            // waiting for it to "settle" would ever have ended.
            //
            // ...AND IT STAYS A RIGID BODY (user 2026-09-15: "turn the
            // red pecies into rigid bodies. it should obey physics").
            //
            // A previous cut PARKED them: placed on the ground and made
            // kinematic the moment they reached it. That did stop the
            // clipping, and it stopped them being physics -- they landed
            // dead flat wherever they happened to arrive, which is not what
            // a corpse coming apart looks like. The clipping had one cause
            // and it was the BIRTH, not the simulation: see the lift in
            // shatterFlyer. With the pieces born above the ground the
            // solver holds them up by itself and there is nothing here to
            // correct.
            //
            // REST IS MEASURED rather than timed, because a piece thrown
            // off a bank falls further than one dropped on the flat.
            Vec3 lin{0, 0, 0}, ang{0, 0, 0};
            // A BODY THE SOLVER WILL NOT ANSWER FOR IS NOT MOVING -- PhysX
            // puts a settled body to sleep, and asleep is exactly the state
            // this is waiting for.
            const bool got = ph.velocityOf(d.phys, &lin, &ang);
            const bool still =
                !got || lin.x * lin.x + lin.y * lin.y + lin.z * lin.z < 0.25f;
            if (still && d.restT0 < -1e8) d.restT0 = nowMs;
            if (!still) d.restT0 = -1e9;
            // ...AND THE CAP IS WHAT COVERS A PIECE THROWN CLEAR. One that
            // lands on a ledge the terrain query does not describe still
            // goes, half a second late.
            // ...AND THEN IT SINKS AWAY, NOT BLINKS OUT (user 2026-10-06: "have
            // them dissapear smoothly, not instantly"). Out of the solver, as
            // an absorbing piece is, and drawn down into the ground over
            // kCorpseSinkMs, slowly at first; gone when it is under.
            // (user, the same evening: "now theres no red chunks from the life at
            // all" -- half a second on the ground was too short to see them; they
            // now lie there 1.5 s before they go, 3.5 s at most)
            constexpr double kCorpseSinkMs = 1500.0;
            const bool lain = d.restT0 > -1e8 && nowMs - d.restT0 > 1500.0;
            // (ON JOLT IT IS NOT DRAWN DOWN -- a scripted sink, user 2026-11-26 "nothing is scripted": it lies as a rigid
            //  body and goes when its time is up, as every piece does)
            if ((ph.onJolt() || rawPhysics()) && (lain || nowMs - d.hurtT0 > 3500.0)) {   // (raw: despawned, not sunk)
                retireDebris(ph, i);
                continue;
            }
            if (d.sinkT0 < -1e8 && (lain || nowMs - d.hurtT0 > 3500.0)) {
                d.sinkT0 = nowMs;
                d.sinkFrom = d.pos;
                ph.setSimulated(d.phys, false);
            }
            if (d.sinkT0 > -1e8) {
                const double kk = (nowMs - d.sinkT0) / kCorpseSinkMs;
                const float k = kk >= 1.0 ? 1.0f : (kk <= 0.0 ? 0.0f : float(kk));
                const float depth = 2.0f * std::max(d.halfM[0], std::max(d.halfM[1], d.halfM[2])) + 0.15f;
                d.pos = d.sinkFrom;
                d.pos.y -= depth * k * k;
                ph.setPose(d.phys, d.pos, d.quat);
                if (k >= 1.0f) {
                    retireDebris(ph, i);
                    continue;
                }
            }
        }
        // A WHOLE FELLED BODY NEVER EXPIRES (player report 2026-12-13, game.log: the spawn's fire tower, 95,425 voxels cut
        // loose from its beams and stairs, settled 1.6 deg over on what was left, stood -- on raw physics nothing breaks a
        // body that does not fall -- and was retired WHOLE at kFelledLifeMs, 60 s after it came loose: "it disappeared").
        // The minute is for the CHUNKS a break leaves (loot) and for twigs too small to bother breaking; a body too big to
        // carry that never broke is a standing structure, and it stays until it falls, breaks, or the ring leaves it.
        else if (!(d.felled && !d.loot && d.voxels > kAbsorbSize && d.lifeMs <= 0.0) &&
                 nowMs - d.bornMs >
                 (d.lifeMs > 0.0 ? d.lifeMs
                                 : ((d.felled || d.scenery) ? kFelledLifeMs
                                                            : kDebrisLifeMs))) {
            if (nowMs != gExpireFrameMs) gExpireFrameMs = nowMs, gExpireThisFrame = 0;
            bool picked = !ph.onJolt() && !kTopDown;   // (on Jolt or V2_EXPIRE_TOPDOWN: only this frame's highest few -- gExpirePick)
            for (int k = 0; k < gExpirePickN && !picked; ++k) picked = gExpirePick[k] == int(i);
            if (picked) {
                ++gExpireThisFrame;
                retireDebris(ph, i);
                continue;
            }
        }
        // ---- ...OR IT IS OUTSIDE THE RING -----------------------------
        //
        // (user 2026-09-17: "a tree that was felled over never despawns in
        //  the renderer. fix this. have it render within render distance
        //  like everything else.")
        //
        // A FELLED TREE LASTS HALF AN HOUR (kFelledLifeMs) and that was the
        // whole of its lifetime rule -- so a trunk you cut and walked away
        // from stayed in the TLAS, and stayed a PhysX body with a static
        // collision window around it, for the rest of the session. Every
        // other piece of the world is bounded by the chunk ring: walk far
        // enough and the chunk unloads. A debris body was the one thing
        // with no such bound, which is exactly what "never despawns" is.
        //
        // THE SAME DISC THE CHUNKS USE, so "render distance" means one
        // thing here -- see the ring in update(), which is viewChunks of
        // CHUNK_VOX voxels and is a disc rather than a square.
        //
        // HORIZONTAL, because the ring is: a body in a valley below you is
        // not further away in the sense that matters.
        //
        // RETIRED RATHER THAN HIDDEN. The slot table is sixty-four for the
        // whole world and a hidden body still holds one, still holds its
        // triangles and still costs the solver a step. Coming back to where
        // a tree fell and finding it gone is what unloading a chunk already
        // does to everything else standing there.
        {
            const float rdx = d.pos.x - eye.x, rdz = d.pos.z - eye.z;
            const float ring = float(maxi(1, viewChunks)) * float(CHUNK_VOX) * VOXEL_M;
            if (rdx * rdx + rdz * rdz > ring * ring) {
                retireDebris(ph, i);
                continue;
            }
        }

        // NO DRAWN SHIVER (user 2026-10-13: "the red meat chunks are still rocking when they are settled on the ground ...
        // the tree chunks work properly when they have settled so mirror that"): a piece on the ground was drawn turning
        // kWobbleRad about its own axis at 3.3 Hz for as long as it lay there -- every chip, meat chunk and loose body
        // but a tree's pieces (sharesWin) and the scenery. Gone: every body is drawn exactly where the solver has it.
        const float wq[4] = {d.quat[0], d.quat[1], d.quat[2], d.quat[3]};
        setDebrisInstance(i, d.pos, wq);
        dpLap(dpRest);
    }
    if (dprof) {
        const double tot = std::chrono::duration<double, std::milli>(DpClock::now() - dpT0).count();
        if (tot > 10.0)
            std::printf("  dprof    %d live: %.1f ms  (pose..lean %.1f  windows %.1f  floor..rest-test %.1f  "
                        "absorb..instance %.1f)  share %d: %.1f  cube %d: %.1f\n",
                        dpN, tot, dpA, dpWin, dpB, dpRest, dpShareN, dpShare, dpCubeN, dpCube);
    }
}

bool World::toppleShape(const std::vector<uint8_t> &v, int sx, int sy, int sz,
                            float *ratio) {
    *ratio = 0.0f;
    int yLo = -1;
    long n = 0;
    double sumY = 0.0;
    const size_t plane = size_t(sx) * size_t(sz);
    for (int y = 0; y < sy; ++y) {
        const uint8_t *row = v.data() + size_t(y) * plane;
        for (size_t i = 0; i < plane; ++i) {
            if (row[i] == mat::AIR) continue;
            if (yLo < 0) yLo = y;
            ++n;
            sumY += double(y) + 0.5;
        }
    }
    if (n == 0) return false;
    int x0 = sx, x1 = -1, z0 = sz, z1 = -1;
    for (int y = yLo; y < mini(sy, yLo + kToppleFootRows); ++y)
        for (int z = 0; z < sz; ++z)
            for (int x = 0; x < sx; ++x) {
                if (v[size_t(x) + size_t(z) * size_t(sx) + size_t(y) * plane] == mat::AIR)
                    continue;
                x0 = mini(x0, x); x1 = maxi(x1, x);
                z0 = mini(z0, z); z1 = maxi(z1, z);
            }
    const float half = maxf(0.5f * VOXEL_M, 0.25f * float((x1 - x0 + 1) + (z1 - z0 + 1)) * VOXEL_M);
    const float comH = float(sumY / double(n) - double(yLo)) * VOXEL_M;
    *ratio = comH / half;
    return *ratio > kToppleRatio;
}

bool World::toppleShapeIx(const std::vector<uint32_t> &ix, int sx, int sz, float *ratio, const float *bole) {
    *ratio = 0.0f;
    if (ix.empty()) return false;
    const size_t plane = size_t(sx) * size_t(sz);
    auto inBole = [&](uint32_t i, int y) {
        if (!bole) return true;
        const int r = int(i - size_t(y) * plane);
        const float dx = float(r % sx) + 0.5f - bole[0], dz = float(r / sx) + 0.5f - bole[1];
        return dx * dx + dz * dz <= bole[2];
    };
    // the foot: the lowest row -- of the bole's voxels, when there is a bole (else the lowest of all, as before)
    int yLo = int(ix.front() / plane);
    if (bole) {
        int lo = INT_MAX;
        for (const uint32_t i : ix) {
            const int y = int(i / plane);
            if (y < lo && inBole(i, y)) lo = y;
        }
        if (lo == INT_MAX) bole = nullptr;   // (no trunk in what falls: the old rule)
        else yLo = lo;
    }
    double sumY = 0.0;
    int x0 = sx, x1 = -1, z0 = sz, z1 = -1;
    for (const uint32_t i : ix) {
        const int y = int(i / plane);
        sumY += double(y) + 0.5;
        if (y < yLo || y >= yLo + kToppleFootRows || !inBole(i, y)) continue;
        const int r = int(i - size_t(y) * plane);
        const int z = r / sx, x = r - z * sx;
        x0 = mini(x0, x); x1 = maxi(x1, x);
        z0 = mini(z0, z); z1 = maxi(z1, z);
    }
    if (x1 < x0) return false;
    const float half = maxf(0.5f * VOXEL_M, 0.25f * float((x1 - x0 + 1) + (z1 - z0 + 1)) * VOXEL_M);
    const float comH = float(sumY / double(ix.size()) - double(yLo)) * VOXEL_M;
    *ratio = comH / half;
    return *ratio > kToppleRatio;
}

void World::pumpFellMeshes() {
    // THE SEAM (2026-10-09): no trees or rocks in the world since the terrain went
}

bool World::fellWhole(Physics &ph, const Solid &so, Chunk &c, const ModelTemplate &t,
                   const std::vector<uint8_t> &vol, double nowMs, int chunkVoxHint,
                   bool breakAtOnce) {
    const auto fw0 = std::chrono::steady_clock::now();
    const int sx = t.sx, sy = t.sy, sz = t.sz;
    int x0 = sx, y0 = sy, z0 = sz, x1 = -1, y1 = -1, z1 = -1, solid = 0;
    joinPrep();
    if (const std::vector<uint32_t> *wix = solidIndexOf(t)) {
        // the template's wood, not its box -- see ModelTemplate::solidIx
        const size_t pl = size_t(sx) * size_t(sz);
        for (const uint32_t si : *wix) {
            if (vol[si] == mat::AIR) continue;
            const int vy = int(si / pl);
            const int vr = int(si - size_t(vy) * pl);
            const int vz = vr / sx, vx = vr - vz * sx;
            ++solid;
            x0 = mini(x0, vx); x1 = maxi(x1, vx);
            y0 = mini(y0, vy); y1 = maxi(y1, vy);
            z0 = mini(z0, vz); z1 = maxi(z1, vz);
        }
    } else
        for (int y = 0; y < sy; ++y) {
            const uint8_t *row = vol.data() + size_t(y) * size_t(sx) * size_t(sz);
            for (int z = 0; z < sz; ++z)
                for (int x = 0; x < sx; ++x) {
                    if (row[size_t(x) + size_t(z) * size_t(sx)] == mat::AIR) continue;
                    ++solid;
                    x0 = mini(x0, x); x1 = maxi(x1, x);
                    y0 = mini(y0, y); y1 = maxi(y1, y);
                    z0 = mini(z0, z); z1 = maxi(z1, z);
                }
        }
    if (solid == 0) return false;
    const int cx = x1 - x0 + 1, cy = y1 - y0 + 1, cz = z1 - z0 + 1;
    std::vector<uint8_t> box(size_t(cx) * size_t(cy) * size_t(cz), mat::AIR);
    for (int y = 0; y < cy; ++y)
        for (int z = 0; z < cz; ++z)
            for (int x = 0; x < cx; ++x)
                box[size_t(x) + size_t(z) * size_t(cx) + size_t(y) * size_t(cx) * size_t(cz)] =
                    vol[size_t(x + x0) + size_t(z + z0) * size_t(sx) +
                        size_t(y + y0) * size_t(sx) * size_t(sz)];
    // A MIRRORED TREE becomes a body as its flipped voxels under the plain
    // quarter turn -- a quaternion cannot reflect. The crop's corner moves
    // to where x1 lands once flipped. See yawOnlyCorner.
    const bool mirrored = (so.yaw & kYawMirror) != 0;
    if (mirrored) flipVolumeX(box, cx, cy, cz);
    const Vec3 off{float(mirrored ? sx - 1 - x1 : x0) * VOXEL_M, float(y0) * VOXEL_M,
                   float(z0) * VOXEL_M};
    float bodyTx = 0.0f, bodyTz = 0.0f;
    const uint8_t bodyYaw = yawOnlyCorner(so, float(sx) * VOXEL_M, &bodyTx, &bodyTz);

    int slot = -1;
    for (int i = 0; i < kDebrisInstances; ++i)
        if (!debris_[i].live) { slot = i; break; }
    if (slot < 0) return false;
    // THE SAME TARGET fellTree works out -- see Debris::chunkVox.
    const int wholeK = maxi(2, mini((solid + kFellChunkVox - 1) / kFellChunkVox,
                                    kFellSlotsShare));
    const int wholeCap =
        chunkVoxHint > 0
            ? mini(chunkVoxHint, maxi(kStumpMinVox, solid / kStumpPieces))
            : maxi(kFellChunkVox, (solid + wholeK - 1) / wholeK);

    const VoxMesh mesh = meshVolume(box, cx, cy, cz, VOXEL_M);
    if (mesh.triCount() == 0) return false;
    Blas blas = recordLooseBuild(mesh);
    if (!blas.valid()) return false;
    // WHAT IT IS MADE OF decides which TOOL cuts it -- see fellTree. It no
    // longer decides anything about how it comes down.
    const bool fleshy = so.modelKind == 3 || so.modelKind == 7 || so.modelKind == 8 || so.modelKind == 9;
    const uint8_t takes = so.modelKind == 0 ? uint8_t(kDebrisWood)
                          : fleshy          ? uint8_t(kDebrisSoft)
                                            : uint8_t(kDebrisStone);
    // LEAVES HOLD NOTHING UP -- unless leaves are all there is. See fellTree.
    bool leafRule = false;
    for (uint8_t mv : box)
        if (mv != mat::AIR && !palette.isFoliage(mv)) { leafRule = true; break; }
    float wholeRatio = 0.0f;
    const bool topples = toppleShape(box, cx, cy, cz, &wholeRatio);
    // THE COLLIDER, fellTree's search on the crop: the same cells, the same
    // wood-or-dense-crown rule, the grid shifted to where the crop sits.
    float cell = kFellCellM;
    for (int tries = 0; tries < 6; ++tries) {
        const int q = maxi(1, int(cell / VOXEL_M + 0.5f));
        const int gx = (cx + q - 1) / q, gy = (cy + q - 1) / q, gz = (cz + q - 1) / q;
        const int need = maxi(1, int(float(q * q * q) * kFellFillFrac));
        const int needAny = leafRule ? maxi(1, int(float(q * q * q) * kFellCrownFrac)) : need;
        greedyBoxes(
            gx, gy, gz, off, cell,
            [&](int i, int j, int k) {
                int wood = 0, any = 0;
                for (int b2 = 0; b2 < q; ++b2)
                    for (int a2 = 0; a2 < q; ++a2)
                        for (int e2 = 0; e2 < q; ++e2) {
                            const int x = i * q + e2, y = j * q + b2, z = k * q + a2;
                            if (x >= cx || y >= cy || z >= cz) continue;
                            const uint8_t mv = box[size_t(x) + size_t(z) * size_t(cx) +
                                                   size_t(y) * size_t(cx) * size_t(cz)];
                            if (mv == mat::AIR) continue;
                            ++any;
                            if (!(leafRule && palette.isFoliage(mv))) ++wood;
                            if (wood >= need || any >= needAny) return true;
                        }
                return false;
            },
            &winBoxes_, kFellMaxBoxes * 4);
        // TOO COARSE TO HOLD A SMALL STUMP: halve, as makeLooseBody does.
        if (winBoxes_.empty() && cell > VOXEL_M * 1.01f) { cell *= 0.5f; continue; }
        if (winBoxes_.size() <= kFellMaxBoxes) break;
        cell *= 1.5f;
    }
    if (winBoxes_.empty()) {
        retireLoose(std::move(blas), TriPool::kInvalid, 0);
        return false;
    }
    const float yawRad = float(bodyYaw) * 1.57079633f;
    const float density = takes == kDebrisWood ? kTimberDensity : densityOfTakes(takes);
    const int phys = ph.addCompoundBody(winBoxes_.data(), int(winBoxes_.size()),
                                        Vec3{bodyTx, so.baseY, bodyTz}, yawRad, density);
    if (phys < 0) {
        retireLoose(std::move(blas), TriPool::kInvalid, 0);
        return false;
    }
    {
        // EVERY BODY WEIGHS WHAT ITS BOXES WEIGH -- see fellTree.
        double logVol = 0.0;
        for (const VoxBox &b : winBoxes_) logVol += 8.0 * double(b.hx) * b.hy * b.hz;
        ph.setBodyMass(phys, maxf(50.0f, float(logVol * density)));
    }
    ph.stopBody(phys);
    ph.markFelled(phys, true);   // it ignores the other bodies' windows of trees -- see v2FelledVsTrees

    Debris &d = debris_[slot];
    d = Debris{};
    d.live = true;
    d.felled = true;
    d.chunkVox = wholeCap;
    d.breakNow = breakAtOnce;
    d.boxes = winBoxes_;
    d.phys = phys;
    d.bornMs = nowMs;
    d.lastMs = nowMs;
    d.blas = std::move(blas);
    d.triOffset = pool_.upload(ctx_, mesh.tri);
    d.tris = mesh.tri.size();
    d.tint = c.decorInfo[size_t(so.decorSlot)].tint;
    d.voxels = cx * cy * cz;   // the box, as fellTree records it
    d.vox = std::move(box);
    d.vsx = cx;
    d.vsy = cy;
    d.vsz = cz;
    d.takesAs = takes;
    d.matBase = t.matBase;   // its own colours -- see spawnDebris
    // THE SAME SHAPE RULE AS A CUT -- see Debris::topples. No swing, so no
    // hinge and the default lean axis, exactly as before; what changed is
    // that a squat body is no longer pushed (and lifted) at all.
    d.topples = topples;
    d.halfM[0] = 0.5f * float(cx) * VOXEL_M;
    d.halfM[1] = 0.5f * float(cy) * VOXEL_M;
    d.halfM[2] = 0.5f * float(cz) * VOXEL_M;
    d.originOff = off;
    d.pos = Vec3{bodyTx, so.baseY, bodyTz};
    d.quat[0] = 0.0f;
    d.quat[1] = std::sin(yawRad * 0.5f);
    d.quat[2] = 0.0f;
    d.quat[3] = std::cos(yawRad * 0.5f);
    d.winCentre = d.pos;
    dropHangers(c, so, t);   // whatever hangs inside it, whatever it is

    // NOTHING IS LEFT STANDING. The placement's own record goes to all air
    // at its full size -- other code indexes it by the model's dimensions --
    // and the instance and its collider go.
    const std::pair<long long, int> key{so.ownerChunk, int(so.decorSlot)};
    auto dit = damaged_.find(key);
    if (dit == damaged_.end()) dit = damaged_.emplace(key, Damaged{}).first;
    Damaged &dm = dit->second;
    dm.vol.assign(size_t(sx) * size_t(sy) * size_t(sz), mat::AIR);
    ++dm.seq;
    dm.meshed = dm.seq;
    c.decorDesc[size_t(so.decorSlot)].instanceMask = 0;
    dropSolid(c, so);
    markFelled(c, so.ownerChunk, int(so.decorSlot));
    {
        Vec3 lo{0, 0, 0}, hi{0, 0, 0};
        if (ph.boundsOf(phys, &lo, &hi)) {
            d.winLo = Vec3{lo.x - kStaticPadM, lo.y - kStaticPadM, lo.z - kStaticPadM};
            d.winHi = Vec3{hi.x + kStaticPadM, hi.y + kStaticPadM, hi.z + kStaticPadM};
            winCrownBody_ = (rawPhysics() && d.felled && d.topples) ? phys : -1;   // (appendCrownBoxes)
            d.window = buildSolidWindow(ph, d.winLo, d.winHi, d.felled, /*reachGround=*/true, &d.winLo);
            winCrownBody_ = -1;
        }
    }
    if (!breakAtOnce && fellSounds_.size() < 32) {
        FellSound fs;
        fs.at = Vec3{so.cx, so.top > so.baseY ? so.baseY + 1.5f : so.top, so.cz};
        fs.heightM = float(sy) * VOXEL_M, fs.born = nowMs, fs.slot = slot;
        fellSounds_.push_back(fs);
        if (thudWatch_.size() < 32) {
            ThudWatch tw;
            tw.born = fs.born, tw.slot = fs.slot, tw.heightM = fs.heightM;
            thudWatch_.push_back(std::move(tw));
        }
    }
    std::printf("  fell     whole, cropped to %d x %d x %d of %d x %d x %d  (%d voxels, "
                "%.1f ms)\n",
                cx, cy, cz, sx, sy, sz, solid,
                std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() -
                                                          fw0).count());
    std::fflush(stdout);
    // -- AND THE BODY IS DRAWN ON THIS FRAME, NOT THE NEXT --------------
    //
    // (user 2026-09-30: "right when the tree falls from being felled it
    //  dissapears very briefly".) The standing instance was just hidden
    //  or swapped for its stump, and the TLAS rebuilt below -- but the
    //  body's own slot was only written by the next updateDebris, so a
    //  fell that landed after it this frame drew NEITHER: one frame with
    //  no tree, which Ray Reconstruction then smears. Written here, both
    //  go in together. (A big one with its mesh still on the worker is
    //  hidden by this, as it should be: the instance still shows it.)
    setDebrisInstance(slot, d.pos, d.quat);
    debrisDirty_ = true;
    rebuildTlas();
    return true;
}

bool World::fellTree(Physics &ph, const Solid &so, const Vec3 &swingDir, double nowMs,
                  bool whole, int chunkVoxHint, bool breakAtOnce) {
    // THE STREAMED WOOD'S TREES (2026-10-11) -- see kStreamTreeOwner
    if (so.ownerChunk == kStreamTreeOwner) return fellStreamTree(ph, so, swingDir, nowMs);
    (void)ph, (void)so, (void)swingDir, (void)nowMs, (void)whole, (void)chunkVoxHint, (void)breakAtOnce;
    // THE SEAM (2026-10-09): no chunk decor since the terrain went
    return false;
}

// A STREAMED KIND'S PRISTINE TEMPLATE: the model as grown (the first worked tree of the kind took a
// copy before its first bite), so v1.6's per-template caches -- the wood index, the sever graph, the
// born-loose count and the born hinge -- serve every tree of that kind
const ModelTemplate *World::streamTemplateFor(int kind) {
    const auto it = streamTemplates_.find(kind);
    return it == streamTemplates_.end() ? nullptr : &it->second;
}

// v1.6's fellTree (32473a32) for a streamed tree: the same sever flood and hinge row decide whether
// the blow cut it through; the same split, wood-only collider (with the bole pass), mass, and the
// hinge armed from the swing to fire when it lands (updateDebris), then the impact shatter into
// pieces you absorb (shatterFelled). The stump stays the tree's own model in its slot, its trunk
// collider cut down to it; nothing left standing and the tree leaves the stream (TreeStream).
// THE FELL'S HEAVY HALF, OFF THE FRAME (2026-10-12, user: "the tree is still hitching right when it starts
// to tilt and fall"): the split into fall and stump, the fall's mesh, its topple test and its wood-only
// collider -- ~10 ms of the 15 the fell's frame still took -- run here, on a worker, from copies (the
// volume, the dense sever map, the palette's foliage table). finishStreamFell builds the rest a frame or
// two later; the tree stands until then (fellPending keeps the axe off it meanwhile).
World::StreamFellJob World::computeStreamFell(StreamFellIn in) {
    StreamFellJob j;
    const auto t0 = std::chrono::steady_clock::now();
    const std::vector<uint8_t> &vol = in.vol;
    const int sx = in.sx, sy = in.sy, sz = in.sz, f = in.sevCell;
    const int nx = (sx + f - 1) / f, nz = (sz + f - 1) / f;
    auto cellIx = [&](int x, int y, int z) {
        return size_t(x / f) + size_t(z / f) * size_t(nx) + size_t(y / f) * size_t(nx) * size_t(nz);
    };
    auto foliage = [&](uint8_t m) { return in.foliage[m] != 0; };
    j.fallVol.assign(vol.size(), mat::AIR), j.stumpVol.assign(vol.size(), mat::AIR);
    auto splitOne = [&](size_t i, int x, int y, int z) {
        const bool stays = in.hingeCut >= 0 ? (y <= in.hingeCut) : (in.seen[cellIx(x, y, z)] != 0);
        if (stays) {
            j.stumpVol[i] = vol[i];
            ++j.stayN;
            j.stumpTop = maxi(j.stumpTop, y);
        } else {
            j.fallVol[i] = vol[i];
            j.fallIx.push_back(uint32_t(i));
            ++j.fallN;
            if (!foliage(vol[i])) j.woodLo = mini(j.woodLo, y), j.woodHi = maxi(j.woodHi, y);
        }
    };
    const size_t pl = size_t(sx) * size_t(sz);
    if (in.hasSix) {
        for (const uint32_t si : in.six) {
            if (vol[si] == mat::AIR) continue;
            const int vy = int(si / pl), vr = int(si - size_t(vy) * pl), vz = vr / sx;
            splitOne(si, vr - vz * sx, vy, vz);
        }
    } else
        for (int y = 0; y < sy; ++y)
            for (int z = 0; z < sz; ++z)
                for (int x = 0; x < sx; ++x) {
                    const size_t i = size_t(x) + size_t(z) * size_t(sx) + size_t(y) * pl;
                    if (vol[i] != mat::AIR) splitOne(i, x, y, z);
                }
    if (j.fallN == 0) return j;
    const auto t1 = std::chrono::steady_clock::now();
    // ---- the falling half, as geometry
    j.fallMesh = meshVolume(j.fallVol, sx, sy, sz, VOXEL_M, false, nullptr, &j.fallIx);
    if (j.fallMesh.triCount() == 0) return j;
    const auto t2 = std::chrono::steady_clock::now();
    // ---- ...and as a collider: its WOOD (leaves hold nothing up), and the bole however thin
    const bool leafRule = j.woodLo <= j.woodHi;
    // ...MEASURED ON THE TRUNK (user 2026-10-21: "this tree never tilted over when cut down" -- a ground-sweeping fir
    // read 2.5, "it stands"): the bole's disc as hingeRow finds it -- what stands within 1.5 m of the model's middle a
    // few rows up its foot, its own area's radius plus two voxels -- so the footing is the cut trunk, not the skirt
    float boleDisc[3] = {0.0f, 0.0f, -1.0f};
    if (sy > 8) {
        const int yb = mini(sy - 1, 7);
        const size_t bpl = size_t(sx) * size_t(sz);
        double ax = 0.0, az = 0.0;
        int an = 0;
        for (int z = 0; z < sz; ++z)
            for (int x = 0; x < sx; ++x) {
                const float ddx = float(x) + 0.5f - 0.5f * float(sx), ddz = float(z) + 0.5f - 0.5f * float(sz);
                if (ddx * ddx + ddz * ddz > 225.0f || vol[size_t(x) + size_t(z) * size_t(sx) + size_t(yb) * bpl] == mat::AIR) continue;
                ax += x + 0.5, az += z + 0.5, ++an;
            }
        if (an > 0) {
            const float r = std::sqrt(float(an) / 3.14159265f) + 2.0f;
            boleDisc[0] = float(ax / an), boleDisc[1] = float(az / an), boleDisc[2] = r * r;
        }
    }
    j.topples = toppleShapeIx(j.fallIx, sx, sz, &j.toppleRatio, boleDisc[2] > 0.0f ? boleDisc : nullptr);
    const int boleTop = j.woodLo <= j.woodHi ? j.woodLo + (j.woodHi - j.woodLo) / 2 : -1;
    // THE COLLIDER REACHES THE CUT (user 2026-10-11: "when the tree tilts, it first clips through the bottom
    // trunk"): v1.6's 1 m let the bole pass sit out a 0.9 m gap on the streamed pines -- --fell-test measured
    // the top dropping 0.9 m with 131 of its voxels inside its stump. Two voxels here (pines and aspens: no
    // oak limbs to blow the box budget, which is what v1.6's metre was for).
    constexpr float kBoleGapM = 0.2f;
    bool bole = false;
    float cell = kFellCellM;
    std::vector<int> cWood, cAnyN;
    std::vector<uint8_t> cAny;
    std::vector<VoxBox> &boxes = j.boxes;
    for (int pass = 0; pass < 2; ++pass) {
        if (pass == 1) {
            if (boxes.empty() || j.woodLo > j.woodHi) break;
            float cLo0 = 1e9f;
            for (const VoxBox &b : boxes) cLo0 = minf(cLo0, b.cy - b.hy);
            if (cLo0 <= float(j.woodLo) * VOXEL_M + kBoleGapM) break;
            bole = true;
            cell = kFellCellM;
        }
        for (int tries = 0; tries < 4; ++tries) {
            const int q = maxi(1, int(cell / VOXEL_M + 0.5f));
            const int cx = (sx + q - 1) / q, cy = (sy + q - 1) / q, cz = (sz + q - 1) / q;
            const int need = maxi(1, int(float(q * q * q) * kFellFillFrac));
            const size_t ncell = size_t(cx) * size_t(cy) * size_t(cz);
            cWood.assign(ncell, 0), cAnyN.assign(ncell, 0), cAny.assign(ncell, 0);
            for (const uint32_t fi : j.fallIx) {
                const int vy = int(fi / pl), vr = int(fi - size_t(vy) * pl), vz = vr / sx, vx = vr - vz * sx;
                const size_t ci = size_t(vx / q) + size_t(vz / q) * size_t(cx) + size_t(vy / q) * size_t(cx) * size_t(cz);
                cAny[ci] |= 1;
                ++cAnyN[ci];
                if (!(leafRule && foliage(j.fallVol[fi]))) {
                    ++cWood[ci];
                    if (vy <= boleTop) cAny[ci] |= 2;
                }
            }
            const int needAny = leafRule ? maxi(1, int(float(q * q * q) * kFellCrownFrac)) : need;
            greedyBoxes(
                cx, cy, cz, Vec3{0.0f, 0.0f, 0.0f}, float(q) * VOXEL_M,   // (q whole voxels -- makeLooseBody's note)
                [&](int i, int jj, int k) {
                    const size_t ci = size_t(i) + size_t(k) * size_t(cx) + size_t(jj) * size_t(cx) * size_t(cz);
                    if (!cAny[ci]) return false;
                    if (bole && (cAny[ci] & 2)) return true;   // the bole
                    return cWood[ci] >= need || cAnyN[ci] >= needAny;
                },
                &boxes, kFellMaxBoxes * 4);
            if (boxes.size() <= kFellMaxBoxes) break;
            cell *= 1.5f;
        }
    }
    // -- THE FRESH JOLT TREES' COLLIDER (user 2026-11-28: "Rewrite from scratch" ... "start" -- the trees on physics.bat
    //    with no hinge and no push; their first --fell-test STOOD: 200 t on a flat cut). What a real tree falls by:
    //    (1) THE NOTCH IS A REAL GAP -- the butt's lowest kExactRows rows voxel for voxel, where the 0.4 m cells filled
    //        the wedge the axe took back in, so the trunk stood on a flat foot; (2) THE CROWN WEIGHS WHAT A CROWN WEIGHS --
    //        its cells are their own boxes, at kCrownDensity (needles and twigs in their bulk), the wood at timber's: the
    //        mass and its centre come out of the boxes (no setBodyMass), ~10-20 t and low, not 200 t over the crown
    static const bool kFresh = (std::getenv("V2_JOLT_TREES_FRESH") && std::atoi(std::getenv("V2_JOLT_TREES_FRESH")) == 1) ||
                               rawPhysics();   // (...and PhysX's trees under V2_RAW_PHYSICS: "do trees have weight?" -- 200 t)
    if (kFresh && !boxes.empty() && boleDisc[2] > 0.0f) {
        constexpr int kExactRows = 5;   // (0.5 m)
        // THE TRUNK BY ITS SHAPE, NOT ITS COLOUR (the first fresh --fell-test: 0 of 102,820 voxels read as foliage -- a
        // streamed tree's needles are in its own table, not the wood's palette, so the whole crown weighed as timber,
        // 200-345 t): the bole's disc at its foot (boleDisc -- centre and radius^2, voxels), followed up the tree a row at
        // a time -- each row's centre the mean of its voxels within that radius of the row below's, so a leaning trunk is
        // followed. Wood = within the radius of its row's centre; the rest -- limbs, twigs, needles -- the crown
        std::vector<std::vector<uint32_t>> rowIx(static_cast<size_t>(sy));
        for (const uint32_t fi : j.fallIx) rowIx[size_t(fi / pl)].push_back(fi);
        std::vector<float> rcx(size_t(sy), boleDisc[0]), rcz(size_t(sy), boleDisc[1]);
        {
            float ccx = boleDisc[0], ccz = boleDisc[1];
            for (int y = 0; y < sy; ++y) {
                double ax = 0.0, az = 0.0;
                int an = 0;
                for (const uint32_t fi : rowIx[size_t(y)]) {
                    const int vr = int(fi - size_t(y) * pl), vz = vr / sx, vx = vr - vz * sx;
                    const float dx = float(vx) + 0.5f - ccx, dz = float(vz) + 0.5f - ccz;
                    if (dx * dx + dz * dz <= boleDisc[2]) ax += vx + 0.5, az += vz + 0.5, ++an;
                }
                if (an > 0) ccx = float(ax / an), ccz = float(az / an);
                rcx[size_t(y)] = ccx, rcz[size_t(y)] = ccz;
            }
        }
        auto isWood = [&](uint32_t fi) {
            const int vy = int(fi / pl), vr = int(fi - size_t(vy) * pl), vz = vr / sx, vx = vr - vz * sx;
            const float dx = float(vx) + 0.5f - rcx[size_t(vy)], dz = float(vz) + 0.5f - rcz[size_t(vy)];
            return dx * dx + dz * dz <= boleDisc[2];
        };
        int yb = INT_MAX;
        for (const uint32_t fi : j.fallIx)
            if (isWood(fi)) yb = mini(yb, int(fi / pl));
        for (const uint32_t fi : j.fallIx) j.trunkVox += isWood(fi) ? 1 : 0;
        j.crownVox = long(j.fallIx.size()) - j.trunkVox;
        if (fellWhy()) {
            const long nWd = j.trunkVox;
            std::printf("  fellwhy  JOLT fresh: trunk %ld voxels (radius %.1f), crown %ld, the trunk's rows from %d%c", nWd,
                        double(std::sqrt(boleDisc[2])), long(j.fallIx.size()) - nWd, yb, 10);
        }
        if (yb != INT_MAX) {
            const int yTop = mini(sy, yb + kExactRows);
            std::vector<VoxBox> exact, wood, crown;
            greedyBoxes(
                sx, yTop - yb, sz, Vec3{0.0f, float(yb) * VOXEL_M, 0.0f}, VOXEL_M,
                [&](int i, int jj, int k) {
                    const size_t vi = size_t(i) + size_t(k) * size_t(sx) + size_t(yb + jj) * pl;
                    return j.fallVol[vi] != mat::AIR && isWood(uint32_t(vi));
                },
                &exact, 4096);
            const int q = maxi(1, int(kFellCellM / VOXEL_M + 0.5f));
            const int cx = (sx + q - 1) / q, cy = (sy + q - 1) / q, cz = (sz + q - 1) / q;
            const size_t ncell = size_t(cx) * size_t(cy) * size_t(cz);
            std::vector<int> nW(ncell, 0), nA(ncell, 0);
            for (const uint32_t fi : j.fallIx) {
                const int vy = int(fi / pl), vr = int(fi - size_t(vy) * pl), vz = vr / sx, vx = vr - vz * sx;
                if (vy < yTop) continue;   // (the exact base has them)
                const size_t ci = size_t(vx / q) + size_t(vz / q) * size_t(cx) + size_t(vy / q) * size_t(cx) * size_t(cz);
                ++nA[ci];
                if (isWood(fi)) ++nW[ci];
            }
            const int needW = maxi(1, int(float(q * q * q) * kFellFillFrac));
            const int needC = maxi(1, int(float(q * q * q) * 0.15f));
            const float yCut = float(yTop) * VOXEL_M;
            auto cellBoxes = [&](bool woodPass, std::vector<VoxBox> *out) {
                greedyBoxes(
                    cx, cy, cz, Vec3{0.0f, 0.0f, 0.0f}, float(q) * VOXEL_M,
                    [&](int i, int jj, int k) {
                        const size_t ci = size_t(i) + size_t(k) * size_t(cx) + size_t(jj) * size_t(cx) * size_t(cz);
                        const bool w = nW[ci] >= needW || (nW[ci] > 0 && nW[ci] * 2 >= nA[ci]);
                        return woodPass ? w : (!w && nA[ci] >= needC);
                    },
                    out, 8192);
                for (VoxBox &b : *out) {   // (nothing of them under the exact base's top: the cell row it shares is cut)
                    const float lo = b.cy - b.hy, hi = b.cy + b.hy;
                    if (lo < yCut && hi > yCut) b.cy = 0.5f * (yCut + hi), b.hy = 0.5f * (hi - yCut);
                }
                out->erase(std::remove_if(out->begin(), out->end(), [&](const VoxBox &b) { return b.cy + b.hy <= yCut + 1e-4f; }),
                           out->end());
            };
            cellBoxes(true, &wood);
            cellBoxes(false, &crown);
            if (!exact.empty() && !wood.empty()) {
                boxes = exact;
                boxes.insert(boxes.end(), wood.begin(), wood.end());
                j.crownFrom = int(boxes.size());
                boxes.insert(boxes.end(), crown.begin(), crown.end());
            }
        }
    }
    const auto t3 = std::chrono::steady_clock::now();
    j.splitMs = std::chrono::duration<double, std::milli>(t1 - t0).count();
    j.meshMs = std::chrono::duration<double, std::milli>(t2 - t1).count();
    j.boxMs = std::chrono::duration<double, std::milli>(t3 - t2).count();
    j.ok = !boxes.empty();
    return j;
}

bool World::fellStreamStump(Physics &ph, int handle, double nowMs, int chunkVoxHint) {
    (void)ph;
    if (fellPending(handle)) return false;   // a fell of it still on the worker: asked again
    auto hit = streamHurt_.find(handle);
    if (hit == streamHurt_.end()) return true;   // its region went out of reach: nothing to break
    StreamHurt &sh = hit->second;
    const ModelTemplate *tp = streamTemplateFor(sh.kind);
    if (!tp || tp->volume.size() != sh.a.a.size()) return true;
    const ModelTemplate &t = *tp;
    bool anyFree = false;
    for (int i = 0; i < kDebrisInstances && !anyFree; ++i) anyFree = !debris_[i].live;
    if (!anyFree) return false;   // no room yet: asked again
    StreamFellIn in;
    in.vol = sh.a.a;
    in.sx = t.sx, in.sy = t.sy, in.sz = t.sz;
    in.sevCell = severCellFor(t.sx, t.sy, t.sz);
    in.hingeCut = -1;
    {   // NOTHING STANDS: a sever map with no cell left on the ground (computeStreamFell's split)
        const int f = in.sevCell;
        in.seen.assign(size_t((t.sx + f - 1) / f) * size_t((t.sy + f - 1) / f) * size_t((t.sz + f - 1) / f), 0);
    }
    if (const std::vector<uint32_t> *six = solidIndexOf(t)) in.six = *six, in.hasSix = true;
    for (int m = 0; m < 256; ++m) in.foliage[size_t(m)] = palette.isFoliage(uint8_t(m)) ? 1 : 0;
    PendingFell p;
    p.handle = handle;
    p.so = sh.stumpSo;
    p.nowMs = nowMs;
    p.wholeCap = chunkVoxHint > 0 ? chunkVoxHint : kFellChunkVox;
    p.stump = true;
    p.job = std::async(std::launch::async, [in = std::move(in)]() mutable { return computeStreamFell(std::move(in)); });
    pendingFells_.push_back(std::move(p));
    std::printf("  fell     streamed tree %d: the stump came away too, breaking with it\n", handle);
    std::fflush(stdout);
    return true;
}

bool World::fellPending(int handle) const {
    for (const PendingFell &p : pendingFells_)
        if (p.handle == handle) return true;
    return false;
}

void World::pumpPendingFells(Physics &ph) {
    for (size_t i = 0; i < pendingFells_.size();) {
        PendingFell &p = pendingFells_[i];
        if (p.job.wait_for(std::chrono::seconds(0)) != std::future_status::ready) { ++i; continue; }
        StreamFellJob j = p.job.get();
        if (fellWhy())
            std::printf("  fellwhy  pending fell %d picked up %.0f ms (wall) / %.0f ms (sim) after it was queued%c", p.handle,
                        msSince(p.queued), lastDebrisMs_ - p.nowMs, 10);
        finishStreamFell(ph, p, j);
        pendingFells_.erase(pendingFells_.begin() + ptrdiff_t(i));
    }
}

bool World::fellStreamTree(Physics &ph, const Solid &so, const Vec3 &swingDir, double nowMs) {
    (void)ph;
    if (!streamTrees.findHandle) return false;
    const int handle = streamTrees.findHandle(int(so.decorSlot));
    if (handle < 0 || fellPending(handle)) return false;
    // ITS STUMP IS ALREADY COMING (user 2026-10-25: "when toppling this tree type... the trunk doesnt break until much
    // later after the top part breaks"): a swing at a stump whose top is still on its way down cut a 2 m piece of trunk
    // off as a fell of its own (run.log: kind 45, 154 voxels), and the queued stump waited on it -- 2.8 s for that piece
    // to break, then 2.2 more for its own: five seconds behind the top, against 17 ms without the stray blow (/fellall
    // 45). Not felled again: it comes away with its top (pumpStumps)
    for (const PendingStump &q : stumpQueue_)
        if (q.chunk == kStreamTreeOwner && q.slot == handle) return false;
    auto hit = streamHurt_.find(handle);
    if (hit == streamHurt_.end()) return false;
    StreamHurt &sh = hit->second;
    const ModelTemplate *tp = streamTemplateFor(sh.kind);
    if (!tp || tp->volume.size() != sh.a.a.size()) return false;
    const ModelTemplate &t = *tp;
    const std::vector<uint8_t> &vol = sh.a.a;
    const auto fw0 = std::chrono::steady_clock::now();

    // -- HAS THIS BLOW CUT IT THROUGH? (v1.6's two questions) --------------------------------------
    const std::vector<uint32_t> *six = solidIndexOf(t);
    const std::shared_ptr<const SeverGraph> sg = severGraphOf(t);
    if (t.bornLoose < 0) {
        looseFraction(t.volume, t.sx, t.sy, t.sz, six, sg);
        t.bornLoose = fell_.sevLooseCells_;
    }
    looseFraction(vol, t.sx, t.sy, t.sz, six, sg);
    const int cut = fell_.sevLooseCells_ - t.bornLoose;
    const int sf = kSeverCell / severCellFor(t.sx, t.sy, t.sz);
    const int minLoose = kMinLooseCells * sf * sf * sf;
    if (t.bornHinge < 0) {
        int r0 = 0, c0 = 0;
        long a0 = 0;
        hingeRow(t.volume, t.sx, t.sy, t.sz, &r0, &c0, &a0, nullptr, nullptr, six);
        t.bornHinge = maxi(1, c0);
    }
    int hr = -1, hc = 0, ho = 0;
    long habove = 0;
    hingeRow(vol, t.sx, t.sy, t.sz, &hr, &hc, &habove, &t.volume, &ho, six, /*bole=*/!so.standable);   // (a tree: its trunk's rows)
    bool hinged = hr >= 0 && habove >= kHingeAboveVox && hc <= maxi(1, int(float(ho) * kHingeFrac));
    // -- UNDER V2_RAW_PHYSICS THE WOOD DECIDES, NOT A COUNT (user 2026-11-28, physics.bat: "implement the blasts stress
    //    solver" -- player/hingestress.h): the trunk's narrowest row's wood is the hinge, each voxel a column of it bonded
    //    to the stump; everything above it is the tree, at its centre of mass. NVIDIA Blast's StressProcessor loads that
    //    with gravity, and the tree goes when the most-pulled column's tension passes kHingeTearPa -- a hinge of the same
    //    size holds where it stands under the weight and tears where the weight hangs past it (the notch's side)
    if (rawPhysics() && hr >= 0 && habove >= kHingeAboveVox) {
        constexpr float kVoxArea = VOXEL_M * VOXEL_M;
        // (BLAST'S FATAL LIMITS, as its ExtStressSolverSettings take them -- green softwood along the grain: it CRUSHES at ~20 MPa,
        //  pulls apart at ~10, shears at ~5. A bond carries its moment as a bend added to its push or pull (calcSolverBondStresses),
        //  so a thin hinge under a 60 t tree fails in compression -- the first test: 1 column left, 270 MPa)
        constexpr float kCrushPa = 20.0e6f, kTearPa = 10.0e6f, kShearPa = 5.0e6f;
        // (EACH TREE ITS OWN WEIGHT -- "make sure each tree has its own weight": its trunk's voxels at its species' green wood,
        //  its crown's at kCrownSolidFrac of it; finishStreamFell weighs the body the same way)
        const int spc = streamTrees.speciesOfKind ? streamTrees.speciesOfKind(int(so.modelIndex)) : -1;
        const float kWoodKg = pinegen::pgGreenDensity(spc) * VOXEL_M * VOXEL_M * VOXEL_M, kCrownKg = kWoodKg * kCrownSolidFrac;
        const size_t pl = size_t(t.sx) * size_t(t.sz);
        // (THE TRUNK'S WOOD ONLY -- hingeRow's own bole: the original model's disc at row 7 within 1.5 m of its middle, its
        //  radius + 2 voxels. The whole row took a fir's low skirt of limbs in too -- 705 "columns", a stance no tree has)
        float bcx = 0.5f * float(t.sx), bcz = 0.5f * float(t.sz), br2 = 1.0e30f;
        if (t.sy > 8) {
            const int yb = mini(t.sy - 1, 7);
            double bx = 0.0, bz = 0.0;
            int bn = 0;
            for (int z = 0; z < t.sz; ++z)
                for (int x = 0; x < t.sx; ++x) {
                    const float ddx = float(x) + 0.5f - 0.5f * float(t.sx), ddz = float(z) + 0.5f - 0.5f * float(t.sz);
                    if (ddx * ddx + ddz * ddz > 225.0f || t.volume[size_t(x) + size_t(z) * size_t(t.sx) + size_t(yb) * pl] == mat::AIR) continue;
                    bx += x + 0.5, bz += z + 0.5, ++bn;
                }
            if (bn > 0) {
                bcx = float(bx / bn), bcz = float(bz / bn);
                const float r = std::sqrt(float(bn) / 3.14159265f) + 2.0f;
                br2 = r * r;
            }
        }
        std::vector<HingeColumn> cols;
        double ax = 0.0, ay = 0.0, az = 0.0, akg = 0.0;
        long an = 0;
        float ccx = bcx, ccz = bcz;   // (the bole's centre, followed up a row at a time -- a leaning trunk is followed)
        for (int y = 0; y < t.sy; ++y) {
            double rx = 0.0, rz = 0.0;
            int rn = 0;
            for (int z = 0; z < t.sz; ++z)
                for (int x = 0; x < t.sx; ++x) {
                    if (vol[size_t(x) + size_t(z) * size_t(t.sx) + size_t(y) * pl] == mat::AIR) continue;
                    const float px = (float(x) + 0.5f) * VOXEL_M, py = (float(y) + 0.5f) * VOXEL_M, pz = (float(z) + 0.5f) * VOXEL_M;
                    const float ddx = float(x) + 0.5f - ccx, ddz = float(z) + 0.5f - ccz;
                    const bool wood = br2 < 1.0e29f && ddx * ddx + ddz * ddz <= br2;
                    if (wood) rx += x + 0.5, rz += z + 0.5, ++rn;
                    if (y == hr) {   // (the hinge's columns by hingeRow's own bole, unmoved -- as it counts them)
                        const float hx = float(x) + 0.5f - bcx, hz = float(z) + 0.5f - bcz;
                        if (hx * hx + hz * hz <= br2) cols.push_back(HingeColumn{Vec3{px, float(y + 1) * VOXEL_M, pz}, kVoxArea});
                    } else if (y > hr) {
                        const double kg = wood ? kWoodKg : kCrownKg;
                        ax += px * kg, ay += py * kg, az += pz * kg, akg += kg, ++an;
                    }
                }
            if (rn > 0) ccx = float(rx / rn), ccz = float(rz / rn);
        }
        if (!cols.empty() && an > 0 && akg > 0.0) {
            Vec3 com{float(ax / akg), float(ay / akg), float(az / akg)};
            {   // (its lean, as its felled body will carry it -- rawLeanOf: the weight that far off the cut, along its own way)
                float ang = 0.0f, dir = 0.0f;
                rawLeanOf(so.cx, so.cz, swingDir, &ang, &dir);
                const float off = std::tan(ang) * std::max(0.0f, com.y - float(hr + 1) * VOXEL_M);
                com.x += std::cos(dir) * off, com.z += std::sin(dir) * off;
            }
            const HingeStress hs = solveHinge(cols, com, float(akg));
            const bool tears = hs.ok && (hs.maxCompressionPa > kCrushPa || hs.maxTensionPa > kTearPa || hs.maxShearPa > kShearPa);
            if (fellWhy())
                std::printf("  hinge    tree %d row %d: %zu columns of trunk wood (of %d, born %d), %.0f t above (centre %.2f %.2f %.2f m) -- tension %.2f MPa, "
                            "compression %.2f, shear %.2f (%d iterations) -> %s%c", handle, hr, cols.size(), hc, ho, akg / 1000.0,
                            double(com.x), double(com.y), double(com.z), double(hs.maxTensionPa) / 1e6, double(hs.maxCompressionPa) / 1e6,
                            double(hs.maxShearPa) / 1e6, hs.iterations, tears ? "TEARS" : "holds", 10);
            hinged = tears;
        }
    }
    // -- A SPRAY OF BITS IS NOT A FELL (user 2026-11-20: "sometimes when a tree falls.. instead of the entire tree
    //    falling... dozens of independent voxels fall" -> "bits fall, tree stands"): a blow that cut a few loose cells
    //    free without taking the trunk down to its quarter -- the car's three bites into a big fir, earth.log: "537 voxels
    //    fall, 12279 stay (cut through)", 51 pieces of 2..3 voxels -- rained slivers while the tree stood. Now a SMALL
    //    loose set (under kSliverFrac of the tree) either takes the tree with it, when the trunk's narrowest row is down to
    //    kSliverHingeFrac of itself (it goes over from there, as a hinge that gave), or, the trunk barely touched, it stays
    //    on the tree (the sever is read on coarse cells: these are bark beside the bite, not wood in the air). A real limb
    //    cut off (kSliverFrac and over) still falls on its own
    {
        constexpr float kSliverFrac = 0.05f, kSliverHingeFrac = 0.6f;
        const bool looseFalls = cut >= minLoose || fell_.sevLooseFrac_ >= kFellFraction;
        if (!hinged && looseFalls && fell_.sevLooseFrac_ < kSliverFrac) {
            if (hr >= 0 && habove >= kHingeAboveVox && hc <= maxi(1, int(float(ho) * kSliverHingeFrac))) {
                hinged = true;
                std::printf("  fell     streamed tree %d: bits cut free with %d of %d of its trunk left -- it goes over%c", handle, hc, ho, 10);
            } else {
                std::printf("  fell     streamed tree %d: bits cut free (%.1f%%) but its trunk holds (%d of %d) -- they stay on it%c", handle,
                            double(fell_.sevLooseFrac_ * 100.0f), hc, ho, 10);
                std::fflush(stdout);
                return false;
            }
        }
    }
    if (fellWhy())
        std::printf("  fellwhy  streamed tree %d: loose cells %d (born %d, cut %d), frac %.3f, hinge row %d count %d above %ld of %d -> %s%c",
                    handle, fell_.sevLooseCells_, t.bornLoose, cut, double(fell_.sevLooseFrac_), hr, hc, habove, ho,
                    (!hinged && cut < minLoose && fell_.sevLooseFrac_ < kFellFraction) ? "STANDS" : "falls", 10);
    if (!hinged && cut < minLoose && fell_.sevLooseFrac_ < kFellFraction) return false;
    sevSeenDense();
    bool anyFree = false;
    for (int i = 0; i < kDebrisInstances && !anyFree; ++i) anyFree = !debris_[i].live;
    if (!anyFree) return false;

    // -- HOW BIG ITS CHUNKS WILL BE, for the whole tree (Debris::chunkVox) --------------------------
    int wholeVox = 0;
    if (six) {
        for (const uint32_t si : *six)
            if (vol[si] != mat::AIR) ++wholeVox;
    } else
        for (uint8_t mv : vol)
            if (mv != mat::AIR) ++wholeVox;
    const int wholeK = maxi(2, mini((wholeVox + kFellChunkVox - 1) / kFellChunkVox, kFellSlotsShare));

    // ---- THE REST ON A WORKER (computeStreamFell), from copies ------------------------------------
    StreamFellIn in;
    in.vol = vol;
    in.sx = t.sx, in.sy = t.sy, in.sz = t.sz;
    in.sevCell = severCellFor(t.sx, t.sy, t.sz);
    in.hingeCut = hinged ? hr : -1;
    if (in.hingeCut < 0) in.seen = fell_.sevSeen_;
    if (six) in.six = *six, in.hasSix = true;   // a copy: the worker owns everything it reads
    for (int m = 0; m < 256; ++m) in.foliage[size_t(m)] = palette.isFoliage(uint8_t(m)) ? 1 : 0;
    PendingFell p;
    p.handle = handle;
    p.so = so;
    p.swingDir = swingDir;
    p.nowMs = nowMs;
    p.hinged = hinged;
    p.wholeCap = maxi(kFellChunkVox, (wholeVox + wholeK - 1) / wholeK);
    p.testMs = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - fw0).count();
    p.job = std::async(std::launch::async, [in = std::move(in)]() mutable { return computeStreamFell(std::move(in)); });
    pendingFells_.push_back(std::move(p));
    return true;
}

// THE FELL'S FRAME HALF (see computeStreamFell): its structure, the body, the stump and the window
bool World::finishStreamFell(Physics &ph, PendingFell &p, StreamFellJob &j) {
    const auto fw0 = std::chrono::steady_clock::now();
    double fwT[4] = {};
    auto fwMark = [&](int k) { fwT[k] = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - fw0).count(); };
    if (!j.ok || j.fallN == 0) return false;
    const int handle = p.handle;
    auto hit = streamHurt_.find(handle);
    if (hit == streamHurt_.end()) return false;
    StreamHurt &sh = hit->second;
    const ModelTemplate *tp = streamTemplateFor(sh.kind);
    if (!tp || tp->volume.size() != j.fallVol.size()) return false;
    const ModelTemplate &t = *tp;
    const Solid &so = p.so;
    int slot = -1;
    for (int i = 0; i < kDebrisInstances; ++i)
        if (!debris_[i].live) { slot = i; break; }
    if (slot < 0) return false;
    float bodyTx = 0.0f, bodyTz = 0.0f;
    const uint8_t bodyYaw = yawOnlyCorner(so, float(t.sx) * VOXEL_M, &bodyTx, &bodyTz);
    // -- A BOULDER'S HALF IS A STONE, NOT A TREE (user 2026-10-13: "when cutting a rock in half, it tilts over. remove
    //    the tilting mechanic from the rocks. have it obey physics. clean up the physics on the rocks") -------------------
    // Everything below is a tree's: the tilt armed from the swing and driven by hand (tipAxis, `felled`), timber's
    // density, a wood-only collider, the shatter into loot when it lands, the stump queued to follow. A rock's piece is
    // none of that -- just a body (makeLooseBody): stone's density, a collider of its own voxels at 10 cm so it sits
    // flush on the cut face it came off, gravity and contacts the only things that move it, and it stays whole.
    if (so.standable) {
        const int sx = t.sx, sy = t.sy, sz = t.sz;
        const size_t pl = size_t(sx) * size_t(sz);
        int lo[3] = {sx, sy, sz}, hi[3] = {-1, -1, -1};
        for (const uint32_t fi : j.fallIx) {
            const int vy = int(fi / pl), vr = int(fi - size_t(vy) * pl), vz = vr / sx, vx = vr - vz * sx;
            const int c[3] = {vx, vy, vz};
            for (int a = 0; a < 3; ++a) lo[a] = mini(lo[a], c[a]), hi[a] = maxi(hi[a], c[a]);
        }
        if (hi[0] < 0) return false;
        const int tx = hi[0] - lo[0] + 1, ty = hi[1] - lo[1] + 1, tz = hi[2] - lo[2] + 1;
        std::vector<uint8_t> piece(size_t(tx) * size_t(ty) * size_t(tz), mat::AIR);
        for (const uint32_t fi : j.fallIx) {
            const int vy = int(fi / pl), vr = int(fi - size_t(vy) * pl), vz = vr / sx, vx = vr - vz * sx;
            piece[size_t(vx - lo[0]) + size_t(vz - lo[2]) * size_t(tx) + size_t(vy - lo[1]) * size_t(tx) * size_t(tz)] = j.fallVol[fi];
        }
        // THE ROCK LOSES THE PIECE FIRST: the body's window (makeLooseBody) is cut from the rock as it is now, and a
        // window holding the piece's own stone would be born around it and throw it
        sh.a.a = std::move(j.stumpVol);
        sh.stumpSo = so;
        sh.stumpTop = -1;   // (no tilt stands on it)
        if (j.stayN > 0) {
            if (sh.meshF.valid()) sh.meshF.get();   // a blow's mesh still out describes the whole rock: dropped
            if (streamTrees.setModel) streamTrees.setModel(handle, -2);   // hidden until the rest's mesh lands
            startStreamMesh(handle, sh);
        } else if (streamTrees.felled) {
            streamTrees.felled(handle);   // the whole rock came loose
        }
        const float yawRad = float(bodyYaw) * 1.57079633f;
        const float q[4] = {0.0f, std::sin(yawRad * 0.5f), 0.0f, std::cos(yawRad * 0.5f)};
        const Vec3 still{0.0f, 0.0f, 0.0f};
        // ...and every other body's window over the rock was cut from the whole of it (see carveStreamTree's thaw)
        thawAt(Vec3{bodyTx, so.baseY + 0.5f * float(sy) * VOXEL_M, bodyTz}, 0.5f * float(maxi(sx, maxi(sy, sz))) * VOXEL_M,
               /*world=*/true);
        if (!makeLooseBody(ph, slot, std::move(piece), tx, ty, tz,
                           Vec3{float(lo[0]) * VOXEL_M, float(lo[1]) * VOXEL_M, float(lo[2]) * VOXEL_M}, Vec3{bodyTx, so.baseY, bodyTz},
                           q, still, still, /*felled=*/false, /*scenery=*/false, uint8_t(kDebrisStone), float3{1.0f, 1.0f, 1.0f},
                           p.nowMs, p.nowMs, /*withWindow=*/true, /*cell0=*/VOXEL_M, /*skinM=*/0.01f)) {
            std::printf("  fell     streamed rock %d: its piece made no body (%s)%c", handle, looseFail_ ? looseFail_ : "?", 10);
            std::fflush(stdout);
            return false;
        }
        Debris &d = debris_[slot];
        if (fellWhy()) {   // what its window holds where it is (winBoxes_ is still that window's scratch)
            Vec3 bl{0, 0, 0}, bh{0, 0, 0};
            ph.boundsOf(d.phys, &bl, &bh);
            int over = 0;
            for (const VoxBox &w : winBoxes_)
                if (w.cx + w.hx > bl.x && w.cx - w.hx < bh.x && w.cy + w.hy > bl.y && w.cy - w.hy < bh.y && w.cz + w.hz > bl.z &&
                    w.cz - w.hz < bh.z) {
                    if (over++ < 6)
                        std::printf("  fellwhy  rock piece's window box INSIDE it: centre (%.2f %.2f %.2f) half (%.2f %.2f %.2f)%c",
                                    double(w.cx), double(w.cy), double(w.cz), double(w.hx), double(w.hy), double(w.hz), 10);
                }
            std::printf("  fellwhy  rock piece: bounds y %.2f..%.2f, window %d, %zu boxes, %d overlap it%c", double(bl.y), double(bh.y),
                        d.window, winBoxes_.size(), over, 10);
            // ...and against its OWN boxes (a quarter turn about y: half-sizes swap on odd turns), deeper than 5 mm
            float m[9];
            quatMat3(d.quat, m);
            int real = 0;
            for (const VoxBox &pb : d.boxes) {
                const Vec3 c{d.pos.x + m[0] * pb.cx + m[1] * pb.cy + m[2] * pb.cz, d.pos.y + m[3] * pb.cx + m[4] * pb.cy + m[5] * pb.cz,
                             d.pos.z + m[6] * pb.cx + m[7] * pb.cy + m[8] * pb.cz};
                const float phx = fabsf(m[0]) * pb.hx + fabsf(m[2]) * pb.hz, phz = fabsf(m[6]) * pb.hx + fabsf(m[8]) * pb.hz;
                for (const VoxBox &w : winBoxes_) {
                    const float ox = minf(c.x + phx, w.cx + w.hx) - maxf(c.x - phx, w.cx - w.hx);
                    const float oy = minf(c.y + pb.hy, w.cy + w.hy) - maxf(c.y - pb.hy, w.cy - w.hy);
                    const float oz = minf(c.z + phz, w.cz + w.hz) - maxf(c.z - phz, w.cz - w.hz);
                    if (ox > 0.005f && oy > 0.005f && oz > 0.005f && real++ < 6)
                        std::printf("  fellwhy  REAL overlap %.3f x %.3f x %.3f: piece box y %.2f..%.2f, window box (%.2f %.2f %.2f) y %.2f..%.2f "
                                    "half x %.2f z %.2f%c",
                                    double(ox), double(oy), double(oz), double(c.y - pb.hy), double(c.y + pb.hy), double(w.cx), double(w.cy),
                                    double(w.cz), double(w.cy - w.hy), double(w.cy + w.hy), double(w.hx), double(w.hz), 10);
                }
            }
            std::printf("  fellwhy  rock piece: %d real overlap(s) with its window%c", real, 10);
            // ...and what it STANDS on: window boxes whose top is within 3 cm of a piece box's bottom, under it
            int under = 0;
            for (const VoxBox &pb : d.boxes) {
                const Vec3 c{d.pos.x + m[0] * pb.cx + m[1] * pb.cy + m[2] * pb.cz, d.pos.y + m[3] * pb.cx + m[4] * pb.cy + m[5] * pb.cz,
                             d.pos.z + m[6] * pb.cx + m[7] * pb.cy + m[8] * pb.cz};
                const float phx = fabsf(m[0]) * pb.hx + fabsf(m[2]) * pb.hz, phz = fabsf(m[6]) * pb.hx + fabsf(m[8]) * pb.hz;
                for (const VoxBox &w : winBoxes_) {
                    const float ox = minf(c.x + phx, w.cx + w.hx) - maxf(c.x - phx, w.cx - w.hx);
                    const float oz = minf(c.z + phz, w.cz + w.hz) - maxf(c.z - phz, w.cz - w.hz);
                    const float gap = (c.y - pb.hy) - (w.cy + w.hy);
                    if (ox > 0.001f && oz > 0.001f && gap > -0.03f && gap < 0.03f && under++ < 6)
                        std::printf("  fellwhy  STANDS ON window box (%.2f %.2f %.2f) top %.3f, half x %.2f y %.2f z %.2f -- gap %.3f%c",
                                    double(w.cx), double(w.cy), double(w.cz), double(w.cy + w.hy), double(w.hx), double(w.hy),
                                    double(w.hz), double(gap), 10);
                }
            }
            std::printf("  fellwhy  rock piece: %d window box(es) right under it%c", under, 10);
        }
        d.matBase = flyers_[size_t(sh.base)].matBase;   // the rock's own colours
        d.absorbR = kFellLootReachM;                     // walked up to, never flown in from across the clearing
        // -- ...AND IT BREAKS INTO CHUNKS, AS A FELLED TREE DOES (user 2026-10-13: "the rock never broke apart into
        //    chunks when made into a rigid body. when a static object gets split from the static terrain, it now
        //    becomes a unstatic rigid body. make this a rule. where it then breaks into chunks, much like the trees
        //    after they fall"): `severed` puts it on the clock everything off the static world is on (kBreakAfterMs,
        //    updateDebris' break), and shatterFelled cuts it into the tree's loot pieces, at the tree's size
        d.severed = true;
        d.voxSolid = int(j.fallN);
        d.chunkVox = p.wholeCap;
        std::printf("  fell     streamed rock %d: %ld voxels came away as a stone body (%d x %d x %d, %zu boxes), %ld stay -- "
                    "no tilt, physics only%c",
                    handle, j.fallN, tx, ty, tz, d.boxes.size(), j.stayN, 10);
        std::fflush(stdout);
        rebuildTlas();
        return true;
    }
    Blas fallBlas = recordLooseBuild(j.fallMesh);
    if (!fallBlas.valid()) return false;
    fwMark(0);   // its structure
    std::printf("  fell     streamed tree: centre of mass %.1f x its footing's half-width over the cut -- %s%c",
                double(j.toppleRatio), j.topples ? "it goes over" : "it stands, gravity only", 10);
    // THE ACTOR STANDS WHERE THE MODEL DOES, at its corner, wearing its quarter turn
    const float yawRad = float(bodyYaw) * 1.57079633f;
    // (the fresh Jolt trees' crown at kCrownDensity -- see computeStreamFell's fresh collider)
    // (4, not 30 -- user 2026-11-28: "is the weight of the tree accurate?": at 30 the test fir's crown boxes weighed 41 t on a
    //  19 t trunk; a conifer's needles and branches are 15-25% of it, ~5 t -- ~4 kg/m^3 over the crown boxes' bulk, ~24 t in all)
    constexpr float kCrownDensity = 4.0f;
    const int phys = ph.addCompoundBody(j.boxes.data(), int(j.boxes.size()), Vec3{bodyTx, so.baseY, bodyTz}, yawRad,
                                        kTimberDensity, nullptr, j.crownFrom, kCrownDensity);
    if (phys < 0) {
        retireLoose(std::move(fallBlas), TriPool::kInvalid, 0);
        return false;
    }
    // (THE MASS OFF THE VOXELS, not the boxes' bulk -- 11-28: the 0.4 m wood cells swelled a 25 m^3 trunk to ~72, 54 t: the trunk's
    //  own voxels at timber's density, and the crown a fifth of the whole, as a conifer's is. The boxes still place its centre)
    // EACH TREE ITS OWN WEIGHT (user 2026-11-28, physics.bat: "make sure each tree has its own weight"): its own trunk's
    // voxels at its species' green wood (pinegen::pgGreenDensity), its own crown's at kCrownSolidFrac of that (a crown's
    // bulk is mostly air: limbs, twigs, needles -- ~20% of a conifer's weight on the test fir). A tall cedar, a squat oak, a
    // bushy fir -- each what its wood weighs. (Off physics.bat: the trunk at timber's, x 1/0.8, as before)
    if (j.crownFrom >= 0 && j.trunkVox > 0) {
        constexpr double kVoxM3 = double(VOXEL_M) * VOXEL_M * VOXEL_M;
        if (rawPhysics()) {
            const int sp = streamTrees.speciesOfKind ? streamTrees.speciesOfKind(int(p.so.modelIndex)) : -1;
            const double rho = double(pinegen::pgGreenDensity(sp));
            const double kg = double(j.trunkVox) * kVoxM3 * rho + double(j.crownVox) * kVoxM3 * rho * double(kCrownSolidFrac);
            ph.setBodyMass(phys, float(kg));
            if (fellWhy())
                std::printf("  fellwhy  WEIGHT: %s, %.0f kg/m^3 green -- trunk %ld voxels %.1f t, crown %ld voxels %.1f t, %.1f t in all%c",
                            pinegen::pgKindName(sp), rho, j.trunkVox, double(j.trunkVox) * kVoxM3 * rho / 1000.0, j.crownVox,
                            double(j.crownVox) * kVoxM3 * rho * double(kCrownSolidFrac) / 1000.0, kg / 1000.0, 10);
        } else {
            ph.setBodyMass(phys, float(double(j.trunkVox) * kVoxM3 * kTimberDensity / 0.8));
        }
    }
    // ...AND ITS LEAN (V2_RAW_PHYSICS -- physics.bat, user 2026-11-28, how a raw tree should go over: "2", the lean): no tree
    // stands dead true. Each tree's own, fixed by where it stands: 3-8 degrees, a direction of its own -- its weight carried
    // that far off its stump (Physics::leanMass). Cut through on a flat cut it goes over that way, by gravity alone; a slight
    // lean on a wide stump may stand, as in a wood
    if (rawPhysics() && j.topples) {
        float ang = 0.0f, dir = 0.0f;
        rawLeanOf(so.cx, so.cz, p.swingDir, &ang, &dir);
        const float off = ph.leanMass(phys, std::cos(dir), std::sin(dir), ang);
        // ...AND THE SOLVER MAY NOT SLEEP IT BEFORE IT GOES (the first lean test: its weight 0.9 m past its support, and it
        // stood -- ASLEEP at 2 s, state 1). A tree coming over starts slow: 0.4 s in, its kinetic energy is ~0.016 J/kg,
        // under the body's 0.05 sleep line, so PhysX froze it mid-tip. A falling tree has no such line: near zero here
        // (1e-4 J/kg -- a still body still sleeps), and kDebrisSleepThresh's once it has settled, as any felled body's
        ph.allowSleep(phys, 1.0e-4f);
        if (fellWhy())
            std::printf("  fellwhy  RAW lean: %.1f degrees toward (%.2f, %.2f) -- its weight %.2f m off its foot%c",
                        double(ang * 57.29578f), double(std::cos(dir)), double(std::sin(dir)), double(off), 10);
    }
    if (fellWhy() && j.crownFrom >= 0)
        std::printf("  fellwhy  JOLT fresh collider: %d exact+wood boxes, %d crown boxes, %.0f kg\n", j.crownFrom,
                    int(j.boxes.size()) - j.crownFrom, double(ph.massOf(phys)));
    if (j.crownFrom < 0) {
        double logVol = 0.0;
        for (const VoxBox &b : j.boxes) logVol += 8.0 * double(b.hx) * b.hy * b.hz;
        ph.setBodyMass(phys, maxf(50.0f, float(logVol * kTimberDensity)));
    }
    // ARMED, NOT DRIVING (v1's own correction): it drops onto its cut face; the hinge fires on landing
    ph.stopBody(phys);
    ph.markFelled(phys, true);

    Debris &d = debris_[slot];
    d = Debris{};
    d.live = true;
    d.felled = true;
    d.chunkVox = p.wholeCap;
    {   // AWAY FROM THE AXE
        const float dl = sqrtf(p.swingDir.x * p.swingDir.x + p.swingDir.z * p.swingDir.z);
        if (j.topples && dl > 1e-4f) {
            d.tipAxis = Vec3{-p.swingDir.z / dl, 0.0f, p.swingDir.x / dl};
            d.tipArmed = true;
        }
    }
    // A STUMP BREAKS AT ONCE (fellStreamStump), into v1.6's stump pieces: a sixth of it each, no smaller than
    // kStumpMinVox, no bigger than the tree's own (pumpStumps' hint)
    if (p.stump) {
        d.breakNow = true;
        d.tipArmed = false;
        d.chunkVox = mini(p.wholeCap, maxi(kStumpMinVox, int(j.fallN) / kStumpPieces));
    }
    d.boxes = j.boxes;
    d.phys = phys;
    d.bornMs = p.nowMs;
    d.lastMs = p.nowMs;
    d.blas = std::move(fallBlas);
    d.triOffset = pool_.upload(ctx_, j.fallMesh.tri);
    d.tris = j.fallMesh.tri.size();
    d.voxels = t.sx * t.sy * t.sz;   // a whole tree: scenery, never collected whole
    d.vox = std::move(j.fallVol);
    d.voxIx = std::make_shared<const std::vector<uint32_t>>(std::move(j.fallIx));
    d.voxIxOf = d.vox.data();
    d.vsx = t.sx, d.vsy = t.sy, d.vsz = t.sz;
    d.takesAs = kDebrisWood;
    d.matBase = flyers_[size_t(sh.base)].matBase;   // the tree's own colours
    d.topples = j.topples;
    // ITS STUMP, for the tilt to stand it on (buildTiltStump) -- the tree's handle, not a chunk's slot
    d.srcChunk = kStreamTreeOwner;
    d.srcSlot = handle;
    // (Jolt: it will hang on its hinge -- its own stump stays out of the windows until the wood tears; joltOwnStumpOff_)
    // (the fresh Jolt trees stand ON their stump -- no hinge holds them, so it stays solid under them: the 11-26 hinge only)
    if (ph.onJolt() && d.tipArmed && d.topples && !(std::getenv("V2_JOLT_TREES_FRESH") && std::atoi(std::getenv("V2_JOLT_TREES_FRESH")) == 1)) joltOwnStumpOff_.push_back({handle, int(so.decorSlot)});
    // (the PhysX raw fell's hinge leaves its stump out once the butt has dropped onto it -- see pxSeated in updateDebris)
    sh.stumpSo = so;
    sh.stumpTop = j.stayN > 0 ? j.stumpTop : -1;
    d.halfM[0] = 0.5f * float(t.sx) * VOXEL_M;
    d.halfM[1] = 0.5f * float(t.sy) * VOXEL_M;
    d.halfM[2] = 0.5f * float(t.sz) * VOXEL_M;
    d.originOff = Vec3{0.0f, 0.0f, 0.0f};
    d.pos = Vec3{bodyTx, so.baseY, bodyTz};
    d.quat[0] = 0.0f;
    d.quat[1] = std::sin(yawRad * 0.5f);
    d.quat[2] = 0.0f;
    d.quat[3] = std::cos(yawRad * 0.5f);
    d.winCentre = d.pos;

    // ---- V2_FELL_WHY: THE CUT, AS A MAP (2026-11-28, the raw felling: "the notch isn't decisive yet" -- what the bites
    //      left): each column of the trunk's footprint, looked down on -- '#' the butt rests on the stump (gap <= 1 voxel),
    //      'n' a gap over the stump (the notch), 'o' butt with no stump under it, 's' stump with nothing on it, '.' air;
    //      'C' the falling part's centre of mass over it. Rows z, columns x, the model's own axes; the swing's way said
    if (fellWhy()) {
        const int sxm = t.sx, sym = t.sy, szm = t.sz;
        const size_t plm = size_t(sxm) * size_t(szm);
        double cmx = 0.0, cmz = 0.0, cmn = 0.0;
        for (const uint32_t fi : *d.voxIx) {   // (the fall's voxels -- moved into the body above)
            const int vy = int(fi / plm), vr = int(fi - size_t(vy) * plm), vz = vr / sxm, vx = vr - vz * sxm;
            (void)vy;
            cmx += vx + 0.5, cmz += vz + 0.5, cmn += 1.0;
        }
        const int ccx = cmn > 0 ? int(cmx / cmn) : -1, ccz = cmn > 0 ? int(cmz / cmn) : -1;
        int x0 = sxm, x1 = -1, z0 = szm, z1 = -1;
        std::vector<int> buttLo(plm, -1), stumpHi(plm, -1);
        for (int z = 0; z < szm; ++z)
            for (int x = 0; x < sxm; ++x) {
                const size_t c = size_t(x) + size_t(z) * size_t(sxm);
                for (int y = 0; y < mini(sym, j.stumpTop + 40); ++y)
                    if (c + size_t(y) * plm < d.vox.size() && d.vox[c + size_t(y) * plm] != mat::AIR) { buttLo[c] = y; break; }
                for (int y = mini(sym - 1, j.stumpTop + 2); y >= 0; --y)
                    if (j.stumpVol[c + size_t(y) * plm] != mat::AIR) { stumpHi[c] = y; break; }
                if ((buttLo[c] >= 0 && buttLo[c] <= j.stumpTop + 12) || (stumpHi[c] >= j.stumpTop - 12 && stumpHi[c] >= 0))
                    x0 = mini(x0, x), x1 = maxi(x1, x), z0 = mini(z0, z), z1 = maxi(z1, z);
            }
        std::printf("  cut      stump top row %d, the fall's centre of mass at column (%d, %d); swing (%.2f, %.2f) world%c", j.stumpTop,
                    ccx, ccz, double(p.swingDir.x), double(p.swingDir.z), 10);
        for (int z = z0; z <= z1 && x1 >= x0; ++z) {
            char line[256];
            int n = 0;
            for (int x = x0; x <= x1 && n < 250; ++x) {
                const size_t c = size_t(x) + size_t(z) * size_t(sxm);
                const bool b = buttLo[c] >= 0 && buttLo[c] <= j.stumpTop + 12, st = stumpHi[c] >= 0 && stumpHi[c] >= j.stumpTop - 12;
                char ch = '.';
                if (b && st) ch = (buttLo[c] - stumpHi[c] <= 2) ? '#' : 'n';
                else if (b) ch = 'o';
                else if (st) ch = 's';
                if (x == ccx && z == ccz) ch = 'C';
                line[n++] = ch;
            }
            line[n] = 0;
            std::printf("  cut      %s%c", line, 10);
        }
    }
    // ---- the stump: the tree's own model with the top gone, its trunk collider cut down to it ------
    sh.a.a = std::move(j.stumpVol);
    // ...AND EVERY OTHER BODY'S WINDOW OVER IT CUT AGAIN, as a felled rock's are (V2_RAW_PHYSICS -- physics.bat, user
    // 2026-11-28: "theres instances of floating chunks": physwatch had them ASLEEP "held by a static", a window box 1.5-1.8 m
    // up -- a window cut while the tree still stood keeps its trunk; the pieces landed on the ghost of it)
    if (rawPhysics())
        thawAt(Vec3{so.cx, so.baseY + 0.5f * float(t.sy) * VOXEL_M, so.cz}, 0.5f * float(maxi(t.sx, maxi(t.sy, t.sz))) * VOXEL_M,
               /*world=*/true);
    // ...ITS BEEHIVE, if it hung above the cut, goes over with the top (TreeStream::toppleHive) -- before felled() hides it
    if (streamTrees.toppleHive)
        streamTrees.toppleHive(handle, slot, j.stayN > 0 ? float(j.stumpTop + 1) * VOXEL_M : 0.0f, ph, p.nowMs);
    if (j.stayN > 0) {
        // the stump's mesh off the frame too: until it lands the slot draws the last mesh, the whole
        // tree, for a frame or two -- so the slot is cleared now and shows the stump when it lands
        if (sh.meshF.valid()) sh.meshF.get();   // a blow's mesh still out describes the whole tree: dropped
        // ...NOT HIDDEN ANY MORE (user 2026-12-08, v2_edit_033: "the bottom trunk of the tree dissapeared briefly when
        // cutting the tree donw"): cleared, the slot drew NOTHING under the cut for the 2-5 frames the stump's mesh took
        // -- the ground showed through where the stump stands. The last mesh stays drawn instead: above the cut it lies
        // exactly under the falling half (which starts where the tree stood -- 0.0 deg over at 0.1 s), so nothing shows
        // twice, and when the stump's mesh lands pumpStreamMeshes swaps it into the same model in place, as every blow's
        // does. kHideUntilStump = true: the old clearing
        constexpr bool kHideUntilStump = false;
        if (kHideUntilStump && streamTrees.setModel) streamTrees.setModel(handle, -2);   // hidden until the stump's mesh lands
        startStreamMesh(handle, sh);
        if (streamTrees.setTrunkTop) streamTrees.setTrunkTop(handle, float(j.stumpTop + 1) * VOXEL_M);
    } else if (streamTrees.felled) {
        streamTrees.felled(handle);   // nothing left standing
    }
    // ...AND THE STUMP FOLLOWS ITS TREE (v1.6's PendingStump): when the felled half has come apart, pumpStumps
    // brings the stump away too -- only when most of the tree went over (a limb sheared off leaves the tree)
    // EVERY TREE ALIKE (user 2026-10-13: "a certain kind of tree, when it does fall, the base doesnt break apart. all
    // trees should behave the same"): it asked j.topples too, and the squat crowns -- the firs whose top DROPS rather
    // than going over (/fellall: kinds 4 9 38 45 47 49) -- kept their stumps; and kind 9's low skirt left a stump
    // bigger than its top. Now any fell a third or more of what stands brings the stump; a limb still does not.
    if (fellWhy())
        std::printf("  fellwhy  streamed tree %d (kind %d): %d voxels fall, %d stay, topples %d (ratio %.2f) -> stump %s%c", handle,
                    int(p.so.modelIndex), j.fallN, j.stayN, j.topples ? 1 : 0, double(j.toppleRatio),
                    (!p.stump && j.stayN > 0 && j.fallN * 3 >= j.stayN) ? "follows" : "STAYS", 10);
    if (!p.stump && j.stayN > 0 && j.fallN * 3 >= j.stayN)
        stumpQueue_.push_back(PendingStump{kStreamTreeOwner, handle, Vec3{so.tx, so.baseY, so.tz}, p.wholeCap, slot,
                                           p.nowMs});
    fwMark(1);   // body, upload, stump
    {
        Vec3 lo{0, 0, 0}, hi{0, 0, 0};
        if (ph.boundsOf(phys, &lo, &hi)) {
            d.winLo = Vec3{lo.x - kStaticPadM, lo.y - kStaticPadM, lo.z - kStaticPadM};
            d.winHi = Vec3{hi.x + kStaticPadM, hi.y + kStaticPadM, hi.z + kStaticPadM};
            winCrownBody_ = (rawPhysics() && d.felled && d.topples) ? phys : -1;   // (appendCrownBoxes)
            d.window = buildSolidWindow(ph, d.winLo, d.winHi, d.felled, /*reachGround=*/true, &d.winLo);
            winCrownBody_ = -1;
        }
    }
    fwMark(2);   // the physics window
    // (...ONLY WHEN THE TREE GOES -- user 2026-11-19: "sometimes when hitting a tree with the car... the tree will play the
    //  felling sound,,, but it wont fall": the car's bites cut a bark slab or a low bough loose -- 403 voxels fall, 44,070
    //  stay -- and any piece that fell cracked and thudded as a whole tree. A real share now: a quarter of what stays, or
    //  3,000 voxels -- the test the stump's follow uses; a chip comes away silent, as a chip does)
    const bool treeGoes = j.fallN * 3 >= j.stayN || j.fallN >= 3000;
    if (!p.stump && treeGoes && fellSounds_.size() < 32) {   // (the crack -- see FellSound)
        FellSound fs;
        fs.at = Vec3{so.cx, so.baseY + 1.5f, so.cz};
        fs.heightM = float(so.vsy) * VOXEL_M, fs.born = d.bornMs, fs.slot = slot, fs.kind = so.modelIndex;
        fellSounds_.push_back(fs);
        if (thudWatch_.size() < 32) {
            ThudWatch tw;
            tw.born = fs.born, tw.slot = fs.slot, tw.heightM = fs.heightM;
            thudWatch_.push_back(std::move(tw));
        }
    }
    std::printf("  fell     streamed tree %d: %ld voxels fall, %ld stay (%s), collider %zu boxes, %.1f ms on the frame%c", handle,
                j.fallN, j.stayN, p.hinged ? "the hinge gave" : "cut through", d.boxes.size(), p.testMs + fwT[2], 10);
    std::printf("  fell     stages: test %.1f | worker: split %.1f  mesh %.1f  boxes %.1f | blas %.1f  body %.1f  window %.1f ms%c",
                p.testMs, j.splitMs, j.meshMs, j.boxMs, fwT[0], fwT[1] - fwT[0], fwT[2] - fwT[1], 10);
    std::fflush(stdout);
    setDebrisInstance(slot, d.pos, d.quat);
    debrisDirty_ = true;
    rebuildTlas();
    return true;
}

void World::dropHangers(Chunk &c, const Solid &so, const ModelTemplate &t) {
    const float ex = float(t.sx) * VOXEL_M, ez = float(t.sz) * VOXEL_M;
    float ax = 0.0f, az = 0.0f, bx = 0.0f, bz = 0.0f;
    solidWorldSpace(so, 0.0f, 0.0f, &ax, &az);
    solidWorldSpace(so, ex, ez, &bx, &bz);
    const float x0 = minf(ax, bx), x1 = maxf(ax, bx);
    const float z0 = minf(az, bz), z1 = maxf(az, bz);
    for (size_t i = 0; i < c.decorAt.size() && i < c.decorDesc.size(); ++i) {
        const DecorAt &q = c.decorAt[i];
        if (q.kind != 4 && q.kind != 5 && q.kind != 6) continue;   // cones, hives, fruit
        if (!c.decorDesc[i].instanceMask) continue;
        if (q.x < x0 || q.x > x1 || q.z < z0 || q.z > z1) continue;
        if (q.y < so.baseY) continue;
        // ...AND NOT ABOVE IT. Asked for anything that is cut now, not only a
        // tree, so a mushroom under a pine must not take the pine's cones.
        if (q.y > so.top) continue;
        c.decorDesc[i].instanceMask = 0;
        // -- THE FRUIT COMES DOWN; IT DOES NOT VANISH AND IT DOES NOT HANG --
        //
        // (user 2026-09-22: "when cutting down a oak tree with
        //  apples/oranges, they float in place and dont fall with the
        //  tree".)
        //
        // This loop hid cones and hives and never looked at kind 6, so an
        // oak's crop stayed hanging in the air where its branches had been.
        // Hiding it would be the cone's answer; a fruit is food, so it is
        // queued with where it hung and which fruit it is, and the app --
        // which owns the drops and the kit -- lets it fall: as a pickable
        // fruit, exactly as one shot off the branch does, while there is a
        // drop slot for it, and as a falling body after that (see
        // spawnFruitBody). Recorded as taken the way a pick records it, so
        // a re-adopted chunk does not hang it back up.
        if (q.kind == 6) {
            const ModelTemplate &ft = templateFor(6, int(q.index));
            fallenFruit_.push_back(
                FallenFruit{Vec3{q.midX(), q.y + 0.5f * float(ft.sy) * VOXEL_M, q.midZ()},
                            int(q.index)});
            hiddenScatter_.insert({so.ownerChunk, int(i)});
            continue;
        }
        markFelled(c, so.ownerChunk, int(i));
    }
}

void World::spawnFruitBody(Physics &ph, const Vec3 &at, int kind, double nowMs) {
    if (!ph.available()) return;
    const ModelTemplate &t = templateFor(6, kind);
    if (t.volume.empty() || t.sx <= 0) return;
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
    const Vec3 still{0.0f, 0.0f, 0.0f};
    const Vec3 spin{jitter(1.4f), jitter(1.4f), jitter(1.4f)};
    spawnDebris(ph, cube, n, at, still, spin, nowMs, 0.0f, nullptr, kDebrisSoft,
                kAbsorbAnywhere, t.matBase);
}

void World::hingeRow(const std::vector<uint8_t> &vol, int sx, int sy, int sz, int *row,
                         int *count, long *above, const std::vector<uint8_t> *orig,
                         int *origCount, const std::vector<uint32_t> *solidIx, bool bole) {
    int bestRow = -1, bestN = INT_MAX, bestO = 0;
    float bestFrac = 2.0f;
    const int top = maxi(2, sy / 2);
    std::vector<int> perRow(size_t(sy), 0), origRow(size_t(sy), 0);
    const size_t plane = size_t(sx) * size_t(sz);
    // THE BOLE'S DISC (bole): off the template, a few rows up its foot -- the middle of what stands within 1.5 m of the
    // model's middle, and a radius of that area's own plus two voxels
    std::vector<int> rowAll;   // (the whole row, for `above`, when the counts are the bole's)
    float bcx = 0.0f, bcz = 0.0f, br2 = -1.0f;
    if (bole && orig && sy > 8) {
        const int yb = mini(sy - 1, 7);
        double ax = 0.0, az = 0.0;
        int an = 0;
        for (int z = 0; z < sz; ++z)
            for (int x = 0; x < sx; ++x) {
                const float ddx = float(x) + 0.5f - 0.5f * float(sx), ddz = float(z) + 0.5f - 0.5f * float(sz);
                if (ddx * ddx + ddz * ddz > 225.0f || (*orig)[size_t(x) + size_t(z) * size_t(sx) + size_t(yb) * plane] == mat::AIR)
                    continue;
                ax += x + 0.5, az += z + 0.5, ++an;
            }
        if (an > 0) {
            bcx = float(ax / an), bcz = float(az / an);
            const float r = std::sqrt(float(an) / 3.14159265f) + 2.0f;
            br2 = r * r;
            rowAll.assign(size_t(sy), 0);
        }
    }
    auto inBole = [&](size_t i) {
        if (br2 < 0.0f) return true;
        const size_t r = i % plane;
        const float ddx = float(r % size_t(sx)) + 0.5f - bcx, ddz = float(r / size_t(sx)) + 0.5f - bcz;
        return ddx * ddx + ddz * ddz <= br2;
    };
    if (solidIx) {
        // The template's solid voxels -- a superset of `vol` and of `orig`,
        // which is the template itself. See ModelTemplate::solidIx.
        for (const uint32_t i : *solidIx) {
            const int y = int(i / plane);
            const bool in = inBole(i);
            if (vol[i] != mat::AIR) {
                if (in) ++perRow[size_t(y)];
                if (!rowAll.empty()) ++rowAll[size_t(y)];
            }
            if (in && orig && y < top && (*orig)[i] != mat::AIR) ++origRow[size_t(y)];
        }
    } else if (br2 >= 0.0f) {
        for (int y = 0; y < sy; ++y)
            for (size_t k = 0; k < plane; ++k) {
                const size_t i = size_t(y) * plane + k;
                const bool in = inBole(i);
                if (vol[i] != mat::AIR) {
                    if (in) ++perRow[size_t(y)];
                    ++rowAll[size_t(y)];
                }
                if (in && y < top && (*orig)[i] != mat::AIR) ++origRow[size_t(y)];
            }
    } else
        for (int y = 0; y < sy; ++y) {
            const size_t y0 = size_t(y) * plane;
            int n = 0, o = 0;
            for (size_t k = 0; k < plane; ++k) {
                if (vol[y0 + k] != mat::AIR) ++n;
                if (orig && y < top && (*orig)[y0 + k] != mat::AIR) ++o;
            }
            perRow[size_t(y)] = n;
            origRow[size_t(y)] = o;
        }
    for (int y = 0; y < sy; ++y) {
        const int n = perRow[size_t(y)], o = origRow[size_t(y)];
        // ROW ZERO IS THE FOOT and is never the hinge -- a tree standing on
        // the ground has its narrowest section there by construction on
        // anything that tapers.
        if (y < 1 || y >= top) continue;
        if (orig) {
            if (o <= 0 || n >= o) continue;   // not cut here
            const float f = float(n) / float(o);
            if (f < bestFrac || (f == bestFrac && n < bestN)) {
                bestFrac = f;
                bestN = n;
                bestO = o;
                bestRow = y;
            }
        } else if (n < bestN) {
            bestN = n;
            bestRow = y;
        }
    }
    if (origCount) *origCount = bestO;
    if (bestRow < 0) {
        if (row) *row = -1;
        if (count) *count = 0;
        if (above) *above = 0;
        return;
    }
    long up = 0;
    for (int y = bestRow + 1; y < sy; ++y) up += rowAll.empty() ? perRow[size_t(y)] : rowAll[size_t(y)];
    if (row) *row = bestRow;
    if (count) *count = bestN;
    if (above) *above = up;
}

float World::looseFraction(const std::vector<uint8_t> &vol, int sx, int sy, int sz,
                        const std::vector<uint32_t> *solidIx,
                        const std::shared_ptr<const SeverGraph> &graph) const {
    const int f = severCellFor(sx, sy, sz);   // the split in fellTree reads the same grid
    const int nx = (sx + f - 1) / f, ny = (sy + f - 1) / f, nz = (sz + f - 1) / f;
    const size_t n = size_t(nx) * size_t(ny) * size_t(nz);
    if (!n) return 0.0f;
    fell_.sevCells_ = n;
    fell_.sevGraph_.reset();
    if (solidIx && graph) {
        // THE COMPACT FLOOD -- see SeverGraph. sevSeen_ is left for
        // sevSeenDense to write, on the one blow that fells the tree.
        const auto gT0 = std::chrono::steady_clock::now();
        const SeverGraph &g = *graph;
        const size_t nc = g.dense.size();
        // ALIVE: 1 a cell with only LEAVES in it, 2 one with WOOD (user 2026-10-13: "this tree is clearly cut in half,
        // but is not falling down ... a certain type of tree" -- the firs whose boughs sweep to the ground: the top's
        // leaves lay against the lower boughs' leaves and the flood walked round the cut through them, /fellall 5 of
        // 24 kinds stood sawn through). The flood holds by WOOD from the ground first, then gives the leaves to the
        // wood that reached them -- a leaf touching the stump's bough stays, one only on the top's goes with it.
        fell_.sevAlive_.assign(nc, 0);
        size_t solidC = 0;
        for (size_t k = 0; k < solidIx->size(); ++k) {
            const uint8_t mv = vol[(*solidIx)[k]];
            if (mv == mat::AIR) continue;
            uint8_t &a = fell_.sevAlive_[g.cellOf[k]];
            if (!a) ++solidC;
            static const bool kLeavesHold = std::getenv("V2_SEVER_LEAVES") != nullptr;   // (the old way: leaves hold, for an A/B)
            a = std::max<uint8_t>(a, (palette.isFoliage(mv) && !kLeavesHold) ? 1 : 2);
        }
        if (!solidC) return 0.0f;
        fell_.sevSeenC_.assign(nc, 0);
        fell_.sevStack_.clear();
        size_t reachedC = 0;
        for (const uint32_t c : g.ground)
            if (fell_.sevAlive_[c] == 2 && !fell_.sevSeenC_[c]) {
                fell_.sevSeenC_[c] = 1;
                ++reachedC;
                fell_.sevStack_.push_back(int(c));
            }
        for (int pass = 0; pass < 2; ++pass) {   // (0: wood through wood; 1: every reached cell into its leaves)
            if (pass == 1)
                for (size_t c = 0; c < nc; ++c)
                    if (fell_.sevSeenC_[c]) fell_.sevStack_.push_back(int(c));
            while (!fell_.sevStack_.empty()) {
                const size_t p = size_t(fell_.sevStack_.back());
                fell_.sevStack_.pop_back();
                for (int o = 0; o < 6; ++o) {
                    const int32_t q = g.nbr[p * 6 + size_t(o)];
                    if (q < 0 || fell_.sevAlive_[size_t(q)] != (pass == 0 ? 2 : 1) || fell_.sevSeenC_[size_t(q)]) continue;
                    fell_.sevSeenC_[size_t(q)] = 1;
                    ++reachedC;
                    fell_.sevStack_.push_back(int(q));
                }
            }
        }
        fell_.sevGraph_ = graph;
        if (hitTiming())
            std::printf("  hit      flood: %zu cells of %zu (compact): %.2f ms\n", solidC, n, msSince(gT0));
        fell_.sevLooseCells_ = int(solidC - reachedC);
        fell_.sevLooseFrac_ = float(double(solidC - reachedC) / double(solidC));
        return fell_.sevLooseFrac_;
    }
    fell_.sevSolid_.assign(n, 0);
    auto ix = [&](int i, int j, int k) {
        return size_t(i) + size_t(k) * size_t(nx) + size_t(j) * size_t(nx) * size_t(nz);
    };
    size_t solid = 0;
    if (solidIx) {
        // THE TEMPLATE'S SOLID VOXELS ONLY -- see ModelTemplate::solidIx.
        const size_t plane = size_t(sx) * size_t(sz);
        for (const uint32_t i : *solidIx) {
            if (vol[i] == mat::AIR) continue;
            const int y = int(i / plane);
            const int r = int(i - size_t(y) * plane);
            const int z = r / sx;
            uint8_t &cell = fell_.sevSolid_[ix((r - z * sx) / f, y / f, z / f)];
            if (!cell) ++solid;
            cell = std::max<uint8_t>(cell, palette.isFoliage(vol[i]) ? 1 : 2);   // (1 leaves only, 2 wood -- see above)
        }
    } else
        for (int y = 0; y < sy; ++y)
            for (int z = 0; z < sz; ++z)
                for (int x = 0; x < sx; ++x)
                    if (const uint8_t mv = vol[size_t(x) + size_t(z) * size_t(sx) + size_t(y) * size_t(sx) * size_t(sz)];
                        mv != mat::AIR) {
                        uint8_t &cell = fell_.sevSolid_[ix(x / f, y / f, z / f)];
                        if (!cell) ++solid;
                        cell = std::max<uint8_t>(cell, palette.isFoliage(mv) ? 1 : 2);
                    }
    if (!solid) return 0.0f;

    fell_.sevSeen_.assign(n, 0);
    fell_.sevStack_.clear();
    size_t reached = 0;
    for (int k = 0; k < nz; ++k)
        for (int i = 0; i < nx; ++i)
            if (fell_.sevSolid_[ix(i, 0, k)] == 2 && !fell_.sevSeen_[ix(i, 0, k)]) {
                fell_.sevSeen_[ix(i, 0, k)] = 1;
                ++reached;
                fell_.sevStack_.push_back(int(ix(i, 0, k)));
            }
    for (int pass = 0; pass < 2; ++pass) {   // (wood through wood, then the reached wood into its leaves -- see above)
        if (pass == 1)
            for (size_t c = 0; c < n; ++c)
                if (fell_.sevSeen_[c]) fell_.sevStack_.push_back(int(c));
        while (!fell_.sevStack_.empty()) {
            const int p = fell_.sevStack_.back();
            fell_.sevStack_.pop_back();
            const int i = p % nx;
            const int k = (p / nx) % nz;
            const int j = p / (nx * nz);
            static const int off[6][3] = {{1, 0, 0},  {-1, 0, 0}, {0, 1, 0},
                                          {0, -1, 0}, {0, 0, 1},  {0, 0, -1}};
            for (const int *o : off) {
                const int a = i + o[0], b = j + o[1], e = k + o[2];
                if (a < 0 || b < 0 || e < 0 || a >= nx || b >= ny || e >= nz) continue;
                const size_t q = ix(a, b, e);
                if (fell_.sevSolid_[q] != (pass == 0 ? 2 : 1) || fell_.sevSeen_[q]) continue;
                fell_.sevSeen_[q] = 1;
                ++reached;
                fell_.sevStack_.push_back(int(q));
            }
        }
    }
    fell_.sevLooseCells_ = int(solid - reached);
    fell_.sevLooseFrac_ = float(double(solid - reached) / double(solid));
    return fell_.sevLooseFrac_;
}

void World::reapplyDamage(Chunk &c, long long key) {
    (void)c, (void)key;
    // THE SEAM (2026-10-09): no trees or rocks in the world since the terrain went
}

}  // namespace v2
